#ifndef TANK_KEYS_H
#define TANK_KEYS_H
#include "tank_game.h"
#define TANK_QUIT 32
#define TANK_FLOOR_TOGGLE 64
#define TANK_PERFORMANCE_TOGGLE 128
#define TANK_TIMING_TOGGLE 256
#define TANK_FLOOR_DOTS_TOGGLE 512
#define TANK_BUILDINGS_TOGGLE 1024
typedef struct TankKeys {
    UWORD held;
    UBYTE old_cra;
} TankKeys;
/* Pure decoder of a CIA serial byte, usable in CPU tests. */
UWORD TankKeyDecode(UWORD held, UBYTE serial);
/* Open/poll/close only during the display's interrupt-disabled takeover. */
void TankKeysOpen(TankKeys *keys);
UWORD TankKeysPoll(TankKeys *keys);
void TankKeysClose(TankKeys *keys);
#endif
