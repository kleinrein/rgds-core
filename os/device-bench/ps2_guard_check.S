// Mirror ARMSX2 fpuEmitGuardedAddSub with dst = s0 and tmp = s2.
.text
.macro guard name, op, candidate
.p2align 6
.global \name
.type \name,%function
\name:
    fmov w0,s0
    fmov w1,s1
    ubfx w9,w0,#23,#8
    ubfx w8,w1,#23,#8
.if \candidate
    subs w9,w9,w8
    cneg w8,w9,mi
    cmp w8,#1
    b.ls 7f
    sub w8,w8,#1
    mov w10,#-1
    lsl w10,w10,w8
    cmp w8,#24
    mov w8,#0x80000000
    csel w10,w8,w10,ge
    cmp w9,#0
    and w8,w1,w10
    and w10,w0,w10
    csel w1,w8,w1,gt
    csel w0,w10,w0,lt
    fmov s0,w0
    fmov s2,w1
    \op s0,s0,s2
    b 8f
7:  \op s0,s0,s1
.else
    sub w9,w9,w8
    cmp w9,#1
    b.gt 1f
    cmn w9,#1
    b.lt 4f
    b 7f
1:  cmp w9,#25
    b.ge 2f
    sub w8,w9,#1
    mov w10,#-1
    lsl w10,w10,w8
    and w1,w1,w10
    b 3f
2:  and w1,w1,#0x80000000
3:  fmov s2,w1
    \op s0,s0,s2
    b 8f
4:  cmn w9,#25
    b.le 5f
    neg w8,w9
    sub w8,w8,#1
    mov w10,#-1
    lsl w10,w10,w8
    and w0,w0,w10
    b 6f
5:  and w0,w0,#0x80000000
6:  fmov s2,w0
    \op s0,s2,s1
    b 8f
7:  \op s0,s0,s1
.endif
8:  ret
.size \name,.-\name
.endm
guard baseline_add,fadd,0
guard baseline_sub,fsub,0
guard select_add,fadd,1
guard select_sub,fsub,1
.section .note.GNU-stack,"",%progbits
