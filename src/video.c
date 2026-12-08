#include <exec/types.h>
#include <exec/memory.h>
#include <exec/execbase.h>
#include <graphics/gfxbase.h>
#include <graphics/view.h>
#include <graphics/copper.h>
#include <proto/exec.h>
#include <proto/graphics.h>
#include <string.h>

#include "hw.h"
#include "video.h"
#include "blitter.h"

/*
 * IMPORTANT:
 * Rendering/display programming below is direct custom-chip access.
 *
 * graphics.library is used for the system View handoff and for
 * OwnBlitter()/DisownBlitter() around direct hardware ownership.  This is
 * demo-host glue, not part of the renderer.  The engine modules themselves
 * do not depend on it.
 */
extern struct ExecBase *SysBase;

struct GfxBase *GfxBase;

/* Visible rows; all map to PAL beam rows below 256 for a simple WAIT. */
static const UWORD gradient_rows[VIDEO_GRADIENT_STEPS] = {
    4,7,10,13,16,19,22,25,28,31,34,37,
    40,43,46,49,52,55,58,61,64,66,68,70,
    72,74,76,78,80,82,84,86,88,90,92,94,
    96,98,100,103,106,109,112,115,118,121,124,127
};

static void copper_move(UWORD **p, UWORD reg, UWORD value)
{
    *(*p)++ = reg;
    *(*p)++ = value;
}

static void copper_wait(UWORD **p, UWORD row)
{
    /* H=$01 can compare true at the tail of the preceding scanline on
     * real custom chips.  H=$07 releases at the start of the requested
     * row and still precedes the first bitplane fetch at H=$38. */
    *(*p)++ = (UWORD)((row << 8) | 7);
    *(*p)++ = 0xfffe;
}

static UWORD read_vpos(void)
{
    UWORD hi;
    UWORD lo;
    UWORD check;

    do {
        hi = HW16(VPOSR);
        lo = HW16(VHPOSR);
        check = HW16(VPOSR);
    } while ((hi ^ check) & 1);

    return (UWORD)(((hi & 1) << 8) | (lo >> 8));
}

static UWORD video_is_ntsc(void)
{
    UWORD previous;
    UWORD row;
    UWORD maximum;

    previous=read_vpos();
    maximum=previous;
    for (;;) {
        row=read_vpos();
        if (row == previous)
            continue;
        if (row < previous)
            break;
        if (row > maximum)
            maximum=row;
        previous=row;
    }
    return maximum < 300;
}

void VideoWaitVBlank(const DemoVideo *v)
{
    UWORD beam_row;
    UWORD vblank_row;

    vblank_row=(v != 0 && v->vblank_row) ? v->vblank_row : 300;

    /*
     * PAL display occupies beam rows 44..299. Wait for the NEXT
     * line 300, after the final visible row, before patching pointers.
     * Line 256 is still inside this display and is not a safe swap point.
     */
    do {
        beam_row = read_vpos();
    } while (beam_row >= vblank_row);

    do {
        beam_row = read_vpos();
    } while (beam_row < vblank_row);
}

/* The NTSC blank tail after a 240-line display is only about two rows.  By
 * moving the bitplane handoff to row four of the next field, the Copper has
 * certainly loaded its old pointers and the CPU has sixteen rows before
 * DIWSTRT to install both new live pointers atomically. */
static void wait_swap_start(const DemoVideo *v)
{
    UWORD beam_row;
    UWORD vblank_row;

    vblank_row=(v != 0 && v->vblank_row) ? v->vblank_row : 300;
    VideoWaitVBlank(v);
    do {
        beam_row=read_vpos();
    } while (beam_row >= vblank_row || beam_row < 4);
}

static BOOL video_open(DemoVideo *v, UWORD buffered, UWORD depth)
{
    ULONG address;
    UWORD p;
    UWORD *cp;

    if (v == 0 || depth == 0 || depth > DEMO_DEPTH)
        return FALSE;
    memset(v, 0, sizeof(*v));
    v->double_buffered = buffered;
    v->depth = depth;

    GfxBase = (struct GfxBase *)
        OpenLibrary((STRPTR)"graphics.library", 0);
    if (GfxBase == 0)
        return FALSE;

    /* NTSC cannot safely present all 256 PAL rows. Show source rows 16..255
     * in a 240-line window: the upper sky is shorter, while the 86-line
     * dashboard remains whole at the bottom. */
    v->source_row_offset=0;
    v->display_start_row=44;
    v->display_height=256;
    v->vblank_row=300;
    v->copper_row_offset=44;
    v->dashboard_palette_delay=0;
    if (video_is_ntsc()) {
        v->source_row_offset=16;
        v->display_start_row=20;
        v->display_height=240;
        v->vblank_row=260;
        v->copper_row_offset=4;
        /* The NTSC display pipeline applies this last palette write a few
           lines early on real hardware and common emulators. */
        v->dashboard_palette_delay=4;
    }

    for (p = 0; p < v->depth; ++p)
        v->planes[p] = (UBYTE *)
            AllocMem(DEMO_PLANE_BYTES, MEMF_CHIP | MEMF_CLEAR);
    v->mask = (UBYTE *)
        AllocMem(DEMO_PLANE_BYTES, MEMF_CHIP | MEMF_CLEAR);

    for (p = 0; p < v->depth; ++p)
        if (v->planes[p] == 0) {
            VideoClose(v);
            return FALSE;
        }
    if (v->mask == 0) {
        VideoClose(v);
        return FALSE;
    }

    if (buffered) {
        for (p = 0; p < v->depth; ++p)
            v->display_planes[p] = (UBYTE *)
                AllocMem(DEMO_PLANE_BYTES, MEMF_CHIP | MEMF_CLEAR);
        for (p = 0; p < v->depth; ++p)
            if (v->display_planes[p] == 0) {
                VideoClose(v);
                return FALSE;
            }
    } else {
        for (p = 0; p < v->depth; ++p)
            v->display_planes[p] = v->planes[p];
    }

    /*
     * Copper:
     * bitplane pointers + display setup + 8 colors + terminator.
     */
    /* Two final moves set colours 2 and 3 only after the last gradient
     * row, leaving the playfield palette untouched above the dashboard. */
    v->copper_words = (UWORD)(46+6*VIDEO_GRADIENT_STEPS);
    v->copper = (UWORD *)
        AllocMem((ULONG)v->copper_words * 2,
                 MEMF_CHIP | MEMF_CLEAR);
    if (v->copper == 0) {
        VideoClose(v);
        return FALSE;
    }

    cp = v->copper;

    for (p = 0; p < v->depth; ++p) {
        address = (ULONG)(v->display_planes[p] +
                          (ULONG)v->source_row_offset * DEMO_ROW_BYTES);
        copper_move(&cp, BPL1PTH + p*4, (UWORD)(address >> 16));
        copper_move(&cp, BPL1PTL + p*4, (UWORD)address);
    }

    v->bplcon0_offset = (UWORD)(cp-v->copper);
    copper_move(&cp, BPLCON0, (UWORD)((v->depth << 12) | 0x0200));
    copper_move(&cp, BPLCON1, 0x0000);
    copper_move(&cp, BPLCON2, 0x0000);
    copper_move(&cp, BPL1MOD, 0x0000);
    copper_move(&cp, BPL2MOD, 0x0000);

    copper_move(&cp, COLOR00 + 0, 0x000);
    copper_move(&cp, COLOR00 + 2, 0xF44);
    copper_move(&cp, COLOR00 + 4, 0x4F4);
    copper_move(&cp, COLOR00 + 6, 0xFFF);
    copper_move(&cp, COLOR00 + 8, 0x44F);
    copper_move(&cp, COLOR00 + 10, 0xF4F);
    copper_move(&cp, COLOR00 + 12, 0x4FF);
    copper_move(&cp, COLOR00 + 14, 0xDDD);

    /* Reserve palette changes at fixed raster rows. By default these
     * repeat the initial colours, so the general demos retain their palette. */
    v->gradient_offset = (UWORD)(cp-v->copper);
    for (p = 0; p < VIDEO_GRADIENT_STEPS; ++p) {
        copper_wait(&cp,(UWORD)(gradient_rows[p]+v->copper_row_offset));
        copper_move(&cp,COLOR00,0x000);
        copper_move(&cp,COLOR00+2,0xF44);
    }

    v->dashboard_palette_offset = (UWORD)(cp-v->copper);
    copper_move(&cp,COLOR00+4,0x4F4);
    copper_move(&cp,COLOR00+6,0xFFF);

    *cp++ = 0xFFFF;
    *cp++ = 0xFFFE;

    /* Make the system View genuinely inactive before direct takeover.
     * This NULL-to-saved transition makes graphics.library reactivate
     * Workbench's Copper, sprite and chipset-fetch state on shutdown. */
    v->old_view = (APTR)GfxBase->ActiView;
    LoadView((struct View *)0);
    WaitTOF();
    WaitTOF();

    /* Reserve graphics.library's blitter before replacing its exclusive
     * interrupt vector.  WaitBlit also drains any queued system operation,
     * so restoring that vector cannot resume a stale QBlit on shutdown. */
    OwnBlitter();
    WaitBlit();
    v->blitter_owned=1;

    Forbid();
    v->old_intena = HW16(INTENAR);
    v->old_dmacon = HW16(DMACONR);
    Disable();
    v->interrupts_disabled = 1;
    v->taken_over = 1;

    /* Finish any active OS blit before stopping its DMA. */
    BlitWait();
    HW16(DMACON) = DMAF_BPL | DMAF_COPPER | DMAF_BLITTER | DMAF_SPRITE;

    /* PAL uses 44..300. NTSC uses 20..260 and crops only upper sky. */
    HW16(DIWSTRT) = (UWORD)((v->display_start_row << 8) | 0x0081);
    HW16(DIWSTOP) = (UWORD)((((v->display_start_row+v->display_height) &
                              255) << 8) | 0x00C1);
    HW16(DDFSTRT) = 0x0038;
    HW16(DDFSTOP) = 0x00D0;
    /* AGA Workbench screens can leave a wide bitplane fetch enabled. Our
     * 320-pixel, 40-byte rows require the original 16-bit fetch increment. */
    HW16(FMODE) = 0x0000;
    hw_set_ptr(COP1LCH, COP1LCL, v->copper);
    HW16(COPJMP1) = 0;

    HW16(DMACON) = DMAF_SETCLR | DMAF_MASTER |
                   DMAF_BPL | DMAF_COPPER | DMAF_BLITTER;

    return TRUE;
}

BOOL VideoOpen(DemoVideo *v)
{
    return video_open(v, 0, DEMO_DEPTH);
}

BOOL VideoOpenBuffered(DemoVideo *v)
{
    return video_open(v, 1, DEMO_DEPTH);
}

BOOL VideoOpenBufferedDepth(DemoVideo *v, UWORD depth)
{
    return video_open(v, 1, depth);
}

/* A tiled 4x4 Bayer sequence keeps each density evenly distributed rather
 * than producing stripes.  The requested percentages map to 14, 11, 8, 5
 * and 2 lit cells out of sixteen: 87.5, 68.75, 50, 31.25 and 12.5%. */
static UWORD stipple_word(UWORD row, UWORD coverage)
{
    static const UBYTE threshold[16] = {
        0,8,2,10, 12,4,14,6, 3,11,1,9, 15,7,13,5
    };
    UWORD bit;
    UWORD value;

    value=0;
    for (bit=0; bit<16; ++bit)
        if (threshold[((row & 3) << 2) + (bit & 3)] < coverage)
            value |= ((UWORD)0x8000 >> bit);
    return value;
}

BOOL VideoMakeStipple(DemoVideo *v)
{
    UWORD row;
    UWORD word;
    UWORD value85;
    UWORD value70;
    UWORD value50;
    UWORD value30;
    UWORD value15;
    UWORD *dense;
    UWORD *medium;
    UWORD *pattern;
    UWORD *sparse;
    UWORD *thin;

    if (v == 0)
        return FALSE;
    if (v->stipple85 != 0 && v->stipple70 != 0 && v->stipple != 0 &&
        v->stipple2 != 0 && v->stipple15 != 0)
        return TRUE;
    if (v->stipple85 != 0 || v->stipple70 != 0 || v->stipple != 0 ||
        v->stipple2 != 0 || v->stipple15 != 0)
        return FALSE;
    v->stipple85 = (UBYTE *)AllocMem(DEMO_PLANE_BYTES, MEMF_CHIP);
    if (v->stipple85 == 0)
        return FALSE;
    v->stipple70 = (UBYTE *)AllocMem(DEMO_PLANE_BYTES, MEMF_CHIP);
    if (v->stipple70 == 0) goto failed;
    v->stipple = (UBYTE *)AllocMem(DEMO_PLANE_BYTES, MEMF_CHIP);
    if (v->stipple == 0) goto failed;
    v->stipple2 = (UBYTE *)AllocMem(DEMO_PLANE_BYTES, MEMF_CHIP);
    if (v->stipple2 == 0) goto failed;
    v->stipple15 = (UBYTE *)AllocMem(DEMO_PLANE_BYTES, MEMF_CHIP);
    if (v->stipple15 == 0) goto failed;
    dense=(UWORD *)v->stipple85;
    medium=(UWORD *)v->stipple70;
    pattern = (UWORD *)v->stipple;
    sparse = (UWORD *)v->stipple2;
    thin=(UWORD *)v->stipple15;
    for (row = 0; row < DEMO_HEIGHT; ++row) {
        value85=stipple_word(row,14);
        value70=stipple_word(row,11);
        value50=stipple_word(row,8);
        value30=stipple_word(row,5);
        value15=stipple_word(row,2);
        for (word = 0; word < DEMO_ROW_BYTES / 2; ++word) {
            *dense++=value85;
            *medium++=value70;
            *pattern++=value50;
            *sparse++=value30;
            *thin++=value15;
        }
    }
    return TRUE;
failed:
    if (v->stipple85 != 0) FreeMem(v->stipple85, DEMO_PLANE_BYTES);
    if (v->stipple70 != 0) FreeMem(v->stipple70, DEMO_PLANE_BYTES);
    if (v->stipple != 0) FreeMem(v->stipple, DEMO_PLANE_BYTES);
    if (v->stipple2 != 0) FreeMem(v->stipple2, DEMO_PLANE_BYTES);
    if (v->stipple15 != 0) FreeMem(v->stipple15, DEMO_PLANE_BYTES);
    v->stipple85=v->stipple70=v->stipple=v->stipple2=v->stipple15=0;
    return FALSE;
}

void VideoSetGradient(DemoVideo *v, const VideoGradient *gradient, UWORD count)
{
    UWORD i, o;
    volatile UWORD *copper;
    if (v == 0 || v->copper == 0 || gradient == 0) return;
    if (count > VIDEO_GRADIENT_STEPS) count = VIDEO_GRADIENT_STEPS;
    copper = v->copper;
    for (i = 0; i < count; ++i) {
        o = (UWORD)(v->gradient_offset+i*6);
        copper[o] = (UWORD)(((gradient[i].row+v->copper_row_offset+
                    ((i+1 == count) ? v->dashboard_palette_delay : 0))
                    << 8) | 7);
        copper[o+1] = 0xfffe;
        copper[o+3] = gradient[i].colour0;
        copper[o+5] = gradient[i].colour1;
    }
}

void VideoSetDashboardPalette(DemoVideo *v, UWORD c0, UWORD c1,
                              UWORD c2, UWORD c3)
{
    UWORD o;

    if (v == 0 || v->copper == 0) return;
    o = (UWORD)(v->gradient_offset + (VIDEO_GRADIENT_STEPS-1)*6);
    v->copper[o+3] = c0;
    v->copper[o+5] = c1;
    o = v->dashboard_palette_offset;
    v->copper[o+1] = c2;
    v->copper[o+3] = c3;
}

void VideoSetDepth(DemoVideo *v, UWORD depth)
{
    if (v == 0 || v->copper == 0 || depth == 0 || depth > v->depth)
        return;
    v->copper[v->bplcon0_offset + 1] = (UWORD)((depth << 12) | 0x0200);
}

void VideoSwapBuffers(DemoVideo *v)
{
    UWORD p;
    ULONG address;
    UBYTE *old_display;
    UBYTE *new_display;
    volatile UWORD *copper;

    if (v == 0 || !v->taken_over || !v->double_buffered)
        return;
    BlitWait();
    wait_swap_start(v);
    copper = v->copper;
    /* The new field has begun but DIWSTRT is still ahead.  Updating both
     * hardware and next-field Copper pointers here prevents a short NTSC
     * blank-tail race from exposing a mixed dashboard buffer. */
    Disable();
    for (p = 0; p < v->depth; ++p) {
        new_display=v->planes[p] +
                    (ULONG)v->source_row_offset * DEMO_ROW_BYTES;
        address = (ULONG)new_display;
        copper[p * 4 + 1] = (UWORD)(address >> 16);
        copper[p * 4 + 3] = (UWORD)address;
        hw_set_ptr(BPL1PTH + p*4, BPL1PTL + p*4, new_display);
        old_display = v->display_planes[p];
        v->display_planes[p] = v->planes[p];
        v->planes[p] = old_display;
    }
    Enable();
}

void VideoEnableInterrupts(DemoVideo *v)
{
    if (v != 0 && v->taken_over && v->interrupts_disabled) {
        v->interrupts_disabled=0;
        Enable();
    }
}

void VideoDisableInterrupts(DemoVideo *v)
{
    if (v != 0 && v->taken_over && !v->interrupts_disabled) {
        Disable();
        v->interrupts_disabled=1;
    }
}

void VideoClose(DemoVideo *v)
{
    UWORD p;
    UWORD restore_dmacon;

    if (v == 0)
        return;
    if (v->taken_over) {
        /*
         * Stop our channels, reinstall the system Copper list, then
         * restore DMA/interrupt enables captured before takeover.
        */
        BlitWait();
        /* Stop at vertical blank, then use graphics.library's safe blank
         * list until LoadView installs the saved Workbench View. */
        VideoWaitVBlank(v);
        HW16(DMACON) = DMAF_BPL | DMAF_COPPER | DMAF_BLITTER | DMAF_SPRITE;
        hw_set_ptr(COP1LCH, COP1LCL, GfxBase->copinit);
        HW16(COPJMP1) = 0;

        /* Keep sprite DMA off until the restored View has executed its
         * Copper list and installed valid sprite pointer/control words. */
        restore_dmacon=(UWORD)(v->old_dmacon & 0x07df);
        HW16(DMACON) = 0x07FF;
        HW16(DMACON) = (UWORD)(DMAF_SETCLR |
                         restore_dmacon);

        HW16(INTENA) = 0x7FFF;
        /* Requests accumulated while the system handlers were detached
         * must not fire the instant their old enable mask is restored.
         * The second clear also covers accelerated Amigas with a delayed
         * custom-register write. */
        HW16(INTREQ) = 0x7FFF;
        HW16(INTREQ) = 0x7FFF;
        HW16(INTENA) = (UWORD)(INTF_SETCLR |
                         (v->old_intena & 0x7FFF));

        v->taken_over = 0;
        if (v->interrupts_disabled) {
            v->interrupts_disabled=0;
            Enable();
        }
        /* LoadView is nonblocking.  Keep task switching forbidden until
         * the saved View is selected and the blitter has been released. */
        LoadView((struct View *)v->old_view);
        if (v->blitter_owned) {
            DisownBlitter();
            v->blitter_owned=0;
        }
        Permit();
        /* Wait with normal task scheduling enabled.  Two fields cover both
         * non-interlaced and interlaced Views before private Chip RAM is
         * released or graphics.library is closed. */
        WaitTOF();
        WaitTOF();
        if (v->old_dmacon & DMAF_SPRITE)
            HW16(DMACON) = DMAF_SETCLR | DMAF_SPRITE;
    }

    if (v->blitter_owned) {
        DisownBlitter();
        v->blitter_owned=0;
    }

    if (v->copper != 0) {
        FreeMem(v->copper, (ULONG)v->copper_words * 2);
        v->copper = 0;
    }

    if (v->mask != 0) {
        FreeMem(v->mask, DEMO_PLANE_BYTES);
        v->mask = 0;
    }

    if (v->stipple != 0) {
        FreeMem(v->stipple, DEMO_PLANE_BYTES);
        v->stipple = 0;
    }

    if (v->stipple2 != 0) {
        FreeMem(v->stipple2, DEMO_PLANE_BYTES);
        v->stipple2 = 0;
    }

    if (v->stipple85 != 0) {
        FreeMem(v->stipple85, DEMO_PLANE_BYTES);
        v->stipple85 = 0;
    }

    if (v->stipple70 != 0) {
        FreeMem(v->stipple70, DEMO_PLANE_BYTES);
        v->stipple70 = 0;
    }

    if (v->stipple15 != 0) {
        FreeMem(v->stipple15, DEMO_PLANE_BYTES);
        v->stipple15 = 0;
    }

    if (v->double_buffered) {
        for (p = 0; p < v->depth; ++p)
            if (v->display_planes[p] != 0)
                FreeMem(v->display_planes[p], DEMO_PLANE_BYTES);
    }
    for (p = 0; p < DEMO_DEPTH; ++p)
        v->display_planes[p] = 0;
    v->double_buffered = 0;

    for (p = 0; p < v->depth; ++p)
        if (v->planes[p] != 0) {
            FreeMem(v->planes[p], DEMO_PLANE_BYTES);
            v->planes[p] = 0;
        }
    v->depth = 0;

    if (GfxBase != 0) {
        CloseLibrary((struct Library *)GfxBase);
        GfxBase = 0;
    }
}
