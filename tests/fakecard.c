/* tests/fakecard.c - see fakecard.h. The registers, the FSP and the GSP of a GB20x as far as gsp.c (or tinygrad:
   tests/gsp_tinygrad.py) deals with them. It is as strict as it can be: it reads only memory that it was given, by the
   addresses it was told, and it complains of whatever a card would trip over. Its clock is its own, so that waiting costs
   nothing. The log has what it was told, in an order and in words that do not depend on who told it or where that was. */
#define _GNU_SOURCE
#include "fakecard.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef gsp_u8 u8;
typedef gsp_u32 u32;
typedef gsp_u64 u64;
enum { PG = 4096, N = 1 << 17, FIRST = 0x500000 /* the first page's number: beyond 4 GB */, SLOTS = 63, OUT = 4096 };

struct rec { u32 fn, result, n; u8 *p; };
struct fake {
    u32 vram, fault, running, slow, late, scatter, dev;
    int bad, resets, master, up, nobj;
    u64 us;
    FILE *log;
    char *page[N];              /* by number, from FIRST: the lower half here and there, the upper half in order */
    u32 low, high;
    char said[400];
    int looks;                  /* until the next thing happens */
    int hold;                   /* and until the GSP is let go */
    int wpr2, halted;
    u32 box[2];
    /* the FSP */
    u32 emem[256], ememc, qhead, qtail, mhead, mtail;
    int locked;                 /* 2: the FSP has the GSP; 1: the FMC; 0: started, or not at all */
    u64 args;
    u32 small_heap, system;
    /* the GSP */
    u64 list[256];
    u32 nlist, cmd_at, stat_at, cmd_read, cmd_seq, stat_seq, stat_write;
    u64 whole[1 << 17];         /* a message as it comes together */
    u32 fn, have;
    struct rec out[OUT];
    u32 oh, ot;
    struct { u32 client, handle, parent; } obj[64];
    u32 seqreg[4];
};

static void complain(struct fake *f, const char *t, ...)
{
    va_list a;
    f->bad++;
    va_start(a, t);
    printf("FAIL the card: "), vprintf(t, a), printf("\n");
    va_end(a);
}
static void note(struct fake *f, const char *t, ...)
{
    va_list a;
    if (!f->log) return;
    va_start(a, t), vfprintf(f->log, t, a), va_end(a);
    fputc('\n', f->log), fflush(f->log);
}
static u64 fnv(u64 h, const void *p, size_t n)
{
    for (const u8 *c = p; n--; c++) h = (h ^ *c) * 0x100000001b3ull;
    return h;
}
#define MSG ((u8 *)f->whole)
#define FNV 0xcbf29ce484222325ull

/* ---- memory ---- */
void *fake_dma(struct fake *f, size_t n, int together, u64 *page)
{
    size_t k = (n + PG - 1) / PG;
    char *p = aligned_alloc(PG, k * PG);
    if (!p) return 0;
    memset(p, 0, k * PG);
    if (together || !f->scatter) f->high += 3; /* (nothing is behind the end of a piece) */
    for (size_t i = 0; i < k; i++) {
        u32 at = together || !f->scatter ? N / 2 + f->high++ : (f->low++ * 40503u + 77) % (N / 2);
        if (at >= N || f->page[at]) return complain(f, "no room for %zu pages", k), (void *)0;
        f->page[at] = p + i * PG, page[i] = (u64)(FIRST + at) * PG;
    }
    return p;
}
static void dma_free(void *at, void *p, size_t n)
{
    struct fake *f = at;
    if (f->master) complain(f, "memory is taken away while the card may use it");
    for (int i = 0; i < N; i++)
        if (f->page[i] >= (char *)p && f->page[i] < (char *)p + n) f->page[i] = 0;
    free(p);
}
static char *mem(struct fake *f, u64 at)
{
    static char none[PG];
    u64 i = at / PG - FIRST;
    if (!f->master) return complain(f, "it may not reach memory (0x%llx)", at), memset(none, 0, PG), none;
    if (i >= N || !f->page[i]) return complain(f, "there is no memory at 0x%llx", at), memset(none, 0, PG), none;
    return f->page[i] + at % PG;
}
static void get(struct fake *f, u64 at, void *p, size_t n) /* (one after the other, as the card sees it) */
{
    for (size_t k; n; n -= k, at += k, p = (char *)p + k) {
        k = PG - at % PG < n ? PG - at % PG : n;
        memcpy(p, mem(f, at), k);
    }
}
static u64 hash(struct fake *f, u64 at, u64 n)
{
    u8 t[PG];
    u64 h = FNV;
    if (n > 1u << 28) return complain(f, "%llu bytes", n), 0;
    for (u64 k; n; n -= k, at += k) k = n < PG ? n : PG, get(f, at, t, k), h = fnv(h, t, k);
    return h;
}
/* the 8-byte words of p that are not 0, but for those that are addresses (skip: offsets, ended by -1) */
static void words(struct fake *f, const char *name, const void *p, size_t n, const int *skip)
{
    for (size_t i = 0; i < n; i += 8) {
        u64 v = 0;
        int no = 0;
        memcpy(&v, (const char *)p + i, n - i < 8 ? n - i : 8);
        for (const int *s = skip; s && *s >= 0; s++) no |= (size_t)*s == i;
        if (!no && v) note(f, "%s+0x%zx = 0x%llx", name, i, v);
    }
}
static u32 sum(const void *p, size_t n)
{
    u64 s = 0, v;
    for (size_t i = 0; i < n; i += 8) v = 0, memcpy(&v, (const char *)p + i, n - i < 8 ? n - i : 8), s ^= v;
    return (u32)(s >> 32) ^ (u32)s;
}

/* ---- the GSP's firmware ---- */
static char *shared(struct fake *f, u32 off)
{
    static char none[PG];
    if (off / PG >= f->nlist) return complain(f, "0x%x is not in the queues", off), none;
    return mem(f, f->list[off / PG]) + off % PG;
}
static void say(struct fake *f, u32 fn, u32 result, const void *p, u32 n) /* a message, to go out when there is time */
{
    const u32 most = 16 * PG - 0x50;
    u32 k = 0;
    do {
        u32 m = n - k < most ? n - k : most;
        struct rec *r = &f->out[f->ot++ % OUT];
        if (f->ot - f->oh > OUT) complain(f, "too much to say");
        r->fn = k ? RPC_CONTINUED : fn, r->result = result, r->n = m, r->p = malloc(m + 1), memcpy(r->p, (const char *)p + k, m);
        k += m;
    } while (k < n);
}
static int go(struct fake *f) /* the next record into the queue; 0: there is none, or no room */
{
    static u8 t[16 * PG];
    if (f->oh == f->ot || !f->up) return 0;
    struct rec *r = &f->out[f->oh % OUT];
    struct gsp_elem *e = (struct gsp_elem *)t;
    struct gsp_rpc *h = (struct gsp_rpc *)(e + 1);
    u32 count = (0x50 + r->n + PG - 1) / PG, read, rx = ((struct gsp_queue *)shared(f, f->cmd_at))->rx_at;
    memcpy(&read, shared(f, f->cmd_at + rx), 4);
    if (read >= SLOTS) return complain(f, "it has read until %u", read), 0;
    if ((read + SLOTS - f->stat_write - 1) % SLOTS < count) return 0;
    memset(t, f->late ? 0xa5 : 0, sizeof t), memset(t, 0, (0x50 + r->n + 7) / 8 * 8), memcpy(h + 1, r->p, r->n);
    h->version = 3 << 24, h->sig = GSP_RPC_SIG, h->length = 0x20 + r->n, h->fn = r->fn, h->result = h->result2 = r->result;
    e->count = count, e->seq = f->stat_seq++;
    if (f->fault == FAKE_BAD_COUNT) e->count = count = 20;
    if (f->fault == FAKE_BAD_SEQ) e->seq += 2;
    e->sum = sum(t, 0x50 + r->n) ^ (f->fault == FAKE_BAD_SUM);
    for (u32 i = 0; i < count; i++) memcpy(shared(f, f->stat_at + PG + (f->stat_write + i) % SLOTS * PG), t + i % 16 * PG, PG);
    f->stat_write = (f->stat_write + count) % SLOTS;
    __sync_synchronize();
    memcpy(shared(f, f->stat_at) + offsetof(struct gsp_queue, write), &f->stat_write, 4);
    free(r->p), r->p = 0, f->oh++;
    return 1;
}
static int find(struct fake *f, u32 client, u32 handle)
{
    for (int i = 0; i < f->nobj; i++)
        if (f->obj[i].client == client && f->obj[i].handle == handle) return i;
    return -1;
}
static void answer(struct fake *f)
{
    u8 *m = MSG;
    char t[200];
    if (f->late) { /* others first: one that does not concern us, that barely needs a second page, and an error */
        static u8 junk[PG];
        say(f, 0x1020, 0, junk, PG - 0x50 + 1);
        memset(junk, 0, 12 + 256), junk[0] = 31, junk[8] = 5, strcpy((char *)junk + 12, "a page is missing");
        say(f, EV_ERROR_LOG, 0, junk, 12 + 256 + 4), memset(junk, 0, sizeof junk);
    }
    if (f->fault == FAKE_CALL_SILENT && f->fn != RPC_STATIC_INFO) return;
    if (f->fn == RPC_ALLOC) {
        struct gsp_alloc *a = (struct gsp_alloc *)m;
        note(f, "alloc client 0x%x parent 0x%x object 0x%x class 0x%x flags 0x%x, %u bytes", a->client, a->parent, a->object, a->cls, a->flags, a->size);
        snprintf(t, sizeof t, "class 0x%x", a->cls), words(f, t, a + 1, a->size, 0);
        if (a->cls && find(f, a->client, a->parent) < 0) a->status = 0x57; /* object not found */
        else if (f->nobj < 64) f->obj[f->nobj].client = a->client, f->obj[f->nobj].parent = a->parent, f->obj[f->nobj++].handle = a->cls ? a->object : a->client;
    } else if (f->fn == RPC_CONTROL) {
        struct gsp_control *c = (struct gsp_control *)m;
        u32 *p = (u32 *)(c + 1);
        note(f, "control client 0x%x object 0x%x cmd 0x%x flags 0x%x, %u bytes", c->client, c->object, c->cmd, c->flags, c->size);
        snprintf(t, sizeof t, "cmd 0x%x", c->cmd), words(f, t, p, c->size < 4000 ? c->size : 4000, 0);
        if (find(f, c->client, c->object) < 0) c->status = 0x57;
        else if (c->cmd == 0x20801112 && c->size == 3212) { /* FIFO_GET_DEVICE_INFO_TABLE: two engines of 100 bytes */
            p[1] = 2;
            for (u32 i = 0; i < 2; i++) p[3 + 25 * i + 2] = i + 1, p[3 + 25 * i + 3] = 7 * i, strcpy((char *)(p + 3 + 25 * i) + 84, i ? "copy" : "graphics");
        } else if (c->cmd == 0x2080fffe) for (u32 i = 0; i < c->size; i++) ((u8 *)p)[i] = (u8)(((u8 *)p)[i] + 1);
        else c->status = 0x56; /* not supported */
    } else if (f->fn == RPC_FREE) {
        struct gsp_free *r = (struct gsp_free *)m;
        int i = find(f, r->client, r->object);
        note(f, "free client 0x%x parent 0x%x object 0x%x", r->client, r->parent, r->object);
        if (i < 0) r->status = 0x57;
        else f->obj[i] = f->obj[--f->nobj];
    } else if (f->fn == RPC_STATIC_INFO) {
        struct gsp_static *s = (struct gsp_static *)m;
        note(f, "static info, %u bytes", f->have);
        for (u32 i = 0; i < f->have; i++) if (m[i]) { complain(f, "it wants to be told what it asks for"); break; }
        s->nregions = 2, s->region[0].limit = ((u64)(f->vram - 300) << 20) - 1, s->region[1].base = (u64)(f->vram - 300) << 20;
        s->region[1].limit = ((u64)f->vram << 20) - 1, s->region[1].reserved = 300ull << 20;
        s->fb_length = (u64)f->vram << 20, s->bus_width = 128, strcpy(s->name, "a card that is not there"), s->client = 0xc2000001;
    } else if (f->fn == RPC_UNLOADING) {
        words(f, "unload", m, f->have, 0);
        if (f->fault == FAKE_NO_UNLOAD) return;
        if (f->fault != FAKE_NO_HALT) f->halted = 1, f->wpr2 = 0;
    } else {
        complain(f, "message %u is not known", f->fn);
        return;
    }
    say(f, f->fn, f->fault == FAKE_NO_INFO ? 0x31 : 0, m, f->have);
}
static u32 length(struct fake *f) /* how long the message is, by itself */
{
    u32 *p = (u32 *)MSG;
    if (f->fn == RPC_ALLOC) return f->have < 32 ? 32 : 32 + p[5];
    if (f->fn == RPC_CONTROL) return f->have < 24 ? 24 : 24 + p[4];
    if (f->fn == RPC_REGISTRY) return f->have < 4 ? 4 : p[0];
    return f->fn == RPC_STATIC_INFO ? sizeof(struct gsp_static) : f->fn == RPC_UNLOADING ? 8 : f->fn == RPC_FREE ? 16 : f->have;
}
static void commands(struct fake *f, int most)
{
    static u8 t[16 * PG];
    struct gsp_elem *e = (struct gsp_elem *)t;
    struct gsp_rpc *h = (struct gsp_rpc *)(e + 1);
    if (!f->up || f->fault == FAKE_NEVER_READS) return;
    while (most--) {
        struct gsp_queue q;
        memcpy(&q, shared(f, f->cmd_at), sizeof q);
        if (q.write >= SLOTS) { complain(f, "it writes at %u", q.write); return; }
        u32 have = (q.write + SLOTS - f->cmd_read) % SLOTS;
        if (!have) return;
        memcpy(t, shared(f, f->cmd_at + PG + f->cmd_read * PG), PG);
        if (!e->count || e->count > 16 || e->count > have) { complain(f, "a record of %u pages where %u are", e->count, have); return; }
        for (u32 i = 1; i < e->count; i++) memcpy(t + i * PG, shared(f, f->cmd_at + PG + (f->cmd_read + i) % SLOTS * PG), PG);
        u32 n = h->length - 0x20;
        if (h->length < 0x20 || h->length > 16 * PG - 0x30) { complain(f, "a record of %u bytes", h->length); return; }
        if (e->count != (n + 0x50 + PG - 1) / PG) complain(f, "%u pages for %u bytes", e->count, n);
        if (e->seq != f->cmd_seq++) complain(f, "record %u where %u was due", e->seq, f->cmd_seq - 1);
        if (h->version != 3 << 24 || h->sig != GSP_RPC_SIG || h->result != ~0u || h->result2 != ~0u || h->seq || h->spare) complain(f, "an odd header (0x%x 0x%x)", h->version, h->sig);
        for (u32 i = 0x50 + n; i < e->count * PG; i++) if (t[i]) { complain(f, "something is left behind the message"); break; }
        if (sum(t, 0x50 + n)) complain(f, "its sum is wrong");
        for (int i = 0; i < 32; i++) if (e->auth[i]) { complain(f, "an odd element"); break; }
        if (h->fn == RPC_CONTINUED ? !f->have : f->have) complain(f, "message %u in the middle of another", h->fn);
        if (h->fn != RPC_CONTINUED) f->fn = h->fn;
        if (f->have + n > sizeof f->whole) { complain(f, "too long"); return; }
        memcpy(MSG + f->have, h + 1, n), f->have += n;
        f->cmd_read = (f->cmd_read + e->count) % SLOTS;
        memcpy(shared(f, f->stat_at + 32), &f->cmd_read, 4);
        if (f->have < length(f)) continue;
        if (f->have != length(f)) complain(f, "message %u has %u bytes, not %u", f->fn, f->have, length(f));
        if (f->fn == RPC_SYSTEM_INFO) {
            struct gsp_system *s = (struct gsp_system *)MSG;
            f->system = f->have;
            if (s->where != (1u << 8 | f->dev)) complain(f, "it is said to be at 0x%llx", s->where);
            note(f, "system info, %u bytes", f->have), words(f, "system", MSG, f->have, 0);
        } else if (f->fn == RPC_REGISTRY) {
            u32 *p = (u32 *)MSG;
            note(f, "registry, %u entries", p[1]);
            for (u32 i = 0; i < p[1] && 8 + 16 * i < f->have; i++) {
                u32 *x = p + 2 + 4 * i;
                if (x[0] >= f->have || !memchr(MSG + x[0], 0, f->have - x[0])) complain(f, "a name that is not there");
                else note(f, "registry %s = %u (type %u, %u bytes)", MSG + x[0], x[2], x[1] & 255, x[3]);
            }
        } else answer(f);
        f->have = 0;
    }
}
static void start(struct fake *f) /* What the FMC does, and the firmware after it: all by the addresses that it was given */
{
    struct gsp_fmc_args a;
    struct gsp_wpr w;
    struct gsp_region r;
    struct gsp_rm_args m = {0};
    static const int at_args[] = {offsetof(struct gsp_fmc_args, wpr) + 8, offsetof(struct gsp_fmc_args, libos) + 8, -1},
                     at_wpr[] = {offsetof(struct gsp_wpr, image), offsetof(struct gsp_wpr, boot), offsetof(struct gsp_wpr, sig), -1};
    f->locked = 0, f->box[0] = f->box[1] = 0;
    if (f->fault == FAKE_FMC_ERROR) { f->box[0] = 0x2c, f->locked = 1; return; }
    get(f, f->args, &a, sizeof a), words(f, "fmc args", &a, sizeof a, at_args);
    if (a.wpr.size != sizeof w) complain(f, "%u bytes about the image", a.wpr.size);
    get(f, a.wpr.at, &w, sizeof w), words(f, "wpr", &w, sizeof w, at_wpr);
    f->small_heap = (u32)w.small_heap;
    note(f, "signature %016llx, bootloader %016llx", hash(f, w.sig, w.sig_size), hash(f, w.boot, w.boot_size));
    u64 h = FNV, l[2][512] = {{0}}, n = (w.image_size + PG - 1) / PG, one = 0;
    get(f, w.image, &one, 8); /* the image: page i is in list i / 512, that one in list 0, and that in the first */
    if (n > 512 * 512) complain(f, "an image of %llu pages", n), n = 0;
    get(f, one, l[0], PG);
    for (u64 i = 0; i < n; i++) {
        if (i % 512 == 0) get(f, l[0][i / 512], l[1], PG);
        u8 t[PG];
        u64 k = w.image_size - i * PG < PG ? w.image_size - i * PG : PG;
        get(f, l[1][i % 512], t, PG), h = fnv(h, t, k);
    }
    note(f, "image %016llx", h);
    for (int i = 0; i < 64; i++) {
        get(f, a.libos.at + (u64)i * sizeof r, &r, sizeof r);
        if (!r.id) break;
        char name[9] = "";
        int k = 0;
        for (int b = 56; b >= 0; b -= 8) if (r.id >> b & 255) name[k++] = (char)(r.id >> b);
        note(f, "region %s, 0x%llx bytes, kind %u, in %u", name, r.size, r.kind, r.loc);
        if (!strcmp(name, "RMARGS")) { get(f, r.at, &m, sizeof m); continue; }
        u64 p[17];
        get(f, r.at, p, sizeof p);
        for (u64 j = 0; j < r.size; j += PG) mem(f, r.at + j);
        int listed = 0;
        for (int j = 0; j < 16; j++) listed += p[1 + j] == r.at + (u64)j * PG;
        note(f, "region %s lists %d of its pages", name, listed);
    }
    static const int at_rm[] = {offsetof(struct gsp_rm_args, pages), -1};
    words(f, "rm args", &m, sizeof m, at_rm);
    if (!m.pages || m.npages > 256) { complain(f, "%u pages of queues", m.npages); return; }
    f->nlist = m.npages, f->cmd_at = (u32)m.cmd_at, f->stat_at = (u32)m.stat_at;
    get(f, m.pages, f->list, m.npages * 8);
    if (f->list[0] != m.pages) complain(f, "the list of the queues' pages does not start with itself");
    struct gsp_queue q;
    memcpy(&q, shared(f, f->cmd_at), sizeof q);
    q.write = 0, words(f, "queue", &q, sizeof q, 0);
    f->wpr2 = 1, f->up = 1;
    if (f->fault == FAKE_NO_QUEUE) { f->up = 0, f->halted = 1; return; }
    if (f->fault == FAKE_ODD_QUEUE) q.msg_count--;
    q.flags = 1, q.rx_at = 32, f->cmd_read = f->cmd_seq = f->stat_seq = f->stat_write = 0;
    memcpy(shared(f, f->stat_at), &q, sizeof q);
    commands(f, SLOTS);
    /* the registers that it wants written: write, change some bits, wait for one, wait, keep */
    u32 list[] = {24, 14, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x9000, 0x1234, 1, 0x9000, 0xff00, 0x0ff0, 2, 0x9004, 1, 1, 1000, 7, 0, 0, 0, 0};
    list[23] = 3, list[24] = 30, list[25] = 4, list[26] = 0x9000;
    u32 full[28];
    memcpy(full, list, sizeof list), full[27] = 2, full[1] = 18;
    if (f->fault == FAKE_BAD_LIST) full[1] = 20;
    if (f->fault == FAKE_FALCON_STEP) full[25] = 5;
    say(f, EV_CPU_SEQUENCER, 0, full, sizeof full);
    if (f->fault != FAKE_NO_DONE) say(f, EV_INIT_DONE, f->fault == FAKE_DONE_BAD ? 0x40 : 0, "", 0);
}

/* ---- the FSP ---- */
static void packet(struct fake *f)
{
    struct gsp_cot c;
    u32 n = f->qtail / 4 + 1;
    note(f, "fsp packet of %u words, 0x%x 0x%x", n, f->emem[0], f->emem[1]);
    if (n < 2 + sizeof c / 4 || n > 256) { complain(f, "a packet of %u words", n); return; }
    memcpy(&c, f->emem + 2, sizeof c);
    for (u32 i = 2 + sizeof c / 4; i < n; i++) if (f->emem[i]) complain(f, "something behind the message");
    note(f, "cot version %u, %u bytes, frts 0x%llx + 0x%x and 0x%llx + 0x%x", c.version, c.size, (u64)c.frts[1] << 32 | c.frts[0], c.frts_size, (u64)c.frts_sys[1] << 32 | c.frts_sys[0], c.frts_sys_size);
    note(f, "cot hash %016llx key %016llx signature %016llx", fnv(FNV, c.hash, 48), fnv(FNV, c.key, 384), fnv(FNV, c.sig, 384));
    u64 fmc = (u64)c.fmc[1] << 32 | c.fmc[0];
    char t[PG], z[PG] = {0};
    u64 len = 0; /* (how long the FMC is, nobody says: until there is no more memory, without the zeros at the end) */
    for (u64 i = fmc / PG - FIRST; i < N && f->page[i]; i++) len += PG;
    if (!len) complain(f, "no program at 0x%llx", fmc);
    for (; len; len -= PG) { get(f, fmc + len - PG, t, PG); if (memcmp(t, z, PG)) break; }
    note(f, "fmc %016llx", hash(f, fmc, len));
    f->args = (u64)c.args[1] << 32 | c.args[0];
    f->box[0] = c.args[0], f->box[1] = c.args[1];
    /* its answer: a packet of the same kind */
    u32 r[5] = {3u << 30, 0x7e | 0x10de << 8 | NVDM_RESPONSE << 24, 1, NVDM_COT, f->fault == FAKE_FSP_REFUSES ? 0xa1 : 0};
    if (f->fault == FAKE_FSP_ODD) r[1] ^= 1;
    memcpy(f->emem, r, sizeof r), f->mhead = 0, f->mtail = 16;
    f->qhead = f->qtail;
    if (r[4]) return;
    f->locked = 2, f->looks = f->slow ? 3 : 0, f->hold = f->slow ? 6 : 0;
    if (!f->hold && f->fault != FAKE_LOCKED) start(f);
}

/* ---- registers ---- */
static int soon(struct fake *f) { return f->looks > 0 ? f->looks-- : 0; }
u32 fake_rd(struct fake *f, u32 r)
{
    u32 v;
    f->us++;
    if (f->fault == FAKE_DEAD) return ~0u;
    switch (r) {
    case 0x0: return 0x1b6000a1;
    case 0xa00: return f->fault == FAKE_OTHER_CHIP ? 0x196a1000 : 0x1b6a1000;
    case 0x1fa828: return f->wpr2 ? 0x3ff00000 : 0;
    case 0x1183a4: return f->vram;
    case 0xad00bc: return f->fault == FAKE_NO_BOOT || soon(f) ? 0x11 : 0xff;
    case 0x110040: return f->box[0];
    case 0x110044: return f->box[1];
    case 0x1100f4:
        if (f->locked == 2 && f->hold > 3) return f->hold--, 0xbadf4124;
        if (f->locked && f->fault == FAKE_LOCKED) return 0x2400;
        if (f->locked && f->box[0] == 0x2c) return 0x2400;
        if (f->locked && f->hold) return f->hold--, 0x2400;
        if (f->locked) start(f);
        return f->locked ? 0x2400 : 0x400;
    case 0x111388: return f->halted ? 0x10 : 0x80;
    case 0x8f2ac0: return f->ememc;
    case 0x8f2ac4:
        if (!(f->ememc >> 25 & 1)) complain(f, "the FSP's window does not move on with reads");
        v = f->ememc >> 2 & 0x3fff, f->ememc += 4;
        return f->emem[v & 255];
    case 0x8f2c00: return f->qhead;
    case 0x8f2c04: return f->fault == FAKE_FSP_BUSY ? f->qhead + 4 : f->qtail;
    case 0x8f2c80: return f->mhead;
    case 0x8f2c84: return f->fault == FAKE_FSP_SILENT || soon(f) ? f->mhead : f->mtail;
    case 0x9000: return f->seqreg[0];
    case 0x9004: return f->seqreg[1]++ > 4 ? 0x21 : 0x20;
    case 0x8f0320: case 0x8f0324: case 0x8f0328: case 0x8f032c: return r & 15;
    }
    complain(f, "it reads register 0x%x", r);
    return 0xbadf1100;
}
void fake_wr(struct fake *f, u32 r, u32 v)
{
    f->us++;
    if (r != 0x8f2ac4) note(f, "register 0x%x = 0x%x", r, v);
    switch (r) {
    case 0x110c00: if (!f->late) commands(f, SLOTS); if (!f->late) while (go(f)) {} return;
    case 0x8f2ac0: f->ememc = v; return;
    case 0x8f2ac4:
        if (!(f->ememc >> 24 & 1)) complain(f, "the FSP's window does not move on with writes");
        f->emem[f->ememc >> 2 & 255] = v, f->ememc += 4;
        return;
    case 0x8f2c04: f->qtail = v; return;
    case 0x8f2c00: f->qhead = v, packet(f); if (!f->late) while (go(f)) {} return;
    case 0x8f2c84: f->mtail = v; return;
    case 0x1704: case 0xb80f60: if (v) complain(f, "BAR1 is not to be mapped"); return;
    case 0x9000: f->seqreg[0] = v; return;
    }
    complain(f, "it writes register 0x%x", r);
}
u32 fake_cfg(struct fake *f, unsigned off, unsigned n)
{
    u32 v = off == 0 ? 0x2d0410de : off == 0x2c ? 0x12345678 : off == 8 ? 0x030000a1 : 0;
    (void)f;
    return n == 4 ? v : v & ((1u << 8 * n) - 1);
}
int fake_master(struct fake *f, int on)
{
    if (f->master != on) note(f, "bus master %s", on ? "on" : "off");
    f->master = on;
    return 0;
}
int fake_reset(struct fake *f)
{
    if (f->master) complain(f, "a reset while it may use the memory");
    if (f->fault == FAKE_NO_RESET) return -1;
    note(f, "reset");
    f->resets++, f->wpr2 = f->fault == FAKE_STUCK, f->up = f->locked = f->halted = 0, f->looks = f->slow ? 5 : 0;
    f->qhead = f->qtail = f->mhead = f->mtail = 0, f->nobj = 0;
    return 0;
}

/* ---- as a struct gsp_bus ---- */
static u32 bus_rd(void *at, u32 r) { return fake_rd(at, r); }
static void bus_wr(void *at, u32 r, u32 v) { fake_wr(at, r, v); }
static u32 bus_cfg(void *at, unsigned o, unsigned n) { return fake_cfg(at, o, n); }
static int bus_master(void *at, int on) { return fake_master(at, on); }
static int bus_reset(void *at) { return fake_reset(at); }
static void *bus_dma(void *at, size_t n, int together, u64 *page, char *why) { snprintf(why, 256, "none"); return fake_dma(at, n, together, page); }
static void bus_wait(void *at, unsigned us)
{
    struct fake *f = at;
    f->us += us;
    if (f->master) commands(f, 1), go(f);
}
static u64 bus_now(void *at) { return ((struct fake *)at)->us; }
static void bus_say(void *at, const char *t) { snprintf(((struct fake *)at)->said, sizeof ((struct fake *)at)->said, "%s", t); }
void fake_bus(struct fake *f, struct gsp_bus *b)
{
    memset(b, 0, sizeof *b);
    b->at = f, b->rd = bus_rd, b->wr = bus_wr, b->cfg = bus_cfg, b->master = bus_master, b->reset = bus_reset;
    b->dma = bus_dma, b->dma_free = dma_free, b->wait = bus_wait, b->now = bus_now, b->say = bus_say;
    b->bar[0] = 0xf4000000, b->bar[1] = 0x6000000000ull, b->bar[3] = 0x6400000000ull, b->bus = 1, b->dev = f->dev;
}
const char *fake_said(struct fake *f) { return f->said; }
void fake_log(struct fake *f, const char *path)
{
    if (f->log) fclose(f->log);
    f->log = path ? fopen(path, "w") : 0;
}
void fake_set(struct fake *f, const char *name, unsigned v)
{
    if (!strcmp(name, "vram")) f->vram = v;
    else if (!strcmp(name, "fault")) f->fault = v;
    else if (!strcmp(name, "running")) f->wpr2 = f->master = (int)v;
    else if (!strcmp(name, "slow")) f->slow = v, f->looks = 3;
    else if (!strcmp(name, "late")) f->late = v;
    else if (!strcmp(name, "scatter")) f->scatter = v;
    else if (!strcmp(name, "dev")) f->dev = v;
    else complain(f, "no setting %s", name);
}
int fake_get(struct fake *f, const char *name)
{
    return !strcmp(name, "bad") ? f->bad : !strcmp(name, "resets") ? f->resets : !strcmp(name, "master") ? f->master : !strcmp(name, "up") ? f->up && !f->halted : !strcmp(name, "objects") ? f->nobj : !strcmp(name, "system") ? (int)f->system : !strcmp(name, "small_heap") ? (int)f->small_heap : -1;
}
struct fake *fake_new(void)
{
    struct fake *f = calloc(1, sizeof *f);
    if (f) f->vram = 32768;
    return f;
}
void fake_del(struct fake *f)
{
    for (; f->oh != f->ot; f->oh++) free(f->out[f->oh % OUT].p);
    fake_log(f, 0), free(f);
}
