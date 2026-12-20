    .text
    .global _start
    .type _start, %function
_start:
    // Compare both byte-relative and page-relative targets after reloading
    // the flat image at a different page-aligned base.
    adr x0, .Ldata
    adrp x1, .Ldata
    b.eq .Lreturn
    b . + 0x100    // Leaves the mapped file on this CFG path.
.Lreturn:
    ret
    .size _start, .-_start
.Ldata:
    .byte 0x12, 0x34, 0x56  // Readable data ending in a partial word.

    .section .note.GNU-stack,"",%progbits
