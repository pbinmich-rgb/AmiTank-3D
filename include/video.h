#ifndef AMIGADEV_VIDEO_H
#define AMIGADEV_VIDEO_H

#include <exec/types.h>

#define DEMO_WIDTH       320
#define DEMO_HEIGHT      256
#define DEMO_DEPTH       3
#define DEMO_ROW_BYTES   (DEMO_WIDTH / 8)
#define DEMO_PLANE_BYTES ((ULONG)DEMO_ROW_BYTES * DEMO_HEIGHT)
#define VIDEO_GRADIENT_STEPS 48

typedef struct VideoGradient {
    UWORD row, colour0, colour1;
} VideoGradient;

typedef struct DemoVideo {
    UBYTE *planes[DEMO_DEPTH];
    UBYTE *display_planes[DEMO_DEPTH];
    UWORD double_buffered;
    UWORD depth;
    UBYTE *mask;
    /* Five permanent Chip-RAM gate sources, approximately 85/70/50/30/15%
       opaque.  Each is DMA-readable at any display row. */
    UBYTE *stipple85;
    UBYTE *stipple70;
    UBYTE *stipple;
    UBYTE *stipple2;
    UBYTE *stipple15;
    UWORD *copper;
    UWORD copper_words;
    UWORD bplcon0_offset;
    UWORD gradient_offset;
    UWORD dashboard_palette_offset;
    UWORD dashboard_depth_offset;
    APTR old_view;
    UWORD old_dmacon;
    UWORD old_intena;
    UWORD taken_over;
    UWORD blitter_owned;
    UWORD interrupts_disabled;
    UWORD source_row_offset;
    UWORD display_start_row;
    UWORD display_height;
    UWORD vblank_row;
    WORD copper_row_offset;
    UWORD dashboard_palette_delay;
} DemoVideo;

BOOL VideoOpen(DemoVideo *v);
/* planes[] is the back buffer; existing VideoOpen remains single-buffered. */
BOOL VideoOpenBuffered(DemoVideo *v);
/* Allocate only the requested display planes (1..DEMO_DEPTH). */
BOOL VideoOpenBufferedDepth(DemoVideo *v, UWORD depth);
/* Allocate the permanent 85/70/50/30/15% stipple sources in Chip RAM. */
BOOL VideoMakeStipple(DemoVideo *v);
/* Wait for blitter and PAL display end, show planes[], return new back buffer. */
void VideoSwapBuffers(DemoVideo *v);
void VideoClose(DemoVideo *v);
/* Rows are relative to the visible 320x256 display. */
void VideoSetGradient(DemoVideo *v, const VideoGradient *gradient, UWORD count);
/* Change all four colours after the final gradient wait (the dashboard). */
void VideoSetDashboardPalette(DemoVideo *v, UWORD c0, UWORD c1,
                              UWORD c2, UWORD c3);
void VideoSetDepth(DemoVideo *v, UWORD depth);
void VideoWaitVBlank(const DemoVideo *v);
/* The tank blitter queue temporarily permits its level-three interrupt.
 * These calls preserve VideoClose's balanced Disable/Enable ownership. */
void VideoEnableInterrupts(DemoVideo *v);
void VideoDisableInterrupts(DemoVideo *v);

#endif
