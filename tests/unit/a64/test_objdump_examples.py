"""Verify every authored JSON example directly with AArch64 GNU objdump.

Run from any directory with the script's path. Each word is written as four
little-endian bytes to a temporary binary; --adjust-vma supplies the example's
instruction address so PC-relative targets are checked correctly. No decoder,
schema, or emitter helpers calculate the expected result here.

Use base instructions (--disassembler-options=no-aliases), matching our
formatter. Normalize only comments, whitespace, number bases, and ADD/SUB
immediate's optional LSL #12 spelling, and byte register offsets' optional #0. The C example test separately enforces
exact formatter spelling against these same authored JSON strings.
"""

import copy
import json
from pathlib import Path
import re
import shutil
import struct
import subprocess
import tempfile
import unittest


REPO = Path(__file__).resolve().parents[3]
INPUT = REPO / 'isa/a64/encodings.json'
NUMBER = r'-?(?:0x[0-9a-f]+|[0-9]+)'


def number(text):
    """Parse a decimal/hexadecimal assembly integer, including negative values."""
    return int(text, 16 if text.lstrip('-').startswith('0x') else 10)


def normalize_assembly(assembly):
    """Canonicalize documented spelling differences without dropping operands.

    ADD/SUB immediate can print the encoded imm12 with LSL #12, while the
    project formatter folds that shift into the immediate value. Only fold
    this exact form: a shifted register must retain its type and amount.
    """
    text = ' '.join(assembly.split('//', 1)[0].lower().split())
    text = re.sub(r'\s*,\s*', ', ', text)
    shifted_immediate = re.fullmatch(
        rf'((?:add|adds|sub|subs) [^,]+, [^,]+, )#({NUMBER}), lsl #({NUMBER})', text)
    if shifted_immediate and number(shifted_immediate[3]) == 12:
        text = shifted_immediate[1] + '#' + hex(number(shifted_immediate[2]) << 12)

    # Normalize the bases of immediates and shift counts on both sides.
    text = re.sub(rf'#({NUMBER})', lambda match: '#' + hex(number(match[1])), text)
    # HINT #0 is objdump's no-aliases spelling of the exact architectural NOP.
    # Byte S records optional #0 spelling, not a different effective shift.
    # Keep extensions and all nonzero shifts significant for the oracle.
    if re.match(r'^(?:ldrb|strb) ', text):
        text = re.sub(r', lsl #0x0\]$', ']', text)
        text = re.sub(r'(, (?:uxtw|sxtw|sxtx)) #0x0\]$', r'\1]', text)
    if text == 'hint #0x0':
        return 'nop'
    # Objdump may print resolved branch/data addresses as bare hex.
    branch = re.fullmatch(r'(b(?:\.[a-z]+)?|bl|cbz [^,]+,|cbnz [^,]+,|tb[n]?z [^,]+, #[^,]+,|adrp? [^,]+,) (?:0x)?([0-9a-f]+)', text)
    if branch:
        text = branch[1] + ' ' + hex(int(branch[2], 16))
    return text


def verify_example(objdump, binary, example):
    """Disassemble one word/address tuple and require its expected assembly.

    binary is a caller-owned temporary path, overwritten with exactly one
    instruction. Raise on tool failure, unexpected output shape/address, or
    an assembly mismatch; no missing-tool or unsupported-word case is skipped.
    """
    word = int(example['word'], 16)
    address = int(example['address'], 16)
    binary.write_bytes(struct.pack('<I', word))
    result = subprocess.run(
        [objdump, '-D', '-b', 'binary', '-m', 'aarch64', '-EL',
         '-M', 'no-aliases', '--no-show-raw-insn',
         f'--adjust-vma={address:#x}', str(binary)],
        text=True, capture_output=True, check=True)
    # Ignore file/section headings, but require exactly one instruction record.
    records = re.findall(r'^\s*([0-9a-fA-F]+):\s+(\S.*)$', result.stdout, re.MULTILINE)
    if len(records) != 1 or int(records[0][0], 16) != address:
        raise AssertionError(f'expected one instruction at {address:#x}:\n{result.stdout}')
    actual = records[0][1]
    expected = example['assembly']
    if normalize_assembly(actual) != normalize_assembly(expected):
        raise AssertionError(
            f'word {word:#010x}, address {address:#x}\n'
            f'JSON:    {expected}\nobjdump: {actual}\n'
            f'normalized JSON:    {normalize_assembly(expected)}\n'
            f'normalized objdump: {normalize_assembly(actual)}')


class ObjdumpExampleTests(unittest.TestCase):
    """Check real input plus controls that prove mismatches are detected."""

    @classmethod
    def setUpClass(cls):
        """Require the cross-binutils already used by CLI integration tests."""
        cls.objdump = shutil.which('aarch64-linux-gnu-objdump')
        if cls.objdump is None:
            raise FileNotFoundError('aarch64-linux-gnu-objdump is required for JSON example checks')
        cls.document = json.loads(INPUT.read_text())

    def test_all_examples(self):
        """Use each exact JSON word and address, including zero addresses."""
        count = 0
        with tempfile.TemporaryDirectory() as directory:
            binary = Path(directory) / 'instruction.bin'
            for entry in self.document['encodings']:
                for index, example in enumerate(entry.get('examples', [])):
                    with self.subTest(encoding=entry['id'], example=index,
                                      word=example['word'], address=example['address']):
                        verify_example(self.objdump, binary, example)
                    count += 1
        self.assertGreater(count, 0, 'the input must contain examples to verify')
        print(f'A64 JSON examples: checked {count} word/address/assembly tuples with objdump')

    def test_changed_examples_fail(self):
        """Wrong conditions, registers, modes, offsets, and addresses must fail."""
        entries = {entry['id']: entry for entry in self.document['encodings']}
        branch = entries['B_CONDITIONAL']['examples'][0]
        register = entries['ADD_IMMEDIATE']['examples'][0]
        store_pre = entries['STR_IMMEDIATE_PRE_INDEX_64']['examples'][0]
        store_post_zero = entries['STR_IMMEDIATE_POST_INDEX_64']['examples'][1]
        store_reg32 = entries['STR_REGISTER_OFFSET_32']['examples'][1]
        unsigned_index = entries['LDR_REGISTER_OFFSET_UXTW_64']['examples'][1]
        signed_index = entries['STR_REGISTER_OFFSET_SXTX_32']['examples'][1]
        unscaled = entries['LDUR_IMMEDIATE_64']['examples'][0]
        adr = entries['ADR']['examples'][1]
        adrp = entries['ADRP']['examples'][1]
        movn = entries['MOVN_IMMEDIATE']['examples'][0]
        movk = entries['MOVK_IMMEDIATE']['examples'][-1]
        pair = entries['STP_IMMEDIATE_PRE_INDEX_64']['examples'][2]
        byte_index = entries['LDRB_REGISTER_OFFSET_UXTW']['examples'][1]
        half_index = entries['STRH_REGISTER_OFFSET_LSL']['examples'][1]
        mutations = [
            (byte_index, 'assembly', 'ldrb w0, [x1, w2, uxtw #1]'),
            (byte_index, 'assembly', 'ldrb w0, [x1, w2, sxtw]'),
            (half_index, 'assembly', 'strh w0, [x1, x2]'),
            (branch, 'assembly', 'b.ne 0x10018'),
            (branch, 'word', '0x54000061'),
            (branch, 'word', '0x54000080'),
            (branch, 'address', '0x2000'),
            (register, 'assembly', 'add x0, x2, #0x2a'),
            (register, 'assembly', 'add x0, x1, #0x2b'),
            (store_pre, 'assembly', 'str x3, [x4], #0x8'),
            (store_pre, 'assembly', 'str x3, [x4, #0x9]!'),
            (store_pre, 'assembly', 'ldr x3, [x4, #0x8]!'),
            (store_post_zero, 'assembly', 'str xzr, [sp]'),
            (store_reg32, 'assembly', 'str x8, [x9, x10, lsl #2]'),
            (store_reg32, 'assembly', 'str w8, [x9, x10, lsl #3]'),
            (unsigned_index, 'assembly', 'ldr x8, [x9, w10, sxtw #3]'),
            (unsigned_index, 'assembly', 'ldr x8, [x9, x10, uxtw #3]'),
            (signed_index, 'assembly', 'str w8, [x9, x10, lsl #2]'),
            (unscaled, 'assembly', 'ldr x0, [x1, #-0x100]'),
            (unscaled, 'assembly', 'ldur x0, [x1, #0x100]'),
            (adr, 'assembly', 'adr x1, 0x4ffc'),
            (adr, 'word', '0x50000001'),
            (adr, 'address', '0x5000'),
            (adrp, 'assembly', 'adrp x1, 0x5000'),
            (adrp, 'address', '0x5000'),
            (movn, 'assembly', 'movn w0, #0xedcb'),
            (movk, 'assembly', 'movk x30, #0xffff, lsl #32'),
            (movk, 'assembly', 'movz x30, #0xffff, lsl #48'),
            (pair, 'assembly', 'stp x30, x29, [sp, #-0x10]!'),
            (pair, 'assembly', 'stp x29, x30, [sp], #-0x10'),
            (pair, 'assembly', 'stp x29, x30, [sp, #-0x8]!'),
        ]
        with tempfile.TemporaryDirectory() as directory:
            binary = Path(directory) / 'instruction.bin'
            for original, field, value in mutations:
                with self.subTest(field=field, value=value):
                    example = copy.deepcopy(original)
                    example[field] = value
                    with self.assertRaisesRegex(AssertionError, 'normalized objdump'):
                        verify_example(self.objdump, binary, example)

    def test_changed_fp_simd_examples_fail(self):
        """Direct objdump controls preserve precision, arrangements, modifier, inversion, and half."""
        entries = {entry['id']: entry for entry in self.document['encodings']}
        mutations = [
            ('FADD_SCALAR_64', 0, 'd', 's'),
            ('SCVTF_SIMD_VECTOR_128_64', 0, '.2d', '.4s'),
            ('FCVTZS_GPR_64_FP_64', 0, 'x0', 'd0'),
            ('ADD_VECTOR_128_32', 0, '.4s', '.2s'),
            ('ADDV_VECTOR_128_32', 0, 'addv', 'addp'),
            ('MOVI_VECTOR_128_32_MSL_16', 1, 'msl', 'lsl'),
            ('MVNI_VECTOR_128_32_LSL_0', 0, 'mvni', 'movi'),
            ('MOVI_SCALAR_64_64_BYTE_MASK_0', 5, 'ff00000000000000', '7f00000000000000'),
            ('SSHLL2_32_64', 0, 'sshll2', 'sshll'),
            ('UADDW2_32_64', 0, 'uaddw2', 'uaddw'),
        ]
        with tempfile.TemporaryDirectory() as directory:
            binary = Path(directory) / 'instruction.bin'
            for encoding, index, old, new in mutations:
                example = copy.deepcopy(entries[encoding]['examples'][index])
                original = example['assembly']
                if encoding == 'FADD_SCALAR_64':
                    example['assembly'] = re.sub(r'\bd(\d+)\b', r's\1', original)
                else:
                    example['assembly'] = original.replace(old, new)
                self.assertNotEqual(original, example['assembly'])
                with self.subTest(encoding=encoding), self.assertRaisesRegex(AssertionError, 'normalized objdump'):
                    verify_example(self.objdump, binary, example)

    def test_byte_zero_shift_spelling(self):
        """Byte S may change optional #0 text, never extension or effective scale."""
        normalize = normalize_assembly
        for opcode in ('ldrb', 'strb'):
            for extension in ('lsl', 'uxtw', 'sxtw', 'sxtx'):
                prefix = 'w' if extension in ('uxtw', 'sxtw') else 'x'
                base = f'{opcode} w0, [x1, {prefix}2'
                canonical = base + ('' if extension == 'lsl' else ', ' + extension) + ']'
                explicit = base + ', ' + extension + ' #0]'
                with self.subTest(opcode=opcode, extension=extension):
                    self.assertEqual(normalize(canonical), normalize(explicit))
                    self.assertNotEqual(normalize(canonical), normalize(explicit.replace('#0', '#1')))
                    wrong_extend = 'sxtw' if extension == 'uxtw' else 'uxtw'
                    self.assertNotEqual(normalize(explicit),
                                        normalize(base + ', ' + wrong_extend + ' #0]'))
        self.assertNotEqual(normalize('ldrh w0, [x1, x2, lsl #1]'),
                            normalize('ldrh w0, [x1, x2]'))
        self.assertNotEqual(normalize('strb w0, [x1], #0'), normalize('strb w0, [x1]'))

    def test_normalization_preserves_modifiers(self):
        """Known alternate spellings agree; different register shifts stay distinct."""
        self.assertEqual(normalize_assembly('hint #0x0'), normalize_assembly('nop'))
        self.assertNotEqual(normalize_assembly('hint #0x1'), normalize_assembly('nop'))
        self.assertEqual(normalize_assembly('subs\tw3, w4, #0x1, lsl #12'),
                         normalize_assembly('subs w3, w4, #0x1000'))
        self.assertEqual(normalize_assembly('b.eq\t4010 // b.none'),
                         normalize_assembly('b.eq 0x4010'))
        self.assertEqual(normalize_assembly('add x0, x1, x2, lsl #3'),
                         normalize_assembly('add x0, x1, x2, lsl #0x3'))
        self.assertNotEqual(normalize_assembly('add x0, x1, x2, lsl #3'),
                            normalize_assembly('add x0, x1, x2, lsl #4'))
        self.assertNotEqual(normalize_assembly('sub x0, x1, x2, lsr #0'),
                            normalize_assembly('sub x0, x1, x2'))
        self.assertNotEqual(normalize_assembly('subs w3, w4, #0x1, lsl #11'),
                            normalize_assembly('subs w3, w4, #0x1000'))
        self.assertNotEqual(normalize_assembly('str x3, [x4, #8]!'),
                            normalize_assembly('str x3, [x4], #8'))
        self.assertNotEqual(normalize_assembly('str xzr, [sp], #0'),
                            normalize_assembly('str xzr, [sp]'))
        self.assertEqual(normalize_assembly('adrp x1, 4000'),
                         normalize_assembly('adrp x1, 0x4000'))
        self.assertNotEqual(normalize_assembly('adr x1, 0x4000'),
                            normalize_assembly('adrp x1, 0x4000'))


if __name__ == '__main__':
    unittest.main()
