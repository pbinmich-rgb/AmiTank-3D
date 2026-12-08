#include "hw.h"
#include "tank_keys.h"

#define KEY_SDR (*(volatile UBYTE *)0xBFEC01UL)
#define KEY_ICR (*(volatile UBYTE *)0xBFED01UL)
#define KEY_CRA (*(volatile UBYTE *)0xBFEE01UL)

UWORD TankKeyDecode(UWORD held, UBYTE serial)
{
    UWORD code, bit;
    code = (UBYTE)~serial;
    code = ((code >> 1) | (code << 7)) & 255;
    /* Overflow, lost sync or power-up stream: discard stale held keys. */
    if (code == 0xf9 || code == 0xfa || code == 0xfd) return 0;
    bit = 0;
    switch (code & 127) {
        case 0x4c: bit = TANK_UP; break;
        case 0x4d: bit = TANK_DOWN; break;
        case 0x4f: bit = TANK_LEFT; break;
        case 0x4e: bit = TANK_RIGHT; break;
        case 0x40: bit = TANK_FIRE; break;
        case 0x45: bit = TANK_QUIT; break;
        case 0x42: bit = TANK_FLOOR_TOGGLE; break; /* Tab */
        case 0x23: bit = TANK_FLOOR_DOTS_TOGGLE; break; /* F */
        case 0x35: bit = TANK_BUILDINGS_TOGGLE; break; /* B */
        case 0x19: bit = TANK_PERFORMANCE_TOGGLE; break; /* P */
        case 0x14: bit = TANK_TIMING_TOGGLE; break; /* T */
    }
    if (code & 128) return held & ~bit;
    return held | bit;
}

static void handshake(void)
{
    UWORD n, row;
    UBYTE cra;
    cra = KEY_CRA;
    KEY_CRA = cra | 0x40;
    /* Three raster transitions guarantee at least two full PAL lines
     * (128 us), exceeding the required 85 us keyboard handshake. */
    row = HW16(VHPOSR) & 0xff00;
    for (n = 0; n < 3; ++n) {
        while ((HW16(VHPOSR) & 0xff00) == row) { }
        row = HW16(VHPOSR) & 0xff00;
    }
    KEY_CRA = cra & 0xbf;
}

void TankKeysOpen(TankKeys *keys)
{
    keys->held = 0;
    keys->old_cra = KEY_CRA;
    /* The blitter queue permits level-three CPU interrupts. Keep the OS
     * level-two keyboard server from consuming serial bytes before polling. */
    KEY_ICR = 0x08;
    (void)KEY_ICR;
    KEY_CRA = keys->old_cra & 0xbf;
}

UWORD TankKeysPoll(TankKeys *keys)
{
    UBYTE serial;
    /* ICR reads acknowledge flags. Do not call while OS IRQs run. */
    if (KEY_ICR & 8) {
        serial = KEY_SDR;
        handshake();
        keys->held = TankKeyDecode(keys->held,serial);
    }
    return keys->held;
}

void TankKeysClose(TankKeys *keys)
{
    TankKeysPoll(keys);
    KEY_CRA = keys->old_cra;
    KEY_ICR = 0x88;
}
