#ifndef TANK_SOUND_H
#define TANK_SOUND_H

#include <exec/types.h>
#include "tank_game.h"

typedef struct TankSound {
    UBYTE *fire_data;
    UBYTE *future_fire_data;
    UBYTE *hit_data;
    UBYTE *explosion_data;
    UBYTE *engine_data;
    UBYTE *pickup_spawn_data;
    UBYTE *pickup_collect_data;
    UWORD fire_time;
    UWORD hit_time;
    UWORD explosion_time;
    UWORD pickup_spawn_time;
    UWORD pickup_collect_time;
    UWORD engine_running;
    /* Channels 0/1 are a temporary left/right engine pair for the nearest
       audible enemy.  Their state is refreshed only at the AI's 5 Hz rate. */
    UWORD enemy_engine_running;
    UWORD enemy_engine_refresh;
    UWORD enemy_engine_left;
    UWORD enemy_engine_right;
    UWORD enemy_engine_period;
    UBYTE enemy_engine_selected;
} TankSound;

BOOL TankSoundOpen(TankSound *sound);
void TankSoundUpdate(TankSound *sound, const TankGame *game, UWORD events,
                     UWORD elapsed_milliseconds);
void TankSoundClose(TankSound *sound);

#endif
