        SECTION tankfast,CODE

; SAS/C 68000 assembler smoke test.  It is not linked by the normal tank
; target; tank-fastasm proves source-to-object assembly independently.
        XDEF    _TankFastAsmProbe

_TankFastAsmProbe:
        MOVEQ   #1,D0
        RTS

        END
