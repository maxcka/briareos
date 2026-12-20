    .text
    .global main
    .type main, %function
main:
    b.eq .Ltaken
    nop
.Ltail:
    nop
    b .Lloop
.Ltaken:
    nop
    nop
    b .Ltail
.Lloop:
    cbnz x0, main
    ret
    .size main, .-main

    .global cfg_calls
    .type cfg_calls, %function
cfg_calls:
    bl .Lcallee
    blr x8
    br xzr
.Lcallee:
    ret
    .size cfg_calls, .-cfg_calls

    .global cfg_barrier
    .type cfg_barrier, %function
cfg_barrier:
    cbz w0, .Lunsupported
    b . + 0x100000
.Lunsupported:
    svc #0
    .size cfg_barrier, .-cfg_barrier

    .global cfg_system_access
    .type cfg_system_access, %function
cfg_system_access:
    msr vbar_el3, x0
    mrs x1, sctlr_el3
    msr daifclr, #4
    msr spsel, #1
    ret
    .size cfg_system_access, .-cfg_system_access

    .global cfg_system_operations
    .type cfg_system_operations, %function
cfg_system_operations:
    isb
    dsb ish
    hint #2
    sys #6, c8, c7, #0
    sys #3, c7, c10, #1, x0
    ret
    .size cfg_system_operations, .-cfg_system_operations

    .global cfg_exception_return
    .type cfg_exception_return, %function
cfg_exception_return:
    nop
    eret
    ret
    .size cfg_exception_return, .-cfg_exception_return

    .global cfg_undefined
    .type cfg_undefined, %function
cfg_undefined:
    nop
    udf #0xffff
    ret
    .size cfg_undefined, .-cfg_undefined

    .global cfg_smc
    .type cfg_smc, %function
cfg_smc:
    smc #0
    ret
    .size cfg_smc, .-cfg_smc

    /* Return 0 for a zero input and 1 otherwise. A compact CFG example. */
    .global cfg_is_nonzero
    .type cfg_is_nonzero, %function
cfg_is_nonzero:
    cbz w0, .Lzero
    movz w0, #1
    ret
.Lzero:
    movz w0, #0
    ret
    .size cfg_is_nonzero, .-cfg_is_nonzero

    .section .note.GNU-stack,"",%progbits
