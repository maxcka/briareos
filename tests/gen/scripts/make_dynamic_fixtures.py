"""Remove section headers from linked controls and corrupt individual dynamic fields."""

from pathlib import Path
import struct
import re
import subprocess


GEN = Path(__file__).resolve().parents[1]
VALID = GEN.parent / 'data/valid'
INVALID = GEN.parent / 'data/invalid'


def sectionless(file_bytes):
    """Clear the ELF64 section directory without changing any mapped bytes."""
    image = bytearray(file_bytes)
    struct.pack_into('<Q', image, 40, 0)  # e_shoff
    struct.pack_into('<HHH', image, 58, 0, 0, 0)  # e_shentsize, e_shnum, e_shstrndx
    return image


def program_headers(image):
    """Yield each ELF64 program header and its file offset."""
    offset = struct.unpack_from('<Q', image, 32)[0]
    size, count = struct.unpack_from('<HH', image, 54)
    for index in range(count):
        position = offset + size * index
        yield position, struct.unpack_from('<IIQQQQQQ', image, position)


def file_offset(image, address):
    """Translate a control fixture's virtual address through its PT_LOAD bytes."""
    for _, (kind, _, offset, vaddr, _, filesz, _, _) in program_headers(image):
        if kind == 1 and vaddr <= address < vaddr + filesz:
            return offset + address - vaddr
    raise ValueError(f'fixture address {address:#x} has no file bytes')


def dynamic_table(image):
    """Return the PT_DYNAMIC header offset and each tag's value and file position."""
    header, (_, _, offset, _, _, size, _, _) = next(
        (position, fields) for position, fields in program_headers(image) if fields[0] == 2
    )
    tags = {}
    for position in range(offset, offset + size, 16):
        kind, value = struct.unpack_from('<qQ', image, position)
        if kind == 0:
            break
        tags[kind] = (value, position + 8)
    return header, tags


def invalid(name, source, offset, value, layout='<Q'):
    """Write a fresh malformed control with exactly one field changed."""
    image = bytearray(source)
    struct.pack_into(layout, image, offset, value)
    (INVALID / f'dynamic_{name}.elf').write_bytes(image)


def relocation_cases(pie, tags):
    """Vary the relocation encoding, slot identity, and PLT shape independently."""
    regular = file_offset(pie, tags[7][0])
    plt = file_offset(pie, tags[23][0])
    slot, info, _ = struct.unpack_from('<QQq', pie, plt)
    invalid('relocation_symbol', pie, plt + 8, (0xffffffff << 32) | (info & 0xffffffff))
    invalid('relocation_slot', pie, plt, 0xfffffffffffffff8)
    invalid('relocation_size', pie, tags[2][1], 23)
    invalid('plt_format', pie, tags[20][1], 0)

    ambiguous = bytearray(pie)
    struct.pack_into('<Q', ambiguous, regular, slot)
    (VALID / 'dynamic_ambiguous.elf').write_bytes(ambiguous)

    # A JUMP_SLOT alone cannot identify code with a different stub shape.
    listing = subprocess.run(
        ['aarch64-linux-gnu-objdump', '-d', '-j', '.plt', VALID / 'dynamic_pie.elf'],
        check=True, text=True, capture_output=True, timeout=10).stdout
    stub = re.search(r'^([0-9a-f]+) <imported_function@plt>:', listing, re.M)
    assert stub is not None, listing
    altered = bytearray(pie)
    struct.pack_into('<I', altered, file_offset(pie, int(stub[1], 16)) + 12, 0xd503201f)
    (VALID / 'dynamic_altered_stub.elf').write_bytes(altered)

    # The Rel control retains the offset and info prefix and omits r_addend.
    implicit = bytearray(pie)
    for original, replacement, value in ((7, 17, tags[7][0]), (8, 18, 16), (9, 19, 16)):
        struct.pack_into('<qQ', implicit, tags[original][1] - 8, replacement, value)
    (VALID / 'dynamic_implicit_addend.elf').write_bytes(implicit)

    # DT_JMPREL may describe a range already included in the regular array.
    assert tags[7][0] + tags[8][0] == tags[23][0]
    overlap = bytearray(pie)
    struct.pack_into('<Q', overlap, tags[8][1], tags[8][0] + tags[2][0])
    (VALID / 'dynamic_plt_subrange.elf').write_bytes(overlap)


def main():
    """Build sectionless positive and negative controls from GNU-linked inputs."""
    for name in ('pie', 'shared', 'gnu_imports'):
        image = sectionless((VALID / f'dynamic_{name}.elf').read_bytes())
        (VALID / f'dynamic_{name}_sectionless.elf').write_bytes(image)

    pie = (VALID / 'dynamic_pie_sectionless.elf').read_bytes()
    header, tags = dynamic_table(pie)
    invalid('truncated', pie, header + 32, 16)  # p_filesz omits DT_NULL.
    invalid('strtab', pie, tags[5][1], 0xffffffffffffffff)
    invalid('strsz', pie, tags[10][1], 0x100000)
    invalid('syment', pie, tags[11][1], 16)
    invalid('sysv_count', pie, file_offset(pie, tags[4][0]) + 4, 0xffffffff, '<I')
    first_symbol = file_offset(pie, tags[6][0])
    invalid('name', pie, first_symbol + 24, tags[10][0], '<I')
    relocation_cases(pie, tags)

    shared = (VALID / 'dynamic_shared_sectionless.elf').read_bytes()
    _, tags = dynamic_table(shared)
    invalid('gnu_bloom', shared, file_offset(shared, tags[0x6ffffef5][0]) + 8, 0, '<I')


if __name__ == '__main__':
    main()
