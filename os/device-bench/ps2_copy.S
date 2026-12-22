// Optional AArch64 benchmark preload. Keep libc handling small copies.
// No explicit prefetch. Keep the same loop layout as the device trial.
.text
.p2align 6
.global memcpy
.type memcpy,%function
memcpy:
    hint #34 // bti c
    cmp x2,#256
    b.lo memmove
    sub x5,x0,x1
    cmp x5,x2
    b.lo memmove
    sub x5,x1,x0
    cmp x5,x2
    b.lo memmove
    mov x3,x0
    mov x4,x1
.p2align 4
1:  nop
    ldp q0,q1,[x4]
    ldp q2,q3,[x4,#32]
    ldp q4,q5,[x4,#64]
    ldp q6,q7,[x4,#96]
    add x4,x4,#128
    stp q0,q1,[x3]
    stp q2,q3,[x3,#32]
    stp q4,q5,[x3,#64]
    stp q6,q7,[x3,#96]
    add x3,x3,#128
    sub x2,x2,#128
    cmp x2,#256
    b.hs 1b
    ldp q0,q1,[x4]
    ldp q2,q3,[x4,#32]
    ldp q4,q5,[x4,#64]
    ldp q6,q7,[x4,#96]
    stp q0,q1,[x3]
    stp q2,q3,[x3,#32]
    stp q4,q5,[x3,#64]
    stp q6,q7,[x3,#96]
    // 128..255 bytes remain on entry to this tail. Cover the final
    // 128 bytes, allowing overlap with the preceding stores to dst.
    cmp x2,#128
    b.eq 2f
    add x4,x4,x2
    add x3,x3,x2
    ldp q0,q1,[x4,#-128]
    ldp q2,q3,[x4,#-96]
    ldp q4,q5,[x4,#-64]
    ldp q6,q7,[x4,#-32]
    stp q0,q1,[x3,#-128]
    stp q2,q3,[x3,#-96]
    stp q4,q5,[x3,#-64]
    stp q6,q7,[x3,#-32]
2:  ret
.size memcpy,.-memcpy
.section .note.GNU-stack,"",%progbits
