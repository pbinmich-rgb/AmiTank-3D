        SECTION tankfloor,CODE

; D0 = signed 32-bit numerator, D1 = signed 16-bit divisor.
; Return D0.W = signed quotient.  The floor renderer only needs values in
; the small viewport range; quotients beyond signed-word range are saturated
; before DIVS so the 68000 overflow case can never occur.
        XDEF    _TankFloorDiv32By16

_TankFloorDiv32By16:
        MOVEM.L D2-D3,-(SP)
        TST.W   D1
        BNE     _TankFloorDivNonZero
        CLR.W   D0
        BRA     _TankFloorDivDone

_TankFloorDivNonZero:
; Compare abs(numerator) / 32768 against abs(divisor).  Equality already
; cannot fit a signed 16-bit quotient, so saturate before the DIVS.W.
        MOVE.L  D0,D2
        BPL     _TankFloorDivNumeratorPositive
        NEG.L   D2
_TankFloorDivNumeratorPositive:
        MOVE.W  D1,D3
        EXT.L   D3
        BPL     _TankFloorDivDivisorPositive
        NEG.L   D3
_TankFloorDivDivisorPositive:
        ASR.L   #8,D2
        ASR.L   #7,D2
        CMP.L   D3,D2
        BLT     _TankFloorDivDo

; Saturated sign is the sign of numerator / divisor.
        TST.L   D0
        BPL     _TankFloorDivNumeratorNonNegative
        TST.W   D1
        BMI     _TankFloorDivPositive
        MOVE.W  #$8000,D0
        BRA     _TankFloorDivDone
_TankFloorDivNumeratorNonNegative:
        TST.W   D1
        BMI     _TankFloorDivNegative
_TankFloorDivPositive:
        MOVE.W  #$7FFF,D0
        BRA     _TankFloorDivDone
_TankFloorDivNegative:
        MOVE.W  #$8000,D0
        BRA     _TankFloorDivDone

_TankFloorDivDo:
        DIVS.W  D1,D0
_TankFloorDivDone:
        MOVEM.L (SP)+,D2-D3
        RTS

        END
