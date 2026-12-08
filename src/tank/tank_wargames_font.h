#ifndef TANK_WARGAMES_FONT_H
#define TANK_WARGAMES_FONT_H

#include <exec/types.h>

#define TANK_WARGAMES_HEIGHT 11

UWORD TankWargamesWidth(const char *text);
void TankWargamesClear(UBYTE **planes, UWORD depth, WORD x, WORD y,
                        UWORD width, UWORD height);
void TankWargamesDraw(UBYTE **planes, UWORD depth, WORD x, WORD y,
                       const char *text, UWORD pen);

#endif
