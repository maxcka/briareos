"""Generate small ELF files for numeric reads and pre-conversion range checks.

All structures are packed explicitly in ELF64 little-endian order. Invalid
files advertise huge offsets/ranges but stay small on disk, so tests exercise
validation without creating sparse files or allocating huge segment buffers.
"""
from pathlib import Path

from make_symbol_fixtures import EHDR, PHDR

DATA = Path(__file__).resolve().parents[2] / 'data'
PAYLOAD = bytes.fromhex('78 56 34 92 ef cd ab 80 10 32 54 76 98 ba dc fe')


def make_image(*, phoff=64, file_offset=0x100, address=0x1000):
    """Build bytes with one PT_LOAD and eight zero-filled bytes after its data.

    The actual program header remains at byte 64 when a malformed phoff is
    advertised. None of the advertised offsets is used to size the file.
    """
    image = bytearray(0x100 + len(PAYLOAD))
    ident = b'\x7fELF\x02\x01\x01' + bytes(9)
    EHDR.pack_into(image, 0, ident, 2, 183, 1, address, phoff, 0,
                   0, 64, PHDR.size, 1, 0, 0, 0)
    PHDR.pack_into(image, 64, 1, 0, file_offset, address, address,
                   len(PAYLOAD), len(PAYLOAD) + 8, 1)
    image[0x100:] = PAYLOAD
    return image


def main():
    """Write the valid byte control and overflowing ELF file/virtual ranges."""
    for directory in ['valid', 'invalid']:
        (DATA / directory).mkdir(parents=True, exist_ok=True)
    (DATA / 'valid/reads_bytes.elf').write_bytes(make_image())
    signed_max = (1 << 63) - 1
    invalid = {
        'phoff_high': dict(phoff=(1 << 63) + 64),
        'phoff_max': dict(phoff=(1 << 64) - 1),
        'phoff_end': dict(phoff=signed_max - PHDR.size + 1),
        'payload_high': dict(file_offset=(1 << 63) + 0x100),
        'payload_end': dict(file_offset=signed_max - len(PAYLOAD) + 1),
        'virtual_end': dict(address=(1 << 64) - 8),
    }
    for name, fields in invalid.items():
        (DATA / f'invalid/reads_{name}.elf').write_bytes(make_image(**fields))


if __name__ == '__main__':
    main()
