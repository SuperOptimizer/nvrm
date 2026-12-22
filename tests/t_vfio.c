/* tests/t_vfio.c: gsp_vfio.c on a device that is there, though none of NVIDIA's: QEMU's teaching device (-device edu,
   dma_mask=0xffffffffffff), which copies memory. In a machine with it, under Linux or micros (not part of make test):
     mcc -static -o t_vfio tests/t_vfio.c; t_vfio PCI-ADDRESS [ANOTHER]
   ANOTHER: one with memory behind BAR1, which has 0x1 at its start (-device vmxnet3) */
#define IOVA_LOW (256ull << 20) /* (its registers take 32 bits at a time: below 4 GB) */
#include "../gsp_vfio.c"

#define CHECK(x) do { if (!(x)) { printf("t_vfio: line %d: %s\n", __LINE__, #x); return 1; } } while (0)
enum { SRC = 0x80, DST = 0x88, COUNT = 0x90, CMD = 0x98, BUF = 0x40000 };

static int copy(struct gsp_bus *b, gsp_u64 from, gsp_u64 to, gsp_u32 n, gsp_u32 out)
{
    if (from >> 32 || to >> 32) return printf("t_vfio: beyond 4 GB: too far for 32-bit registers\n"), -1;
    b->wr(b->at, SRC, (gsp_u32)from), b->wr(b->at, DST, (gsp_u32)to), b->wr(b->at, COUNT, n), b->wr(b->at, CMD, 1 | out << 1);
    for (int i = 0; i < 3000; i++) {
        if (!(b->rd(b->at, CMD) & 1)) return 0;
        b->wait(b->at, 1000);
    }
    return -1;
}
int main(int argc, char **argv)
{
    static gsp_u64 one[512], many[1024], more[16];
    char why[256] = "";
    struct gsp_bus b;
    if (argc != 2 && argc != 3) return 2;
    if (gsp_vfio_open(&b, argv[1], why)) return printf("t_vfio: %s\n", why), 1;
    CHECK(!b.vram && !b.vram_size);
    printf("t_vfio: %s an I/O MMU\n", ((struct vfio *)b.at)->noiommu ? "without" : "with");
    CHECK((b.rd(b.at, 0) & 0xffff) == 0xed && b.cfg(b.at, 0, 4) == 0x11e81234 && b.cfg(b.at, 0, 2) == 0x1234 && b.bar[0]);
    b.wr(b.at, 4, 0x12345678);
    CHECK(b.rd(b.at, 4) == ~0x12345678u);
    char *p = b.dma(b.at, 512 * 1024, 1, one, why);
    if (!p) return printf("t_vfio: together: %s\n", why), 1;
    char *q = b.dma(b.at, 4 << 20, 0, many, why);
    if (!q) return printf("t_vfio: apart: %s\n", why), 1;
    for (int i = 1; i < 128; i++) CHECK(one[i] == one[0] + (gsp_u64)i * PG);
    for (int i = 0; i < 1024; i++) for (int k = 0; k < 4; k++) CHECK(!(many[i] & (PG - 1)) && (i == k || many[i] != many[k]));
    for (int i = 0; i < 4 << 20; i++) CHECK(!q[i]);
    /* the card sees each page where it is said to be: page i of the one goes through it to page 1000 - i * 7 of the other */
    CHECK(!b.master(b.at, 1));
    for (int i = 0; i < 128; i += 9) {
        for (int k = 0; k < PG; k++) p[i * PG + k] = (char)(i * 31 + k * 7 + (k >> 8));
        CHECK(!copy(&b, one[i], BUF, PG, 0) && !copy(&b, BUF, many[1000 - i * 7], PG, 1));
        CHECK(!memcmp(p + i * PG, q + (1000 - i * 7) * PG, PG));
    }
    /* and none once it may not */
    CHECK(!b.master(b.at, 0));
    q[0] = 77, copy(&b, BUF, many[0], PG, 1);
    CHECK(q[0] == 77);
    printf("t_vfio: reset: %d\n", b.reset(b.at));
    /* what is given back can be had again */
    b.dma_free(b.at, p, 512 * 1024), b.dma_free(b.at, q, 4 << 20);
    for (int i = 0; i < 100; i++) {
        p = b.dma(b.at, 64 * 1024, 1, more, why);
        if (!p) return printf("t_vfio: again: %s\n", why), 1;
        CHECK(!p[0] && !p[65535]);
        p[0] = p[65535] = 1, b.dma_free(b.at, p, 64 * 1024);
    }
    /* more of them than one would think: with an I/O MMU each in one piece for the card, the large ones for large pages,
       and all addresses are free again at the end */
    static struct { char *p; gsp_u64 at; size_t n; } a[300];
    struct vfio *v = b.at;
    gsp_u64 left = v->iova.left;
    for (int r = 0; r < 3; r++) {
        for (int i = r; i < 300; i += r + 1) {
            if (a[i].p) continue;
            a[i].n = i % 50 ? (size_t)(i % 7 + 1) * PG : i % 100 ? 4 << 20 : 64 * 1024;
            if (!(a[i].p = b.dma(b.at, a[i].n, 0, many, why))) return printf("t_vfio: %d: %s\n", i, why), 1;
            a[i].at = many[0], a[i].p[a[i].n - 1] = 1;
            for (size_t k = 1; !v->noiommu && k < a[i].n / PG; k++) CHECK(many[k] == many[0] + k * PG);
            CHECK(v->noiommu || !(many[0] % (a[i].n > 1 << 20 ? 2 << 20 : a[i].n >= 65536 ? 65536 : PG)));
            for (int k = 0; !v->noiommu && k < 300; k++) CHECK(k == i || !a[k].p || a[k].at + a[k].n <= a[i].at || a[i].at + a[i].n <= a[k].at);
        }
        for (int i = 0; i < 300; i += r == 2 ? 1 : 3) if (a[i].p) b.dma_free(b.at, a[i].p, a[i].n), a[i].p = 0;
    }
    CHECK(v->iova.left == left && !v->nmap && v->iova.n == 1);
    gsp_u64 t = b.now(b.at);
    b.wait(b.at, 20000), t = b.now(b.at) - t;
    CHECK(t >= 20000 && t < 2000000);
    gsp_vfio_close(&b);
    if (gsp_vfio_open(&b, argv[1], why)) return printf("t_vfio: again: %s\n", why), 1;
    gsp_vfio_close(&b);
    if (argc == 3) {
        if (gsp_vfio_open(&b, argv[2], why)) return printf("t_vfio: %s\n", why), 1;
        CHECK(b.vram && b.vram_size == 4096 && *(volatile gsp_u32 *)b.vram == 1 && b.bar[1]);
        gsp_vfio_close(&b);
        printf("t_vfio: BAR1 is there\n");
    }
    CHECK(gsp_vfio_open(&b, "#0", why) && strstr(why, "no NVIDIA GPU"));
    CHECK(gsp_vfio_open(&b, "0000:77:00.0", why));
    printf("t_vfio: ok\n");
    return 0;
}
