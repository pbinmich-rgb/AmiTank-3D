        SECTION tankblitirq,CODE

        XDEF    _TankBlitInterrupt

; Exec interrupt-server entry: A1 = TankBlitQueue *.  The first fields are
; next(0), completed(4), remaining(8), active(10).
; TankBlitJob is 44 bytes; post_address=16, registers=20..42.
_TankBlitInterrupt:
; This handler changes only D0/D1/A0/A2. D0 is its Exec return value, so
; preserving D1/A0/A2 alone avoids four unnecessary register save/restore
; pairs for every queued blit.
        MOVEM.L D1/A0/A2,-(SP)
        MOVE.W  $DFF01E,D0
        ANDI.W  #$0040,D0
        BEQ     _TankBlitNotOurs
        MOVE.W  #$0040,$DFF09C

; Apply the completed line's optional top-pixel XOR before another blit can
; touch the atlas. Area-fill jobs have a null post_address.
        MOVEA.L 4(A1),A2
        MOVE.L  A2,D0
        BEQ     _TankBlitNoPost
        MOVEA.L 16(A2),A0
        MOVE.L  A0,D0
        BEQ     _TankBlitNoPost
        MOVE.W  42(A2),D1
        BTST    #15,D1
        BEQ     _TankBlitPostNotOr
        OR.B    D1,(A0)
        BRA     _TankBlitNoPost
_TankBlitPostNotOr:
        BTST    #14,D1
        BEQ     _TankBlitPostXor
        NOT.B   D1
        AND.B   D1,(A0)
        BRA     _TankBlitNoPost
_TankBlitPostXor:
        EOR.B   D1,(A0)
_TankBlitNoPost:
        TST.W   8(A1)
        BEQ     _TankBlitFinished

        MOVEA.L (A1),A2
        MOVE.L  A2,4(A1)
        LEA     44(A2),A0
        MOVE.L  A0,(A1)
        SUBQ.W  #1,8(A1)

; Pointer pairs are adjacent custom registers and accept a high-word-first
; long write on the 68000.
        MOVE.L  0(A2),$DFF050
        MOVE.L  4(A2),$DFF04C
        MOVE.L  8(A2),$DFF048
        MOVE.L  12(A2),$DFF054
        MOVE.W  20(A2),$DFF040
        MOVE.W  22(A2),$DFF042
        MOVE.W  24(A2),$DFF044
        MOVE.W  26(A2),$DFF046
        MOVE.W  28(A2),$DFF064
        MOVE.W  30(A2),$DFF062
        MOVE.W  32(A2),$DFF060
        MOVE.W  34(A2),$DFF066
        MOVE.W  36(A2),$DFF074
        MOVE.W  38(A2),$DFF072
        MOVE.W  40(A2),$DFF058
        MOVEQ   #1,D0
        BRA     _TankBlitReturn

_TankBlitFinished:
        MOVE.W  #$0040,$DFF09A
        CLR.L   4(A1)
        CLR.W   10(A1)
        MOVEQ   #1,D0
        BRA     _TankBlitReturn

_TankBlitNotOurs:
        MOVEQ   #0,D0
_TankBlitReturn:
        MOVEM.L (SP)+,D1/A0/A2
        RTS

        END
