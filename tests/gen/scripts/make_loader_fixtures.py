"""Generate compact ELF controls for loader validation and lifecycle auditing.

Advertised large ranges never determine physical fixture size. Each segment has
a small fixed file slot, allowing limit/overflow tests to fail before allocation.
"""
from pathlib import Path
import struct

from make_symbol_fixtures import EHDR, PHDR, fixture

DATA = Path(__file__).resolve().parents[2] / 'data'
IMAGE_LIMIT = 512 * 1024 * 1024


def image(segments=None, elf_type=2):
    """Build sectionless bytes from (address, payload, memory_size, alignment).

    The file offset of segment i is 0x200 + 0x40*i. All scalar fields use ELF64
    little-endian packing, with no dependency on native C structure contents.
    """
    if segments is None:
        segments = [(0x2000, bytes.fromhex('78 56 34 12'), 16, 4)]
    result = bytearray(0x200 + 0x40 * len(segments))
    ident = b'\x7fELF\x02\x01\x01' + bytes(9)
    EHDR.pack_into(result, 0, ident, elf_type, 183, 1, segments[0][0], 64, 0,
                   0, 64, PHDR.size, len(segments), 0, 0, 0)
    for index, (address, payload, size, alignment) in enumerate(segments):
        offset = 0x200 + 0x40 * index
        PHDR.pack_into(result, 64 + PHDR.size * index, 1, 4, offset,
                       address, address, len(payload), size, alignment)
        result[offset:offset + len(payload)] = payload
    return result


def save(name, data, valid=True):
    """Write a fresh generated fixture under the matching data category."""
    directory = DATA / ('valid' if valid else 'invalid')
    directory.mkdir(parents=True, exist_ok=True)
    (directory / f'loader_{name}.elf').write_bytes(data)


def main():
    """Write accepted mapping policies and isolated malformed-header controls."""
    save('exec', image())
    save('dyn', image(elf_type=3))
    save('overlap', image([(0x2000, b'\x01\x02\x03\x04', 4, 1),
                           (0x2002, b'\xaa\xbb\xcc\xdd', 4, 1)]))
    save('adjacent', image([(0x2000, b'\x01\x02\x03\x04', 4, 1),
                            (0x2004, b'\xaa\xbb\xcc\xdd', 4, 1)]))
    save('bss', image([(0x2000, b'', 8, 0)]))
    save('empty_entry', image([(0, b'', 0, 0), (0x2000, b'\x42', 1, 1)]))
    save('align_one', image([(0x2001, b'\x42', 1, 1)]))
    # Only the fault-injection test loads this boundary: it fails the payload
    # allocation deliberately, proving that validation accepts the exact limit
    # without actually reserving 512 MiB in a test process.
    save('limit_exact', image([(0x2000, b'\x42', IMAGE_LIMIT, 1)]))

    # Field offsets are from the ELF64 header/program-header layouts above.
    cases = {
        'magic': (0, 'B', 0), 'class': (4, 'B', 1), 'endian': (5, 'B', 2),
        'ident_version': (6, 'B', 0), 'header_version': (20, 'I', 0),
        'header_size': (52, 'H', 63), 'machine': (18, 'H', 62),
        'none_type': (16, 'H', 0), 'rel_type': (16, 'H', 1),
        'core_type': (16, 'H', 4), 'unknown_type': (16, 'H', 0xffff),
        'phnum_zero': (56, 'H', 0), 'phnum_extended': (56, 'H', 0xffff),
        'phentsize': (54, 'H', 55), 'phoff_zero': (32, 'Q', 0),
        'no_load': (64, 'I', 0), 'file_larger': (64 + 32, 'Q', 17),
        'virtual_overflow': (64 + 16, 'Q', (1 << 64) - 8),
        'file_overflow': (64 + 8, 'Q', (1 << 63) - 1),
        'file_outside': (64 + 8, 'Q', 0x1000),
        'alignment': (64 + 48, 'Q', 3),
        'congruence': (64 + 16, 'Q', 0x2001),
        'image_limit': (64 + 40, 'Q', IMAGE_LIMIT + 1),
    }
    for name, (offset, kind, value) in cases.items():
        data = image()
        struct.pack_into('<' + kind, data, offset, value)
        save(name, data, False)
    save('truncated_header', image()[:63], False)
    save('truncated_phdrs', image()[:64 + PHDR.size - 1], False)
    save('truncated_payload', image()[:0x203], False)
    save('truncated_sections', fixture()[:-1], False)
    save('aggregate_limit', image([(0x2000, b'', IMAGE_LIMIT // 2, 1),
                                   (0x3000, b'', IMAGE_LIMIT // 2 + 1, 1)]), False)
    save('all_empty', image([(0, b'', 0, 0)]), False)


if __name__ == '__main__':
    main()
