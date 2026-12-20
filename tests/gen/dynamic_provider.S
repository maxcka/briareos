    .text
    .global imported_function
    .type imported_function, %function
imported_function:
    ret
    .size imported_function, .-imported_function

    .data
    .balign 8
    .global imported_data
    .type imported_data, %object
imported_data:
    .xword 42
    .size imported_data, .-imported_data

    .section .note.GNU-stack,"",%progbits
