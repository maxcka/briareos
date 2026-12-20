.text
.global _start
.type _start, %function
.global main
.type main, %function

/* The ELF entry point names _start, so `print ehdr` exposes this address. */
_start:
main:
    add x0, x1, #42
    b branch_target
    bl call_target
    b.eq conditional_target

branch_target:
    ldr x0, [x1, #24]

call_target:
    str w2, [sp, #12]

conditional_target:
    ldr w13, [x14, #4]
    str x15, [x16, #16]
    ldr x3, [x4, #8]!
    ldr x5, [x6], #-16
    ldr x7, [x8, x9]
    ldr x10, [x11, x12, lsl #3]

/* Compare branches cover W/X forms, forward/backward offsets, and ZR. */
    cbz w0, compare_target
    cbnz x1, main
    cbz xzr, main
compare_target:
    cbnz wzr, compare_target

/* Shifted arithmetic preserves the register modifier as one typed operand. */
    add x0, x1, x2, lsl #3
    adds w3, w4, w5, lsr #31
    sub x6, x7, x8, asr #63
    subs w9, w10, w11
    add w0, wzr, w2, lsl #31
    adds xzr, x1, x2, lsr #0
    sub x0, xzr, x2, asr #0
    subs wzr, w1, wzr, asr #31

/* Backward direct branches independently assemble the signed imm26=-1 case. */
    b . - 4
    bl . - 4

/* Every four-bit condition has a distinct base mnemonic, including AL/NV.
 * Forward, backward, and zero offsets exercise target formatting separately.
 */
    b.eq condition_target
    b.ne . - 4
    b.cs condition_target
    b.cc condition_target
    b.mi condition_target
    b.pl condition_target
    b.vs condition_target
    b.vc condition_target
    b.hi condition_target
    b.ls condition_target
    b.ge condition_target
    b.lt condition_target
    b.gt condition_target
    b.le condition_target
    b.al .
condition_target:
    b.nv .

/* Indexed stores retain signed byte offsets and write back the X/SP base.
 * Include both imm9 limits and zero with distinct SP/ZR roles.
 */
    str x3, [x4, #8]!
    str xzr, [sp, #0]!
    str x0, [x1, #-256]!
    str x30, [x29, #255]!
    str x5, [x6], #-16
    str xzr, [sp], #0
    str x0, [x1], #-256
    str x30, [x29], #255

/* Register-offset stores share the Xm/LSL address recipe with loads. */
    str x5, [x6, x7]
    str x8, [x9, x10, lsl #3]
    str xzr, [sp, xzr, lsl #3]
    str x30, [x30, x30]

/* W transfers keep X/SP bases and X/ZR indices; scale is zero or two. */
    ldr w3, [x4, #0x4]!
    ldr wzr, [sp, #0x0]!
    ldr w0, [x1, #-0x100]!
    ldr w30, [x29, #0xff]!
    ldr w5, [x6], #-0x10
    ldr wzr, [sp], #0x0
    ldr w0, [x1], #-0x100
    ldr w30, [x29], #0xff
    str w3, [x4, #0x4]!
    str wzr, [sp, #0x0]!
    str w0, [x1, #-0x100]!
    str w30, [x29, #0xff]!
    str w5, [x6], #-0x10
    str wzr, [sp], #0x0
    str w0, [x1], #-0x100
    str w30, [x29], #0xff
    ldr w5, [x6, x7]
    ldr w8, [x9, x10, lsl #2]
    ldr wzr, [sp, xzr, lsl #2]
    ldr w30, [x30, x30]
    str w5, [x6, x7]
    str w8, [x9, x10, lsl #2]
    str wzr, [sp, xzr, lsl #2]
    str w30, [x30, x30]

/* Extended register offsets retain W/X indices, extension kind, and scale. */
    ldr w5, [x6, w7, uxtw]
    ldr w8, [x9, w10, uxtw #2]
    ldr wzr, [sp, wzr, uxtw]
    ldr w30, [x30, w30, uxtw #2]
    ldr w5, [x6, w7, sxtw]
    ldr w8, [x9, w10, sxtw #2]
    ldr wzr, [sp, wzr, sxtw]
    ldr w30, [x30, w30, sxtw #2]
    ldr w5, [x6, x7, sxtx]
    ldr w8, [x9, x10, sxtx #2]
    ldr wzr, [sp, xzr, sxtx]
    ldr w30, [x30, x30, sxtx #2]
    str w5, [x6, w7, uxtw]
    str w8, [x9, w10, uxtw #2]
    str wzr, [sp, wzr, uxtw]
    str w30, [x30, w30, uxtw #2]
    str w5, [x6, w7, sxtw]
    str w8, [x9, w10, sxtw #2]
    str wzr, [sp, wzr, sxtw]
    str w30, [x30, w30, sxtw #2]
    str w5, [x6, x7, sxtx]
    str w8, [x9, x10, sxtx #2]
    str wzr, [sp, xzr, sxtx]
    str w30, [x30, x30, sxtx #2]
    ldr x5, [x6, w7, uxtw]
    ldr x8, [x9, w10, uxtw #3]
    ldr xzr, [sp, wzr, uxtw]
    ldr x30, [x30, w30, uxtw #3]
    ldr x5, [x6, w7, sxtw]
    ldr x8, [x9, w10, sxtw #3]
    ldr xzr, [sp, wzr, sxtw]
    ldr x30, [x30, w30, sxtw #3]
    ldr x5, [x6, x7, sxtx]
    ldr x8, [x9, x10, sxtx #3]
    ldr xzr, [sp, xzr, sxtx]
    ldr x30, [x30, x30, sxtx #3]
    str x5, [x6, w7, uxtw]
    str x8, [x9, w10, uxtw #3]
    str xzr, [sp, wzr, uxtw]
    str x30, [x30, w30, uxtw #3]
    str x5, [x6, w7, sxtw]
    str x8, [x9, w10, sxtw #3]
    str xzr, [sp, wzr, sxtw]
    str x30, [x30, w30, sxtw #3]
    str x5, [x6, x7, sxtx]
    str x8, [x9, x10, sxtx #3]
    str xzr, [sp, xzr, sxtx]
    str x30, [x30, x30, sxtx #3]

/* Unscaled loads/stores retain signed byte offsets and never write back. */
    ldur w0, [x1, #-0x100]
    ldur w30, [x29, #0xff]
    ldur wzr, [sp]
    ldur w5, [x5, #0x1]
    ldur w3, [x4, #-0x1]
    ldur w0, [sp, #0x4]
    ldur x0, [x1, #-0x100]
    ldur x30, [x29, #0xff]
    ldur xzr, [sp]
    ldur x5, [x5, #0x1]
    ldur x3, [x4, #-0x1]
    ldur x0, [sp, #0x8]
    stur w0, [x1, #-0x100]
    stur w30, [x29, #0xff]
    stur wzr, [sp]
    stur w5, [x5, #0x1]
    stur w3, [x4, #-0x1]
    stur w0, [sp, #0x4]
    stur x0, [x1, #-0x100]
    stur x30, [x29, #0xff]
    stur xzr, [sp]
    stur x5, [x5, #0x1]
    stur x3, [x4, #-0x1]
    stur x0, [sp, #0x8]

/* Indirect branches retain Rn; RET defaults to X30. */
    br x0
    br x16
    br x30
    br xzr
    blr x0
    blr x16
    blr x30
    blr xzr
    ret x0
    ret x16
    ret
    ret xzr

/* Constructed addresses use split immediates and PC or architectural page bases. */
    adr x0, .
    adr x1, . + 1
    adr x2, . + 2
    adr x3, . + 3
    adr x4, . + 4
    adr x5, . - 1
    adr x6, . - 4
    adr x30, . - 32
    adr xzr, . + 31
    adr x7, . - 3
    adrp x0, _start
    adrp x1, _start
    adrp x2, _start + 0x1000
    adrp x3, _start - 0x1000
    adrp x4, _start
    adrp x5, _start + 0x2000
    adrp x6, _start + 0x3000
    adrp x30, _start - 0x2000
    adrp xzr, _start + 0x4000
    adrp x7, _start - 0x3000

/* Move-wide literals keep lane shifts; MOVK preserves the other destination lanes. */
    movz w0, #0x1234
    movz w1, #0x1234, lsl #16
    movz wzr, #0x0
    movz w30, #0xffff, lsl #16
    movz x0, #0x1234
    movz x1, #0x1234, lsl #16
    movz x2, #0x1234, lsl #32
    movz x3, #0x1234, lsl #48
    movz xzr, #0x0
    movz x30, #0xffff, lsl #48
    movn w0, #0x1234
    movn w1, #0x1234, lsl #16
    movn wzr, #0x0
    movn w30, #0xffff, lsl #16
    movn x0, #0x1234
    movn x1, #0x1234, lsl #16
    movn x2, #0x1234, lsl #32
    movn x3, #0x1234, lsl #48
    movn xzr, #0x0
    movn x30, #0xffff, lsl #48
    movk w0, #0x1234
    movk w1, #0x1234, lsl #16
    movk wzr, #0x0
    movk w30, #0xffff, lsl #16
    movk x0, #0x1234
    movk x1, #0x1234, lsl #16
    movk x2, #0x1234, lsl #32
    movk x3, #0x1234, lsl #48
    movk xzr, #0x0
    movk x30, #0xffff, lsl #48

/* Integer register pairs: signed scaled offsets without base writeback. */
    ldp x0, x1, [x2, #-0x200]
    ldp x3, x4, [x5, #0x1f8]
    ldp x29, x30, [sp, #-0x10]
    ldp xzr, x0, [sp]
    ldp x0, x1, [x0, #0x8]
    ldp x0, x1, [x1, #0x10]
    stp x0, x1, [x2, #-0x200]
    stp x3, x4, [x5, #0x1f8]
    stp x29, x30, [sp, #-0x10]
    stp xzr, xzr, [sp]
    stp x0, x0, [x0, #0x8]
    stp x0, x1, [x1, #0x10]

/* Integer register pairs: pre/post-index stack save/restore and writeback. */
    ldp x0, x1, [x2, #-0x200]!
    ldp x3, x4, [x5, #0x1f8]!
    ldp x29, x30, [sp, #-0x10]!
    ldp xzr, x0, [sp, #0x0]!
    ldp x0, x1, [x2, #0x8]!
    ldp x0, x1, [sp, #0x10]!
    stp x0, x1, [x2, #-0x200]!
    stp x3, x4, [x5, #0x1f8]!
    stp x29, x30, [sp, #-0x10]!
    stp xzr, xzr, [sp, #0x0]!
    stp x0, x0, [x2, #0x8]!
    stp x0, x1, [sp, #0x10]!
    ldp x0, x1, [x2], #-0x200
    ldp x3, x4, [x5], #0x1f8
    ldp x29, x30, [sp], #-0x10
    ldp xzr, x0, [sp], #0x0
    ldp x0, x1, [x2], #0x8
    ldp x0, x1, [sp], #0x10
    stp x0, x1, [x2], #-0x200
    stp x3, x4, [x5], #0x1f8
    stp x29, x30, [sp], #-0x10
    stp xzr, xzr, [sp], #0x0
    stp x0, x0, [x2], #0x8
    stp x0, x1, [sp], #0x10

/* W pairs use four-byte elements and X/SP address bases. */
    ldp w0, w1, [x2, #-0x100]
    ldp w3, w4, [x5, #0xfc]
    ldp w29, w30, [sp, #-0x8]
    ldp wzr, w0, [sp]
    ldp w0, w1, [x0, #0x4]
    ldp w0, w1, [x1, #0x8]
    stp w0, w1, [x2, #-0x100]
    stp w3, w4, [x5, #0xfc]
    stp w29, w30, [sp, #-0x8]
    stp wzr, wzr, [sp]
    stp w0, w0, [x0, #0x4]
    stp w0, w1, [x1, #0x8]
    ldp w0, w1, [x2, #-0x100]!
    ldp w3, w4, [x5, #0xfc]!
    ldp w29, w30, [sp, #-0x8]!
    ldp wzr, w0, [sp, #0x0]!
    ldp w0, w1, [x2, #0x4]!
    ldp w0, w1, [sp, #0x8]!
    stp w0, w1, [x2, #-0x100]!
    stp w3, w4, [x5, #0xfc]!
    stp w29, w30, [sp, #-0x8]!
    stp wzr, wzr, [sp, #0x0]!
    stp w0, w0, [x2, #0x4]!
    stp w0, w1, [sp, #0x8]!
    ldp w0, w1, [x2], #-0x100
    ldp w3, w4, [x5], #0xfc
    ldp w29, w30, [sp], #-0x8
    ldp wzr, w0, [sp], #0x0
    ldp w0, w1, [x2], #0x4
    ldp w0, w1, [sp], #0x8
    stp w0, w1, [x2], #-0x100
    stp w3, w4, [x5], #0xfc
    stp w29, w30, [sp], #-0x8
    stp wzr, wzr, [sp], #0x0
    stp w0, w0, [x2], #0x4
    stp w0, w1, [sp], #0x8

/* Exact architectural NOP; neighboring hints are outside this slice. */
    nop

/* Byte/halfword unsigned offsets keep W transfers and X/SP bases. */
    ldrb w0, [x1]
    ldrb w30, [x29, #0xfff]
    ldrb wzr, [sp]
    ldrb w5, [x5, #0x1]
    ldrb w0, [sp, #0x4]
    ldrb w3, [x4, #0x123]
    strb w0, [x1]
    strb w30, [x29, #0xfff]
    strb wzr, [sp]
    strb w5, [x5, #0x1]
    strb w0, [sp, #0x4]
    strb w3, [x4, #0x123]
    ldrh w0, [x1]
    ldrh w30, [x29, #0x1ffe]
    ldrh wzr, [sp]
    ldrh w5, [x5, #0x2]
    ldrh w0, [sp, #0x8]
    ldrh w3, [x4, #0x246]
    strh w0, [x1]
    strh w30, [x29, #0x1ffe]
    strh wzr, [sp]
    strh w5, [x5, #0x2]
    strh w0, [sp, #0x8]
    strh w3, [x4, #0x246]

/* Logical shifted-register operations retain base identities and ROR. */
    and w0, w1, w2
    and w3, w4, w5, lsr #31
    and w6, w7, w8, asr #1
    and w9, w10, w11, ror #31
    and w0, wzr, w2
    and wzr, w1, wzr, ror #0
    and x0, x1, x2
    and x3, x4, x5, lsr #63
    and x6, x7, x8, asr #1
    and x9, x10, x11, ror #63
    and x0, xzr, x2
    and xzr, x1, xzr, ror #0
    orr w0, w1, w2
    orr w3, w4, w5, lsr #31
    orr w6, w7, w8, asr #1
    orr w9, w10, w11, ror #31
    orr w0, wzr, w2
    orr wzr, w1, wzr, ror #0
    orr x0, x1, x2
    orr x3, x4, x5, lsr #63
    orr x6, x7, x8, asr #1
    orr x9, x10, x11, ror #63
    orr x0, xzr, x2
    orr xzr, x1, xzr, ror #0
    eor w0, w1, w2
    eor w3, w4, w5, lsr #31
    eor w6, w7, w8, asr #1
    eor w9, w10, w11, ror #31
    eor w0, wzr, w2
    eor wzr, w1, wzr, ror #0
    eor x0, x1, x2
    eor x3, x4, x5, lsr #63
    eor x6, x7, x8, asr #1
    eor x9, x10, x11, ror #63
    eor x0, xzr, x2
    eor xzr, x1, xzr, ror #0
    ands w0, w1, w2
    ands w3, w4, w5, lsr #31
    ands w6, w7, w8, asr #1
    ands w9, w10, w11, ror #31
    ands w0, wzr, w2
    ands wzr, w1, wzr, ror #0
    ands x0, x1, x2
    ands x3, x4, x5, lsr #63
    ands x6, x7, x8, asr #1
    ands x9, x10, x11, ror #63
    ands x0, xzr, x2
    ands xzr, x1, xzr, ror #0
    bic w0, w1, w2
    bic w3, w4, w5, lsr #31
    bic w6, w7, w8, asr #1
    bic w9, w10, w11, ror #31
    bic w0, wzr, w2
    bic wzr, w1, wzr, ror #0
    bic x0, x1, x2
    bic x3, x4, x5, lsr #63
    bic x6, x7, x8, asr #1
    bic x9, x10, x11, ror #63
    bic x0, xzr, x2
    bic xzr, x1, xzr, ror #0
    orn w0, w1, w2
    orn w3, w4, w5, lsr #31
    orn w6, w7, w8, asr #1
    orn w9, w10, w11, ror #31
    orn w0, wzr, w2
    orn wzr, w1, wzr, ror #0
    orn x0, x1, x2
    orn x3, x4, x5, lsr #63
    orn x6, x7, x8, asr #1
    orn x9, x10, x11, ror #63
    orn x0, xzr, x2
    orn xzr, x1, xzr, ror #0
    eon w0, w1, w2
    eon w3, w4, w5, lsr #31
    eon w6, w7, w8, asr #1
    eon w9, w10, w11, ror #31
    eon w0, wzr, w2
    eon wzr, w1, wzr, ror #0
    eon x0, x1, x2
    eon x3, x4, x5, lsr #63
    eon x6, x7, x8, asr #1
    eon x9, x10, x11, ror #63
    eon x0, xzr, x2
    eon xzr, x1, xzr, ror #0
    bics w0, w1, w2
    bics w3, w4, w5, lsr #31
    bics w6, w7, w8, asr #1
    bics w9, w10, w11, ror #31
    bics w0, wzr, w2
    bics wzr, w1, wzr, ror #0
    bics x0, x1, x2
    bics x3, x4, x5, lsr #63
    bics x6, x7, x8, asr #1
    bics x9, x10, x11, ror #63
    bics x0, xzr, x2
    bics xzr, x1, xzr, ror #0

/* Logical masks retain unsigned high bits, rotations, repetition and SP/ZR. */
    and w0, w1, #0x1
    and w30, w29, #0x80000000
    and w2, w3, #0xff00ff
    and wsp, wzr, #0xaaaaaaaa
    and w0, wzr, #0x7fffffff
    and w3, w4, #0xffff0000
    and w4, w5, #0x80000001
    and wsp, w0, #0x3
    and x0, x1, #0x1
    and x30, x29, #0x8000000000000000
    and x2, x3, #0xff00ff00ff00ff
    and sp, xzr, #0xaaaaaaaaaaaaaaaa
    and x0, xzr, #0x7fffffffffffffff
    and x3, x4, #0xffff000000000000
    and x4, x5, #0x8000000000000001
    and sp, x0, #0x3
    orr w0, w1, #0x1
    orr w30, w29, #0x80000000
    orr w2, w3, #0xff00ff
    orr wsp, wzr, #0xaaaaaaaa
    orr w0, wzr, #0x7fffffff
    orr w3, w4, #0xffff0000
    orr w4, w5, #0x80000001
    orr wsp, w0, #0x3
    orr x0, x1, #0x1
    orr x30, x29, #0x8000000000000000
    orr x2, x3, #0xff00ff00ff00ff
    orr sp, xzr, #0xaaaaaaaaaaaaaaaa
    orr x0, xzr, #0x7fffffffffffffff
    orr x3, x4, #0xffff000000000000
    orr x4, x5, #0x8000000000000001
    orr sp, x0, #0x3
    eor w0, w1, #0x1
    eor w30, w29, #0x80000000
    eor w2, w3, #0xff00ff
    eor wsp, wzr, #0xaaaaaaaa
    eor w0, wzr, #0x7fffffff
    eor w3, w4, #0xffff0000
    eor w4, w5, #0x80000001
    eor wsp, w0, #0x3
    eor x0, x1, #0x1
    eor x30, x29, #0x8000000000000000
    eor x2, x3, #0xff00ff00ff00ff
    eor sp, xzr, #0xaaaaaaaaaaaaaaaa
    eor x0, xzr, #0x7fffffffffffffff
    eor x3, x4, #0xffff000000000000
    eor x4, x5, #0x8000000000000001
    eor sp, x0, #0x3
    ands w0, w1, #0x1
    ands w30, w29, #0x80000000
    ands w2, w3, #0xff00ff
    ands wzr, wzr, #0xaaaaaaaa
    ands w0, wzr, #0x7fffffff
    ands w3, w4, #0xffff0000
    ands w4, w5, #0x80000001
    ands wzr, w0, #0x3
    ands x0, x1, #0x1
    ands x30, x29, #0x8000000000000000
    ands x2, x3, #0xff00ff00ff00ff
    ands xzr, xzr, #0xaaaaaaaaaaaaaaaa
    ands x0, xzr, #0x7fffffffffffffff
    ands x3, x4, #0xffff000000000000
    ands x4, x5, #0x8000000000000001
    ands xzr, x0, #0x3

/* Bitfield operations retain encoded rotate and mask bounds; no aliases. */
    sbfm w0, w1, #0x0, #0x0
    sbfm w2, w3, #0x0, #0x1f
    sbfm w4, w5, #0x1f, #0x1f
    sbfm w6, w7, #0x1f, #0x0
    sbfm w8, w9, #0x7, #0xf
    sbfm w10, w11, #0xf, #0x7
    sbfm wzr, wzr, #0x0, #0x7
    sbfm w5, w5, #0x3, #0xb
    sbfm x0, x1, #0x0, #0x0
    sbfm x2, x3, #0x0, #0x3f
    sbfm x4, x5, #0x3f, #0x3f
    sbfm x6, x7, #0x3f, #0x0
    sbfm x8, x9, #0x7, #0xf
    sbfm x10, x11, #0xf, #0x7
    sbfm xzr, xzr, #0x0, #0x7
    sbfm x5, x5, #0x3, #0xb
    bfm w0, w1, #0x0, #0x0
    bfm w2, w3, #0x0, #0x1f
    bfm w4, w5, #0x1f, #0x1f
    bfm w6, w7, #0x1f, #0x0
    bfm w8, w9, #0x7, #0xf
    bfm w10, w11, #0xf, #0x7
    bfm wzr, wzr, #0x0, #0x7
    bfm w5, w5, #0x3, #0xb
    bfm x0, x1, #0x0, #0x0
    bfm x2, x3, #0x0, #0x3f
    bfm x4, x5, #0x3f, #0x3f
    bfm x6, x7, #0x3f, #0x0
    bfm x8, x9, #0x7, #0xf
    bfm x10, x11, #0xf, #0x7
    bfm xzr, xzr, #0x0, #0x7
    bfm x5, x5, #0x3, #0xb
    ubfm w0, w1, #0x0, #0x0
    ubfm w2, w3, #0x0, #0x1f
    ubfm w4, w5, #0x1f, #0x1f
    ubfm w6, w7, #0x1f, #0x0
    ubfm w8, w9, #0x7, #0xf
    ubfm w10, w11, #0xf, #0x7
    ubfm wzr, wzr, #0x0, #0x7
    ubfm w5, w5, #0x3, #0xb
    ubfm x0, x1, #0x0, #0x0
    ubfm x2, x3, #0x0, #0x3f
    ubfm x4, x5, #0x3f, #0x3f
    ubfm x6, x7, #0x3f, #0x0
    ubfm x8, x9, #0x7, #0xf
    ubfm x10, x11, #0xf, #0x7
    ubfm xzr, xzr, #0x0, #0x7
    ubfm x5, x5, #0x3, #0xb

/* Test-bit branches cover every bit number, both directions, and register ZR. */
    tbz w0, #0, .-32768
    tbz w30, #1, .-4
    tbz wzr, #2, .+0
    tbz w5, #3, .+4
    tbz w0, #4, .+32764
    tbz w30, #5, .-32768
    tbz wzr, #6, .-4
    tbz w5, #7, .+0
    tbz w0, #8, .+4
    tbz w30, #9, .+32764
    tbz wzr, #10, .-32768
    tbz w5, #11, .-4
    tbz w0, #12, .+0
    tbz w30, #13, .+4
    tbz wzr, #14, .+32764
    tbz w5, #15, .-32768
    tbz w0, #16, .-4
    tbz w30, #17, .+0
    tbz wzr, #18, .+4
    tbz w5, #19, .+32764
    tbz w0, #20, .-32768
    tbz w30, #21, .-4
    tbz wzr, #22, .+0
    tbz w5, #23, .+4
    tbz w0, #24, .+32764
    tbz w30, #25, .-32768
    tbz wzr, #26, .-4
    tbz w5, #27, .+0
    tbz w0, #28, .+4
    tbz w30, #29, .+32764
    tbz wzr, #30, .-32768
    tbz w5, #31, .-4
    tbz x0, #32, .+0
    tbz x30, #33, .+4
    tbz xzr, #34, .+32764
    tbz x5, #35, .-32768
    tbz x0, #36, .-4
    tbz x30, #37, .+0
    tbz xzr, #38, .+4
    tbz x5, #39, .+32764
    tbz x0, #40, .-32768
    tbz x30, #41, .-4
    tbz xzr, #42, .+0
    tbz x5, #43, .+4
    tbz x0, #44, .+32764
    tbz x30, #45, .-32768
    tbz xzr, #46, .-4
    tbz x5, #47, .+0
    tbz x0, #48, .+4
    tbz x30, #49, .+32764
    tbz xzr, #50, .-32768
    tbz x5, #51, .-4
    tbz x0, #52, .+0
    tbz x30, #53, .+4
    tbz xzr, #54, .+32764
    tbz x5, #55, .-32768
    tbz x0, #56, .-4
    tbz x30, #57, .+0
    tbz xzr, #58, .+4
    tbz x5, #59, .+32764
    tbz x0, #60, .-32768
    tbz x30, #61, .-4
    tbz xzr, #62, .+0
    tbz x5, #63, .+4
    tbnz w0, #0, .-32768
    tbnz w30, #1, .-4
    tbnz wzr, #2, .+0
    tbnz w5, #3, .+4
    tbnz w0, #4, .+32764
    tbnz w30, #5, .-32768
    tbnz wzr, #6, .-4
    tbnz w5, #7, .+0
    tbnz w0, #8, .+4
    tbnz w30, #9, .+32764
    tbnz wzr, #10, .-32768
    tbnz w5, #11, .-4
    tbnz w0, #12, .+0
    tbnz w30, #13, .+4
    tbnz wzr, #14, .+32764
    tbnz w5, #15, .-32768
    tbnz w0, #16, .-4
    tbnz w30, #17, .+0
    tbnz wzr, #18, .+4
    tbnz w5, #19, .+32764
    tbnz w0, #20, .-32768
    tbnz w30, #21, .-4
    tbnz wzr, #22, .+0
    tbnz w5, #23, .+4
    tbnz w0, #24, .+32764
    tbnz w30, #25, .-32768
    tbnz wzr, #26, .-4
    tbnz w5, #27, .+0
    tbnz w0, #28, .+4
    tbnz w30, #29, .+32764
    tbnz wzr, #30, .-32768
    tbnz w5, #31, .-4
    tbnz x0, #32, .+0
    tbnz x30, #33, .+4
    tbnz xzr, #34, .+32764
    tbnz x5, #35, .-32768
    tbnz x0, #36, .-4
    tbnz x30, #37, .+0
    tbnz xzr, #38, .+4
    tbnz x5, #39, .+32764
    tbnz x0, #40, .-32768
    tbnz x30, #41, .-4
    tbnz xzr, #42, .+0
    tbnz x5, #43, .+4
    tbnz x0, #44, .+32764
    tbnz x30, #45, .-32768
    tbnz xzr, #46, .-4
    tbnz x5, #47, .+0
    tbnz x0, #48, .+4
    tbnz x30, #49, .+32764
    tbnz xzr, #50, .-32768
    tbnz x5, #51, .-4
    tbnz x0, #52, .+0
    tbnz x30, #53, .+4
    tbnz xzr, #54, .+32764
    tbnz x5, #55, .-32768
    tbnz x0, #56, .-4
    tbnz x30, #57, .+0
    tbnz xzr, #58, .+4
    tbnz x5, #59, .+32764
    tbnz x0, #60, .-32768
    tbnz x30, #61, .-4
    tbnz xzr, #62, .+0
    tbnz x5, #63, .+4

/* Extended arithmetic keeps source widths, extension identity, and bit shift. */
    add w0, w1, w2, uxtb
    add wsp, wsp, wzr, uxtb #4
    add w5, w5, w5, uxtb #1
    add x0, x1, w2, uxtb
    add sp, sp, wzr, uxtb #4
    add x5, x5, w5, uxtb #1
    add w0, w1, w2, uxth
    add wsp, wsp, wzr, uxth #4
    add w5, w5, w5, uxth #1
    add x0, x1, w2, uxth
    add sp, sp, wzr, uxth #4
    add x5, x5, w5, uxth #1
    add w0, w1, w2, uxtw
    add wsp, wsp, wzr, uxtw #4
    add w5, w5, w5, uxtw #1
    add x0, x1, w2, uxtw
    add sp, sp, wzr, uxtw #4
    add x5, x5, w5, uxtw #1
    add w0, w1, w2, uxtx
    add wsp, wsp, wzr, uxtx #4
    add w5, w5, w5, uxtx #1
    add x0, x1, x2, uxtx
    add sp, sp, xzr, uxtx #4
    add x5, x5, x5, uxtx #1
    add w0, w1, w2, sxtb
    add wsp, wsp, wzr, sxtb #4
    add w5, w5, w5, sxtb #1
    add x0, x1, w2, sxtb
    add sp, sp, wzr, sxtb #4
    add x5, x5, w5, sxtb #1
    add w0, w1, w2, sxth
    add wsp, wsp, wzr, sxth #4
    add w5, w5, w5, sxth #1
    add x0, x1, w2, sxth
    add sp, sp, wzr, sxth #4
    add x5, x5, w5, sxth #1
    add w0, w1, w2, sxtw
    add wsp, wsp, wzr, sxtw #4
    add w5, w5, w5, sxtw #1
    add x0, x1, w2, sxtw
    add sp, sp, wzr, sxtw #4
    add x5, x5, w5, sxtw #1
    add w0, w1, w2, sxtx
    add wsp, wsp, wzr, sxtx #4
    add w5, w5, w5, sxtx #1
    add x0, x1, x2, sxtx
    add sp, sp, xzr, sxtx #4
    add x5, x5, x5, sxtx #1
    adds w0, w1, w2, uxtb
    adds wzr, wsp, wzr, uxtb #4
    adds w5, w5, w5, uxtb #1
    adds x0, x1, w2, uxtb
    adds xzr, sp, wzr, uxtb #4
    adds x5, x5, w5, uxtb #1
    adds w0, w1, w2, uxth
    adds wzr, wsp, wzr, uxth #4
    adds w5, w5, w5, uxth #1
    adds x0, x1, w2, uxth
    adds xzr, sp, wzr, uxth #4
    adds x5, x5, w5, uxth #1
    adds w0, w1, w2, uxtw
    adds wzr, wsp, wzr, uxtw #4
    adds w5, w5, w5, uxtw #1
    adds x0, x1, w2, uxtw
    adds xzr, sp, wzr, uxtw #4
    adds x5, x5, w5, uxtw #1
    adds w0, w1, w2, uxtx
    adds wzr, wsp, wzr, uxtx #4
    adds w5, w5, w5, uxtx #1
    adds x0, x1, x2, uxtx
    adds xzr, sp, xzr, uxtx #4
    adds x5, x5, x5, uxtx #1
    adds w0, w1, w2, sxtb
    adds wzr, wsp, wzr, sxtb #4
    adds w5, w5, w5, sxtb #1
    adds x0, x1, w2, sxtb
    adds xzr, sp, wzr, sxtb #4
    adds x5, x5, w5, sxtb #1
    adds w0, w1, w2, sxth
    adds wzr, wsp, wzr, sxth #4
    adds w5, w5, w5, sxth #1
    adds x0, x1, w2, sxth
    adds xzr, sp, wzr, sxth #4
    adds x5, x5, w5, sxth #1
    adds w0, w1, w2, sxtw
    adds wzr, wsp, wzr, sxtw #4
    adds w5, w5, w5, sxtw #1
    adds x0, x1, w2, sxtw
    adds xzr, sp, wzr, sxtw #4
    adds x5, x5, w5, sxtw #1
    adds w0, w1, w2, sxtx
    adds wzr, wsp, wzr, sxtx #4
    adds w5, w5, w5, sxtx #1
    adds x0, x1, x2, sxtx
    adds xzr, sp, xzr, sxtx #4
    adds x5, x5, x5, sxtx #1
    sub w0, w1, w2, uxtb
    sub wsp, wsp, wzr, uxtb #4
    sub w5, w5, w5, uxtb #1
    sub x0, x1, w2, uxtb
    sub sp, sp, wzr, uxtb #4
    sub x5, x5, w5, uxtb #1
    sub w0, w1, w2, uxth
    sub wsp, wsp, wzr, uxth #4
    sub w5, w5, w5, uxth #1
    sub x0, x1, w2, uxth
    sub sp, sp, wzr, uxth #4
    sub x5, x5, w5, uxth #1
    sub w0, w1, w2, uxtw
    sub wsp, wsp, wzr, uxtw #4
    sub w5, w5, w5, uxtw #1
    sub x0, x1, w2, uxtw
    sub sp, sp, wzr, uxtw #4
    sub x5, x5, w5, uxtw #1
    sub w0, w1, w2, uxtx
    sub wsp, wsp, wzr, uxtx #4
    sub w5, w5, w5, uxtx #1
    sub x0, x1, x2, uxtx
    sub sp, sp, xzr, uxtx #4
    sub x5, x5, x5, uxtx #1
    sub w0, w1, w2, sxtb
    sub wsp, wsp, wzr, sxtb #4
    sub w5, w5, w5, sxtb #1
    sub x0, x1, w2, sxtb
    sub sp, sp, wzr, sxtb #4
    sub x5, x5, w5, sxtb #1
    sub w0, w1, w2, sxth
    sub wsp, wsp, wzr, sxth #4
    sub w5, w5, w5, sxth #1
    sub x0, x1, w2, sxth
    sub sp, sp, wzr, sxth #4
    sub x5, x5, w5, sxth #1
    sub w0, w1, w2, sxtw
    sub wsp, wsp, wzr, sxtw #4
    sub w5, w5, w5, sxtw #1
    sub x0, x1, w2, sxtw
    sub sp, sp, wzr, sxtw #4
    sub x5, x5, w5, sxtw #1
    sub w0, w1, w2, sxtx
    sub wsp, wsp, wzr, sxtx #4
    sub w5, w5, w5, sxtx #1
    sub x0, x1, x2, sxtx
    sub sp, sp, xzr, sxtx #4
    sub x5, x5, x5, sxtx #1
    subs w0, w1, w2, uxtb
    subs wzr, wsp, wzr, uxtb #4
    subs w5, w5, w5, uxtb #1
    subs x0, x1, w2, uxtb
    subs xzr, sp, wzr, uxtb #4
    subs x5, x5, w5, uxtb #1
    subs w0, w1, w2, uxth
    subs wzr, wsp, wzr, uxth #4
    subs w5, w5, w5, uxth #1
    subs x0, x1, w2, uxth
    subs xzr, sp, wzr, uxth #4
    subs x5, x5, w5, uxth #1
    subs w0, w1, w2, uxtw
    subs wzr, wsp, wzr, uxtw #4
    subs w5, w5, w5, uxtw #1
    subs x0, x1, w2, uxtw
    subs xzr, sp, wzr, uxtw #4
    subs x5, x5, w5, uxtw #1
    subs w0, w1, w2, uxtx
    subs wzr, wsp, wzr, uxtx #4
    subs w5, w5, w5, uxtx #1
    subs x0, x1, x2, uxtx
    subs xzr, sp, xzr, uxtx #4
    subs x5, x5, x5, uxtx #1
    subs w0, w1, w2, sxtb
    subs wzr, wsp, wzr, sxtb #4
    subs w5, w5, w5, sxtb #1
    subs x0, x1, w2, sxtb
    subs xzr, sp, wzr, sxtb #4
    subs x5, x5, w5, sxtb #1
    subs w0, w1, w2, sxth
    subs wzr, wsp, wzr, sxth #4
    subs w5, w5, w5, sxth #1
    subs x0, x1, w2, sxth
    subs xzr, sp, wzr, sxth #4
    subs x5, x5, w5, sxth #1
    subs w0, w1, w2, sxtw
    subs wzr, wsp, wzr, sxtw #4
    subs w5, w5, w5, sxtw #1
    subs x0, x1, w2, sxtw
    subs xzr, sp, wzr, sxtw #4
    subs x5, x5, w5, sxtw #1
    subs w0, w1, w2, sxtx
    subs wzr, wsp, wzr, sxtx #4
    subs w5, w5, w5, sxtx #1
    subs x0, x1, x2, sxtx
    subs xzr, sp, xzr, sxtx #4
    subs x5, x5, x5, sxtx #1

/* Conditional selects retain encoded conditions and base operations, including AL/NV. */
    csel w0, wzr, wzr, eq
    csel w30, w1, w2, ne
    csel wzr, w1, w2, cs
    csel w5, w1, w1, cc
    csel w0, wzr, wzr, mi
    csel w30, w1, w2, pl
    csel wzr, w1, w2, vs
    csel w5, w1, w1, vc
    csel w0, wzr, wzr, hi
    csel w30, w1, w2, ls
    csel wzr, w1, w2, ge
    csel w5, w1, w1, lt
    csel w0, wzr, wzr, gt
    csel w30, w1, w2, le
    csel wzr, w1, w2, al
    csel w5, w1, w1, nv
    csel x0, xzr, xzr, eq
    csel x30, x1, x2, ne
    csel xzr, x1, x2, cs
    csel x5, x1, x1, cc
    csel x0, xzr, xzr, mi
    csel x30, x1, x2, pl
    csel xzr, x1, x2, vs
    csel x5, x1, x1, vc
    csel x0, xzr, xzr, hi
    csel x30, x1, x2, ls
    csel xzr, x1, x2, ge
    csel x5, x1, x1, lt
    csel x0, xzr, xzr, gt
    csel x30, x1, x2, le
    csel xzr, x1, x2, al
    csel x5, x1, x1, nv
    csinc w0, wzr, wzr, eq
    csinc w30, w1, w2, ne
    csinc wzr, w1, w2, cs
    csinc w5, w1, w1, cc
    csinc w0, wzr, wzr, mi
    csinc w30, w1, w2, pl
    csinc wzr, w1, w2, vs
    csinc w5, w1, w1, vc
    csinc w0, wzr, wzr, hi
    csinc w30, w1, w2, ls
    csinc wzr, w1, w2, ge
    csinc w5, w1, w1, lt
    csinc w0, wzr, wzr, gt
    csinc w30, w1, w2, le
    csinc wzr, w1, w2, al
    csinc w5, w1, w1, nv
    csinc x0, xzr, xzr, eq
    csinc x30, x1, x2, ne
    csinc xzr, x1, x2, cs
    csinc x5, x1, x1, cc
    csinc x0, xzr, xzr, mi
    csinc x30, x1, x2, pl
    csinc xzr, x1, x2, vs
    csinc x5, x1, x1, vc
    csinc x0, xzr, xzr, hi
    csinc x30, x1, x2, ls
    csinc xzr, x1, x2, ge
    csinc x5, x1, x1, lt
    csinc x0, xzr, xzr, gt
    csinc x30, x1, x2, le
    csinc xzr, x1, x2, al
    csinc x5, x1, x1, nv

/* Multiply add/subtract retain destination, two factors, and addend in architectural order. */
    madd w0, w1, w2, w3
    madd w30, w29, w28, w27
    madd w0, w1, w2, wzr
    madd w0, wzr, w2, w3
    madd wzr, w0, wzr, w0
    madd wzr, wzr, wzr, wzr
    madd w5, w5, w5, w5
    madd w0, w1, wzr, w2
    madd x0, x1, x2, x3
    madd x30, x29, x28, x27
    madd x0, x1, x2, xzr
    madd x0, xzr, x2, x3
    madd xzr, x0, xzr, x0
    madd xzr, xzr, xzr, xzr
    madd x5, x5, x5, x5
    madd x0, x1, xzr, x2
    msub w0, w1, w2, w3
    msub w30, w29, w28, w27
    msub w0, w1, w2, wzr
    msub w0, wzr, w2, w3
    msub wzr, w0, wzr, w0
    msub wzr, wzr, wzr, wzr
    msub w5, w5, w5, w5
    msub w0, w1, wzr, w2
    msub x0, x1, x2, x3
    msub x30, x29, x28, x27
    msub x0, x1, x2, xzr
    msub x0, xzr, x2, x3
    msub xzr, x0, xzr, x0
    msub xzr, xzr, xzr, xzr
    msub x5, x5, x5, x5
    msub x0, x1, xzr, x2

/* Unsigned long/high multiplication: fixed widths and explicit UMADDL addend. */
    umaddl x0, w1, w2, x3
    umaddl x30, w29, w28, x27
    umaddl x0, w1, w2, xzr
    umaddl xzr, wzr, wzr, xzr
    umaddl x5, w5, w5, x5
    umaddl x0, wzr, w2, x3
    umaddl x0, w1, wzr, x3
    umaddl xzr, w1, w2, x3
    umulh x0, x1, x2
    umulh x30, x29, x28
    umulh xzr, xzr, xzr
    umulh x5, x5, x5
    umulh x0, xzr, x2
    umulh x0, x1, xzr
    umulh xzr, x1, x2

/* Signed/unsigned division: W/X, ZR divisor, and legal overlaps. */
    sdiv w0, w1, w2
    sdiv w30, w29, w28
    sdiv w0, w1, wzr
    sdiv w0, wzr, w2
    sdiv wzr, w1, w2
    sdiv wzr, wzr, wzr
    sdiv w5, w5, w5
    sdiv w1, w2, w1
    sdiv x0, x1, x2
    sdiv x30, x29, x28
    sdiv x0, x1, xzr
    sdiv x0, xzr, x2
    sdiv xzr, x1, x2
    sdiv xzr, xzr, xzr
    sdiv x5, x5, x5
    sdiv x1, x2, x1
    udiv w0, w1, w2
    udiv w30, w29, w28
    udiv w0, w1, wzr
    udiv w0, wzr, w2
    udiv wzr, w1, w2
    udiv wzr, wzr, wzr
    udiv w5, w5, w5
    udiv w1, w2, w1
    udiv x0, x1, x2
    udiv x30, x29, x28
    udiv x0, x1, xzr
    udiv x0, xzr, x2
    udiv xzr, x1, x2
    udiv xzr, xzr, xzr
    udiv x5, x5, x5
    udiv x1, x2, x1

/* Byte/halfword indexed and register offsets; both encoded scale bits, canonical zero shifts. */
    ldrb w0, [x1, #-0x100]!
    ldrb w30, [x29, #0xff]!
    ldrb w0, [x1, #-0x1]!
    ldrb w0, [x1, #0x0]!
    ldrb w0, [x1, #0x1]!
    ldrb wzr, [sp, #0x0]!
    ldrb w0, [x1], #-0x100
    ldrb w30, [x29], #0xff
    ldrb w0, [x1], #-0x1
    ldrb w0, [x1], #0x0
    ldrb w0, [x1], #0x1
    ldrb wzr, [sp], #0x0
    ldrb w0, [x1, w2, uxtw]
    ldrb w0, [x1, w2, uxtw #0]
    ldrb wzr, [sp, wzr, uxtw]
    ldrb wzr, [sp, wzr, uxtw #0]
    ldrb w5, [x5, w5, uxtw]
    ldrb w30, [x29, w28, uxtw #0]
    ldrb w0, [x1, x2]
    ldrb w0, [x1, x2, lsl #0]
    ldrb wzr, [sp, xzr]
    ldrb wzr, [sp, xzr, lsl #0]
    ldrb w5, [x5, x5]
    ldrb w30, [x29, x28, lsl #0]
    ldrb w0, [x1, w2, sxtw]
    ldrb w0, [x1, w2, sxtw #0]
    ldrb wzr, [sp, wzr, sxtw]
    ldrb wzr, [sp, wzr, sxtw #0]
    ldrb w5, [x5, w5, sxtw]
    ldrb w30, [x29, w28, sxtw #0]
    ldrb w0, [x1, x2, sxtx]
    ldrb w0, [x1, x2, sxtx #0]
    ldrb wzr, [sp, xzr, sxtx]
    ldrb wzr, [sp, xzr, sxtx #0]
    ldrb w5, [x5, x5, sxtx]
    ldrb w30, [x29, x28, sxtx #0]
    strb w0, [x1, #-0x100]!
    strb w30, [x29, #0xff]!
    strb w0, [x1, #-0x1]!
    strb w0, [x1, #0x0]!
    strb w0, [x1, #0x1]!
    strb wzr, [sp, #0x0]!
    strb w0, [x1], #-0x100
    strb w30, [x29], #0xff
    strb w0, [x1], #-0x1
    strb w0, [x1], #0x0
    strb w0, [x1], #0x1
    strb wzr, [sp], #0x0
    strb w0, [x1, w2, uxtw]
    strb w0, [x1, w2, uxtw #0]
    strb wzr, [sp, wzr, uxtw]
    strb wzr, [sp, wzr, uxtw #0]
    strb w5, [x5, w5, uxtw]
    strb w30, [x29, w28, uxtw #0]
    strb w0, [x1, x2]
    strb w0, [x1, x2, lsl #0]
    strb wzr, [sp, xzr]
    strb wzr, [sp, xzr, lsl #0]
    strb w5, [x5, x5]
    strb w30, [x29, x28, lsl #0]
    strb w0, [x1, w2, sxtw]
    strb w0, [x1, w2, sxtw #0]
    strb wzr, [sp, wzr, sxtw]
    strb wzr, [sp, wzr, sxtw #0]
    strb w5, [x5, w5, sxtw]
    strb w30, [x29, w28, sxtw #0]
    strb w0, [x1, x2, sxtx]
    strb w0, [x1, x2, sxtx #0]
    strb wzr, [sp, xzr, sxtx]
    strb wzr, [sp, xzr, sxtx #0]
    strb w5, [x5, x5, sxtx]
    strb w30, [x29, x28, sxtx #0]
    ldrh w0, [x1, #-0x100]!
    ldrh w30, [x29, #0xff]!
    ldrh w0, [x1, #-0x1]!
    ldrh w0, [x1, #0x0]!
    ldrh w0, [x1, #0x1]!
    ldrh wzr, [sp, #0x0]!
    ldrh w0, [x1], #-0x100
    ldrh w30, [x29], #0xff
    ldrh w0, [x1], #-0x1
    ldrh w0, [x1], #0x0
    ldrh w0, [x1], #0x1
    ldrh wzr, [sp], #0x0
    ldrh w0, [x1, w2, uxtw]
    ldrh w0, [x1, w2, uxtw #1]
    ldrh wzr, [sp, wzr, uxtw]
    ldrh wzr, [sp, wzr, uxtw #1]
    ldrh w5, [x5, w5, uxtw]
    ldrh w30, [x29, w28, uxtw #1]
    ldrh w0, [x1, x2]
    ldrh w0, [x1, x2, lsl #1]
    ldrh wzr, [sp, xzr]
    ldrh wzr, [sp, xzr, lsl #1]
    ldrh w5, [x5, x5]
    ldrh w30, [x29, x28, lsl #1]
    ldrh w0, [x1, w2, sxtw]
    ldrh w0, [x1, w2, sxtw #1]
    ldrh wzr, [sp, wzr, sxtw]
    ldrh wzr, [sp, wzr, sxtw #1]
    ldrh w5, [x5, w5, sxtw]
    ldrh w30, [x29, w28, sxtw #1]
    ldrh w0, [x1, x2, sxtx]
    ldrh w0, [x1, x2, sxtx #1]
    ldrh wzr, [sp, xzr, sxtx]
    ldrh wzr, [sp, xzr, sxtx #1]
    ldrh w5, [x5, x5, sxtx]
    ldrh w30, [x29, x28, sxtx #1]
    strh w0, [x1, #-0x100]!
    strh w30, [x29, #0xff]!
    strh w0, [x1, #-0x1]!
    strh w0, [x1, #0x0]!
    strh w0, [x1, #0x1]!
    strh wzr, [sp, #0x0]!
    strh w0, [x1], #-0x100
    strh w30, [x29], #0xff
    strh w0, [x1], #-0x1
    strh w0, [x1], #0x0
    strh w0, [x1], #0x1
    strh wzr, [sp], #0x0
    strh w0, [x1, w2, uxtw]
    strh w0, [x1, w2, uxtw #1]
    strh wzr, [sp, wzr, uxtw]
    strh wzr, [sp, wzr, uxtw #1]
    strh w5, [x5, w5, uxtw]
    strh w30, [x29, w28, uxtw #1]
    strh w0, [x1, x2]
    strh w0, [x1, x2, lsl #1]
    strh wzr, [sp, xzr]
    strh wzr, [sp, xzr, lsl #1]
    strh w5, [x5, x5]
    strh w30, [x29, x28, lsl #1]
    strh w0, [x1, w2, sxtw]
    strh w0, [x1, w2, sxtw #1]
    strh wzr, [sp, wzr, sxtw]
    strh wzr, [sp, wzr, sxtw #1]
    strh w5, [x5, w5, sxtw]
    strh w30, [x29, w28, sxtw #1]
    strh w0, [x1, x2, sxtx]
    strh w0, [x1, x2, sxtx #1]
    strh wzr, [sp, xzr, sxtx]
    strh wzr, [sp, xzr, sxtx #1]
    strh w5, [x5, x5, sxtx]
    strh w30, [x29, x28, sxtx #1]

/* LDRSW unsigned offsets: X results, 32-bit memory, and imm12 scaled by four bytes. */
    ldrsw x0, [x1]
    ldrsw x0, [x1, #0x4]
    ldrsw x30, [x29, #0x3ffc]
    ldrsw x0, [x1, #0x2000]
    ldrsw x5, [x5]
    ldrsw x5, [x5, #0x4]
    ldrsw xzr, [x0, #0x4]
    ldrsw x0, [sp, #0x4]
    ldrsw xzr, [sp]
    ldrsw xzr, [sp, #0x3ffc]

/* Independently assembled FP/SIMD coverage controls. */
    ldr s0, [x1]
    ldr s0, [x0, #0x3ffc]
    ldr s31, [sp]
    ldr s30, [x29, #0x4]
    str s0, [x1]
    str s0, [x0, #0x3ffc]
    str s31, [sp]
    str s30, [x29, #0x4]
    ldr d0, [x1]
    ldr d0, [x0, #0x7ff8]
    ldr d31, [sp]
    ldr d30, [x29, #0x8]
    str d0, [x1]
    str d0, [x0, #0x7ff8]
    str d31, [sp]
    str d30, [x29, #0x8]
    ldr q0, [x1]
    ldr q0, [x0, #0xfff0]
    ldr q31, [sp]
    ldr q30, [x29, #0x10]
    str q0, [x1]
    str q0, [x0, #0xfff0]
    str q31, [sp]
    str q30, [x29, #0x10]

/* Independently assembled FP/SIMD coverage controls. */
    ldr s0, [x1, #0x0]!
    ldr s0, [x0, #-0x100]!
    ldr s31, [sp, #0x0]!
    ldr s30, [x29, #0xff]!
    ldr s0, [x1], #0x0
    ldr s0, [x0], #-0x100
    ldr s31, [sp], #0x0
    ldr s30, [x29], #0xff
    ldur s0, [x1]
    ldur s0, [x0, #-0x100]
    ldur s31, [sp]
    ldur s30, [x29, #0xff]
    str s0, [x1, #0x0]!
    str s0, [x0, #-0x100]!
    str s31, [sp, #0x0]!
    str s30, [x29, #0xff]!
    str s0, [x1], #0x0
    str s0, [x0], #-0x100
    str s31, [sp], #0x0
    str s30, [x29], #0xff
    stur s0, [x1]
    stur s0, [x0, #-0x100]
    stur s31, [sp]
    stur s30, [x29, #0xff]
    ldr d0, [x1, #0x0]!
    ldr d0, [x0, #-0x100]!
    ldr d31, [sp, #0x0]!
    ldr d30, [x29, #0xff]!
    ldr d0, [x1], #0x0
    ldr d0, [x0], #-0x100
    ldr d31, [sp], #0x0
    ldr d30, [x29], #0xff
    ldur d0, [x1]
    ldur d0, [x0, #-0x100]
    ldur d31, [sp]
    ldur d30, [x29, #0xff]
    str d0, [x1, #0x0]!
    str d0, [x0, #-0x100]!
    str d31, [sp, #0x0]!
    str d30, [x29, #0xff]!
    str d0, [x1], #0x0
    str d0, [x0], #-0x100
    str d31, [sp], #0x0
    str d30, [x29], #0xff
    stur d0, [x1]
    stur d0, [x0, #-0x100]
    stur d31, [sp]
    stur d30, [x29, #0xff]
    ldr q0, [x1, #0x0]!
    ldr q0, [x0, #-0x100]!
    ldr q31, [sp, #0x0]!
    ldr q30, [x29, #0xff]!
    ldr q0, [x1], #0x0
    ldr q0, [x0], #-0x100
    ldr q31, [sp], #0x0
    ldr q30, [x29], #0xff
    ldur q0, [x1]
    ldur q0, [x0, #-0x100]
    ldur q31, [sp]
    ldur q30, [x29, #0xff]
    str q0, [x1, #0x0]!
    str q0, [x0, #-0x100]!
    str q31, [sp, #0x0]!
    str q30, [x29, #0xff]!
    str q0, [x1], #0x0
    str q0, [x0], #-0x100
    str q31, [sp], #0x0
    str q30, [x29], #0xff
    stur q0, [x1]
    stur q0, [x0, #-0x100]
    stur q31, [sp]
    stur q30, [x29, #0xff]

/* Independently assembled FP/SIMD coverage controls. */
    ldr s0, [x1, w2, uxtw]
    ldr s0, [x0, w0, uxtw #2]
    ldr s31, [sp, wzr, uxtw]
    ldr s30, [x29, w28, uxtw #2]
    ldr s0, [x1, x2]
    ldr s0, [x0, x0, lsl #2]
    ldr s31, [sp, xzr]
    ldr s30, [x29, x28, lsl #2]
    ldr s0, [x1, w2, sxtw]
    ldr s0, [x0, w0, sxtw #2]
    ldr s31, [sp, wzr, sxtw]
    ldr s30, [x29, w28, sxtw #2]
    ldr s0, [x1, x2, sxtx]
    ldr s0, [x0, x0, sxtx #2]
    ldr s31, [sp, xzr, sxtx]
    ldr s30, [x29, x28, sxtx #2]
    str s0, [x1, w2, uxtw]
    str s0, [x0, w0, uxtw #2]
    str s31, [sp, wzr, uxtw]
    str s30, [x29, w28, uxtw #2]
    str s0, [x1, x2]
    str s0, [x0, x0, lsl #2]
    str s31, [sp, xzr]
    str s30, [x29, x28, lsl #2]
    str s0, [x1, w2, sxtw]
    str s0, [x0, w0, sxtw #2]
    str s31, [sp, wzr, sxtw]
    str s30, [x29, w28, sxtw #2]
    str s0, [x1, x2, sxtx]
    str s0, [x0, x0, sxtx #2]
    str s31, [sp, xzr, sxtx]
    str s30, [x29, x28, sxtx #2]
    ldr d0, [x1, w2, uxtw]
    ldr d0, [x0, w0, uxtw #3]
    ldr d31, [sp, wzr, uxtw]
    ldr d30, [x29, w28, uxtw #3]
    ldr d0, [x1, x2]
    ldr d0, [x0, x0, lsl #3]
    ldr d31, [sp, xzr]
    ldr d30, [x29, x28, lsl #3]
    ldr d0, [x1, w2, sxtw]
    ldr d0, [x0, w0, sxtw #3]
    ldr d31, [sp, wzr, sxtw]
    ldr d30, [x29, w28, sxtw #3]
    ldr d0, [x1, x2, sxtx]
    ldr d0, [x0, x0, sxtx #3]
    ldr d31, [sp, xzr, sxtx]
    ldr d30, [x29, x28, sxtx #3]
    str d0, [x1, w2, uxtw]
    str d0, [x0, w0, uxtw #3]
    str d31, [sp, wzr, uxtw]
    str d30, [x29, w28, uxtw #3]
    str d0, [x1, x2]
    str d0, [x0, x0, lsl #3]
    str d31, [sp, xzr]
    str d30, [x29, x28, lsl #3]
    str d0, [x1, w2, sxtw]
    str d0, [x0, w0, sxtw #3]
    str d31, [sp, wzr, sxtw]
    str d30, [x29, w28, sxtw #3]
    str d0, [x1, x2, sxtx]
    str d0, [x0, x0, sxtx #3]
    str d31, [sp, xzr, sxtx]
    str d30, [x29, x28, sxtx #3]
    ldr q0, [x1, w2, uxtw]
    ldr q0, [x0, w0, uxtw #4]
    ldr q31, [sp, wzr, uxtw]
    ldr q30, [x29, w28, uxtw #4]
    ldr q0, [x1, x2]
    ldr q0, [x0, x0, lsl #4]
    ldr q31, [sp, xzr]
    ldr q30, [x29, x28, lsl #4]
    ldr q0, [x1, w2, sxtw]
    ldr q0, [x0, w0, sxtw #4]
    ldr q31, [sp, wzr, sxtw]
    ldr q30, [x29, w28, sxtw #4]
    ldr q0, [x1, x2, sxtx]
    ldr q0, [x0, x0, sxtx #4]
    ldr q31, [sp, xzr, sxtx]
    ldr q30, [x29, x28, sxtx #4]
    str q0, [x1, w2, uxtw]
    str q0, [x0, w0, uxtw #4]
    str q31, [sp, wzr, uxtw]
    str q30, [x29, w28, uxtw #4]
    str q0, [x1, x2]
    str q0, [x0, x0, lsl #4]
    str q31, [sp, xzr]
    str q30, [x29, x28, lsl #4]
    str q0, [x1, w2, sxtw]
    str q0, [x0, w0, sxtw #4]
    str q31, [sp, wzr, sxtw]
    str q30, [x29, w28, sxtw #4]
    str q0, [x1, x2, sxtx]
    str q0, [x0, x0, sxtx #4]
    str q31, [sp, xzr, sxtx]
    str q30, [x29, x28, sxtx #4]

/* Independently assembled FP/SIMD coverage controls. */
    ldp d0, d1, [x2]
    ldp d0, d1, [x0, #-0x200]
    ldp d30, d31, [sp, #0x1f8]
    ldp d31, d0, [sp]
    ldp d5, d6, [x5, #0x8]
    ldp d0, d31, [sp, #-0x8]
    stp d0, d1, [x2]
    stp d0, d1, [x0, #-0x200]
    stp d30, d31, [sp, #0x1f8]
    stp d31, d0, [sp]
    stp d5, d5, [x5, #0x8]
    stp d0, d31, [sp, #-0x8]
    ldp q0, q1, [x2]
    ldp q0, q1, [x0, #-0x400]
    ldp q30, q31, [sp, #0x3f0]
    ldp q31, q0, [sp]
    ldp q5, q6, [x5, #0x10]
    ldp q0, q31, [sp, #-0x10]
    stp q0, q1, [x2]
    stp q0, q1, [x0, #-0x400]
    stp q30, q31, [sp, #0x3f0]
    stp q31, q0, [sp]
    stp q5, q5, [x5, #0x10]
    stp q0, q31, [sp, #-0x10]

/* Independently assembled FP/SIMD coverage controls. */
    fmov w0, s1
    fmov w30, s29
    fmov wzr, s0
    fmov w0, s31
    fmov wzr, s31
    fmov w5, s5
    fmov s0, w1
    fmov s30, w29
    fmov s31, w0
    fmov s0, wzr
    fmov s31, wzr
    fmov s5, w5
    fmov x0, d1
    fmov x30, d29
    fmov xzr, d0
    fmov x0, d31
    fmov xzr, d31
    fmov x5, d5
    fmov d0, x1
    fmov d30, x29
    fmov d31, x0
    fmov d0, xzr
    fmov d31, xzr
    fmov d5, x5

/* Independently assembled FP/SIMD coverage controls. */
    fadd s0, s1, s2
    fadd s30, s29, s28
    fadd s31, s1, s2
    fadd s0, s31, s2
    fadd s0, s1, s31
    fadd s31, s31, s31
    fadd s5, s5, s5
    fadd s0, s0, s0
    fadd d0, d1, d2
    fadd d30, d29, d28
    fadd d31, d1, d2
    fadd d0, d31, d2
    fadd d0, d1, d31
    fadd d31, d31, d31
    fadd d5, d5, d5
    fadd d0, d0, d0
    fmul s0, s1, s2
    fmul s30, s29, s28
    fmul s31, s1, s2
    fmul s0, s31, s2
    fmul s0, s1, s31
    fmul s31, s31, s31
    fmul s5, s5, s5
    fmul s0, s0, s0
    fmul d0, d1, d2
    fmul d30, d29, d28
    fmul d31, d1, d2
    fmul d0, d31, d2
    fmul d0, d1, d31
    fmul d31, d31, d31
    fmul d5, d5, d5
    fmul d0, d0, d0

/* Independently assembled FP/SIMD coverage controls. */
    scvtf s0, w1
    scvtf s31, w0
    scvtf s0, wzr
    scvtf s31, wzr
    scvtf s7, w7
    scvtf s15, w16
    scvtf d0, w1
    scvtf d31, w0
    scvtf d0, wzr
    scvtf d31, wzr
    scvtf d7, w7
    scvtf d15, w16
    scvtf s0, x1
    scvtf s31, x0
    scvtf s0, xzr
    scvtf s31, xzr
    scvtf s7, x7
    scvtf s15, x16
    scvtf d0, x1
    scvtf d31, x0
    scvtf d0, xzr
    scvtf d31, xzr
    scvtf d7, x7
    scvtf d15, x16
    ucvtf s0, w1
    ucvtf s31, w0
    ucvtf s0, wzr
    ucvtf s31, wzr
    ucvtf s7, w7
    ucvtf s15, w16
    ucvtf d0, w1
    ucvtf d31, w0
    ucvtf d0, wzr
    ucvtf d31, wzr
    ucvtf d7, w7
    ucvtf d15, w16
    ucvtf s0, x1
    ucvtf s31, x0
    ucvtf s0, xzr
    ucvtf s31, xzr
    ucvtf s7, x7
    ucvtf s15, x16
    ucvtf d0, x1
    ucvtf d31, x0
    ucvtf d0, xzr
    ucvtf d31, xzr
    ucvtf d7, x7
    ucvtf d15, x16
    fcvtzs w0, s1
    fcvtzs wzr, s0
    fcvtzs w0, s31
    fcvtzs wzr, s31
    fcvtzs w7, s7
    fcvtzs w15, s16
    fcvtzs w0, d1
    fcvtzs wzr, d0
    fcvtzs w0, d31
    fcvtzs wzr, d31
    fcvtzs w7, d7
    fcvtzs w15, d16
    fcvtzs x0, s1
    fcvtzs xzr, s0
    fcvtzs x0, s31
    fcvtzs xzr, s31
    fcvtzs x7, s7
    fcvtzs x15, s16
    fcvtzs x0, d1
    fcvtzs xzr, d0
    fcvtzs x0, d31
    fcvtzs xzr, d31
    fcvtzs x7, d7
    fcvtzs x15, d16

/* Independently assembled FP/SIMD coverage controls. */
    scvtf s0, s1
    scvtf s31, s0
    scvtf s0, s31
    scvtf s31, s31
    scvtf s7, s7
    scvtf s15, s16
    scvtf d0, d1
    scvtf d31, d0
    scvtf d0, d31
    scvtf d31, d31
    scvtf d7, d7
    scvtf d15, d16
    ucvtf s0, s1
    ucvtf s31, s0
    ucvtf s0, s31
    ucvtf s31, s31
    ucvtf s7, s7
    ucvtf s15, s16
    ucvtf d0, d1
    ucvtf d31, d0
    ucvtf d0, d31
    ucvtf d31, d31
    ucvtf d7, d7
    ucvtf d15, d16
    fcvtzs s0, s1
    fcvtzs s31, s0
    fcvtzs s0, s31
    fcvtzs s31, s31
    fcvtzs s7, s7
    fcvtzs s15, s16
    fcvtzs d0, d1
    fcvtzs d31, d0
    fcvtzs d0, d31
    fcvtzs d31, d31
    fcvtzs d7, d7
    fcvtzs d15, d16

/* Independently assembled FP/SIMD coverage controls. */
    scvtf v0.2s, v1.2s
    scvtf v31.2s, v0.2s
    scvtf v0.2s, v31.2s
    scvtf v31.2s, v31.2s
    scvtf v7.2s, v7.2s
    scvtf v15.2s, v16.2s
    scvtf v0.4s, v1.4s
    scvtf v31.4s, v0.4s
    scvtf v0.4s, v31.4s
    scvtf v31.4s, v31.4s
    scvtf v7.4s, v7.4s
    scvtf v15.4s, v16.4s
    scvtf v0.2d, v1.2d
    scvtf v31.2d, v0.2d
    scvtf v0.2d, v31.2d
    scvtf v31.2d, v31.2d
    scvtf v7.2d, v7.2d
    scvtf v15.2d, v16.2d
    ucvtf v0.2s, v1.2s
    ucvtf v31.2s, v0.2s
    ucvtf v0.2s, v31.2s
    ucvtf v31.2s, v31.2s
    ucvtf v7.2s, v7.2s
    ucvtf v15.2s, v16.2s
    ucvtf v0.4s, v1.4s
    ucvtf v31.4s, v0.4s
    ucvtf v0.4s, v31.4s
    ucvtf v31.4s, v31.4s
    ucvtf v7.4s, v7.4s
    ucvtf v15.4s, v16.4s
    ucvtf v0.2d, v1.2d
    ucvtf v31.2d, v0.2d
    ucvtf v0.2d, v31.2d
    ucvtf v31.2d, v31.2d
    ucvtf v7.2d, v7.2d
    ucvtf v15.2d, v16.2d
    fcvtzs v0.2s, v1.2s
    fcvtzs v31.2s, v0.2s
    fcvtzs v0.2s, v31.2s
    fcvtzs v31.2s, v31.2s
    fcvtzs v7.2s, v7.2s
    fcvtzs v15.2s, v16.2s
    fcvtzs v0.4s, v1.4s
    fcvtzs v31.4s, v0.4s
    fcvtzs v0.4s, v31.4s
    fcvtzs v31.4s, v31.4s
    fcvtzs v7.4s, v7.4s
    fcvtzs v15.4s, v16.4s
    fcvtzs v0.2d, v1.2d
    fcvtzs v31.2d, v0.2d
    fcvtzs v0.2d, v31.2d
    fcvtzs v31.2d, v31.2d
    fcvtzs v7.2d, v7.2d
    fcvtzs v15.2d, v16.2d

/* Independently assembled FP/SIMD coverage controls. */
    movi v0.2s, #0x0
    movi v31.2s, #0x1
    movi v7.2s, #0x1f
    movi v16.2s, #0x20
    movi v1.2s, #0x7f
    movi v30.2s, #0x80
    movi v15.2s, #0xaa
    movi v31.2s, #0xff
    movi v0.2s, #0x0, lsl #8
    movi v31.2s, #0x1, lsl #8
    movi v7.2s, #0x1f, lsl #8
    movi v16.2s, #0x20, lsl #8
    movi v1.2s, #0x7f, lsl #8
    movi v30.2s, #0x80, lsl #8
    movi v15.2s, #0xaa, lsl #8
    movi v31.2s, #0xff, lsl #8
    movi v0.2s, #0x0, lsl #16
    movi v31.2s, #0x1, lsl #16
    movi v7.2s, #0x1f, lsl #16
    movi v16.2s, #0x20, lsl #16
    movi v1.2s, #0x7f, lsl #16
    movi v30.2s, #0x80, lsl #16
    movi v15.2s, #0xaa, lsl #16
    movi v31.2s, #0xff, lsl #16
    movi v0.2s, #0x0, lsl #24
    movi v31.2s, #0x1, lsl #24
    movi v7.2s, #0x1f, lsl #24
    movi v16.2s, #0x20, lsl #24
    movi v1.2s, #0x7f, lsl #24
    movi v30.2s, #0x80, lsl #24
    movi v15.2s, #0xaa, lsl #24
    movi v31.2s, #0xff, lsl #24
    movi v0.4h, #0x0
    movi v31.4h, #0x1
    movi v7.4h, #0x1f
    movi v16.4h, #0x20
    movi v1.4h, #0x7f
    movi v30.4h, #0x80
    movi v15.4h, #0xaa
    movi v31.4h, #0xff
    movi v0.4h, #0x0, lsl #8
    movi v31.4h, #0x1, lsl #8
    movi v7.4h, #0x1f, lsl #8
    movi v16.4h, #0x20, lsl #8
    movi v1.4h, #0x7f, lsl #8
    movi v30.4h, #0x80, lsl #8
    movi v15.4h, #0xaa, lsl #8
    movi v31.4h, #0xff, lsl #8
    movi v0.2s, #0x0, msl #8
    movi v31.2s, #0x1, msl #8
    movi v7.2s, #0x1f, msl #8
    movi v16.2s, #0x20, msl #8
    movi v1.2s, #0x7f, msl #8
    movi v30.2s, #0x80, msl #8
    movi v15.2s, #0xaa, msl #8
    movi v31.2s, #0xff, msl #8
    movi v0.2s, #0x0, msl #16
    movi v31.2s, #0x1, msl #16
    movi v7.2s, #0x1f, msl #16
    movi v16.2s, #0x20, msl #16
    movi v1.2s, #0x7f, msl #16
    movi v30.2s, #0x80, msl #16
    movi v15.2s, #0xaa, msl #16
    movi v31.2s, #0xff, msl #16
    movi v0.8b, #0x0
    movi v31.8b, #0x1
    movi v7.8b, #0x1f
    movi v16.8b, #0x20
    movi v1.8b, #0x7f
    movi v30.8b, #0x80
    movi v15.8b, #0xaa
    movi v31.8b, #0xff
    mvni v0.2s, #0x0
    mvni v31.2s, #0x1
    mvni v7.2s, #0x1f
    mvni v16.2s, #0x20
    mvni v1.2s, #0x7f
    mvni v30.2s, #0x80
    mvni v15.2s, #0xaa
    mvni v31.2s, #0xff
    mvni v0.2s, #0x0, lsl #8
    mvni v31.2s, #0x1, lsl #8
    mvni v7.2s, #0x1f, lsl #8
    mvni v16.2s, #0x20, lsl #8
    mvni v1.2s, #0x7f, lsl #8
    mvni v30.2s, #0x80, lsl #8
    mvni v15.2s, #0xaa, lsl #8
    mvni v31.2s, #0xff, lsl #8
    mvni v0.2s, #0x0, lsl #16
    mvni v31.2s, #0x1, lsl #16
    mvni v7.2s, #0x1f, lsl #16
    mvni v16.2s, #0x20, lsl #16
    mvni v1.2s, #0x7f, lsl #16
    mvni v30.2s, #0x80, lsl #16
    mvni v15.2s, #0xaa, lsl #16
    mvni v31.2s, #0xff, lsl #16
    mvni v0.2s, #0x0, lsl #24
    mvni v31.2s, #0x1, lsl #24
    mvni v7.2s, #0x1f, lsl #24
    mvni v16.2s, #0x20, lsl #24
    mvni v1.2s, #0x7f, lsl #24
    mvni v30.2s, #0x80, lsl #24
    mvni v15.2s, #0xaa, lsl #24
    mvni v31.2s, #0xff, lsl #24
    mvni v0.4h, #0x0
    mvni v31.4h, #0x1
    mvni v7.4h, #0x1f
    mvni v16.4h, #0x20
    mvni v1.4h, #0x7f
    mvni v30.4h, #0x80
    mvni v15.4h, #0xaa
    mvni v31.4h, #0xff
    mvni v0.4h, #0x0, lsl #8
    mvni v31.4h, #0x1, lsl #8
    mvni v7.4h, #0x1f, lsl #8
    mvni v16.4h, #0x20, lsl #8
    mvni v1.4h, #0x7f, lsl #8
    mvni v30.4h, #0x80, lsl #8
    mvni v15.4h, #0xaa, lsl #8
    mvni v31.4h, #0xff, lsl #8
    mvni v0.2s, #0x0, msl #8
    mvni v31.2s, #0x1, msl #8
    mvni v7.2s, #0x1f, msl #8
    mvni v16.2s, #0x20, msl #8
    mvni v1.2s, #0x7f, msl #8
    mvni v30.2s, #0x80, msl #8
    mvni v15.2s, #0xaa, msl #8
    mvni v31.2s, #0xff, msl #8
    mvni v0.2s, #0x0, msl #16
    mvni v31.2s, #0x1, msl #16
    mvni v7.2s, #0x1f, msl #16
    mvni v16.2s, #0x20, msl #16
    mvni v1.2s, #0x7f, msl #16
    mvni v30.2s, #0x80, msl #16
    mvni v15.2s, #0xaa, msl #16
    mvni v31.2s, #0xff, msl #16
    movi d0, #0x0
    movi d31, #0xff
    movi d7, #0xffffffffff
    movi d16, #0xff0000000000
    movi d1, #0xffffffffffffff
    movi d30, #0xff00000000000000
    movi d15, #0xff00ff00ff00ff00
    movi d31, #0xffffffffffffffff
    movi v0.4s, #0x0
    movi v31.4s, #0x1
    movi v7.4s, #0x1f
    movi v16.4s, #0x20
    movi v1.4s, #0x7f
    movi v30.4s, #0x80
    movi v15.4s, #0xaa
    movi v31.4s, #0xff
    movi v0.4s, #0x0, lsl #8
    movi v31.4s, #0x1, lsl #8
    movi v7.4s, #0x1f, lsl #8
    movi v16.4s, #0x20, lsl #8
    movi v1.4s, #0x7f, lsl #8
    movi v30.4s, #0x80, lsl #8
    movi v15.4s, #0xaa, lsl #8
    movi v31.4s, #0xff, lsl #8
    movi v0.4s, #0x0, lsl #16
    movi v31.4s, #0x1, lsl #16
    movi v7.4s, #0x1f, lsl #16
    movi v16.4s, #0x20, lsl #16
    movi v1.4s, #0x7f, lsl #16
    movi v30.4s, #0x80, lsl #16
    movi v15.4s, #0xaa, lsl #16
    movi v31.4s, #0xff, lsl #16
    movi v0.4s, #0x0, lsl #24
    movi v31.4s, #0x1, lsl #24
    movi v7.4s, #0x1f, lsl #24
    movi v16.4s, #0x20, lsl #24
    movi v1.4s, #0x7f, lsl #24
    movi v30.4s, #0x80, lsl #24
    movi v15.4s, #0xaa, lsl #24
    movi v31.4s, #0xff, lsl #24
    movi v0.8h, #0x0
    movi v31.8h, #0x1
    movi v7.8h, #0x1f
    movi v16.8h, #0x20
    movi v1.8h, #0x7f
    movi v30.8h, #0x80
    movi v15.8h, #0xaa
    movi v31.8h, #0xff
    movi v0.8h, #0x0, lsl #8
    movi v31.8h, #0x1, lsl #8
    movi v7.8h, #0x1f, lsl #8
    movi v16.8h, #0x20, lsl #8
    movi v1.8h, #0x7f, lsl #8
    movi v30.8h, #0x80, lsl #8
    movi v15.8h, #0xaa, lsl #8
    movi v31.8h, #0xff, lsl #8
    movi v0.4s, #0x0, msl #8
    movi v31.4s, #0x1, msl #8
    movi v7.4s, #0x1f, msl #8
    movi v16.4s, #0x20, msl #8
    movi v1.4s, #0x7f, msl #8
    movi v30.4s, #0x80, msl #8
    movi v15.4s, #0xaa, msl #8
    movi v31.4s, #0xff, msl #8
    movi v0.4s, #0x0, msl #16
    movi v31.4s, #0x1, msl #16
    movi v7.4s, #0x1f, msl #16
    movi v16.4s, #0x20, msl #16
    movi v1.4s, #0x7f, msl #16
    movi v30.4s, #0x80, msl #16
    movi v15.4s, #0xaa, msl #16
    movi v31.4s, #0xff, msl #16
    movi v0.16b, #0x0
    movi v31.16b, #0x1
    movi v7.16b, #0x1f
    movi v16.16b, #0x20
    movi v1.16b, #0x7f
    movi v30.16b, #0x80
    movi v15.16b, #0xaa
    movi v31.16b, #0xff
    mvni v0.4s, #0x0
    mvni v31.4s, #0x1
    mvni v7.4s, #0x1f
    mvni v16.4s, #0x20
    mvni v1.4s, #0x7f
    mvni v30.4s, #0x80
    mvni v15.4s, #0xaa
    mvni v31.4s, #0xff
    mvni v0.4s, #0x0, lsl #8
    mvni v31.4s, #0x1, lsl #8
    mvni v7.4s, #0x1f, lsl #8
    mvni v16.4s, #0x20, lsl #8
    mvni v1.4s, #0x7f, lsl #8
    mvni v30.4s, #0x80, lsl #8
    mvni v15.4s, #0xaa, lsl #8
    mvni v31.4s, #0xff, lsl #8
    mvni v0.4s, #0x0, lsl #16
    mvni v31.4s, #0x1, lsl #16
    mvni v7.4s, #0x1f, lsl #16
    mvni v16.4s, #0x20, lsl #16
    mvni v1.4s, #0x7f, lsl #16
    mvni v30.4s, #0x80, lsl #16
    mvni v15.4s, #0xaa, lsl #16
    mvni v31.4s, #0xff, lsl #16
    mvni v0.4s, #0x0, lsl #24
    mvni v31.4s, #0x1, lsl #24
    mvni v7.4s, #0x1f, lsl #24
    mvni v16.4s, #0x20, lsl #24
    mvni v1.4s, #0x7f, lsl #24
    mvni v30.4s, #0x80, lsl #24
    mvni v15.4s, #0xaa, lsl #24
    mvni v31.4s, #0xff, lsl #24
    mvni v0.8h, #0x0
    mvni v31.8h, #0x1
    mvni v7.8h, #0x1f
    mvni v16.8h, #0x20
    mvni v1.8h, #0x7f
    mvni v30.8h, #0x80
    mvni v15.8h, #0xaa
    mvni v31.8h, #0xff
    mvni v0.8h, #0x0, lsl #8
    mvni v31.8h, #0x1, lsl #8
    mvni v7.8h, #0x1f, lsl #8
    mvni v16.8h, #0x20, lsl #8
    mvni v1.8h, #0x7f, lsl #8
    mvni v30.8h, #0x80, lsl #8
    mvni v15.8h, #0xaa, lsl #8
    mvni v31.8h, #0xff, lsl #8
    mvni v0.4s, #0x0, msl #8
    mvni v31.4s, #0x1, msl #8
    mvni v7.4s, #0x1f, msl #8
    mvni v16.4s, #0x20, msl #8
    mvni v1.4s, #0x7f, msl #8
    mvni v30.4s, #0x80, msl #8
    mvni v15.4s, #0xaa, msl #8
    mvni v31.4s, #0xff, msl #8
    mvni v0.4s, #0x0, msl #16
    mvni v31.4s, #0x1, msl #16
    mvni v7.4s, #0x1f, msl #16
    mvni v16.4s, #0x20, msl #16
    mvni v1.4s, #0x7f, msl #16
    mvni v30.4s, #0x80, msl #16
    mvni v15.4s, #0xaa, msl #16
    mvni v31.4s, #0xff, msl #16
    movi v0.2d, #0x0
    movi v31.2d, #0xff
    movi v7.2d, #0xffffffffff
    movi v16.2d, #0xff0000000000
    movi v1.2d, #0xffffffffffffff
    movi v30.2d, #0xff00000000000000
    movi v15.2d, #0xff00ff00ff00ff00
    movi v31.2d, #0xffffffffffffffff

/* Independently assembled FP/SIMD coverage controls. */
    add v0.8b, v1.8b, v2.8b
    add v31.8b, v0.8b, v30.8b
    add v0.8b, v31.8b, v1.8b
    add v1.8b, v0.8b, v31.8b
    add v31.8b, v31.8b, v31.8b
    add v7.8b, v7.8b, v7.8b
    add v0.4h, v1.4h, v2.4h
    add v31.4h, v0.4h, v30.4h
    add v0.4h, v31.4h, v1.4h
    add v1.4h, v0.4h, v31.4h
    add v31.4h, v31.4h, v31.4h
    add v7.4h, v7.4h, v7.4h
    add v0.2s, v1.2s, v2.2s
    add v31.2s, v0.2s, v30.2s
    add v0.2s, v31.2s, v1.2s
    add v1.2s, v0.2s, v31.2s
    add v31.2s, v31.2s, v31.2s
    add v7.2s, v7.2s, v7.2s
    add v0.16b, v1.16b, v2.16b
    add v31.16b, v0.16b, v30.16b
    add v0.16b, v31.16b, v1.16b
    add v1.16b, v0.16b, v31.16b
    add v31.16b, v31.16b, v31.16b
    add v7.16b, v7.16b, v7.16b
    add v0.8h, v1.8h, v2.8h
    add v31.8h, v0.8h, v30.8h
    add v0.8h, v31.8h, v1.8h
    add v1.8h, v0.8h, v31.8h
    add v31.8h, v31.8h, v31.8h
    add v7.8h, v7.8h, v7.8h
    add v0.4s, v1.4s, v2.4s
    add v31.4s, v0.4s, v30.4s
    add v0.4s, v31.4s, v1.4s
    add v1.4s, v0.4s, v31.4s
    add v31.4s, v31.4s, v31.4s
    add v7.4s, v7.4s, v7.4s
    add v0.2d, v1.2d, v2.2d
    add v31.2d, v0.2d, v30.2d
    add v0.2d, v31.2d, v1.2d
    add v1.2d, v0.2d, v31.2d
    add v31.2d, v31.2d, v31.2d
    add v7.2d, v7.2d, v7.2d

/* Independently assembled FP/SIMD coverage controls. */
    addv b0, v1.8b
    addv b31, v0.8b
    addv b0, v31.8b
    addv b31, v31.8b
    addv b7, v7.8b
    addv b15, v16.8b
    addv h0, v1.4h
    addv h31, v0.4h
    addv h0, v31.4h
    addv h31, v31.4h
    addv h7, v7.4h
    addv h15, v16.4h
    addv b0, v1.16b
    addv b31, v0.16b
    addv b0, v31.16b
    addv b31, v31.16b
    addv b7, v7.16b
    addv b15, v16.16b
    addv h0, v1.8h
    addv h31, v0.8h
    addv h0, v31.8h
    addv h31, v31.8h
    addv h7, v7.8h
    addv h15, v16.8h
    addv s0, v1.4s
    addv s31, v0.4s
    addv s0, v31.4s
    addv s31, v31.4s
    addv s7, v7.4s
    addv s15, v16.4s

/* Independently assembled FP/SIMD coverage controls. */
    addp d0, v1.2d
    addp d31, v0.2d
    addp d0, v31.2d
    addp d31, v31.2d
    addp d7, v7.2d
    addp d15, v16.2d

/* Independently assembled FP/SIMD coverage controls. */
    sshll v0.8h, v1.8b, #0x0
    sshll v31.8h, v0.8b, #0x7
    sshll v0.8h, v31.8b, #0x1
    sshll v31.8h, v31.8b, #0x4
    sshll v7.8h, v7.8b, #0x7
    sshll v15.8h, v16.8b, #0x0
    sshll2 v0.8h, v1.16b, #0x0
    sshll2 v31.8h, v0.16b, #0x7
    sshll2 v0.8h, v31.16b, #0x1
    sshll2 v31.8h, v31.16b, #0x4
    sshll2 v7.8h, v7.16b, #0x7
    sshll2 v15.8h, v16.16b, #0x0
    ushll v0.8h, v1.8b, #0x0
    ushll v31.8h, v0.8b, #0x7
    ushll v0.8h, v31.8b, #0x1
    ushll v31.8h, v31.8b, #0x4
    ushll v7.8h, v7.8b, #0x7
    ushll v15.8h, v16.8b, #0x0
    ushll2 v0.8h, v1.16b, #0x0
    ushll2 v31.8h, v0.16b, #0x7
    ushll2 v0.8h, v31.16b, #0x1
    ushll2 v31.8h, v31.16b, #0x4
    ushll2 v7.8h, v7.16b, #0x7
    ushll2 v15.8h, v16.16b, #0x0

/* Independently assembled FP/SIMD coverage controls. */
    sshll v0.4s, v1.4h, #0x0
    sshll v31.4s, v0.4h, #0xf
    sshll v0.4s, v31.4h, #0x1
    sshll v31.4s, v31.4h, #0x8
    sshll v7.4s, v7.4h, #0xf
    sshll v15.4s, v16.4h, #0x0
    sshll2 v0.4s, v1.8h, #0x0
    sshll2 v31.4s, v0.8h, #0xf
    sshll2 v0.4s, v31.8h, #0x1
    sshll2 v31.4s, v31.8h, #0x8
    sshll2 v7.4s, v7.8h, #0xf
    sshll2 v15.4s, v16.8h, #0x0
    ushll v0.4s, v1.4h, #0x0
    ushll v31.4s, v0.4h, #0xf
    ushll v0.4s, v31.4h, #0x1
    ushll v31.4s, v31.4h, #0x8
    ushll v7.4s, v7.4h, #0xf
    ushll v15.4s, v16.4h, #0x0
    ushll2 v0.4s, v1.8h, #0x0
    ushll2 v31.4s, v0.8h, #0xf
    ushll2 v0.4s, v31.8h, #0x1
    ushll2 v31.4s, v31.8h, #0x8
    ushll2 v7.4s, v7.8h, #0xf
    ushll2 v15.4s, v16.8h, #0x0

/* Independently assembled FP/SIMD coverage controls. */
    sshll v0.2d, v1.2s, #0x0
    sshll v31.2d, v0.2s, #0x1f
    sshll v0.2d, v31.2s, #0x1
    sshll v31.2d, v31.2s, #0x10
    sshll v7.2d, v7.2s, #0x1f
    sshll v15.2d, v16.2s, #0x0
    sshll2 v0.2d, v1.4s, #0x0
    sshll2 v31.2d, v0.4s, #0x1f
    sshll2 v0.2d, v31.4s, #0x1
    sshll2 v31.2d, v31.4s, #0x10
    sshll2 v7.2d, v7.4s, #0x1f
    sshll2 v15.2d, v16.4s, #0x0
    ushll v0.2d, v1.2s, #0x0
    ushll v31.2d, v0.2s, #0x1f
    ushll v0.2d, v31.2s, #0x1
    ushll v31.2d, v31.2s, #0x10
    ushll v7.2d, v7.2s, #0x1f
    ushll v15.2d, v16.2s, #0x0
    ushll2 v0.2d, v1.4s, #0x0
    ushll2 v31.2d, v0.4s, #0x1f
    ushll2 v0.2d, v31.4s, #0x1
    ushll2 v31.2d, v31.4s, #0x10
    ushll2 v7.2d, v7.4s, #0x1f
    ushll2 v15.2d, v16.4s, #0x0

/* Independently assembled FP/SIMD coverage controls. */
    uaddw v0.8h, v1.8h, v2.8b
    uaddw v31.8h, v0.8h, v30.8b
    uaddw v0.8h, v31.8h, v1.8b
    uaddw v1.8h, v0.8h, v31.8b
    uaddw v31.8h, v31.8h, v31.8b
    uaddw v7.8h, v7.8h, v7.8b
    uaddw v0.4s, v1.4s, v2.4h
    uaddw v31.4s, v0.4s, v30.4h
    uaddw v0.4s, v31.4s, v1.4h
    uaddw v1.4s, v0.4s, v31.4h
    uaddw v31.4s, v31.4s, v31.4h
    uaddw v7.4s, v7.4s, v7.4h
    uaddw v0.2d, v1.2d, v2.2s
    uaddw v31.2d, v0.2d, v30.2s
    uaddw v0.2d, v31.2d, v1.2s
    uaddw v1.2d, v0.2d, v31.2s
    uaddw v31.2d, v31.2d, v31.2s
    uaddw v7.2d, v7.2d, v7.2s
    uaddw2 v0.8h, v1.8h, v2.16b
    uaddw2 v31.8h, v0.8h, v30.16b
    uaddw2 v0.8h, v31.8h, v1.16b
    uaddw2 v1.8h, v0.8h, v31.16b
    uaddw2 v31.8h, v31.8h, v31.16b
    uaddw2 v7.8h, v7.8h, v7.16b
    uaddw2 v0.4s, v1.4s, v2.8h
    uaddw2 v31.4s, v0.4s, v30.8h
    uaddw2 v0.4s, v31.4s, v1.8h
    uaddw2 v1.4s, v0.4s, v31.8h
    uaddw2 v31.4s, v31.4s, v31.8h
    uaddw2 v7.4s, v7.4s, v7.8h
    uaddw2 v0.2d, v1.2d, v2.4s
    uaddw2 v31.2d, v0.2d, v30.4s
    uaddw2 v0.2d, v31.2d, v1.4s
    uaddw2 v1.2d, v0.2d, v31.4s
    uaddw2 v31.2d, v31.2d, v31.4s
    uaddw2 v7.2d, v7.2d, v7.4s

    /* Conditional comparisons and select-invert used by BL31. */
    ccmp w20, w0, #0, ne
    ccmp x0, x1, #2, cs
    ccmp x0, #2, #0, ne
    ccmn w0, #6, #4, ne
    csetm w0, hi
    csinv x0, x0, xzr, eq

    /* Variable shifts, bit operations, and signed long multiply-add. */
    lslv w9, w4, w5
    lslv x2, x2, x3
    lsrv x0, x4, x5
    clz w5, w4
    clz x2, x2
    rbit x2, x2
    smaddl x24, w24, w1, x2

    /* Base-only exclusive and release memory forms. */
    ldaxr w2, [x0]
    stxr w2, w1, [x0]
    stlr wzr, [x0]

    /* BL31 system and exception controls for the regular CLI suite. */
    mrs x0, sctlr_el3
    msr vbar_el3, x0
    msr daifclr, #4
    msr spsel, #1
    isb
    dsb sy
    dsb ish
    hint #2
    hint #3
    hint #4
    hint #5
    hint #7
    hint #0x11
    sys #3, c7, c10, #1, x0
    sys #6, c8, c7, #0
    eret

.size _start, .-_start
.size main, .-main

/* Data symbols exercise the same CLI address path without instruction decoding. */
.data
.global sample_data
.type sample_data, %object
sample_data:
    .byte 0x78, 0x56, 0x34, 0x12
.size sample_data, .-sample_data

/* The full CLI read-buffer limit can be checked using zero-filled mapped bytes. */
.bss
.global sample_bss
.type sample_bss, %object
sample_bss:
    .skip 256
.size sample_bss, .-sample_bss
