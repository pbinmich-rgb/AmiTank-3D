#ifndef TANK_BLIT_QUEUE_H
#define TANK_BLIT_QUEUE_H

#include <exec/types.h>
#include <exec/interrupts.h>
#include "blitter.h"

/* Two Fast-RAM command lists make the IRQ dispatcher a producer/consumer
 * pipeline.  While the Blitter consumes one immutable list, the 68000 builds
 * the next dependent phase in the other.  Chip-RAM bitmaps, including the
 * atlas, remain single-buffered and are only reused after their consumer. */
#define TANK_BLIT_QUEUE_CAPACITY 768
#define TANK_BLIT_POST_XOR 0x0000
#define TANK_BLIT_POST_CLEAR 0x4000
#define TANK_BLIT_POST_OR 0x8000

/* Layout is shared with tank_blit_irq.asm. Keep pointer fields first and
 * BLTSIZE last among the hardware values. */
typedef struct TankBlitJob {
    ULONG apt, bpt, cpt, dpt;
    UBYTE *post_address;
    UWORD con0, con1;
    UWORD afwm, alwm;
    UWORD amod, bmod, cmod, dmod;
    UWORD adat, bdat;
    UWORD size;
    UWORD post_mask;
} TankBlitJob;

/* A list is immutable from QueueStart() until its final BLIT interrupt. */
typedef struct TankBlitList {
    UWORD count;
    TankBlitJob job[TANK_BLIT_QUEUE_CAPACITY];
} TankBlitList;

/* The first twelve bytes are consumed directly by the assembly server. */
typedef struct TankBlitQueue {
    TankBlitJob *next;
    TankBlitJob *completed;
    volatile UWORD remaining;
    volatile UWORD active;
    UWORD installed;
    struct Interrupt *old_handler;
    struct Interrupt server;
    UWORD clock_hz;
    UWORD build_slot;
    UWORD active_slot;
    UWORD submitted_count;
    UWORD peak_count;
    TankBlitList list[2];
} TankBlitQueue;

/* Compact persistent template. The destination pointer and optional
 * top-pixel correction are patched for the current atlas placement. */
typedef struct TankCachedLine {
    WORD x0, y0, x1, y1;
    UWORD con0, con1;
    UWORD amod, bmod;
    UWORD error, size;
    UWORD valid;
} TankCachedLine;

BOOL TankBlitQueueOpen(TankBlitQueue *queue);
void TankBlitQueueClose(TankBlitQueue *queue);
void TankBlitQueueReset(TankBlitQueue *queue);
/* Select a command-list producer slot.  The active slot is immutable until
 * the Blitter interrupt has completed it; the other slot can be built. */
BOOL TankBlitQueueSelectBuild(TankBlitQueue *queue, UWORD slot);
UWORD TankBlitQueueBuildCount(const TankBlitQueue *queue);
void TankBlitQueueRewind(TankBlitQueue *queue, UWORD count);
UWORD TankBlitQueuePeakCount(const TankBlitQueue *queue);
BOOL TankBlitQueueStart(TankBlitQueue *queue);
void TankBlitQueueWait(TankBlitQueue *queue);
ULONG TankBlitQueueClock(const TankBlitQueue *queue);
UWORD TankBlitQueueClockRate(const TankBlitQueue *queue);

/* Queue whole-row destination clears and one-word source/C/D OR writes.
 * These let the frame-start floor batch run without CPU BlitWait calls. */
BOOL TankBlitQueueClear(TankBlitQueue *queue, UBYTE *plane,
                        UWORD bytes_per_row, UWORD height);
BOOL TankBlitQueueClearRect(TankBlitQueue *queue, UBYTE *plane,
                            UWORD bytes_per_row,
                            const BlitWordRect *bounds);
BOOL TankBlitQueueOrWords(TankBlitQueue *queue, const UWORD *source,
                          UBYTE *destination, UWORD bytes_per_row,
                          UWORD count);
BOOL TankBlitQueueMaskPenAt(TankBlitQueue *queue, UBYTE **planes,
                            UWORD depth, UWORD bytes_per_row,
                            const UBYTE *mask, UWORD mask_bytes_per_row,
                            const UBYTE *stipple,
                            const BlitWordRect *mask_bounds,
                            const BlitWordRect *destination_bounds,
                            UWORD pen, UWORD stipple_id);
BOOL TankBlitQueueSolidLine(TankBlitQueue *queue, UBYTE *plane,
                            UWORD bytes_per_row,
                            WORD x0, WORD y0, WORD x1, WORD y1);
/* A one-pixel C->D no-op followed by an IRQ-side byte update.  It is used
 * for exact-colour point effects after the scene has been composited. */
BOOL TankBlitQueuePixel(TankBlitQueue *queue, UBYTE *plane,
                        UWORD bytes_per_row, WORD x, WORD y,
                        UWORD post_operation);

BOOL TankBlitQueueLine(TankBlitQueue *queue, TankCachedLine *cache,
                       UBYTE *plane, UWORD bytes_per_row,
                       WORD x0, WORD y0, WORD x1, WORD y1,
                       WORD shift_x, WORD shift_y, UWORD skip_top);
BOOL TankBlitQueueAreaFill(TankBlitQueue *queue, UBYTE *mask,
                           UWORD bytes_per_row,
                           const BlitWordRect *bounds);

extern ULONG __asm TankBlitInterrupt(register __a1 TankBlitQueue *queue);

#endif
