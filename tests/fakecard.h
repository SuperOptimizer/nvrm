/* tests/fakecard.h - a GB20x that is not there: as much of one as starting its firmware needs (fakecard.c). */
#ifndef FAKECARD_H
#define FAKECARD_H
#include "../gsp.h"

enum { /* what is wrong with it */
    FAKE_FINE, FAKE_DEAD, FAKE_OTHER_CHIP, FAKE_NO_BOOT, FAKE_NO_RESET, FAKE_STUCK, FAKE_FSP_BUSY, FAKE_FSP_SILENT, FAKE_FSP_REFUSES,
    FAKE_FSP_ODD, FAKE_FMC_ERROR, FAKE_LOCKED, FAKE_NO_QUEUE, FAKE_ODD_QUEUE, FAKE_NO_DONE, FAKE_DONE_BAD, FAKE_BAD_SUM, FAKE_BAD_SEQ,
    FAKE_BAD_LIST, FAKE_FALCON_STEP, FAKE_NEVER_READS, FAKE_CALL_SILENT, FAKE_NO_UNLOAD, FAKE_NO_HALT,
    FAKE_BAD_COUNT, FAKE_NO_INFO, FAKE_KINDS
};
struct fake;
struct fake *fake_new(void);
void fake_del(struct fake *f);
/* settings by name: vram (MB), fault, running (somebody's firmware is in it already, and it may reach memory), slow (it takes a few looks for
   everything), late (messages are read and come one by one, with others before them), scatter (pages all over the memory), dev */
void fake_set(struct fake *f, const char *name, unsigned v);
int fake_get(struct fake *f, const char *name); /* bad: complaints; resets, master, up, objects; system, small_heap: as it was told */
void fake_log(struct fake *f, const char *path); /* what it is told goes there: addresses as what is there */
void fake_bus(struct fake *f, struct gsp_bus *b);

gsp_u32 fake_rd(struct fake *f, gsp_u32 r);
void fake_wr(struct fake *f, gsp_u32 r, gsp_u32 v);
gsp_u32 fake_cfg(struct fake *f, unsigned off, unsigned n);
int fake_master(struct fake *f, int on);
int fake_reset(struct fake *f);
void *fake_dma(struct fake *f, size_t n, int together, gsp_u64 *page);
const char *fake_said(struct fake *f); /* the last line of gsp_bus.say */
#endif
