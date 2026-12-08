#include "hw.h"
#include "blitter.h"

/*
 * Blitter primitives for classic Amiga OCS/ECS line/area modes.
 *
 * Coordinates are assumed already clipped by the caller.
 * Destination planes must reside in Chip RAM.
 */

static UWORD absw(WORD v)
{
    return (UWORD)((v < 0) ? -v : v);
}

static UWORD line_octant(WORD dx, WORD dy, UWORD adx, UWORD ady)
{
    /*
     * Return the hardware bits 4..2, before shifting into BLTCON1.
     * Screen y increases DOWN. HRM figure 6-8 distinguishes the
     * geometric octant labels from these actual register codes.
     */

    if (dy >= 0) {
        if (dx >= 0) {
            if (adx >= ady)
                return 4;
            return 0;
        }

        if (adx <= ady)
            return 2;
        return 5;
    }

    if (dx < 0) {
        if (adx >= ady)
            return 7;
        return 3;
    }

    if (adx <= ady)
        return 1;
    return 6;
}

void BlitWait(void)
{
    /*
     * The extra read before polling is the traditional 68000-safe
     * blitter wait sequence: it avoids racing a just-started blit.
     */
    (void)HW16(DMACONR);
    while (HW16(DMACONR) & DMAF_BLTDONE) {
    }
}

void BlitFillPlane(UBYTE *plane, UWORD bytes_per_row,
                   UWORD height, UWORD set_bits)
{
    UWORD words;

    if (plane == 0 || bytes_per_row == 0 || bytes_per_row > 128 ||
        (bytes_per_row & 1) || height == 0 || height > 1024)
        return;

    words = bytes_per_row >> 1;

    BlitWait();

    HW16(BLTCON0) = (UWORD)(0x0100 | (set_bits ? 0x00FF : 0x0000));
    HW16(BLTCON1) = 0;
    HW16(BLTDMOD) = 0;
    hw_set_ptr(BLTDPTH, BLTDPTL, plane);

    /* width is in words, height in raster rows */
    HW16(BLTSIZE) = (UWORD)((height << 6) | (words & 63));
}

void BlitClearPlane(UBYTE *plane, UWORD bytes_per_row,
                    UWORD height)
{
    BlitFillPlane(plane, bytes_per_row, height, 0);
}

void BlitFillRect(UBYTE *plane, UWORD bytes_per_row,
                  WORD x, WORD y, WORD width, WORD height,
                  UWORD set_bits)
{
    UWORD first_word;
    UWORD last_word;
    UWORD words;
    UWORD first_mask;
    UWORD last_mask;
    UWORD start_bit;
    UWORD end_bit;
    WORD modulo;
    UBYTE *dst;

    if (plane == 0 || bytes_per_row == 0 || bytes_per_row > 128 ||
        (bytes_per_row & 1) || x < 0 || y < 0 ||
        width <= 0 || height <= 0 ||
        (LONG)x + width > (LONG)bytes_per_row * 8 ||
        (LONG)y + height > 1024)
        return;

    first_word = (UWORD)x >> 4;
    last_word = (UWORD)(x + width - 1) >> 4;
    words = last_word - first_word + 1;

    start_bit = (UWORD)x & 15;
    end_bit = (UWORD)(x + width - 1) & 15;

    first_mask = (UWORD)(0xFFFFU >> start_bit);
    last_mask = (UWORD)(0xFFFFU << (15 - end_bit));

    if (words == 1) {
        first_mask &= last_mask;
        last_mask = first_mask;
    }

    dst = plane + ((ULONG)y * bytes_per_row) + ((ULONG)first_word << 1);
    modulo = (WORD)(bytes_per_row - (words << 1));

    BlitWait();

    /*
     * A is a constant mask source.  C is the old destination.
     * D = (A & Bconst) | (~A & C)
     *
     * We use B disabled and choose minterms:
     * set_bits=1: D = A | C       -> $FA
     * set_bits=0: D = ~A & C      -> $0A
     *
     * A DMA is disabled; BLTADAT supplies all ones and first/last
     * word masks shape the rectangle.
     */
    HW16(BLTADAT) = 0xFFFF;
    HW16(BLTAFWM) = first_mask;
    HW16(BLTALWM) = last_mask;

    /* USEC | USED; A is supplied from preloaded BLTADAT, not DMA. */
    HW16(BLTCON0) = (UWORD)(0x0300 | (set_bits ? 0x00FA : 0x000A));
    HW16(BLTCON1) = 0;

    HW16(BLTCMOD) = modulo;
    HW16(BLTDMOD) = modulo;

    hw_set_ptr(BLTCPTH, BLTCPTL, dst);
    hw_set_ptr(BLTDPTH, BLTDPTL, dst);

    HW16(BLTSIZE) = (UWORD)(((UWORD)height << 6) | (words & 63));
}

void BlitLinePlane(UBYTE *plane, UWORD bytes_per_row,
                   WORD x0, WORD y0, WORD x1, WORD y1,
                   UWORD bit_value, UWORD mode, UWORD one_dot)
{
    UWORD adx;
    UWORD ady;
    UWORD major;
    UWORD minor;
    UWORD oct;
    UWORD con0;
    UWORD con1;
    WORD error;
    WORD amod;
    WORD bmod;
    WORD dx;
    WORD dy;
    UBYTE *dst;

    if (plane == 0 || bytes_per_row == 0 || bytes_per_row > 128 ||
        (bytes_per_row & 1) || x0 < 0 || x1 < 0 ||
        y0 < 0 || y1 < 0 || y0 > 1023 || y1 > 1023 ||
        (UWORD)x0 >= bytes_per_row * 8 ||
        (UWORD)x1 >= bytes_per_row * 8)
        return;

    dx = x1 - x0;
    dy = y1 - y0;
    adx = absw(dx);
    ady = absw(dy);

    if (adx >= ady) {
        major = adx;
        minor = ady;
    } else {
        major = ady;
        minor = adx;
    }

    oct = line_octant(dx, dy, adx, ady);

    /*
     * HRM line-mode values are scaled by two relative to the
     * textbook Bresenham recurrence.
     */
    error = (WORD)((minor << 2) - (major << 1));
    amod = (WORD)((minor << 2) - (major << 2));
    bmod = (WORD)(minor << 2);

    dst = plane + ((ULONG)y0 * bytes_per_row)
                + (((ULONG)(UWORD)x0 >> 4) << 1);

    BlitWait();

    HW16(BLTADAT) = 0x8000;
    HW16(BLTBDAT) = bit_value ? 0xFFFF : 0x0000;
    HW16(BLTAFWM) = 0xFFFF;
    HW16(BLTALWM) = 0xFFFF;

    HW16(BLTAMOD) = (UWORD)amod;
    HW16(BLTBMOD) = (UWORD)bmod;
    HW16(BLTCMOD) = bytes_per_row;
    HW16(BLTDMOD) = bytes_per_row;

    /* In line mode BLTAPT holds the signed error accumulator. */
    HW16(BLTAPTH) = 0;
    HW16(BLTAPTL) = (UWORD)error;

    hw_set_ptr(BLTCPTH, BLTCPTL, dst);
    hw_set_ptr(BLTDPTH, BLTDPTL, dst);

    /*
     * USEA | USEC | USED = $0B00.
     * $CA writes the B texture bit at A's line position.
     * $4A XORs at the line position.
     */
    con0 = (UWORD)(((UWORD)x0 & 15) << 12);
    con0 |= 0x0B00;
    con0 |= (mode == BLIT_LINE_XOR) ? 0x004A : 0x00CA;

    con1 = (UWORD)(oct << 2);
    con1 |= 0x0001;              /* LINE */
    if (one_dot)
        con1 |= 0x0002;          /* SING / ONEDOT */
    if (error < 0)
        con1 |= 0x0040;          /* SIGN */

    HW16(BLTCON0) = con0;
    HW16(BLTCON1) = con1;

    /*
     * HRM: width=2 in line mode, height=major+1 pixels.
     * A zero 10-bit height represents 1024.
     */
    HW16(BLTSIZE) = (UWORD)(((major + 1) << 6) | 2);
}

void BlitLinePen(UBYTE **planes, UWORD depth, UWORD bytes_per_row,
                 WORD x0, WORD y0, WORD x1, WORD y1,
                 UWORD pen)
{
    UWORD p;

    for (p = 0; p < depth; ++p) {
        BlitLinePlane(planes[p], bytes_per_row,
                      x0, y0, x1, y1,
                      (UWORD)((pen >> p) & 1),
                      BLIT_LINE_NORMAL, 0);
    }

    BlitWait();
}

void BlitPolygonOutline(UBYTE **planes, UWORD depth,
                        UWORD bytes_per_row,
                        const WORD *xy, UWORD vertex_count,
                        UWORD pen)
{
    UWORD i;
    UWORD j;

    if (vertex_count < 2)
        return;

    j = vertex_count - 1;

    for (i = 0; i < vertex_count; ++i) {
        BlitLinePen(planes, depth, bytes_per_row,
                    xy[j * 2], xy[j * 2 + 1],
                    xy[i * 2], xy[i * 2 + 1],
                    pen);
        j = i;
    }
}

static BOOL valid_word_rect(UWORD bytes_per_row,
                            const BlitWordRect *rect)
{
    if (rect == 0 || bytes_per_row == 0 || bytes_per_row > 128 ||
        (bytes_per_row & 1))
        return FALSE;

    return rect->width_words != 0 && rect->width_words <= 64 &&
           (ULONG)rect->first_word + rect->width_words <=
               (bytes_per_row >> 1) &&
           rect->height != 0 &&
           (ULONG)rect->top + rect->height <= 1024;
}

void BlitFillLine(UBYTE *plane, UWORD bytes_per_row,
                  WORD x0, WORD y0, WORD x1, WORD y1, UWORD skip_top)
{
    WORD t;
    UBYTE *first;

    /* Validate before the optional CPU endpoint correction as well. */
    if (plane == 0 || ((ULONG)plane & 1) ||
        bytes_per_row == 0 || bytes_per_row > 128 ||
        (bytes_per_row & 1) || x0 < 0 || x1 < 0 ||
        y0 < 0 || y1 < 0 || y0 > 1023 || y1 > 1023 ||
        (UWORD)x0 >= bytes_per_row * 8 ||
        (UWORD)x1 >= bytes_per_row * 8)
        return;

    if (skip_top && y0 == y1)
        return;                 /* Horizontal edges are not crossings. */

    if (y0 > y1) {
        t = x0; x0 = x1; x1 = t;
        t = y0; y0 = y1; y1 = t;
    }

    /*
     * Always travel downwards, independent of polygon winding. XOR
     * coincident crossings. The caller chooses whether these form closed
     * regions or open boundaries extending a fill to the screen edge.
     * ONEDOT supplies the first visited pixel on each raster row.
     */
    BlitLinePlane(plane, bytes_per_row, x0, y0, x1, y1,
                   1, BLIT_LINE_XOR, 1);
    if (!skip_top)
        return;
    BlitWait();

    /*
     * Exclude the top row, include the bottom row: (y0, y1]. Undo
     * the first dot only AFTER DMA completes. This also works for
     * shallow edges: ONEDOT has suppressed all other top-row dots.
     * Use a byte so the bit numbering is independent of word access.
     */
    first = plane + (ULONG)y0 * bytes_per_row + ((UWORD)x0 >> 3);
    *first ^= (UBYTE)(0x80U >> ((UWORD)x0 & 7));
}

BOOL BlitPolygonMask(UBYTE *mask, UWORD bytes_per_row,
                     UWORD bitmap_height, const WORD *xy,
                     UWORD vertex_count, BlitWordRect *bounds)
{
    UWORD i;
    UWORD j;
    WORD x;
    WORD y;
    WORD min_x;
    WORD max_x;
    WORD min_y;
    WORD max_y;
    LONG twice_area;

    if (mask == 0 || ((ULONG)mask & 1) || xy == 0 || bounds == 0 ||
        vertex_count < 3 || vertex_count > 1024 ||
        bytes_per_row == 0 || bytes_per_row > 128 ||
        (bytes_per_row & 1) || bitmap_height == 0 || bitmap_height > 1024)
        return FALSE;

    min_x = max_x = xy[0];
    min_y = max_y = xy[1];
    for (i = 0; i < vertex_count; ++i) {
        x = xy[i * 2];
        y = xy[i * 2 + 1];
        /* Validate all vertices before changing either bitmap. */
        if (x < 0 || y < 0 || (UWORD)x >= bytes_per_row * 8 ||
            (UWORD)y >= bitmap_height)
            return FALSE;
        if (x < min_x) min_x = x;
        if (x > max_x) max_x = x;
        if (y < min_y) min_y = y;
        if (y > max_y) max_y = y;
    }

    bounds->first_word = (UWORD)min_x >> 4;
    bounds->width_words = ((UWORD)max_x >> 4) - bounds->first_word + 1;
    bounds->top = (UWORD)min_y;
    bounds->height = (UWORD)(max_y - min_y + 1);

    /* Bounded coordinates/count keep the signed area sum within LONG. */
    twice_area = 0;
    j = vertex_count - 1;
    for (i = 0; i < vertex_count; ++i) {
        twice_area += (LONG)xy[j * 2] * xy[i * 2 + 1]
                    - (LONG)xy[i * 2] * xy[j * 2 + 1];
        j = i;
    }

    /* Clear complete words, including padding consumed by area fill. */
    BlitFillRect(mask, bytes_per_row,
                 (WORD)(bounds->first_word << 4), min_y,
                 (WORD)(bounds->width_words << 4),
                 (WORD)bounds->height, 0);

    if (twice_area == 0) {
        BlitWait();
        return TRUE;
    }

    j = vertex_count - 1;
    for (i = 0; i < vertex_count; ++i) {
        BlitFillLine(mask, bytes_per_row,
                      xy[j * 2], xy[j * 2 + 1],
                      xy[i * 2], xy[i * 2 + 1], BLIT_FILL_SKIP_TOP);
        j = i;
    }

    BlitWait();
    return TRUE;
}

void BlitAreaFill(UBYTE *mask, UWORD bytes_per_row,
                  const BlitWordRect *bounds)
{
    ULONG offset;
    UWORD modulo;

    if (mask == 0 || !valid_word_rect(bytes_per_row, bounds))
        return;

    /* Descending pointers begin at the bottom-right WORD, not byte. */
    offset = ((ULONG)bounds->top + bounds->height - 1) * bytes_per_row
           + ((ULONG)bounds->first_word + bounds->width_words - 1) * 2;
    modulo = bytes_per_row - (bounds->width_words << 1);

    BlitWait();
    HW16(BLTCON0) = 0x09F0;      /* A -> D, both DMA channels enabled. */
    HW16(BLTCON1) = 0x000A;      /* DESC | inclusive fill; carry-in = 0. */
    HW16(BLTAFWM) = 0xFFFF;
    HW16(BLTALWM) = 0xFFFF;
    HW16(BLTAMOD) = modulo;      /* Hardware subtracts it in DESC mode. */
    HW16(BLTDMOD) = modulo;
    hw_set_ptr(BLTAPTH, BLTAPTL, mask + offset);
    hw_set_ptr(BLTDPTH, BLTDPTL, mask + offset);
    HW16(BLTSIZE) = (UWORD)((bounds->height << 6) |
                            (bounds->width_words & 63));
}

BOOL BlitFillRows(UBYTE *plane, UWORD bytes_per_row, UWORD bitmap_height,
                  UWORD first_row, UWORD row_count)
{
    BlitWordRect bounds;

    if (plane == 0 || ((ULONG)plane & 1) ||
        bitmap_height == 0 || bitmap_height > 1024 ||
        bytes_per_row == 0 || bytes_per_row > 128 ||
        (bytes_per_row & 1) || row_count == 0 ||
        (ULONG)first_row + row_count > bitmap_height)
        return FALSE;

    bounds.first_word = 0;
    bounds.top = first_row;
    bounds.width_words = bytes_per_row >> 1;
    bounds.height = row_count;
    BlitAreaFill(plane, bytes_per_row, &bounds);
    return TRUE;
}

void BlitMaskPen(UBYTE **planes, UWORD depth, UWORD bytes_per_row,
                 const UBYTE *mask, const BlitWordRect *bounds,
                 UWORD pen)
{
    UWORD p;
    UWORD modulo;
    ULONG offset;

    if (planes == 0 || mask == 0 || depth == 0 || depth > 8 ||
        !valid_word_rect(bytes_per_row, bounds))
        return;
    for (p = 0; p < depth; ++p) {
        if (planes[p] == 0 || planes[p] == mask)
            return;
    }

    offset = (ULONG)bounds->top * bytes_per_row
           + (ULONG)bounds->first_word * 2;
    modulo = bytes_per_row - (bounds->width_words << 1);

    for (p = 0; p < depth; ++p) {
        BlitWait();
        /* A = mask, B = constant pen bit, C = old destination. */
        HW16(BLTCON0) = 0x0BCA;
        HW16(BLTCON1) = 0;
        HW16(BLTBDAT) = (pen & (1U << p)) ? 0xFFFF : 0;
        HW16(BLTAFWM) = 0xFFFF;
        HW16(BLTALWM) = 0xFFFF;
        HW16(BLTAMOD) = modulo;
        HW16(BLTCMOD) = modulo;
        HW16(BLTDMOD) = modulo;
        hw_set_ptr(BLTAPTH, BLTAPTL, mask + offset);
        hw_set_ptr(BLTCPTH, BLTCPTL, planes[p] + offset);
        hw_set_ptr(BLTDPTH, BLTDPTL, planes[p] + offset);
        HW16(BLTSIZE) = (UWORD)((bounds->height << 6) |
                                (bounds->width_words & 63));
    }
    BlitWait();
}

static BOOL blit_mask_pen_at(UBYTE **planes, UWORD depth,
                   UWORD bytes_per_row, const UBYTE *mask,
                   UWORD mask_bytes_per_row,
                   const BlitWordRect *mask_bounds,
                   const BlitWordRect *destination_bounds, UWORD pen,
                   UWORD wait_final)
{
    UWORD p;
    UWORD mask_modulo;
    UWORD destination_modulo;
    ULONG mask_offset;
    ULONG destination_offset;

    if (planes == 0 || mask == 0 || depth == 0 || depth > 8 ||
        !valid_word_rect(mask_bytes_per_row,mask_bounds) ||
        !valid_word_rect(bytes_per_row,destination_bounds) ||
        mask_bounds->width_words != destination_bounds->width_words ||
        mask_bounds->height != destination_bounds->height)
        return FALSE;
    for (p = 0; p < depth; ++p)
        if (planes[p] == 0 || planes[p] == mask)
            return FALSE;

    mask_offset = (ULONG)mask_bounds->top * mask_bytes_per_row +
                  (ULONG)mask_bounds->first_word * 2;
    destination_offset = (ULONG)destination_bounds->top * bytes_per_row +
                         (ULONG)destination_bounds->first_word * 2;
    mask_modulo = mask_bytes_per_row - (mask_bounds->width_words << 1);
    destination_modulo = bytes_per_row -
                         (destination_bounds->width_words << 1);
    for (p = 0; p < depth; ++p) {
        BlitWait();
        HW16(BLTCON0) = 0x0BCA;
        HW16(BLTCON1) = 0;
        HW16(BLTBDAT) = (pen & (1U << p)) ? 0xFFFF : 0;
        HW16(BLTAFWM) = 0xFFFF;
        HW16(BLTALWM) = 0xFFFF;
        HW16(BLTAMOD) = mask_modulo;
        HW16(BLTCMOD) = destination_modulo;
        HW16(BLTDMOD) = destination_modulo;
        hw_set_ptr(BLTAPTH, BLTAPTL, mask + mask_offset);
        hw_set_ptr(BLTCPTH, BLTCPTL, planes[p] + destination_offset);
        hw_set_ptr(BLTDPTH, BLTDPTL, planes[p] + destination_offset);
        HW16(BLTSIZE) = (UWORD)((mask_bounds->height << 6) |
                                (mask_bounds->width_words & 63));
    }
    if (wait_final) BlitWait();
    return TRUE;
}

BOOL BlitMaskPenAt(UBYTE **planes, UWORD depth, UWORD bytes_per_row,
                   const UBYTE *mask, UWORD mask_bytes_per_row,
                   const BlitWordRect *mask_bounds,
                   const BlitWordRect *destination_bounds, UWORD pen)
{
    return blit_mask_pen_at(planes,depth,bytes_per_row,mask,
                            mask_bytes_per_row,mask_bounds,
                            destination_bounds,pen,1);
}

BOOL BlitMaskPenAtAsync(UBYTE **planes, UWORD depth, UWORD bytes_per_row,
                        const UBYTE *mask, UWORD mask_bytes_per_row,
                        const BlitWordRect *mask_bounds,
                        const BlitWordRect *destination_bounds, UWORD pen)
{
    return blit_mask_pen_at(planes,depth,bytes_per_row,mask,
                            mask_bytes_per_row,mask_bounds,
                            destination_bounds,pen,0);
}

BOOL BlitPolygonFill(UBYTE **planes, UWORD depth, UWORD bytes_per_row,
                     UWORD bitmap_height, UBYTE *mask,
                     const WORD *xy, UWORD vertex_count, UWORD pen)
{
    BlitWordRect bounds;
    UWORD p;

    if (planes == 0 || depth == 0 || depth > 8)
        return FALSE;
    for (p = 0; p < depth; ++p) {
        if (planes[p] == 0 || ((ULONG)planes[p] & 1) || planes[p] == mask)
            return FALSE;
    }

    if (!BlitPolygonMask(mask, bytes_per_row, bitmap_height,
                         xy, vertex_count, &bounds))
        return FALSE;
    BlitAreaFill(mask, bytes_per_row, &bounds);
    BlitMaskPen(planes, depth, bytes_per_row, mask, &bounds, pen);
    return TRUE;
}

/* The low two pen bits select a fully opaque green pair:
 * 1 = dark/medium, 2 = dark/light, 3 = medium/light.  A is the filled
 * polygon, B is the checker source and C/D is the old destination. */
static UWORD stipple_minterm(UWORD pen, UWORD plane)
{
    switch (pen & 3) {
    case 1: return plane ? 0x00CA : 0x003A;
    case 2: return plane ? 0x00CA : 0x00FA;
    default: return plane ? 0x00FA : 0x00CA;
    }
}

static void BlitMaskPenStipple(UBYTE **planes, UWORD depth,
                               UWORD bytes_per_row, const UBYTE *mask,
                               const UBYTE *stipple,
                               const BlitWordRect *bounds, UWORD pen)
{
    UWORD p;
    UWORD minterm;
    UWORD modulo;
    ULONG offset;

    if (planes == 0 || mask == 0 || stipple == 0 || depth == 0 ||
        depth > 8 || !valid_word_rect(bytes_per_row, bounds))
        return;
    for (p = 0; p < depth; ++p) {
        if (planes[p] == 0 || planes[p] == mask || planes[p] == stipple)
            return;
    }
    offset = (ULONG)bounds->top * bytes_per_row
           + (ULONG)bounds->first_word * 2;
    modulo = bytes_per_row - (bounds->width_words << 1);
    for (p = 0; p < depth; ++p) {
        BlitWait();
        minterm = stipple_minterm(pen, p);
        /* $FA is the solid base plane and does not need B DMA. */
        HW16(BLTCON0) = (UWORD)((minterm == 0x00FA ? 0x0B00 : 0x0F00) |
                                 minterm);
        HW16(BLTCON1) = 0;
        HW16(BLTAFWM) = 0xFFFF;
        HW16(BLTALWM) = 0xFFFF;
        HW16(BLTAMOD) = modulo;
        HW16(BLTBMOD) = modulo;
        HW16(BLTCMOD) = modulo;
        HW16(BLTDMOD) = modulo;
        hw_set_ptr(BLTAPTH, BLTAPTL, mask + offset);
        hw_set_ptr(BLTBPTH, BLTBPTL, stipple + offset);
        hw_set_ptr(BLTCPTH, BLTCPTL, planes[p] + offset);
        hw_set_ptr(BLTDPTH, BLTDPTL, planes[p] + offset);
        HW16(BLTSIZE) = (UWORD)((bounds->height << 6) |
                                (bounds->width_words & 63));
    }
    BlitWait();
}

static BOOL blit_mask_pen_stipple_at(UBYTE **planes, UWORD depth,
                          UWORD bytes_per_row, const UBYTE *mask,
                          UWORD mask_bytes_per_row, const UBYTE *stipple,
                          const BlitWordRect *mask_bounds,
                          const BlitWordRect *destination_bounds,
                          UWORD pen, UWORD wait_final)
{
    UWORD p;
    UWORD minterm;
    UWORD mask_modulo;
    UWORD destination_modulo;
    ULONG mask_offset;
    ULONG destination_offset;

    if (planes == 0 || mask == 0 || stipple == 0 || depth == 0 ||
        depth > 8 || !valid_word_rect(mask_bytes_per_row,mask_bounds) ||
        !valid_word_rect(bytes_per_row,destination_bounds) ||
        mask_bounds->width_words != destination_bounds->width_words ||
        mask_bounds->height != destination_bounds->height)
        return FALSE;
    for (p = 0; p < depth; ++p)
        if (planes[p] == 0 || planes[p] == mask || planes[p] == stipple)
            return FALSE;
    mask_offset = (ULONG)mask_bounds->top * mask_bytes_per_row +
                  (ULONG)mask_bounds->first_word * 2;
    destination_offset = (ULONG)destination_bounds->top * bytes_per_row +
                         (ULONG)destination_bounds->first_word * 2;
    mask_modulo = mask_bytes_per_row - (mask_bounds->width_words << 1);
    destination_modulo = bytes_per_row -
                         (destination_bounds->width_words << 1);
    for (p = 0; p < depth; ++p) {
        BlitWait();
        minterm = stipple_minterm(pen,p);
        HW16(BLTCON0) = (UWORD)((minterm == 0x00FA ? 0x0B00 : 0x0F00) |
                                 minterm);
        HW16(BLTCON1) = 0;
        HW16(BLTAFWM) = 0xFFFF;
        HW16(BLTALWM) = 0xFFFF;
        HW16(BLTAMOD) = mask_modulo;
        HW16(BLTBMOD) = destination_modulo;
        HW16(BLTCMOD) = destination_modulo;
        HW16(BLTDMOD) = destination_modulo;
        hw_set_ptr(BLTAPTH, BLTAPTL, mask + mask_offset);
        hw_set_ptr(BLTBPTH, BLTBPTL, stipple + destination_offset);
        hw_set_ptr(BLTCPTH, BLTCPTL, planes[p] + destination_offset);
        hw_set_ptr(BLTDPTH, BLTDPTL, planes[p] + destination_offset);
        HW16(BLTSIZE) = (UWORD)((mask_bounds->height << 6) |
                                (mask_bounds->width_words & 63));
    }
    if (wait_final) BlitWait();
    return TRUE;
}

BOOL BlitMaskPenStippleAt(UBYTE **planes, UWORD depth,
                          UWORD bytes_per_row, const UBYTE *mask,
                          UWORD mask_bytes_per_row, const UBYTE *stipple,
                          const BlitWordRect *mask_bounds,
                          const BlitWordRect *destination_bounds,
                          UWORD pen)
{
    return blit_mask_pen_stipple_at(planes,depth,bytes_per_row,mask,
                                    mask_bytes_per_row,stipple,mask_bounds,
                                    destination_bounds,pen,1);
}

BOOL BlitMaskPenStippleAtAsync(UBYTE **planes, UWORD depth,
                               UWORD bytes_per_row, const UBYTE *mask,
                               UWORD mask_bytes_per_row,
                               const UBYTE *stipple,
                               const BlitWordRect *mask_bounds,
                               const BlitWordRect *destination_bounds,
                               UWORD pen)
{
    return blit_mask_pen_stipple_at(planes,depth,bytes_per_row,mask,
                                    mask_bytes_per_row,stipple,mask_bounds,
                                    destination_bounds,pen,0);
}

BOOL BlitPolygonFillStipple(UBYTE **planes, UWORD depth,
                            UWORD bytes_per_row, UWORD bitmap_height,
                            UBYTE *mask, const UBYTE *stipple,
                            const WORD *xy, UWORD vertex_count, UWORD pen)
{
    BlitWordRect bounds;
    UWORD p;

    if (planes == 0 || mask == 0 || stipple == 0 || depth == 0 || depth > 8)
        return FALSE;
    for (p = 0; p < depth; ++p) {
        if (planes[p] == 0 || ((ULONG)planes[p] & 1) ||
            planes[p] == mask || planes[p] == stipple)
            return FALSE;
    }
    if (!BlitPolygonMask(mask, bytes_per_row, bitmap_height,
                         xy, vertex_count, &bounds))
        return FALSE;
    BlitAreaFill(mask, bytes_per_row, &bounds);
    BlitMaskPenStipple(planes, depth, bytes_per_row, mask, stipple,
                       &bounds, pen);
    return TRUE;
}
