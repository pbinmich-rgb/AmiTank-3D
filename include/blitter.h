#ifndef AMIGADEV_BLITTER_H
#define AMIGADEV_BLITTER_H

#include <exec/types.h>

#define BLIT_LINE_NORMAL 0
#define BLIT_LINE_XOR    1

#define BLIT_FILL_KEEP_TOP 0
#define BLIT_FILL_SKIP_TOP 1

/* Horizontal coordinates here are WORDS (16 pixels); vertical are rows. */
typedef struct BlitWordRect {
    UWORD first_word;
    UWORD top;
    UWORD width_words;
    UWORD height;
} BlitWordRect;

void BlitWait(void);

void BlitClearPlane(UBYTE *plane, UWORD bytes_per_row,
                    UWORD height);

void BlitFillPlane(UBYTE *plane, UWORD bytes_per_row,
                   UWORD height, UWORD set_bits);

void BlitFillRect(UBYTE *plane, UWORD bytes_per_row,
                  WORD x, WORD y, WORD width, WORD height,
                  UWORD set_bits);

void BlitLinePlane(UBYTE *plane, UWORD bytes_per_row,
                   WORD x0, WORD y0, WORD x1, WORD y1,
                   UWORD bit_value, UWORD mode, UWORD one_dot);

/*
 * Accumulate arbitrary pre-fill lines directly into ONE bitplane.
 * XOR, one dot per scanline, normalized from top to bottom.
 * KEEP_TOP includes both endpoint rows and is asynchronous. A horizontal
 * line (or point) contributes just its first pixel in this mode.
 * SKIP_TOP excludes the top row, includes the bottom, and waits to undo
 * the first dot. Use it for connected polygon edges; horizontals do nothing.
 * Caller supplies clipped coordinates, even-aligned Chip RAM and ownership.
 * No allocation, clearing, polygon closure or other-plane writes occur.
 */
void BlitFillLine(UBYTE *plane, UWORD bytes_per_row,
                  WORD x0, WORD y0, WORD x1, WORD y1, UWORD skip_top);

/*
 * Inclusive in-place area fill of full-width rows:
 * [first_row, first_row + row_count). Rows outside the range are untouched.
 * Hardware traverses bottom-to-top/right-to-left; fill state starts at zero
 * independently on EACH row. An odd crossing count fills to the left edge.
 * Does not clear the plane, use scratch memory, or access other planes.
 * Returns FALSE for invalid arguments, TRUE after starting an asynchronous
 * fill. Call BlitWait before CPU access or reuse. Bitmap height: 1..1024.
 */
BOOL BlitFillRows(UBYTE *plane, UWORD bytes_per_row, UWORD bitmap_height,
                  UWORD first_row, UWORD row_count);

void BlitLinePen(UBYTE **planes, UWORD depth, UWORD bytes_per_row,
                 WORD x0, WORD y0, WORD x1, WORD y1,
                 UWORD pen);

void BlitPolygonOutline(UBYTE **planes, UWORD depth,
                        UWORD bytes_per_row,
                        const WORD *xy, UWORD vertex_count,
                        UWORD pen);

/*
 * Polygon pipeline. All bitmaps are separate, even-aligned Chip RAM
 * allocations with the same stride and height. Supported stride: 2..128
 * even bytes; height: 1..1024; depth: 1..8. Caller owns the blitter.
 * No clipping: vertices must be inside the bitmap. Up to 1024 vertices.
 *
 * PolygonMask clears only its word-aligned bounds and draws XOR ONEDOT
 * edges, with the top row excluded and bottom row included. It waits.
 * AreaFill fills those bounds inclusively, in place; it is asynchronous.
 * MaskPen replaces ALL pen bits beneath the mask (including pen zero)
 * and waits. Pixels outside the mask are preserved. Pen high bits ignored.
 * PolygonFill performs all three stages and waits before returning TRUE.
 * Invalid PolygonMask/PolygonFill input returns FALSE before bitmap writes.
 * Do not alias xy/bounds with the scratch bitmap. Mask/destination memory
 * must not overlap. Bounds passed directly to primitives must fit memory.
 *
 * Simple convex/concave polygons use even/odd crossings. Zero-area polygons
 * produce an empty mask; narrow tips can disappear. This is ONEDOT coverage,
 * not a subpixel or top-left rasterizer. Add outlines separately if wanted.
 */
BOOL BlitPolygonMask(UBYTE *mask, UWORD bytes_per_row,
                     UWORD bitmap_height, const WORD *xy,
                     UWORD vertex_count, BlitWordRect *bounds);

void BlitAreaFill(UBYTE *mask, UWORD bytes_per_row,
                  const BlitWordRect *bounds);

void BlitMaskPen(UBYTE **planes, UWORD depth, UWORD bytes_per_row,
                 const UBYTE *mask, const BlitWordRect *bounds, UWORD pen);

/* Apply a filled rectangle from a packed mask atlas to a different
 * same-sized rectangle in the destination bitplanes. */
BOOL BlitMaskPenAt(UBYTE **planes, UWORD depth, UWORD bytes_per_row,
                   const UBYTE *mask, UWORD mask_bytes_per_row,
                   const BlitWordRect *mask_bounds,
                   const BlitWordRect *destination_bounds, UWORD pen);

/* Start the final destination-plane blit and return immediately.  The
 * caller must wait before touching its destination or reusing the mask. */
BOOL BlitMaskPenAtAsync(UBYTE **planes, UWORD depth, UWORD bytes_per_row,
                        const UBYTE *mask, UWORD mask_bytes_per_row,
                        const BlitWordRect *mask_bounds,
                        const BlitWordRect *destination_bounds, UWORD pen);

BOOL BlitMaskPenStippleAt(UBYTE **planes, UWORD depth,
                          UWORD bytes_per_row, const UBYTE *mask,
                          UWORD mask_bytes_per_row, const UBYTE *stipple,
                          const BlitWordRect *mask_bounds,
                          const BlitWordRect *destination_bounds,
                          UWORD pen);
BOOL BlitMaskPenStippleAtAsync(UBYTE **planes, UWORD depth,
                               UWORD bytes_per_row, const UBYTE *mask,
                               UWORD mask_bytes_per_row,
                               const UBYTE *stipple,
                               const BlitWordRect *mask_bounds,
                               const BlitWordRect *destination_bounds,
                               UWORD pen);

BOOL BlitPolygonFill(UBYTE **planes, UWORD depth, UWORD bytes_per_row,
                     UWORD bitmap_height, UBYTE *mask,
                     const WORD *xy, UWORD vertex_count, UWORD pen);
/* Like BlitPolygonFill, but creates an opaque checker mix of two palette
 * shades. Pens 1, 2 and 3 select dark/medium, dark/light and medium/light. */
BOOL BlitPolygonFillStipple(UBYTE **planes, UWORD depth, UWORD bytes_per_row,
                            UWORD bitmap_height, UBYTE *mask,
                            const UBYTE *stipple, const WORD *xy,
                            UWORD vertex_count, UWORD pen);

#endif
