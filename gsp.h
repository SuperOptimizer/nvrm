/* gsp.h - starting an NVIDIA GPU without NVIDIA's kernel driver: its firmware, the resource manager that runs on the
   card's own processor (the GSP), is loaded and started from a program, and then answers what the kernel driver would
   (objects, controls). Cards of the GB20x family (GeForce RTX 50); docs/nvrm.md, "Without the kernel driver".

   The card is reached through struct gsp_bus, so that the same code drives one that VFIO gives (gsp_vfio.c) and the one
   that the tests make up (tests/fakecard.c). */
#ifndef GSP_H
#define GSP_H
#include <stddef.h>
#include "gsp_abi.h"

struct gsp_bus {
    void *at;                                                     /* whatever the functions need */
    gsp_u32 (*rd)(void *at, gsp_u32 reg);                         /* BAR0 */
    void (*wr)(void *at, gsp_u32 reg, gsp_u32 v);
    gsp_u32 (*cfg)(void *at, unsigned off, unsigned bytes);       /* the configuration space */
    int (*master)(void *at, int on);                              /* the card may reach memory, or not; 0 */
    int (*reset)(void *at);                                       /* 0 */
    /* zeroed memory that the card reaches, and in page[] where it sees each 4 KB of it: one after the other if
       `together` is asked (2 MB at most), anywhere else. 0: none, and why */
    void *(*dma)(void *at, size_t size, int together, gsp_u64 *page, char *why);
    void (*dma_free)(void *at, void *p, size_t size);
    void (*wait)(void *at, unsigned us);
    gsp_u64 (*now)(void *at);                                     /* us */
    void (*say)(void *at, const char *line);                      /* what the card reports by itself; may be 0 */
    gsp_u64 bar[6];                                               /* where the CPU has the BARs */
    unsigned domain, bus, dev, fn;
};

struct gsp;
/* Starts the firmware in the directory fw (flat, or as linux-firmware has it under nvidia/): 0, or the card is as after
   a reset and why (256 bytes) says what was wrong. */
struct gsp *gsp_start(const struct gsp_bus *b, const char *fw, char *why);
/* The firmware ends and the card no longer reaches memory. 0, or -1 and why (the card had to be reset). */
int gsp_stop(struct gsp *g, char *why);

/* An object of the class cls named `object` (a number of the caller's choice) under parent; the parameters go there and
   back. 0; or NVIDIA's status (nvstatuscodes.h); or -1: the firmware does not answer (gsp_why), nor will it again. */
long gsp_rm_alloc(struct gsp *g, gsp_u32 client, gsp_u32 parent, gsp_u32 object, gsp_u32 cls, void *params, gsp_u32 size);
long gsp_rm_control(struct gsp *g, gsp_u32 client, gsp_u32 object, gsp_u32 cmd, void *params, gsp_u32 size);
long gsp_rm_free(struct gsp *g, gsp_u32 client, gsp_u32 parent, gsp_u32 object);
/* what the firmware has to say by itself meanwhile (errors: gsp_bus.say). 0, or -1 */
int gsp_poll(struct gsp *g);
const char *gsp_why(struct gsp *g);

const struct gsp_static *gsp_info(struct gsp *g);
const char *gsp_chip(struct gsp *g);     /* "GB206" */
const char *gsp_version(struct gsp *g);  /* the firmware's, "570.144" */
gsp_u64 gsp_vram(struct gsp *g);         /* bytes */

/* The card at a PCI address ("0000:01:00.0"), or the n-th NVIDIA GPU that vfio-pci has ("#0"), through VFIO: with an
   I/O MMU, or without (on micros always). 0, or -1 and why. */
int gsp_vfio_open(struct gsp_bus *b, const char *addr, char *why);
void gsp_vfio_close(struct gsp_bus *b);
#endif
