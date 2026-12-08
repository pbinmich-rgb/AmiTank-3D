#ifndef TANK_FLOOR_H
#define TANK_FLOOR_H
#include "tank_game.h"
#define TANK_VIEW_LEFT 32
/* Keep the 256x144 renderer intact, but place its final row immediately
 * above the fixed dashboard Copper hand-off at source row 170.  Rows 0..25
 * are now reserved for later static/status UI rather than 3D rendering. */
#define TANK_VIEW_TOP 26
#define TANK_VIEW_WIDTH 256
#define TANK_VIEW_HEIGHT 144
#define TANK_VIEW_RIGHT (TANK_VIEW_LEFT+TANK_VIEW_WIDTH)
#define TANK_VIEW_BOTTOM (TANK_VIEW_TOP+TANK_VIEW_HEIGHT)
#define TANK_HORIZON (TANK_VIEW_TOP+58)
#define TANK_FOCAL 128
#define TANK_FLOOR_TOP (TANK_HORIZON+6)
#define TANK_FLOOR_BOTTOM TANK_VIEW_BOTTOM
#define TANK_FLOOR_LAST (TANK_FLOOR_BOTTOM-1)
#define TANK_FLOOR_ROWS (TANK_FLOOR_BOTTOM-TANK_FLOOR_TOP)
#define TANK_GRID_HALF_LINES 3
#define TANK_GRID_LINES (2*(2*TANK_GRID_HALF_LINES+1))
typedef struct TankGridLine {
    WORD x0, y0, x1, y1;
} TankGridLine;
typedef struct TankGrid {
    UWORD count;
    TankGridLine line[TANK_GRID_LINES];
} TankGrid;
/* Exact signed 32/16 divide for the bounded floor intersections.  Values
 * whose quotient cannot affect the viewport are returned saturated. */
extern WORD __asm TankFloorDiv32By16(register __d0 LONG numerator,
                                     register __d1 WORD divisor);
/* CPU-only world-projected checkerboard preparation for the core viewport. */
void TankFloorPrepare(TankGrid *grid, const TankGame *g);
/* Filled mode uses exact right-edge checker seeds. */
void TankFloorPrepareFill(TankGrid *grid, const TankGame *g);
/* CPU-only right-edge fill seeds. */
void TankFloorSeeds(UBYTE *seeds, const TankGame *g);
#endif


