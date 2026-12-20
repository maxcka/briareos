"""Generate small ELF64/AArch64 images and malformed symbol metadata cases.

Only the instruction at file offset 0x100 is mapped. Both symbol tables and
their strings live outside PT_LOAD, and there is no section-name table.
"""
from pathlib import Path
import struct


DATA = Path(__file__).resolve().parents[2] / "data"
# '<' fixes little-endian byte order and standard field sizes without native
# padding. These layouts match Elf64_Ehdr, Elf64_Phdr, Elf64_Shdr, and Elf64_Sym
# respectively, regardless of the machine running this fixture generator.
EHDR = struct.Struct("<16sHHIQQQIHHHHHH")
PHDR = struct.Struct("<IIQQQQQQ")
SHDR = struct.Struct("<IIQQQQIIQQ")
SYM = struct.Struct("<IBBHQQ")


def fixture(main_name=b"main", import_name=b"puts"):
    """Return an independent image with ordinary and dynamic symbol tables.

    The names are raw, non-NUL bytes. Both string tables must fit the fixed
    32-byte slots in the generated image.
    """
    # File layout (all offsets are bytes, not virtual addresses):
    #   0x000: ELF header; 0x040: one program header; 0x100: mapped RET
    #   0x200: ordinary symbols; 0x260: dynamic symbols (three entries each)
    #   0x300: ordinary strings; 0x320: dynamic strings
    #   0x400: six section headers, ending at 0x580
    # Zero-initialization supplies padding and the required null symbol entries.
    image = bytearray(0x400 + 6 * SHDR.size)
    # ELFCLASS64=2, ELFDATA2LSB=1, EV_CURRENT=1; remaining identity bytes are zero.
    ident = b"\x7fELF\x02\x01\x01" + bytes(9)
    # ET_EXEC=2, EM_AARCH64=183. The header advertises one 56-byte program
    # header and six 64-byte section headers, with no section-name string table.
    EHDR.pack_into(image, 0, ident, 2, 183, 1, 0x10000, 64, 0x400,
                   0, 64, 56, 1, 64, 6, 0)
    # PT_LOAD=1, PF_R|PF_X=5: map only four bytes at virtual address 0x10000.
    # The loader must read symbol metadata from the file, not from this segment.
    PHDR.pack_into(image, 64, 1, 5, 0x100, 0x10000, 0x10000, 4, 4, 4)
    struct.pack_into("<I", image, 0x100, 0xD65F03C0)  # ret
    # Each table has: null symbol, defined main, undefined puts. st_info=0x12
    # combines STB_GLOBAL (high nibble) with STT_FUNC (low nibble). main belongs
    # to section 1; puts uses SHN_UNDEF=0 and has no definition in this image.
    # Reversed string ordering ensures each table's sh_link is actually used.
    ordinary_strings = b"\0" + main_name + b"\0" + import_name + b"\0"
    dynamic_strings = b"\0" + import_name + b"\0" + main_name + b"\0"
    assert b"\0" not in main_name and b"\0" not in import_name
    assert len(ordinary_strings) <= 32
    for offset, main_index, import_index in (
        (0x200, 1, len(main_name) + 2),
        (0x260, len(import_name) + 2, 1),
    ):
        SYM.pack_into(image, offset + 24, main_index, 0x12, 0, 1, 0x10000, 4)
        SYM.pack_into(image, offset + 48, import_index, 0x12, 0, 0, 0, 0)
    image[0x300:0x300 + len(ordinary_strings)] = ordinary_strings
    image[0x320:0x320 + len(dynamic_strings)] = dynamic_strings
    # Fields: name, type, flags, addr, offset, size, link, info, align, entsize.
    # Both symbol tables have 3 * 24 bytes and sh_info=1 (first non-local entry).
    # Every sh_name is zero: discovery must use sh_type, not conventional names.
    sections = [
        (0, 0, 0, 0, 0, 0, 0, 0, 0, 0),                # 0: SHT_NULL
        (0, 1, 6, 0x10000, 0x100, 4, 0, 0, 4, 0),    # 1: executable PROGBITS
        (0, 2, 0, 0, 0x200, 72, 3, 1, 8, 24),        # 2: SYMTAB -> section 3
        (0, 3, 0, 0, 0x300, len(ordinary_strings), 0, 0, 1, 0),  # 3: ordinary STRTAB
        (0, 11, 0, 0, 0x260, 72, 5, 1, 8, 24),       # 4: DYNSYM -> section 5
        (0, 3, 0, 0, 0x320, len(dynamic_strings), 0, 0, 1, 0),   # 5: dynamic STRTAB
    ]
    for index, fields in enumerate(sections):
        SHDR.pack_into(image, 0x400 + index * SHDR.size, *fields)
    return image


def write(name, valid=True, patches=(), truncate=None):
    """Apply explicit field edits to a fresh image and write a generated ELF."""
    # Rebuild the base image for every case so mutations cannot leak between
    # fixtures. Each patch is (absolute file offset, struct format, new value).
    image = fixture()
    for offset, fmt, value in patches:
        struct.pack_into("<" + fmt, image, offset, value)
    destination = DATA / ("valid" if valid else "invalid")
    destination.mkdir(parents=True, exist_ok=True)
    # [:None] retains the full image; a numeric limit deliberately creates EOF
    # inside metadata while leaving its advertised size in the headers intact.
    (destination / f"symbols_{name}.elf").write_bytes(image[:truncate])


def add_section_names(image, text_name=b".text"):
    """Append a section-name table with the supplied name for code section 1."""
    section_names = [b"", text_name, b".symtab", b".strtab",
                     b".dynsym", b".dynstr", b".shstrtab"]
    names = b"\0".join(section_names) + b"\0"
    image.extend(bytes(0x600 + len(names) - len(image)))
    struct.pack_into("<HH", image, 60, 7, 6)
    offset = 0
    for index, name in enumerate(section_names[:-1]):
        struct.pack_into("<I", image, 0x400 + index * SHDR.size, offset)
        offset += len(name) + 1
    SHDR.pack_into(image, 0x580, offset, 3, 0, 0, 0x600,
                   len(names), 0, 0, 1, 0)
    image[0x600:] = names


def write_section_names():
    """Generate a named image and isolated section-name validation faults."""
    (DATA / "invalid").mkdir(parents=True, exist_ok=True)
    image = fixture()
    add_section_names(image)
    names_size = len(image) - 0x600
    (DATA / "valid/symbols_named_sections.elf").write_bytes(image)
    faults = {"name_offset": (0x440, "I", names_size),
              "names_start": (0x600, "B", 65),
              "names_end": (len(image) - 1, "B", 65),
              "names_range": (0x580 + 24, "Q", len(image)),
              "names_empty": (0x580 + 32, "Q", 0),
              "names_compressed": (0x580 + 8, "Q", 0x800)}
    for name, (offset, fmt, value) in faults.items():
        bad = bytearray(image)
        struct.pack_into("<" + fmt, bad, offset, value)
        (DATA / f"invalid/symbols_{name}.elf").write_bytes(bad)


def write_terminal_names():
    """Generate ELF names with control bytes or valid UTF-8 for display tests."""
    cases = [("escape", b"m\x1b[0"), ("c1", b"m\x9b[0"),
             ("utf8_c1", b"m\xc2\x9b0"), ("utf8", "mé0".encode("utf-8"))]
    for label, name in cases:
        image = fixture(name, b"bad\x1b")
        add_section_names(image, b"\x1b[31m")
        (DATA / f"valid/symbols_terminal_{label}.elf").write_bytes(image)


def main():
    """Generate supported layouts and one failure per relevant metadata field."""
    write("both")
    write_section_names()
    write_terminal_names()
    # Changing a symbol section to SHT_PROGBITS hides it from symbol discovery
    # without changing the number of sections or any other section indices.
    write("none", patches=((0x480 + 4, "I", 1), (0x500 + 4, "I", 1)))
    write("dynamic", patches=((0x480 + 4, "I", 1),))
    # Clear e_shoff/e_shentsize/e_shnum together to advertise no section table.
    # Leftover bytes are immaterial when no header points at them.
    write("no_sections", patches=((40, "Q", 0), (58, "H", 0), (60, "H", 0)))
    # SHT_NOBITS=8 has no section payload. Its deliberately impossible file
    # offset must not prevent the independently described PT_LOAD from loading.
    write("nobits", patches=((0x440 + 4, "I", 8), (0x440 + 24, "Q", 2**64 - 1)))
    # Undefined, absolute, common and TLS values remain raw metadata.
    # SHN_ABS=0xFFF1, SHN_COMMON=0xFFF2; st_info=0x16 denotes GLOBAL + TLS.
    write("special", patches=((0x200 + 24 + 6, "H", 0xFFF1),
                               (0x200 + 48 + 6, "H", 0xFFF2),
                               (0x260 + 24 + 4, "B", 0x16)))
    # These parse successfully but exercise CLI address eligibility. Modify
    # both definitions of main so duplicate-table preference cannot hide a case.
    write("tls", patches=((0x21C, "B", 0x16), (0x27C, "B", 0x16)))
    write("ifunc", patches=((0x21C, "B", 0x1A), (0x27C, "B", 0x1A)))
    write("unmapped", patches=((0x220, "Q", 0x20000), (0x280, "Q", 0x20000)))
    write("zero_extent", patches=((0x228, "Q", 0), (0x288, "Q", 0)))
    write("partial_extent", patches=((0x228, "Q", 6), (0x288, "Q", 6)))
    write("overflow_extent", patches=((0x220, "Q", 2**64 - 4), (0x280, "Q", 2**64 - 4),
                                       (0x228, "Q", 8), (0x288, "Q", 8)))
    write("unaligned", patches=((0x220, "Q", 0x10001), (0x280, "Q", 0x10001)))
    write("nonalloc", patches=((0x440 + 8, "Q", 0),))
    write("tls_section", patches=((0x440 + 8, "Q", 0x406),))
    write("relocatable", patches=((16, "H", 1),))
    # These names cannot be passed as a symbolic CLI token: digits/signs select
    # numeric parsing, and whitespace splits command arguments.
    for name, spelling in (("numeric_name", b"1234"),
                           ("signed_name", b"+foo"),
                           ("spaced_name", b"a b ")):
        write(name, patches=((0x301, "4s", spelling), (0x326, "4s", spelling)))
    # Patch offset guide:
    #   ELF header: shoff=40, shentsize=58, shnum=60, shstrndx=62
    #   Section bases: null=0x400, text=0x440, symtab=0x480, strtab=0x4C0,
    #                  dynsym=0x500, dynstr=0x540
    #   Section fields: type=+4, flags=+8, offset=+24, size=+32, link=+40,
    #                   info=+44, entsize=+56
    #   First named symbol: st_name=0x218, st_info=0x21C, st_shndx=0x21E
    # Formats B/H/I/Q write unsigned 8/16/32/64-bit fields, respectively.
    cases = {
        # Header inconsistencies, reserved encodings, and table bounds.
        "missing_shoff": ((40, "Q", 0),),
        "shentsize": ((58, "H", 1),),
        "shoff_overflow": ((40, "Q", 2**64 - 1),),
        "shstrndx": ((62, "H", 6),),
        "shstr_type": ((62, "H", 1),),
        "null_section": ((0x400 + 4, "I", 1),),
        "reserved_count": ((60, "H", 0xFF00),),
        "extended_count": ((60, "H", 0),),
        "extended_names": ((62, "H", 0xFFFF),),
        # Entry layout and linked-string index checks on the ordinary table.
        "sym_entsize": ((0x480 + 56, "Q", 1),),
        "sym_size": ((0x480 + 32, "Q", 71),),
        "empty_symtab": ((0x480 + 32, "Q", 0),),
        "sym_range": ((0x480 + 24, "Q", 0x570),),
        # This huge size is divisible by 24, so it reaches the range check.
        "sym_overflow": ((0x480 + 32, "Q", 2**64 - 16),),
        "sym_info": ((0x480 + 44, "I", 4),),
        "link_range": ((0x480 + 40, "I", 6),),
        "link_type": ((0x480 + 40, "I", 1),),
        # String storage must fit in the file and retain both boundary NULs.
        "empty_strings": ((0x4C0 + 32, "Q", 0),),
        "strings_range": ((0x4C0 + 24, "Q", 0x580),),
        "strings_overflow": ((0x4C0 + 32, "Q", 2**64 - 1),),
        "strings_start": ((0x300, "B", 65),),
        "strings_end": ((0x30A, "B", 65),),
        # A name offset equal to the byte count is already out of bounds.
        "name_range": ((0x218, "I", 11),),
        "symbol_section": ((0x21E, "H", 6),),
        "extended_symbol": ((0x21E, "H", 0xFFFF),),
        # SHF_COMPRESSED=0x800 requires decoding that this parser does not do.
        "compressed_symbols": ((0x480 + 8, "Q", 0x800),),
        "compressed_strings": ((0x4C0 + 8, "Q", 0x800),),
        # Fail after the first table is completely owned by the temporary loader.
        "second_table": ((0x500 + 40, "I", 6),),
    }
    for name, patches in cases.items():
        write(name, valid=False, patches=patches)
    # Drop the final byte of the section-header table (normally ends at 0x580).
    write("truncated_sections", valid=False, truncate=0x57F)


if __name__ == "__main__":
    main()
