        SECTION tankfast,CODE

; D0=cos, D1=sin, D2=local x, D3=local z, A0=&camera x, A1=&camera z.
; Produces the two Q14 yaw products in one SAS/C register call.
        XDEF    _TankFastAsmYawPair
        XDEF    _TankFastAsmYawVertex
        XDEF    _TankFastAsmYawProjectVertex
        XDEF    _TankFastAsmProjectVertex
        XDEF    _TankFastAsmProjectMesh

_TankFastAsmYawPair:
        MOVEM.L D4-D5,-(SP)
        MOVE.W  D0,D4
        MOVE.W  D1,D5
        MULS    D2,D0
        MULS    D3,D1
        ADD.L   D1,D0
        MOVE.L  D0,(A0)
        MOVE.W  D4,D0
        MOVE.W  D5,D1
        MULS    D3,D0
        MULS    D2,D1
        SUB.L   D1,D0
        MOVE.L  D0,(A1)
        MOVEM.L (SP)+,D4-D5
        RTS

; D0=cos, D1=sin, A0=local Vec3D, A1=translation Vec3D,
; A2=destination camera Vec3D.  The local and translation layouts are
; x/y/z WORDs at offsets 0/2/4.  Keep reciprocal projection in C so its
; near-plane and long-distance fallback remain identical.
_TankFastAsmYawVertex:
        MOVEM.L D2-D5,-(SP)
        MOVE.W  D0,D4
        MOVE.W  D1,D5
        MOVE.W  (A0),D2
        MOVE.W  4(A0),D3

; camera x = round((local x*cos + local z*sin) / 16384) + translation x
        MULS    D2,D0
        MULS    D3,D1
        ADD.L   D1,D0
        BSR     _TankFastAsmShiftQ14
        ADD.W   (A1),D0
        MOVE.W  D0,(A2)

; camera y has no yaw component.
        MOVE.W  2(A0),D0
        ADD.W   2(A1),D0
        MOVE.W  D0,2(A2)

; camera z = round((local z*cos - local x*sin) / 16384) + translation z
        MOVE.W  D4,D0
        MULS    D3,D0
        MOVE.W  D5,D1
        MULS    D2,D1
        SUB.L   D1,D0
        BSR     _TankFastAsmShiftQ14
        ADD.W   4(A1),D0
        MOVE.W  D0,4(A2)
        MOVEM.L (SP)+,D2-D5
        RTS

; C's signed Q14 rounding: values are rounded away from zero at half.
; A 68000 only accepts immediate shift counts through eight, hence 8 + 6.
_TankFastAsmShiftQ14:
        TST.L   D0
        BPL     _TankFastAsmShiftPositive
        NEG.L   D0
        ADD.L   #8192,D0
        ASR.L   #8,D0
        ASR.L   #6,D0
        NEG.L   D0
        RTS
_TankFastAsmShiftPositive:
        ADD.L   #8192,D0
        ASR.L   #8,D0
        ASR.L   #6,D0
        RTS

; D0=cos, D1=sin, A0=local Vec3D, A1=TankAsmProject, A2=camera Vec3D.
; TankAsmProject: translation/view/screen/Q12-scale-table at 0/4/8/12.
; Returns D0=1 projected, D0=0 outside viewport, D0=2 C fallback required.
_TankFastAsmYawProjectVertex:
        MOVEM.L D2-D5/A3,-(SP)
        MOVEA.L (A1),A3
        MOVE.W  D0,D4
        MOVE.W  D1,D5
        MOVE.W  (A0),D2
        MOVE.W  4(A0),D3
        MULS    D2,D0
        MULS    D3,D1
        ADD.L   D1,D0
        BSR     _TankFastAsmShiftQ14
        ADD.W   (A3),D0
        MOVE.W  D0,(A2)
        MOVE.W  2(A0),D0
        ADD.W   2(A3),D0
        MOVE.W  D0,2(A2)
        MOVE.W  D4,D0
        MULS    D3,D0
        MOVE.W  D5,D1
        MULS    D2,D1
        SUB.L   D1,D0
        BSR     _TankFastAsmShiftQ14
        ADD.W   4(A3),D0
        MOVE.W  D0,4(A2)

        CMP.W   #24,D0
        BLT     _TankFastAsmProjectFallback
        CMP.W   #1100,D0
        BGT     _TankFastAsmProjectFallback
        ADD.W   D0,D0
        MOVEA.L 12(A1),A3
        MOVE.W  0(A3,D0.W),D4
        MOVE.W  (A2),D0
        MULS    D4,D0
        BSR     _TankFastAsmShiftQ12
        MOVEA.L 4(A1),A3
        ADD.W   4(A3),D0
        BLT     _TankFastAsmProjectOutside
        CMP.W   (A3),D0
        BGE     _TankFastAsmProjectOutside
        MOVEA.L 8(A1),A0
        MOVE.W  D0,(A0)
        MOVE.W  2(A2),D0
        MULS    D4,D0
        BSR     _TankFastAsmShiftQ12
        MOVE.W  6(A3),D1
        SUB.W   D0,D1
        BLT     _TankFastAsmProjectOutside
        CMP.W   2(A3),D1
        BGE     _TankFastAsmProjectOutside
        MOVE.W  D1,2(A0)
        MOVEQ   #1,D0
        BRA     _TankFastAsmProjectDone
_TankFastAsmProjectOutside:
        MOVEQ   #0,D0
        BRA     _TankFastAsmProjectDone
_TankFastAsmProjectFallback:
        MOVEQ   #2,D0
_TankFastAsmProjectDone:
        MOVEM.L (SP)+,D2-D5/A3
        RTS

; D0/D1 unused, A0=pre-yawed local Vec3D, A1=TankAsmProject, A2=camera.
; This is the cached-geometry fast path: only camera translation and the
; reciprocal-table projection remain, so it avoids four MULS per vertex.
_TankFastAsmProjectVertex:
        MOVEM.L D2-D5/A3,-(SP)
        MOVEA.L (A1),A3
        MOVE.W  (A0),D0
        ADD.W   (A3),D0
        MOVE.W  D0,(A2)
        MOVE.W  2(A0),D0
        ADD.W   2(A3),D0
        MOVE.W  D0,2(A2)
        MOVE.W  4(A0),D0
        ADD.W   4(A3),D0
        MOVE.W  D0,4(A2)

        CMP.W   #24,D0
        BLT     _TankFastAsmCachedFallback
        CMP.W   #1100,D0
        BGT     _TankFastAsmCachedFallback
        ADD.W   D0,D0
        MOVEA.L 12(A1),A3
        MOVE.W  0(A3,D0.W),D4
        MOVE.W  (A2),D0
        MULS    D4,D0
        BSR     _TankFastAsmShiftQ12
        MOVEA.L 4(A1),A3
        ADD.W   4(A3),D0
        BLT     _TankFastAsmCachedOutside
        CMP.W   (A3),D0
        BGE     _TankFastAsmCachedOutside
        MOVEA.L 8(A1),A0
        MOVE.W  D0,(A0)
        MOVE.W  2(A2),D0
        MULS    D4,D0
        BSR     _TankFastAsmShiftQ12
        MOVE.W  6(A3),D1
        SUB.W   D0,D1
        BLT     _TankFastAsmCachedOutside
        CMP.W   2(A3),D1
        BGE     _TankFastAsmCachedOutside
        MOVE.W  D1,2(A0)
        MOVEQ   #1,D0
        BRA     _TankFastAsmCachedDone
_TankFastAsmCachedOutside:
        MOVEQ   #0,D0
        BRA     _TankFastAsmCachedDone
_TankFastAsmCachedFallback:
        MOVEQ   #2,D0
_TankFastAsmCachedDone:
        MOVEM.L (SP)+,D2-D5/A3
        RTS

; A0=TankAsmMeshProject.  Descriptor offsets: local=0, project=4,
; camera=8, screen=12, projected=16, count=20.  The project descriptor
; supplies translation=0, view=4 and Q12 scale table=12.  This is the
; cached-yaw bulk path: one C/assembly transition and one register save for
; a whole mesh.  Per-vertex status is 0=outside, 1=projected, 2=C fallback.
_TankFastAsmProjectMesh:
        MOVEM.L D2-D7/A1-A6,-(SP)
        MOVE.W  20(A0),D6
        BNE     _TankFastAsmMeshStart
        BRA     _TankFastAsmMeshDone
_TankFastAsmMeshStart:
        MOVEA.L (A0),A1
        MOVEA.L 4(A0),A2
        MOVEA.L 8(A0),A3
        MOVEA.L 12(A0),A4
        MOVEA.L 16(A0),A5

; Keep the three translation words in data registers and retain the view and
; scale pointers in address registers throughout the vertex loop.
        MOVEA.L (A2),A0
        MOVE.W  (A0),D4
        MOVE.W  2(A0),D5
        MOVE.W  4(A0),D7
        MOVEA.L 4(A2),A6
        MOVEA.L 12(A2),A0
        SUBQ.W  #1,D6

_TankFastAsmMeshLoop:
; Copy the cached yaw vertex into camera space with post-increment pointers.
        MOVE.W  (A1)+,D0
        ADD.W   D4,D0
        MOVE.W  D0,(A3)+
        MOVE.W  (A1)+,D0
        ADD.W   D5,D0
        MOVE.W  D0,(A3)+
        MOVE.W  (A1)+,D0
        ADD.W   D7,D0
        MOVE.W  D0,(A3)+

; The cached assembly scale is valid only for the normal near/far range.
        CMP.W   #24,D0
        BLT     _TankFastAsmMeshFallback
        CMP.W   #1100,D0
        BGT     _TankFastAsmMeshFallback
        ADD.W   D0,D0
        MOVE.W  0(A0,D0.W),D2

; Project camera X.  Inline signed Q12 rounding to avoid a BSR/RTS pair.
        MOVE.W  -6(A3),D0
        MULS    D2,D0
        TST.L   D0
        BPL     _TankFastAsmMeshXPositive
        NEG.L   D0
        ADD.L   #2048,D0
        ASR.L   #8,D0
        ASR.L   #4,D0
        NEG.L   D0
        BRA     _TankFastAsmMeshXRounded
_TankFastAsmMeshXPositive:
        ADD.L   #2048,D0
        ASR.L   #8,D0
        ASR.L   #4,D0
_TankFastAsmMeshXRounded:
        ADD.W   4(A6),D0
        BLT     _TankFastAsmMeshOutside
        CMP.W   (A6),D0
        BGE     _TankFastAsmMeshOutside
        MOVE.W  D0,(A4)

; Project camera Y.
        MOVE.W  -4(A3),D0
        MULS    D2,D0
        TST.L   D0
        BPL     _TankFastAsmMeshYPositive
        NEG.L   D0
        ADD.L   #2048,D0
        ASR.L   #8,D0
        ASR.L   #4,D0
        NEG.L   D0
        BRA     _TankFastAsmMeshYRounded
_TankFastAsmMeshYPositive:
        ADD.L   #2048,D0
        ASR.L   #8,D0
        ASR.L   #4,D0
_TankFastAsmMeshYRounded:
        MOVE.W  6(A6),D1
        SUB.W   D0,D1
        BLT     _TankFastAsmMeshOutside
        CMP.W   2(A6),D1
        BGE     _TankFastAsmMeshOutside
        MOVE.W  D1,2(A4)
        LEA     4(A4),A4
        MOVE.B  #1,(A5)+
        BRA     _TankFastAsmMeshNext

_TankFastAsmMeshOutside:
        LEA     4(A4),A4
        CLR.B   (A5)+
        BRA     _TankFastAsmMeshNext

_TankFastAsmMeshFallback:
        LEA     4(A4),A4
        MOVE.B  #2,(A5)+

_TankFastAsmMeshNext:
        DBRA    D6,_TankFastAsmMeshLoop
_TankFastAsmMeshDone:
        MOVEM.L (SP)+,D2-D7/A1-A6
        RTS

; Signed Q12 rounding for the projection scale table.
_TankFastAsmShiftQ12:
        TST.L   D0
        BPL     _TankFastAsmShiftQ12Positive
        NEG.L   D0
        ADD.L   #2048,D0
        ASR.L   #8,D0
        ASR.L   #4,D0
        NEG.L   D0
        RTS
_TankFastAsmShiftQ12Positive:
        ADD.L   #2048,D0
        ASR.L   #8,D0
        ASR.L   #4,D0
        RTS

        END
