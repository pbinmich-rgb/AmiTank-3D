#include <exec/types.h>
#include <exec/nodes.h>
#include <proto/exec.h>
#include <string.h>

#include "hw.h"
#include "tank_blit_queue.h"

#define TANK_INTB_BLIT 6
/* Every queued destination/source bitmap in the tank renderer is a
 * 320x256 Chip-RAM allocation.  The Blitter accepts taller sizes, but the
 * allocator does not: validate against the allocation, not the hardware. */
#define TANK_BLIT_BITMAP_ROWS 256

/* CIAA TOD is a free-running 24-bit binary counter clocked from VSYNC.
 * Reading high-to-low latches a coherent value without an interrupt server,
 * so PAL and NTSC gameplay timing cannot disturb Exec's shared VERTB chain. */
#define TANK_TODLO (*(volatile UBYTE *)0xBFE801UL)
#define TANK_TODMID (*(volatile UBYTE *)0xBFE901UL)
#define TANK_TODHI (*(volatile UBYTE *)0xBFEA01UL)

static ULONG read_clock_ticks(void)
{
    ULONG high;
    ULONG middle;
    ULONG low;

    high=TANK_TODHI;
    middle=TANK_TODMID;
    low=TANK_TODLO;
    return (high<<16)|(middle<<8)|low;
}

static UWORD abs_word(WORD value)
{
    return (UWORD)(value < 0 ? -value : value);
}

static UWORD line_octant(WORD dx, WORD dy, UWORD adx, UWORD ady)
{
    if (dy >= 0) {
        if (dx >= 0) return adx >= ady ? 4 : 0;
        return adx <= ady ? 2 : 5;
    }
    if (dx < 0) return adx >= ady ? 7 : 3;
    return adx <= ady ? 1 : 6;
}

static UWORD valid_rect(UWORD bytes_per_row, const BlitWordRect *bounds);

static TankBlitList *build_list(TankBlitQueue *queue)
{
    return &queue->list[queue->build_slot&1];
}

/* The interrupt owns only active_slot.  The CPU can fill the other list
 * while DMA runs, but must never mutate a published list. */
static UWORD build_allowed(const TankBlitQueue *queue)
{
    return queue != 0 && (!queue->active ||
                          queue->build_slot != queue->active_slot);
}

static UWORD frame_row(void)
{
    UWORD high;
    UWORD low;
    UWORD check;

    do {
        high=HW16(VPOSR);
        low=HW16(VHPOSR);
        check=HW16(VPOSR);
    } while ((high^check)&1);
    return (UWORD)(((high&1)<<8)|(low>>8));
}

/* PAL fields reach roughly row 311; NTSC fields stop near row 261.  Sample
 * one actual field before gameplay begins. */
static UWORD detect_clock_rate(void)
{
    UWORD previous;
    UWORD row;
    UWORD maximum;

    previous=frame_row();
    maximum=previous;
    for (;;) {
        row=frame_row();
        if (row == previous)
            continue;
        if (row < previous)
            break;
        if (row > maximum) maximum=row;
        previous=row;
    }
    return maximum >= 300 ? 50 : 60;
}

static void load_job(const TankBlitJob *job)
{
    hw_set_ptr(BLTAPTH,BLTAPTL,(const void *)job->apt);
    hw_set_ptr(BLTBPTH,BLTBPTL,(const void *)job->bpt);
    hw_set_ptr(BLTCPTH,BLTCPTL,(const void *)job->cpt);
    hw_set_ptr(BLTDPTH,BLTDPTL,(const void *)job->dpt);
    HW16(BLTCON0)=job->con0;
    HW16(BLTCON1)=job->con1;
    HW16(BLTAFWM)=job->afwm;
    HW16(BLTALWM)=job->alwm;
    HW16(BLTAMOD)=job->amod;
    HW16(BLTBMOD)=job->bmod;
    HW16(BLTCMOD)=job->cmod;
    HW16(BLTDMOD)=job->dmod;
    HW16(BLTADAT)=job->adat;
    HW16(BLTBDAT)=job->bdat;
    HW16(BLTSIZE)=job->size;
}

BOOL TankBlitQueueOpen(TankBlitQueue *queue)
{
    TankBlitJob *layout;
    if (queue == 0) return FALSE;
    layout=&queue->list[0].job[0];
    /* SAS/C 6 does not treat offsetof() as an integer constant expression.
     * Validate the C/assembly shared layout once at runtime instead. */
    if (sizeof(TankBlitJob) != 44 ||
        (ULONG)((UBYTE *)&queue->remaining-(UBYTE *)queue) != 8 ||
        (ULONG)((UBYTE *)&queue->active-(UBYTE *)queue) != 10 ||
        (ULONG)((UBYTE *)&layout->post_address-(UBYTE *)layout) != 16 ||
        (ULONG)((UBYTE *)&layout->con0-(UBYTE *)layout) != 20 ||
        (ULONG)((UBYTE *)&layout->size-(UBYTE *)layout) != 40 ||
        (ULONG)((UBYTE *)&layout->post_mask-(UBYTE *)layout) != 42)
        return FALSE;
    memset(queue,0,sizeof(*queue));
    queue->server.is_Node.ln_Type=NT_INTERRUPT;
    queue->server.is_Node.ln_Pri=0;
    queue->server.is_Node.ln_Name=(char *)"tank blitter";
    queue->server.is_Data=(APTR)queue;
    queue->server.is_Code=(VOID (*)())TankBlitInterrupt;
    queue->old_handler=SetIntVector(TANK_INTB_BLIT,&queue->server);
    queue->clock_hz=detect_clock_rate();
    queue->installed=1;
    /* Leave the source disabled until a fully published queue starts. */
    HW16(INTENA)=0x7fff;
    HW16(INTREQ)=0x7fff;
    HW16(INTENA)=INTF_SETCLR|INTF_INTEN;
    return TRUE;
}

void TankBlitQueueClose(TankBlitQueue *queue)
{
    if (queue == 0) return;
    TankBlitQueueWait(queue);
    HW16(INTENA)=INTF_BLIT;
    HW16(INTREQ)=INTF_BLIT;
    if (queue->installed) {
        SetIntVector(TANK_INTB_BLIT,queue->old_handler);
        queue->old_handler=0;
        queue->installed=0;
    }
}

ULONG TankBlitQueueClock(const TankBlitQueue *queue)
{
    if (queue == 0)
        return 0;
    return read_clock_ticks();
}

UWORD TankBlitQueueClockRate(const TankBlitQueue *queue)
{
    if (queue == 0 || queue->clock_hz == 0)
        return 50;
    return queue->clock_hz;
}

void TankBlitQueueReset(TankBlitQueue *queue)
{
    if (!build_allowed(queue)) return;
    build_list(queue)->count=0;
}

BOOL TankBlitQueueSelectBuild(TankBlitQueue *queue, UWORD slot)
{
    if (queue == 0)
        return FALSE;
    slot&=1;
    if (queue->active && slot == queue->active_slot)
        return FALSE;
    queue->build_slot=slot;
    return TRUE;
}

UWORD TankBlitQueueBuildCount(const TankBlitQueue *queue)
{
    if (queue == 0)
        return 0;
    return queue->list[queue->build_slot&1].count;
}

void TankBlitQueueRewind(TankBlitQueue *queue, UWORD count)
{
    TankBlitList *list;
    if (queue == 0 || !build_allowed(queue)) return;
    list=build_list(queue);
    if (count <= list->count)
        list->count=count;
}

UWORD TankBlitQueuePeakCount(const TankBlitQueue *queue)
{
    return queue ? queue->peak_count : 0;
}

BOOL TankBlitQueueStart(TankBlitQueue *queue)
{
    TankBlitJob *first;
    TankBlitList *list;
    if (queue == 0 || queue->active)
        return FALSE;
    list=build_list(queue);
    if (list->count == 0)
        return FALSE;
    BlitWait();
    first=&list->job[0];
    queue->completed=first;
    queue->next=first+1;
    queue->remaining=(UWORD)(list->count-1);
    queue->active_slot=queue->build_slot;
    queue->submitted_count=list->count;
    if (list->count > queue->peak_count)
        queue->peak_count=list->count;
    queue->active=1;
    /* From this write until active becomes zero, only the interrupt handler
     * may advance next/completed/remaining or acknowledge BLIT requests. */
    HW16(INTREQ)=INTF_BLIT;
    HW16(INTENA)=INTF_SETCLR|INTF_INTEN|INTF_BLIT;
    load_job(first);
    return TRUE;
}

void TankBlitQueueWait(TankBlitQueue *queue)
{
    if (queue == 0) return;
    while (queue->active) { }
}

BOOL TankBlitQueueClear(TankBlitQueue *queue, UBYTE *plane,
                        UWORD bytes_per_row, UWORD height)
{
    TankBlitJob *job;
    TankBlitList *list;
    UWORD words;

    if (queue == 0 || plane == 0 || ((ULONG)plane & 1) ||
        bytes_per_row == 0 || bytes_per_row > 128 ||
        (bytes_per_row & 1) || height == 0 || height > TANK_BLIT_BITMAP_ROWS ||
        !build_allowed(queue))
        return FALSE;
    list=build_list(queue);
    if (list->count >= TANK_BLIT_QUEUE_CAPACITY)
        return FALSE;
    words=(UWORD)(bytes_per_row>>1);
    job=&list->job[list->count++];
    job->apt=job->bpt=job->cpt=0;
    job->dpt=(ULONG)plane;
    job->post_address=0;
    job->con0=0x0100;
    job->con1=0;
    job->afwm=job->alwm=0xffff;
    job->amod=job->bmod=job->cmod=job->dmod=0;
    job->adat=job->bdat=0;
    job->size=(UWORD)((height<<6)|(words&63));
    job->post_mask=0;
    return TRUE;
}

BOOL TankBlitQueueOrWords(TankBlitQueue *queue, const UWORD *source,
                          UBYTE *destination, UWORD bytes_per_row,
                          UWORD count)
{
    TankBlitJob *job;
    TankBlitList *list;
    UWORD modulo;

    if (queue == 0 || source == 0 || destination == 0 ||
        ((ULONG)source & 1) || ((ULONG)destination & 1) ||
        bytes_per_row < 2 || bytes_per_row > 128 ||
        (bytes_per_row & 1) || count == 0 || count > TANK_BLIT_BITMAP_ROWS ||
        !build_allowed(queue))
        return FALSE;
    list=build_list(queue);
    if (list->count >= TANK_BLIT_QUEUE_CAPACITY)
        return FALSE;
    modulo=(UWORD)(bytes_per_row-2);
    job=&list->job[list->count++];
    job->apt=(ULONG)source;
    job->bpt=0;
    job->cpt=job->dpt=(ULONG)destination;
    job->post_address=0;
    /* A OR C -> D, one source word and one destination word per row. */
    job->con0=0x0bfa;
    job->con1=0;
    job->afwm=job->alwm=0xffff;
    job->amod=job->bmod=0;
    job->cmod=job->dmod=modulo;
    job->adat=job->bdat=0;
    job->size=(UWORD)((count<<6)|1);
    job->post_mask=0;
    return TRUE;
}

static UWORD valid_rect(UWORD bytes_per_row, const BlitWordRect *bounds)
{
    if (bounds == 0 || bytes_per_row == 0 || bytes_per_row > 128 ||
        (bytes_per_row & 1) || bounds->width_words == 0 ||
        bounds->width_words > 64 || bounds->height == 0 ||
        bounds->height > TANK_BLIT_BITMAP_ROWS)
        return FALSE;
    return (ULONG)bounds->first_word+bounds->width_words <=
               (bytes_per_row>>1) &&
           (ULONG)bounds->top+bounds->height <= TANK_BLIT_BITMAP_ROWS;
}

BOOL TankBlitQueueClearRect(TankBlitQueue *queue, UBYTE *plane,
                            UWORD bytes_per_row,
                            const BlitWordRect *bounds)
{
    TankBlitJob *job;
    TankBlitList *list;
    UWORD modulo;
    ULONG offset;

    if (queue == 0 || plane == 0 || ((ULONG)plane & 1) ||
        !valid_rect(bytes_per_row,bounds) || !build_allowed(queue))
        return FALSE;
    list=build_list(queue);
    if (list->count >= TANK_BLIT_QUEUE_CAPACITY)
        return FALSE;
    modulo=(UWORD)(bytes_per_row-(bounds->width_words<<1));
    offset=(ULONG)bounds->top*bytes_per_row+
           (ULONG)bounds->first_word*2;
    job=&list->job[list->count++];
    job->apt=job->bpt=job->cpt=0;
    job->dpt=(ULONG)(plane+offset);
    job->post_address=0;
    job->con0=0x0100;
    job->con1=0;
    job->afwm=job->alwm=0xffff;
    job->amod=job->bmod=job->cmod=0;
    job->dmod=modulo;
    job->adat=job->bdat=0;
    job->size=(UWORD)((bounds->height<<6)|
                      (bounds->width_words&63));
    job->post_mask=0;
    return TRUE;
}

BOOL TankBlitQueueMaskPenAt(TankBlitQueue *queue, UBYTE **planes,
                            UWORD depth, UWORD bytes_per_row,
                            const UBYTE *mask, UWORD mask_bytes_per_row,
                            const UBYTE *stipple,
                            const BlitWordRect *mask_bounds,
                            const BlitWordRect *destination_bounds,
                            UWORD pen, UWORD stipple_id)
{
    TankBlitJob *job;
    TankBlitList *list;
    UWORD p;
    UWORD first_plane;
    UWORD plane_limit;
    UWORD job_count;
    UWORD mask_modulo;
    UWORD destination_modulo;
    UWORD minterm;
    ULONG mask_offset;
    ULONG destination_offset;

    first_plane=0;
    plane_limit=depth;
    job_count=depth;
    /* A transparent gate still needs all planes at an ON pixel.  Otherwise
       the floor's plane 0/1 bits survive below plane 2 and the result is a
       palette blend that looks like a solid wall.  At an OFF pixel each
       plane retains C, which is the true transparent part of the pattern. */
    if (queue == 0 || planes == 0 || mask == 0 || depth == 0 || depth > 8 ||
        !valid_rect(mask_bytes_per_row,mask_bounds) ||
        !valid_rect(bytes_per_row,destination_bounds) ||
        mask_bounds->width_words != destination_bounds->width_words ||
        mask_bounds->height != destination_bounds->height || !build_allowed(queue) ||
        (stipple_id != 0 && stipple == 0))
        return FALSE;
    list=build_list(queue);
    if ((ULONG)list->count+job_count > TANK_BLIT_QUEUE_CAPACITY)
        return FALSE;
    mask_offset=(ULONG)mask_bounds->top*mask_bytes_per_row+
                (ULONG)mask_bounds->first_word*2;
    destination_offset=(ULONG)destination_bounds->top*bytes_per_row+
                       (ULONG)destination_bounds->first_word*2;
    mask_modulo=(UWORD)(mask_bytes_per_row-(mask_bounds->width_words<<1));
    destination_modulo=(UWORD)(bytes_per_row-
                               (destination_bounds->width_words<<1));
    for (p=first_plane; p<plane_limit; ++p) {
        if (planes[p] == 0 || planes[p] == mask ||
            (stipple_id != 0 &&
             planes[p] == stipple))
            return FALSE;
        job=&list->job[list->count++];
        job->apt=(ULONG)(mask+mask_offset);
        job->cpt=job->dpt=(ULONG)(planes[p]+destination_offset);
        job->post_address=0;
        job->con1=0;
        job->afwm=job->alwm=0xffff;
        job->amod=mask_modulo;
        job->cmod=job->dmod=destination_modulo;
        job->adat=0;
        job->post_mask=0;
        if (stipple_id != 0) {
            /* D = (A AND B) OR (C AND NOT(A AND B)).  A is the filled
             * polygon mask, B the alternating source and C the current
             * display plane.  It changes only checker pixels inside the
             * gate; every other pixel is exactly the prior scene. */
            minterm=(pen & (1U<<p)) ? 0x00ea : 0x002a;
            job->bpt=(ULONG)(stipple+destination_offset);
            job->con0=(UWORD)(0x0f00|minterm);
            job->bmod=destination_modulo;
            job->bdat=0;
        } else {
            job->bpt=0;
            job->con0=0x0bca;
            job->bmod=0;
            job->bdat=(pen & (1U<<p)) ? 0xffff : 0;
        }
        job->size=(UWORD)((mask_bounds->height<<6)|
                          (mask_bounds->width_words&63));
    }
    return TRUE;
}

BOOL TankBlitQueueSolidLine(TankBlitQueue *queue, UBYTE *plane,
                            UWORD bytes_per_row,
                            WORD x0, WORD y0, WORD x1, WORD y1)
{
    TankBlitJob *job;
    TankBlitList *list;
    WORD dx, dy;
    UWORD adx, ady, major, minor, oct;

    if (queue == 0 || plane == 0 || bytes_per_row == 0 ||
        bytes_per_row > 128 || (bytes_per_row & 1) || x0 < 0 || x1 < 0 ||
        y0 < 0 || y1 < 0 || y0 >= TANK_BLIT_BITMAP_ROWS ||
        y1 >= TANK_BLIT_BITMAP_ROWS ||
        (UWORD)x0 >= bytes_per_row*8 || (UWORD)x1 >= bytes_per_row*8 ||
        !build_allowed(queue))
        return FALSE;
    list=build_list(queue);
    if (list->count >= TANK_BLIT_QUEUE_CAPACITY)
        return FALSE;
    dx=(WORD)(x1-x0); dy=(WORD)(y1-y0);
    adx=abs_word(dx); ady=abs_word(dy);
    if (adx >= ady) { major=adx; minor=ady; }
    else { major=ady; minor=adx; }
    oct=line_octant(dx,dy,adx,ady);
    job=&list->job[list->count++];
    job->apt=(ULONG)(UWORD)((minor<<2)-(major<<1));
    job->bpt=0;
    job->cpt=job->dpt=(ULONG)(plane+(ULONG)y0*bytes_per_row+
                               (((UWORD)x0>>4)<<1));
    job->post_address=0;
    job->con0=(UWORD)((((UWORD)x0&15)<<12)|0x0bca);
    job->con1=(UWORD)((oct<<2)|0x0001);
    if ((WORD)(minor*2-major) < 0) job->con1|=0x0040;
    job->afwm=job->alwm=0xffff;
    job->amod=(UWORD)((minor<<2)-(major<<2));
    job->bmod=(UWORD)(minor<<2);
    job->cmod=job->dmod=bytes_per_row;
    job->adat=0x8000;
    job->bdat=0xffff;
    job->size=(UWORD)(((major+1)<<6)|2);
    job->post_mask=0;
    return TRUE;
}

BOOL TankBlitQueuePixel(TankBlitQueue *queue, UBYTE *plane,
                        UWORD bytes_per_row, WORD x, WORD y,
                        UWORD post_operation)
{
    TankBlitJob *job;
    TankBlitList *list;
    ULONG offset;
    UBYTE mask;

    if (queue == 0 || plane == 0 || bytes_per_row == 0 ||
        bytes_per_row > 128 || (bytes_per_row & 1) || x < 0 || y < 0 ||
        y >= TANK_BLIT_BITMAP_ROWS || (UWORD)x >= bytes_per_row*8 ||
        !build_allowed(queue))
        return FALSE;
    list=build_list(queue);
    if (list->count >= TANK_BLIT_QUEUE_CAPACITY)
        return FALSE;
    offset=(ULONG)y*bytes_per_row+(((UWORD)x>>4)<<1);
    mask=(UBYTE)(0x80>>((UWORD)x&7));
    job=&list->job[list->count++];
    job->apt=job->bpt=0;
    job->cpt=job->dpt=(ULONG)(plane+offset);
    job->post_address=plane+(ULONG)y*bytes_per_row+((UWORD)x>>3);
    /* C -> D copies the source word unchanged.  The IRQ then changes only
     * the selected byte and bit, preserving neighbouring pixels. */
    job->con0=0x03aa;
    job->con1=0;
    job->afwm=job->alwm=0xffff;
    job->amod=job->bmod=job->cmod=job->dmod=0;
    job->adat=job->bdat=0;
    job->size=0x0041;
    job->post_mask=(UWORD)(post_operation|mask);
    return TRUE;
}

BOOL TankBlitQueueLine(TankBlitQueue *queue, TankCachedLine *cache,
                       UBYTE *plane, UWORD bytes_per_row,
                       WORD x0, WORD y0, WORD x1, WORD y1,
                       WORD shift_x, WORD shift_y, UWORD skip_top)
{
    TankBlitJob *job;
    TankBlitList *list;
    WORD temporary;
    WORD dx,dy;
    UWORD adx,ady,major,minor,oct;
    WORD atlas_x,atlas_y,atlas_x1,atlas_y1;

    if (queue == 0 || plane == 0 || cache == 0 || !build_allowed(queue))
        return FALSE;
    list=build_list(queue);
    if (list->count >= TANK_BLIT_QUEUE_CAPACITY)
        return FALSE;
    if (skip_top && y0 == y1) return TRUE;
    if (y0 > y1) {
        temporary=x0; x0=x1; x1=temporary;
        temporary=y0; y0=y1; y1=temporary;
    }
    if (!cache->valid || cache->x0 != x0 || cache->y0 != y0 ||
        cache->x1 != x1 || cache->y1 != y1) {
        dx=(WORD)(x1-x0);
        dy=(WORD)(y1-y0);
        adx=abs_word(dx);
        ady=abs_word(dy);
        if (adx >= ady) { major=adx; minor=ady; }
        else { major=ady; minor=adx; }
        oct=line_octant(dx,dy,adx,ady);
        cache->error=(UWORD)((minor<<2)-(major<<1));
        cache->amod=(UWORD)((minor<<2)-(major<<2));
        cache->bmod=(UWORD)(minor<<2);
        cache->con0=(UWORD)(((UWORD)x0&15)<<12);
        cache->con0|=0x0b4a;       /* USEA/C/D, XOR line. */
        cache->con1=(UWORD)((oct<<2)|0x0003); /* LINE | ONEDOT */
        if ((WORD)cache->error < 0) cache->con1|=0x0040;
        cache->size=(UWORD)(((major+1)<<6)|2);
        cache->x0=x0; cache->y0=y0;
        cache->x1=x1; cache->y1=y1;
        cache->valid=1;
    }

    atlas_x=(WORD)(x0+shift_x);
    atlas_y=(WORD)(y0+shift_y);
    atlas_x1=(WORD)(x1+shift_x);
    atlas_y1=(WORD)(y1+shift_y);
    /* A Bresenham line stays within its endpoint rectangle.  Checking both
       endpoints keeps a malformed clipped face from running past a plane. */
    if (atlas_x < 0 || atlas_y < 0 || atlas_x1 < 0 || atlas_y1 < 0 ||
        (UWORD)atlas_x >= bytes_per_row*8 ||
        (UWORD)atlas_x1 >= bytes_per_row*8 ||
        atlas_y >= TANK_BLIT_BITMAP_ROWS ||
        atlas_y1 >= TANK_BLIT_BITMAP_ROWS)
        return FALSE;
    job=&list->job[list->count++];
    job->apt=(ULONG)cache->error;
    job->bpt=0;
    job->cpt=(ULONG)(plane+(ULONG)atlas_y*bytes_per_row+
                    (((UWORD)atlas_x>>4)<<1));
    job->dpt=job->cpt;
    job->con0=cache->con0;
    job->con1=cache->con1;
    job->afwm=job->alwm=0xffff;
    job->amod=cache->amod;
    job->bmod=cache->bmod;
    job->cmod=job->dmod=bytes_per_row;
    job->adat=0x8000;
    job->bdat=0xffff;
    job->size=cache->size;
    job->post_address=0;
    job->post_mask=0;
    if (skip_top) {
        job->post_address=plane+(ULONG)atlas_y*bytes_per_row+
                          ((UWORD)atlas_x>>3);
        job->post_mask=(UWORD)(0x80U>>((UWORD)atlas_x&7));
    }
    return TRUE;
}

BOOL TankBlitQueueAreaFill(TankBlitQueue *queue, UBYTE *mask,
                           UWORD bytes_per_row,
                           const BlitWordRect *bounds)
{
    TankBlitJob *job;
    TankBlitList *list;
    ULONG offset;
    UWORD modulo;
    if (queue == 0 || mask == 0 || !valid_rect(bytes_per_row,bounds) ||
        !build_allowed(queue))
        return FALSE;
    list=build_list(queue);
    if (list->count >= TANK_BLIT_QUEUE_CAPACITY)
        return FALSE;
    offset=((ULONG)bounds->top+bounds->height-1)*bytes_per_row+
           ((ULONG)bounds->first_word+bounds->width_words-1)*2;
    modulo=(UWORD)(bytes_per_row-(bounds->width_words<<1));
    job=&list->job[list->count++];
    job->apt=(ULONG)(mask+offset);
    job->bpt=0;
    job->cpt=0;
    job->dpt=job->apt;
    job->post_address=0;
    job->con0=0x09f0;
    job->con1=0x000a;
    job->afwm=job->alwm=0xffff;
    job->amod=job->dmod=modulo;
    job->bmod=job->cmod=0;
    job->adat=job->bdat=0;
    job->size=(UWORD)((bounds->height<<6)|(bounds->width_words&63));
    job->post_mask=0;
    return TRUE;
}
