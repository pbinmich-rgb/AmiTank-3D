#include "tank_floor.h"

/* A*x+B*y+C=0, coordinates relative to the horizon. This intersection
 * is specific to the ground grid, not general polygon clipping. */
/* Coefficients are divided by eight before reaching this routine.  That
 * leaves A and B safely within a signed word while preserving the equation
 * exactly, so each visible intersection can use the 68000's DIVS.W. */
static LONG floor_div_trunc(LONG numerator, WORD divisor)
{
    return (LONG)TankFloorDiv32By16(numerator,divisor);
}

static void grid_line(TankGrid *grid, WORD a, WORD b, LONG c)
{
    LONG x, y, d, farthest;
    WORD px[4], py[4];
    UWORD n, i, end;
    TankGridLine *line;
    n = 0;
    if (b) {
        y = floor_div_trunc(-(c-(LONG)a*(TANK_VIEW_WIDTH/2)),b);
        if (y >= 6 && y <= TANK_FLOOR_LAST-TANK_HORIZON) { px[n] = 0; py[n++] = (WORD)y+TANK_HORIZON; }
        y = floor_div_trunc(-(c+(LONG)a*(TANK_VIEW_WIDTH/2-1)),b);
        if (y >= 6 && y <= TANK_FLOOR_LAST-TANK_HORIZON) { px[n] = TANK_VIEW_WIDTH-1; py[n++] = (WORD)y+TANK_HORIZON; }
    }
    if (a) {
        x = floor_div_trunc(-(c+(LONG)b*6),a);
        if (x >= -(TANK_VIEW_WIDTH/2) && x <= TANK_VIEW_WIDTH/2-1) { px[n] = (WORD)x+TANK_VIEW_WIDTH/2; py[n++] = TANK_FLOOR_TOP; }
        x = floor_div_trunc(-(c+(LONG)b*(TANK_FLOOR_LAST-TANK_HORIZON)),a);
        if (x >= -(TANK_VIEW_WIDTH/2) && x <= TANK_VIEW_WIDTH/2-1) { px[n] = (WORD)x+TANK_VIEW_WIDTH/2; py[n++] = TANK_FLOOR_LAST; }
    }
    if (n < 2 || grid->count >= TANK_GRID_LINES) return;
    /* Rounded corner intersections can repeat. Select the farthest one. */
    end = 0; farthest = 0;
    for (i = 1; i < n; ++i) {
        x = px[i]-px[0]; y = py[i]-py[0];
        d = x*x+y*y;
        if (d > farthest) { farthest = d; end = i; }
    }
    if (!farthest) return;
    line = &grid->line[grid->count++];
    line->x0 = (WORD)(px[0]+TANK_VIEW_LEFT); line->y0 = py[0];
    line->x1 = (WORD)(px[end]+TANK_VIEW_LEFT); line->y1 = py[end];
}

static WORD grid_origin(WORD n)
{
    if (n < 0) return (WORD)(-1-((-1-(LONG)n)/128))*128;
    return (n/128)*128;
}

void TankFloorPrepare(TankGrid *grid, const TankGame *g)
{
    WORD px, pz, gx, gz, sn, cs, i;
    px = (WORD)(g->x/16); pz = (WORD)(g->z/16);
    gx = grid_origin(px); gz = grid_origin(pz);
    sn = M3DSin(g->angle)/64; cs = M3DCos(g->angle)/64;
    grid->count = 0;
    /* Seven lines per world axis, 128-unit spacing; fourteen line blits.
     * Q8 coefficients avoid overflow and per-pixel floor work. */
    for (i = -TANK_GRID_HALF_LINES; i <= TANK_GRID_HALF_LINES; ++i) {
        grid_line(grid,(WORD)(3*cs),
                  (WORD)(-((LONG)gx+i*128-px)*32),
                  3L*sn*TANK_FOCAL);
        grid_line(grid,(WORD)(-3*sn),
                  (WORD)(-((LONG)gz+i*128-pz)*32),
                  3L*cs*TANK_FOCAL);
    }
}

static LONG floor_div_long(LONG n, LONG d)
{
    if (n < 0) return -1-((-1-n)/d);
    return n/d;
}

/* Floor division is needed only for the clipped row interval.  DIVS.W
 * truncates toward zero, so restore mathematical floor with one remainder
 * check; it is still far cheaper than SAS/C's general long divide. */
static LONG floor_div_word(LONG n, WORD d)
{
    LONG quotient;

    quotient=floor_div_trunc(n,d);
    if (n < 0 && n != quotient*(LONG)d)
        --quotient;
    return quotient;
}

static void fill_line(TankGrid *grid, WORD a, WORD b, LONG c)
{
    LONG lo, hi, temp, first, last, x0, x1;
    WORD d;
    TankGridLine *line;
    /* Horizontal world-grid boundaries have no within-row crossings. */
    if (!a) return;
    first = TANK_FLOOR_TOP-TANK_HORIZON; last = TANK_FLOOR_LAST-TANK_HORIZON;
    if (b) {
        /* Clip continuous x to [0,319.5], then ceil the first raster row
         * and floor the last. Rounded screen-edge y endpoints cannot be
         * reused here: a spurious crossing would invert the entire row. */
        lo = TANK_VIEW_WIDTH*a-2*c; hi =
             -(TANK_VIEW_WIDTH-1)*a-2*c; d = 2*b;
        if (d < 0) { lo = -lo; hi = -hi; d = -d; }
        if (lo > hi) { temp = lo; lo = hi; hi = temp; }
        lo = -floor_div_word(-lo,d); hi = floor_div_word(hi,d);
        if (lo > first) first = lo;
        if (hi < last) last = hi;
        if (first > last) return;
    } else {
        /* Vertical line: reject continuous positions outside the strip. */
        lo = -2*c; d = a;
        if (d < 0) { lo = -lo; d = -d; }
        if (lo < -TANK_VIEW_WIDTH*d ||
            lo > (TANK_VIEW_WIDTH-1)*d) return;
    }
    x0 = floor_div_trunc(-(c+(LONG)b*first),a)+TANK_VIEW_WIDTH/2;
    x1 = floor_div_trunc(-(c+(LONG)b*last),a)+TANK_VIEW_WIDTH/2;
    /* Reserve the rightmost bit solely for the initial fill state. A
     * crossing in the last pixel is moved left, never erased by its seed. */
    if (x0 < 0) x0 = 0;
    if (x1 < 0) x1 = 0;
    if (x0 > TANK_VIEW_WIDTH-2) x0 = TANK_VIEW_WIDTH-2;
    if (x1 > TANK_VIEW_WIDTH-2) x1 = TANK_VIEW_WIDTH-2;
    if (grid->count >= TANK_GRID_LINES) return;
    line = &grid->line[grid->count++];
    line->x0 = (WORD)(x0+TANK_VIEW_LEFT); line->y0 = (WORD)first+TANK_HORIZON;
    line->x1 = (WORD)(x1+TANK_VIEW_LEFT); line->y1 = (WORD)last+TANK_HORIZON;
}

void TankFloorPrepareFill(TankGrid *grid, const TankGame *g)
{
    WORD px, pz, gx, gz, sn, cs, i;
    px = (WORD)(g->x/16); pz = (WORD)(g->z/16);
    gx = grid_origin(px); gz = grid_origin(pz);
    sn = M3DSin(g->angle)/64; cs = M3DCos(g->angle)/64;
    grid->count = 0;
    for (i = -TANK_GRID_HALF_LINES; i <= TANK_GRID_HALF_LINES; ++i) {
        fill_line(grid,(WORD)(3*cs),
                  (WORD)(-((LONG)gx+i*128-px)*32),
                  3L*sn*TANK_FOCAL);
        fill_line(grid,(WORD)(-3*sn),
                  (WORD)(-((LONG)gz+i*128-pz)*32),
                  3L*cs*TANK_FOCAL);
    }
}

void TankFloorSeeds(UBYTE *seeds, const TankGame *g)
{
    LONG denominator, nx, nz, qx, qz, rx, rz, step_x, step_z;
    WORD sn, cs;
    UWORD i;
    sn = M3DSin(g->angle)/64; cs = M3DCos(g->angle)/64;
    step_x = (g->x/16)*512; step_z = (g->z/16)*512;
    denominator = 65536L*(TANK_FLOOR_TOP-TANK_HORIZON);
    nx = step_x*(TANK_FLOOR_TOP-TANK_HORIZON)+
         24L*((LONG)sn*TANK_FOCAL*2+(LONG)cs*(TANK_VIEW_WIDTH-1));
    nz = step_z*(TANK_FLOOR_TOP-TANK_HORIZON)+
         24L*((LONG)cs*TANK_FOCAL*2-(LONG)sn*(TANK_VIEW_WIDTH-1));
    /* At an exact boundary choose the side infinitesimally to the right. */
    if (cs < 0) --nx;
    if (sn > 0) --nz;
    qx = floor_div_long(nx,denominator); qz = floor_div_long(nz,denominator);
    rx = nx-qx*denominator; rz = nz-qz*denominator;
    /* The denominator grows by one raster row. Track the quotient and
     * remainder incrementally instead of dividing at every row/pixel. */
    for (i = 0; i < TANK_FLOOR_ROWS; ++i) {
        seeds[i] = (UBYTE)((qx+qz) & 1);
        rx += step_x-qx*65536L; rz += step_z-qz*65536L;
        denominator += 65536L;
        while (rx < 0) { --qx; rx += denominator; }
        while (rx >= denominator) { ++qx; rx -= denominator; }
        while (rz < 0) { --qz; rz += denominator; }
        while (rz >= denominator) { ++qz; rz -= denominator; }
    }
}



