/* gsptool.c - nvgsp: starts a card's firmware through VFIO, says what the card says of itself, makes page tables, and stops it
   again
   (gsp.h; docs/nvrm.md, "Without the kernel driver").
     nvgsp [CARD [DIR]]   CARD: a PCI address, or #N, the N-th NVIDIA GPU that vfio-pci has (default #0)
                          DIR: the firmware (default: NVRM_FW, or /lib/firmware/nvidia); scripts/firmware.sh gets it */
#include "gsp.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { CLIENT = 0xc1e00004, DEVICE = 0xcf000001, SUBDEVICE = 0xcf000002, ITS_SPACE = 0xcf000003, OUR_SPACE = 0xcf000004 };

static void say(void *at, const char *line) { (void)at, printf("card: %s\n", line); }

/* The engines, as the firmware lists them: this goes the whole way of an object and a control */
static int engines(struct gsp *g)
{
    static gsp_u32 t[3212 / 4]; /* NV2080_CTRL_FIFO_GET_DEVICE_INFO_TABLE_PARAMS: base, number, more; 32 entries of 100 bytes */
    gsp_u32 root[120 / 4] = {0}, dev[56 / 4] = {0}, sub = 0; /* NV0000/NV0080/NV2080_ALLOC_PARAMETERS */
    dev[1] = CLIENT;
    long e = gsp_rm_alloc(g, CLIENT, 0, CLIENT, 0, root, sizeof root);
    if (!e) e = gsp_rm_alloc(g, CLIENT, CLIENT, DEVICE, 0x80, dev, sizeof dev);
    if (!e) e = gsp_rm_alloc(g, CLIENT, DEVICE, SUBDEVICE, 0x2080, &sub, sizeof sub);
    printf("engines:");
    for (gsp_u32 base = 0; !e; base += 32) {
        memset(t, 0, sizeof t), t[0] = base;
        if ((e = gsp_rm_control(g, CLIENT, SUBDEVICE, 0x20801112, t, sizeof t))) break;
        for (gsp_u32 i = 0; i < t[1] && i < 32; i++) printf(" %.16s", (char *)(t + 3 + 25 * i) + 84);
        if (!(t[2] & 255) || base >= 512) break;
    }
    printf("\n");
    if (e == -1) printf("nvgsp: %s\n", gsp_why(g));
    else if (e) printf("nvgsp: the firmware refuses: status 0x%lx\n", e);
    return e != 0;
}

/* Page tables, buffers of each kind, and the firmware told of both kinds of address space. That the card's engines find
   the way through the tables can only be seen when there are channels. */
static int memory(struct gsp *g, const struct gsp_bus *bus)
{
    static const struct { const char *name; gsp_u64 size; int kind; } t[] = {
        {"its own", 1ull << 30, GSP_VRAM}, {"what the CPU sees", 3 << 20, GSP_VRAM_SEEN}, {"the computer's", 9 << 20, GSP_HOST}
    };
    gsp_u32 its[12] = {0}, our[12] = {0, 1 << 3 | 1 << 6 /* somebody else's; pages may be missing */}; /* NV_VASPACE_ALLOCATION_PARAMETERS */
    struct gsp_buf b[3];
    struct gsp_mem *m = gsp_mem_open(g);
    gsp_u64 left, all, at = bus->now(bus->at);
    int n = 0, bad = 0;
    const char *what = "page tables";
    long e = m ? 0 : -1;
    if (m) gsp_mem_left(m, &left, &all), printf("for us: %llu MB, %llu MB of the memory seen by the CPU\n", all >> 20, bus->vram_size >> 20);
    for (; n < 3 && !e; n++) if ((e = gsp_mem_alloc(m, t[n].size, t[n].kind, 0, &b[n]))) { what = t[n].name; break; }
    for (int i = 1; i < n; i++) { /* (is it there?) */
        volatile unsigned *p = b[i].cpu;
        for (unsigned k = 0; k < b[i].size / 4; k += 1021) p[k] = k * 2654435761u + (unsigned)i;
        for (unsigned k = 0; k < b[i].size / 4; k += 1021) bad += p[k] != k * 2654435761u + (unsigned)i;
    }
    if (!e) what = "the firmware's address space", e = gsp_rm_alloc(g, CLIENT, DEVICE, ITS_SPACE, 0x90f1, its, sizeof its);
    if (!e) e = gsp_mem_share(m, CLIENT, ITS_SPACE);
    if (!e) what = "ours", e = gsp_rm_alloc(g, CLIENT, DEVICE, OUR_SPACE, 0x90f1, our, sizeof our);
    if (!e) e = gsp_mem_attach(m, CLIENT, DEVICE, OUR_SPACE);
    if (!e) e = gsp_mem_detach(m, CLIENT, DEVICE, OUR_SPACE);
    while (n-- > 0) if (gsp_mem_free(m, &b[n]) && !e) what = "free", e = -1;
    if (!e) printf("memory of three kinds mapped, two address spaces: %llu us%s\n", bus->now(bus->at) - at, bad ? "; BUT it does not keep what is written" : "");
    else if (e == -1) printf("nvgsp: %s: %s\n", what, gsp_why(g));
    else printf("nvgsp: %s: the firmware refuses: status 0x%lx\n", what, e);
    /* (m stays: the firmware has some of its tables until it is stopped) */
    return e || bad;
}

int main(int argc, char **argv)
{
    const char *card = argc > 1 ? argv[1] : "#0", *dir = argc > 2 ? argv[2] : getenv("NVRM_FW");
    char why[256] = "";
    struct gsp_bus b;
    int bad = 0;
    if (argc > 3 || card[0] == '-') return fprintf(stderr, "usage: nvgsp [PCI-ADDRESS | #N [FIRMWARE-DIR]]\n"), 2;
    if (!dir) dir = "/lib/firmware/nvidia";
    if (gsp_vfio_open(&b, card, why)) return fprintf(stderr, "nvgsp: %s: %s\n", card, why), 1;
    b.say = say;
    gsp_u64 t = b.now(b.at);
    struct gsp *g = gsp_start(&b, dir, why);
    if (!g) return fprintf(stderr, "nvgsp: %s\n", why), gsp_vfio_close(&b), 1;
    const struct gsp_static *s = gsp_info(g);
    printf("%04x:%02x:%02x.%x: %.64s, %s, firmware %s started in %llu ms\n", b.domain, b.bus, b.dev, b.fn, s->name, gsp_chip(g), gsp_version(g), (b.now(b.at) - t) / 1000);
    printf("memory: %llu MB, %u bits wide\n", gsp_vram(g) >> 20, s->bus_width);
    for (gsp_u32 i = 0; i < s->nregions && i < 16; i++) {
        const struct gsp_fb_region *r = &s->region[i];
        printf("  %012llx-%012llx%s\n", r->base, r->limit, r->reserved ? " (not to be used)" : "");
    }
    bad |= engines(g) || memory(g, &b);
    if (gsp_stop(g, why)) fprintf(stderr, "nvgsp: %s\n", why), bad = 1;
    else printf("stopped in order\n");
    gsp_vfio_close(&b);
    return bad;
}
