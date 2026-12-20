    .text
    .global client_entry
    .type client_entry, %function
client_entry:
    stp x29, x30, [sp, #-16]!
    bl imported_function
    adrp x0, :got:imported_data
    ldr x0, [x0, :got_lo12:imported_data]
    ldp x29, x30, [sp], #16
    ret
    .size client_entry, .-client_entry

    .section .note.GNU-stack,"",%progbits
