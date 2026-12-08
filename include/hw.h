#ifndef AMIGADEV_HW_H
#define AMIGADEV_HW_H

#include <exec/types.h>

/* Custom chips */
#define CUSTOM_BASE 0xDFF000UL
#define HW16(off) (*(volatile UWORD *)(CUSTOM_BASE + (ULONG)(off)))

#define DMACONR   0x002
#define VPOSR     0x004
#define VHPOSR    0x006

#define BLTCON0   0x040
#define BLTCON1   0x042
#define BLTAFWM   0x044
#define BLTALWM   0x046
#define BLTCPTH   0x048
#define BLTCPTL   0x04A
#define BLTBPTH   0x04C
#define BLTBPTL   0x04E
#define BLTAPTH   0x050
#define BLTAPTL   0x052
#define BLTDPTH   0x054
#define BLTDPTL   0x056
#define BLTSIZE   0x058
#define BLTCMOD   0x060
#define BLTBMOD   0x062
#define BLTAMOD   0x064
#define BLTDMOD   0x066
#define BLTCDAT   0x070
#define BLTBDAT   0x072
#define BLTADAT   0x074

#define AUD0LCH   0x0A0
#define AUD0LCL   0x0A2
#define AUD0LEN   0x0A4
#define AUD0PER   0x0A6
#define AUD0VOL   0x0A8

#define COP1LCH   0x080
#define COP1LCL   0x082
#define COPJMP1   0x088

#define DIWSTRT   0x08E
#define DIWSTOP   0x090
#define DDFSTRT   0x092
#define DDFSTOP   0x094
#define DMACON    0x096
#define INTENA    0x09A
#define INTREQ    0x09C
#define INTENAR   0x01C
#define INTREQR   0x01E

#define BPL1PTH   0x0E0
#define BPL1PTL   0x0E2
#define BPLCON0   0x100
#define BPLCON1   0x102
#define BPLCON2   0x104
#define BPL1MOD   0x108
#define BPL2MOD   0x10A

#define COLOR00   0x180

/* AGA fetch control. This register is a no-op on OCS/ECS. */
#define FMODE     0x1FC

/* DMACON */
#define DMAF_SETCLR  0x8000
#define DMAF_BLTPRI  0x0400
#define DMAF_MASTER  0x0200
#define DMAF_BPL     0x0100
#define DMAF_COPPER  0x0080
#define DMAF_BLITTER 0x0040
#define DMAF_SPRITE  0x0020
#define DMAF_AUD3    0x0008
#define DMAF_AUD2    0x0004
#define DMAF_AUD1    0x0002
#define DMAF_AUD0    0x0001

#define DMAF_BLTDONE 0x4000

/* Custom interrupt control. */
#ifndef INTF_SETCLR
#define INTF_SETCLR 0x8000
#endif
#ifndef INTF_INTEN
#define INTF_INTEN  0x4000
#endif
#ifndef INTF_BLIT
#define INTF_BLIT   0x0040
#endif

/* CIA-A PRA */
#define CIAAPRA (*(volatile UBYTE *)0xBFE001UL)
#define CIAF_LMB 0x40

static void hw_set_ptr(UWORD hi_off, UWORD lo_off, const void *p)
{
    ULONG a;

    a = (ULONG)p;
    HW16(hi_off) = (UWORD)(a >> 16);
    HW16(lo_off) = (UWORD)a;
}

#endif
