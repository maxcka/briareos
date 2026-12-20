"""Generate sectionless AArch64 ELF images for instruction-fetch boundaries.

Program headers describe tiny independent PT_LOAD ranges; no symbols or section
headers are needed. Words are known RET/ADD encodings already checked by decoder
and assembler tests. Files are regenerated, never hand-edited after creation.
"""
from pathlib import Path
import struct

from make_symbol_fixtures import EHDR, PHDR

DATA = Path(__file__).resolve().parents[2] / 'data/valid'
RET = struct.pack('<I', 0xd65f03c0)
ADD = struct.pack('<I', 0x91000400)


def write_fixture(name, segments):
    """Write (virtual address, file bytes, memory size, flags) segment tuples.

    Headers live before offset 0x200; each segment's file data has a separate
    padded slot. Alignment one permits adjacent and deliberately split words.
    p_memsz may exceed p_filesz to exercise loader-owned zero-fill memory.
    """
    image = bytearray(0x200 + 0x20 * len(segments))
    ident = b'\x7fELF\x02\x01\x01' + bytes(9)
    EHDR.pack_into(image, 0, ident, 2, 183, 1, segments[0][0], 64, 0,
                   0, 64, PHDR.size, len(segments), 0, 0, 0)
    for index, (address, data, memory_size, flags) in enumerate(segments):
        file_offset = 0x200 + index * 0x20
        PHDR.pack_into(image, 64 + index * PHDR.size, 1, flags, file_offset,
                       address, address, len(data), memory_size, 1)
        image[file_offset:file_offset + len(data)] = data
    DATA.mkdir(parents=True, exist_ok=True)
    (DATA / f'disassemble_{name}.elf').write_bytes(image)


def main():
    """Generate adjacent, split, gapped, partial, zero-filled, and high ranges."""
    # PF_R=4 without PF_X deliberately tests the inspection permission policy.
    write_fixture('adjacent', [(0x2000, ADD, 4, 4), (0x2004, RET, 4, 5)])
    write_fixture('split', [(0x2000, RET[:2], 2, 5), (0x2002, RET[2:], 2, 5)])
    write_fixture('gap', [(0x2000, RET, 4, 5), (0x2008, ADD, 4, 5)])
    write_fixture('partial', [(0x2000, RET + ADD[:2], 6, 5)])
    write_fixture('bss', [(0x2000, RET, 8, 4)])
    write_fixture('exec_bss', [(0x2000, RET, 8, 5)])
    # The loader's non-overflowing segment ends at UINT64_MAX (exclusive).
    # The second aligned word has only three mapped bytes available.
    write_fixture('high', [((1 << 64) - 8, RET + ADD[:3], 7, 5)])


if __name__ == '__main__':
    main()
