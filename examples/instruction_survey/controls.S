/*
 * Stable v0.1 coverage controls, independent of compiler instruction selection
 * and the decoder JSON. These instructions are assembled and inspected only;
 * branch targets, register values, and memory addresses are never executed.
 * Keep the complete function below 256 words for one bounded CLI scan.
 */
.text
.balign 4
.global survey_controls
.type survey_controls, %function
survey_controls:
    /* Immediate, shifted, and extended ADD/SUB; flags and SP/ZR roles. */
    add w0, w1, #42
    add x0, sp, #1, lsl #12
    adds w0, w1, #1
    adds xzr, x1, #1
    sub w0, w1, #1
    sub sp, sp, #16
    subs w0, w1, #1
    subs xzr, x1, #1
    add w0, w1, w2, lsl #31
    adds x0, x1, x2, lsr #63
    sub w0, w1, w2, asr #31
    subs xzr, x1, x2
    add x0, x1, w2, uxtb #4
    add x0, x1, w2, uxth
    adds x0, sp, w2, uxtw #2
    sub x0, x1, w2, sxtw
    subs w0, wsp, w2, sxth #1
    sub x0, x1, x2, sxtx

    /* Logical register/immediate, including inverted sources and high masks. */
    and w0, w1, w2, lsl #31
    and x0, x1, x2, ror #63
    orr w0, wzr, w2
    orr x0, x1, x2, lsr #1
    eor w0, w1, w2, asr #2
    eor x0, x1, x2, ror #3
    ands wzr, w1, w2
    ands x0, x1, x2
    bic w0, w1, w2
    bic x0, x1, x2, ror #3
    orn w0, wzr, w2
    orn x0, x1, x2
    eon w0, w1, w2
    eon x0, x1, x2
    bics wzr, w1, w2
    bics x0, x1, x2
    and w0, w1, #0xff00ff00
    and x0, x1, #0x8000000000000000
    orr w0, w1, #0x80000000
    orr x0, x1, #0xff00ff00ff00ff00
    eor w0, w1, #0x55555555
    eor x0, x1, #0x5555555555555555
    ands wzr, w1, #0xff
    ands xzr, x1, #0xff
    sbfm w0, w1, #31, #0
    sbfm x0, x1, #63, #63
    bfm w0, w1, #31, #0
    bfm x0, x1, #0, #63
    ubfm w0, w1, #0, #31
    ubfm x0, x1, #63, #0

    /* Conditions, base multiply identities, mixed widths, and ZR divisors. */
    csel w0, w1, w2, al
    csel x0, x1, x2, nv
    csinc w0, wzr, wzr, ne
    csinc x0, x1, x2, eq
    madd w0, w1, w2, wzr
    madd x0, x1, x2, x3
    msub w0, w1, w2, w3
    msub x0, x1, x2, xzr
    umaddl x0, w1, w2, xzr
    umulh x0, x1, x2
    sdiv w0, w1, wzr
    sdiv x0, x1, x2
    udiv w0, w1, w2
    udiv x0, x1, xzr
    movz w0, #0xabcd, lsl #16
    movz x0, #0xabcd, lsl #48
    movn w0, #0xabcd
    movn x0, #0xabcd, lsl #32
    movk w0, #0xabcd, lsl #16
    movk x0, #0xabcd, lsl #48
    adr x0, survey_controls
    adrp x0, survey_controls

    /* Every current single-register memory addressing family. */
    ldr w0, [x1, #16380]
    ldr x0, [sp, #32760]
    str wzr, [sp]
    str x0, [x1, #8]
    ldr w0, [x1, #-256]!
    ldr w0, [x1], #255
    ldr x0, [x1, #0]!
    ldr xzr, [sp], #0
    str w0, [x1, #-1]!
    str wzr, [sp], #1
    str x0, [x1, #255]!
    str x0, [x1], #-256
    ldr w0, [x1, w2, uxtw #2]
    ldr x0, [x1, x2, lsl #3]
    ldr x0, [x1, w2, sxtw]
    ldr w0, [sp, xzr, sxtx #2]
    str w0, [x1, x2, lsl #2]
    str x0, [x1, w2, uxtw #3]
    str w0, [x1, w2, sxtw]
    str x0, [sp, xzr, sxtx #3]
    ldur w0, [x1, #-1]
    ldur x0, [x1, #-256]
    stur w0, [x1, #255]
    stur x0, [x1, #1]
    ldp w0, w1, [x2, #-256]
    ldp x0, x1, [sp, #504]
    stp w0, w1, [x2, #252]
    stp x0, x1, [sp, #-512]
    ldp w0, w1, [x2, #-4]!
    ldp x0, x1, [sp, #-16]!
    stp w0, w1, [x2, #4]!
    stp x0, x1, [sp, #16]!
    ldp w0, w1, [x2], #4
    ldp x0, x1, [sp], #16
    stp w0, w1, [x2], #-4
    stp x0, x1, [sp], #-16

    /* Byte/halfword widths and scales; byte S can encode explicit #0. */
    ldrb w0, [x1, #4095]
    strb wzr, [sp]
    ldrh w0, [x1, #8190]
    strh wzr, [sp]
    ldrb w0, [x1, #-256]!
    ldrb w0, [x1], #1
    strb w0, [x1, #0]!
    strb wzr, [sp], #255
    ldrh w0, [x1, #-1]!
    ldrh w0, [x1], #1
    strh wzr, [sp, #0]!
    strh w0, [x1], #-256
    ldrb w0, [x1, w2, uxtw #0]
    ldrb w0, [x1, x2, lsl #0]
    ldrb w0, [x1, w2, sxtw]
    ldrb w0, [x1, x2, sxtx]
    strb w0, [x1, w2, uxtw]
    strb w0, [x1, x2]
    strb w0, [x1, w2, sxtw #0]
    strb w0, [x1, x2, sxtx #0]
    ldrh w0, [x1, w2, uxtw #1]
    ldrh w0, [x1, x2]
    ldrh w0, [x1, w2, sxtw #1]
    ldrh w0, [x1, x2, sxtx]
    strh w0, [x1, w2, uxtw]
    strh w0, [x1, x2, lsl #1]
    strh w0, [x1, w2, sxtw]
    strh w0, [x1, x2, sxtx #1]
    ldrsw x0, [sp, #16380]

    /* FP/SIMD transfer views, address modes, widths, and ordinary V31. */
    ldr s31, [sp, #16380]
    str s0, [x0, #4]
    ldr d1, [x1, #32760]
    str d31, [sp]
    ldr q2, [x2, #65520]
    str q31, [sp, #16]
    ldr s0, [x0, #-256]!
    str d1, [x1], #255
    ldr q31, [sp], #0
    str q31, [sp, #0]!
    ldr s0, [x0, w2, uxtw #2]
    str d1, [x1, w3, sxtw #3]
    ldr q31, [sp, xzr, lsl #4]
    str q2, [x2, x3, sxtx]
    ldur s31, [sp, #-256]
    stur d0, [x0, #255]
    ldur q1, [x1, #-1]
    stur q31, [sp]
    ldp d0, d31, [sp, #-512]
    stp d31, d31, [sp, #504]
    ldp q0, q31, [sp, #-1024]
    stp q31, q31, [sp, #1008]

    /* Bit copies and numeric conversions have distinct identities and banks. */
    fmov s31, wzr
    fmov wzr, s31
    fmov d31, xzr
    fmov xzr, d31
    fadd s31, s0, s31
    fadd d0, d31, d0
    fmul s0, s31, s0
    fmul d31, d0, d31
    scvtf s31, wzr
    scvtf d0, x0
    ucvtf s0, w0
    ucvtf d31, xzr
    fcvtzs wzr, s31
    fcvtzs x0, d0
    scvtf s31, s31
    scvtf v0.2s, v31.2s
    scvtf v31.4s, v0.4s
    scvtf v31.2d, v31.2d
    ucvtf d31, d31
    ucvtf v0.2d, v0.2d
    fcvtzs s0, s31
    fcvtzs d31, d31
    fcvtzs v0.4s, v31.4s
    fcvtzs v31.2d, v0.2d

    /* Nonzero split literals, shifts, MSL fill, inversion, and unsigned masks. */
    movi v31.4s, #0
    movi v0.2s, #255, lsl #24
    movi v31.8h, #128, lsl #8
    movi v0.16b, #170
    movi v31.4s, #32, msl #8
    movi v0.2s, #127, msl #16
    mvni v31.4s, #0
    mvni v0.4h, #31, lsl #8
    mvni v31.4s, #255, msl #16
    movi d31, #0xff00000000000000
    movi v0.2d, #0xffffffffffffffff

    /* Lane-wise integer addition and distinct scalar reductions. */
    add v0.8b, v31.8b, v0.8b
    add v31.16b, v0.16b, v31.16b
    add v0.4h, v31.4h, v0.4h
    add v31.8h, v0.8h, v31.8h
    add v0.2s, v31.2s, v0.2s
    add v31.4s, v0.4s, v31.4s
    add v0.2d, v31.2d, v0.2d
    addv b31, v0.8b
    addv b0, v31.16b
    addv h31, v0.4h
    addv h0, v31.8h
    addv s31, v0.4s
    addp d0, v31.2d

    /* Signedness, lower/upper source selection, element growth, and shift bounds. */
    sshll v31.8h, v0.8b, #7
    sshll v0.4s, v31.4h, #15
    sshll v31.2d, v0.2s, #31
    sshll2 v0.8h, v31.16b, #0
    sshll2 v31.4s, v0.8h, #15
    sshll2 v0.2d, v31.4s, #31
    ushll v31.8h, v0.8b, #0
    ushll v0.4s, v31.4h, #15
    ushll v31.2d, v0.2s, #31
    ushll2 v0.8h, v31.16b, #7
    ushll2 v31.4s, v0.8h, #15
    ushll2 v0.2d, v31.4s, #0
    uaddw v31.8h, v0.8h, v31.8b
    uaddw v0.4s, v31.4s, v0.4h
    uaddw v31.2d, v0.2d, v31.2s
    uaddw2 v0.8h, v31.8h, v0.16b
    uaddw2 v31.4s, v0.4s, v31.8h
    uaddw2 v0.2d, v31.2d, v0.4s

    /* Address-relative branches include backward and forward targets. */
    b survey_controls
    bl .Ldone
    b.eq survey_controls
    b.nv .Ldone
    cbz w0, .Ldone
    cbnz xzr, survey_controls
    tbz w0, #0, survey_controls
    tbnz xzr, #63, .Ldone
    br x0
    blr x1
    ret x2
.Ldone:
    nop
    ret
.size survey_controls, .-survey_controls
.section .note.GNU-stack,"",%progbits
