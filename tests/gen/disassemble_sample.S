/* Sixteen words exercise linear scanning, including three decoder failures. */
.text
.global main
.type main, %function
main:
    stp x29, x30, [sp, #-16]!
    add x29, sp, #0
    movz x0, #0x1234
    movk x0, #0x5678, lsl #16
    adrp x1, main
    adr x2, done
    b done
    svc #0 /* Deliberately unsupported exception instruction. */
    .inst 0x52c00000 /* Reserved MOVZ W halfword selector (shift 32). */
    .inst 0xa9400000 /* Constrained-unpredictable LDP with equal targets. */
    add x3, x3, #1
    cbz x3, done
    ldr x4, [sp, #8]
    str x4, [sp, #8]
done:
    ldp x29, x30, [sp], #16
    ret
.size main, .-main

/* Count limits are independent of symbol size and branch/return semantics. */
.global max_run
.type max_run, %function
max_run:
.rept 256
    add x0, x0, #1
.endr
.size max_run, .-max_run
/* Whole-function requests must span more than one 256-word scan chunk. */
.global long_run
.type long_run, %function
long_run:
.rept 257
    ret
.endr
.size long_run, .-long_run

/* Adjacent data must not become part of an eight-instruction function dump. */
.global short_main
.type short_main, %function
short_main:
.rept 7
    nop
.endr
    ret
.size short_main, .-short_main
    .word 0x6c6c6548, 0x00020001

/* Whole-ELF disassembly must visit both executable sections and skip .rodata. */
.section .extra_text,"ax",%progbits
.p2align 2
    movz x7, #0x123
    ret
.section .rodata,"a",%progbits
.p2align 2
    .word 0xd503201f /* NOP in a data section. */
.section .note.GNU-stack,"",%progbits
