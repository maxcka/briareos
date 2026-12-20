"""Test generator input rules, emitted C, and command-line output behavior.

Run from the repository root: python3 -B tests/unit/a64/test_generator.py
unittest discovers the test_* methods; setUp() supplies fresh input per method.
subTest() identifies individual cases inside methods that exercise many errors.

GeneratorTests checks the full schema using real ADD/SUB data and small synthetic
descriptions. A description passing these tests is internally consistent, not
necessarily an architecturally correct instruction.

EmitterTests covers public IDs and supported operand recipes: repeatable text,
shared arrays, C syntax/types, and CLI read/write behavior. Temporary-directory
fixtures keep generated experiments out of the working tree. The compiler
checks here use -fsyntax-only; they do not link or execute generated decoders.
Production decoding behavior is tested separately in test_decoder_tables.c.

Test expectations come from authored fixtures and explicit assertions. Comparing
two render() calls establishes repeatability, not correctness; compilation,
public-ID compatibility checks, and production decoder tests supply other evidence.
"""

import copy
import json
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest


REPO = Path(__file__).resolve().parents[3]
# The generator is a repository tool, not an installed Python package. Import
# its validation module directly so these tests need no installation step.
sys.path.insert(0, str(REPO / 'tools/a64'))
from schema import MAX_ADDRESS_FIELDS, MAX_OPERANDS, ValidationError, load_database, validate_database
from emitter import render


def remove_exclusive_memory(document):
    """Prune base-only memory introduced in schema v12 for compatibility checks."""
    opcodes = {'LDAXR', 'STXR', 'STLR'}
    document['opcodes'] = [opcode for opcode in document['opcodes'] if opcode not in opcodes]
    document['encodings'] = [entry for entry in document['encodings'] if entry['opcode'] not in opcodes]
    for root in document['roots']:
        if root['name'] == 'load_store':
            root['children'] = [node for node in root['children'] if node['name'] != 'exclusive_and_ordered']


def remove_system_operations(document):
    """Restore the branch/system tree before the v11 system operations."""
    remove_exclusive_memory(document)
    opcodes = {'ISB', 'DSB', 'HINT', 'SYS'}
    document['opcodes'] = [opcode for opcode in document['opcodes'] if opcode not in opcodes]
    document['encodings'] = [entry for entry in document['encodings'] if entry['opcode'] not in opcodes]
    for root in document['roots']:
        if root['name'] == 'branch_system':
            root['children'] = [node for node in root['children']
                                if node['name'] not in {'barriers', 'system_operations'}]
            hints = next(node for node in root['children'] if node['name'] == 'hints')
            hints.update(name='nop', mask='0xffffffff', encodings=['NOP'])


def remove_system_access(document):
    """Keep the production inputs that predate v10 system-access recipes."""
    remove_system_operations(document)
    opcodes = {'MRS', 'MSR'}
    document['opcodes'] = [opcode for opcode in document['opcodes'] if opcode not in opcodes]
    document['encodings'] = [entry for entry in document['encodings'] if entry['opcode'] not in opcodes]
    for root in document['roots']:
        if root['name'] == 'branch_system':
            root['children'] = [node for node in root['children']
                                if node['name'] not in {'system_register_transfer', 'pstate_immediate'}]


def remove_modified_operands(document):
    """Prune operands newer than v8 for byte-for-byte comparisons."""
    remove_system_access(document)
    removed = {entry['id'] for entry in document['encodings']
               if any(op['kind'] == 'simd_modified_immediate' for op in entry['operands'])}
    document['encodings'] = [entry for entry in document['encodings'] if entry['id'] not in removed]
    def keep(node):
        """Remove empty leaves without changing surviving fields or order."""
        if 'encodings' in node:
            node['encodings'] = [name for name in node['encodings'] if name not in removed]
            return bool(node['encodings'])
        node['children'] = [child for child in node['children'] if keep(child)]
        return bool(node['children'])
    document['roots'] = [node for node in document['roots'] if keep(node)]


class GeneratorTests(unittest.TestCase):
    """Check accepted descriptions and reject deliberate violations of invariants.

    Start with test_real_input_and_normalization(), then follow one reject()
    case to see how a bad field or reference becomes a ValidationError. Branch
    and memory cases validate input support, not support in the current emitter.
    """

    def setUp(self):
        """Give each test a fresh copy of the authored input."""
        self.document = json.loads((REPO / 'isa/a64/encodings.json').read_text())

    def reject(self, path, value, message):
        """Mutate one JSON location and require a useful schema diagnostic.

        path mixes dictionary keys and list indices: ['encodings', 0, 'mask']
        means document['encodings'][0]['mask']. Each mutation starts with a
        fresh copy so one malformed case cannot influence the next.
        """
        document = copy.deepcopy(self.document)
        target = document
        # Stop at the containing object/list, then replace the final member.
        for key in path[:-1]:
            target = target[key]
        target[path[-1]] = value
        with self.assertRaisesRegex(ValidationError, re.escape(message)):
            validate_database(document)

    def single_encoding(self, operands, mask='0xff000000', value='0x12000000'):
        """Build a minimal tree for testing other operand kinds in isolation."""
        # TEST is synthetic. Fixing the top byte leaves bits 23:0 available
        # for operand recipes; this fixture tests metadata, not a real opcode.
        entry = dict(id='TEST_ENCODING', opcode='TEST', mask=mask, value=value,
                     attributes=[], operands=operands)
        self.document = dict(schema_version=1, opcodes=['TEST'], encodings=[entry],
                             roots=[dict(name='test', mask=mask, value=value,
                                         encodings=['TEST_ENCODING'])])
        return entry

    def memory_operand(self, register_offset=False):
        """Model the existing LDR recipes without adding production coverage."""
        # Rn uses bits 9:5. The offset uses either signed imm9 at 20:12, or
        # Rm at 20:16 plus the S scale selector at bit 12. These positions let
        # the tests create valid recipes, then deliberately introduce overlaps.
        reg = dict(lsb=5, width=5, width_rule='64', reg31='sp')
        offset = dict(kind='immediate', lsb=12, width=9, signed=True)
        if register_offset:
            offset = dict(kind='register',
                          register=dict(lsb=16, width=5, width_rule='64', reg31='zero'),
                          extend='lsl', scaled_shift=dict(mask='0x00001000', amount=3))
        return dict(kind='memory', access='read', mode='offset', access_width=64,
                    base_access='read', base=reg, offset=offset)

    def test_shifted_register_schema(self):
        """Keep v1 frozen and reject malformed/overlapping v2 shift recipes."""
        self.reject(['schema_version'], 1, 'expected one of')
        index = next(i for i, entry in enumerate(self.document['encodings'])
                     if entry['id'] == 'ADD_SHIFTED_REGISTER')
        base = ['encodings', index, 'operands', 2]
        for path, value, message in [
            (base + ['access'], 'write', 'expected one of'),
            (base + ['shift', 'width'], 1, 'width must be 2'),
            (base + ['amount', 'width'], 5, 'width must be 6'),
            (base + ['shift', 'lsb'], 31, 'extends beyond'),
            (base + ['shift', 'lsb'], 16, 'overlapping'),
            (base + ['amount', 'lsb'], 16, 'overlapping'),
            (base + ['amount', 'lsb'], 21, 'overlapping'),
            (base + ['amount', 'lsb'], 24, 'fixed instruction bit'),
            (base + ['register', 'lsb'], 5, 'overlapping'),
            (base + ['allowed_shifts'], [], 'must not be empty'),
            (base + ['allowed_shifts'], ['lsl', 'lsl'], 'duplicate allowed shift'),
            (base + ['allowed_shifts'], ['invalid'], 'expected one of'),
        ]:
            with self.subTest(path=path, value=value):
                self.reject(path, value, message)
        # Metadata can describe another family's ROR; ADD/SUB's authored
        # allowlist deliberately excludes it. Validation is not an ISA oracle.
        self.document['encodings'][index]['operands'][2]['allowed_shifts'].append('ror')
        validate_database(self.document)

    def test_version_one_compatibility(self):
        """The original four-entry input still validates and emits under v1."""
        self.document['schema_version'] = 1
        self.document['opcodes'] = self.document['opcodes'][:4]
        self.document['encodings'] = self.document['encodings'][:4]
        self.document['roots'] = self.document['roots'][:1]
        self.document['roots'][0]['children'] = self.document['roots'][0]['children'][:1]
        outputs = render(validate_database(self.document))
        self.assertEqual(len(outputs), 5)
        # All versions must interpret the original recipes identically. The
        # production immediate family now also includes v3-only address data.
        for version in range(2, 13):
            self.document['schema_version'] = version
            self.assertEqual(outputs, render(validate_database(self.document)))
        # Branches and SMC use existing v1 recipes. Their generated family
        # must be identical under either schema version.
        branches = json.loads((REPO / 'isa/a64/encodings.json').read_text())
        remove_system_access(branches)
        branches['opcodes'] = ['B', 'BL', 'CBZ', 'CBNZ', 'BR', 'BLR', 'RET', 'NOP',
                               'TBZ', 'TBNZ', 'ERET', 'SMC']
        branches['encodings'] = [entry for entry in branches['encodings']
                                 if entry['opcode'] in branches['opcodes']]
        branches['roots'] = branches['roots'][1:2]
        outputs = render(validate_database(branches))
        branches['schema_version'] = 1
        self.assertEqual(outputs, render(validate_database(branches)))
        # Immediate memory and the symbolic writeback hook were present in v1. Check that
        # nested base/offset emission does not depend on the version upgrade.
        memory = json.loads((REPO / 'isa/a64/encodings.json').read_text())
        memory['opcodes'] = ['LDR', 'STR', 'LDUR', 'STUR', 'LDP', 'STP', 'LDRB', 'STRB', 'LDRH', 'STRH', 'LDRSW']
        memory['encodings'] = [entry for entry in memory['encodings']
                               if entry['opcode'] in memory['opcodes']]
        memory['roots'] = memory['roots'][2:3]
        family = 'src/a64/generated/a64_tables_load_store.c'
        self.remove_zero_scaled_memory(memory)
        expected = render(validate_database(memory))[family]
        memory['schema_version'] = 1
        self.assertEqual(render(validate_database(memory))[family], expected)

    def test_version_two_compatibility(self):
        """Earlier register/memory recipes emit identically in v2 and current input."""
        document = copy.deepcopy(self.document)
        self.remove_extended_operands(document)
        self.remove_bitmask_operands(document)
        document['opcodes'] = [op for op in document['opcodes'] if op not in {'ADR', 'ADRP', 'MOVZ', 'MOVN', 'MOVK'}]
        document['encodings'] = [entry for entry in document['encodings']
                                 if entry['opcode'] not in {'ADR', 'ADRP', 'MOVZ', 'MOVN', 'MOVK'}]
        document['roots'][0]['children'] = [node for node in document['roots'][0]['children']
                                             if node['name'] not in {'pc_relative_address', 'move_wide'}]
        expected = render(validate_database(document))
        document['schema_version'] = 2
        self.assertEqual(expected, render(validate_database(document)))

    def test_address_schema(self):
        """Validate split-field order/limits and reject v3 data in older input."""
        address = dict(kind='address', access='read',
                       fields=[dict(lsb=29, width=2), dict(lsb=5, width=19)],
                       left_shift=12, base='page')
        reg = dict(kind='register', access='write', lsb=0, width=5,
                   width_rule='64', reg31='zero')
        self.single_encoding([reg, address], '0x80000000', '0x00000000')
        self.document['schema_version'] = 3
        original = copy.deepcopy(self.document)
        result = validate_database(self.document)
        self.assertEqual(self.document, original)
        self.assertEqual(result['encodings'][0]['operands'][1], address)
        for version in (1, 2):
            self.reject(['schema_version'], version, 'expected one of')
        base = ['encodings', 0, 'operands', 1]
        for path, value, message in [
            (['access'], 'write', 'expected one of'),
            (['base'], 'register', 'expected one of'),
            (['fields'], [], 'must not be empty'),
            (['fields'], [dict(lsb=i, width=1) for i in range(5)], 'at most 4'),
            (['fields', 0, 'width'], 0, 'expected an integer'),
            (['fields', 0, 'width'], 4, 'beyond the 32-bit'),
            (['fields', 1, 'lsb'], 29, 'beyond the 32-bit'),
            (['fields', 1], dict(lsb=29, width=1), 'overlapping operand fields'),
            (['fields', 1], dict(lsb=0, width=19), 'overlapping operand fields'),
            (['fields', 0], dict(lsb=31, width=1), 'extracts a fixed instruction bit'),
            (['fields', 0], dict(lsb=29, width=2, signed=True), 'unknown fields'),
            (['left_shift'], -1, 'expected an integer'),
            (['left_shift'], True, 'expected an integer'),
            (['left_shift'], 43, '63-bit limit'),
        ]:
            with self.subTest(path=path, value=value):
                self.reject(base + path, value, message)
        self.document['encodings'][0]['operands'][1]['left_shift'] = 42
        validate_database(self.document)
        # Four disjoint one-bit fields exercise capacity without fixed bits.
        self.document['encodings'][0]['operands'][1]['fields'] = [
            dict(lsb=bit, width=1) for bit in (29, 5, 7, 9)]
        validate_database(self.document)
        internal = (REPO / 'include/a64/internal/a64.h').read_text()
        self.assertEqual(MAX_ADDRESS_FIELDS,
                         int(re.search(r'#define A64_MAX_ADDRESS_FIELDS (\d+)', internal)[1]))

    def test_version_three_compatibility(self):
        """Current generation preserves v3 recipes, including split addresses."""
        document = copy.deepcopy(self.document)
        self.remove_extended_operands(document)
        self.remove_bitmask_operands(document)
        document['opcodes'] = [op for op in document['opcodes']
                               if op not in {'MOVZ', 'MOVN', 'MOVK'}]
        document['encodings'] = [entry for entry in document['encodings']
                                 if entry['opcode'] not in {'MOVZ', 'MOVN', 'MOVK'}]
        document['roots'][0]['children'] = [node for node in document['roots'][0]['children']
                                             if node['name'] != 'move_wide']
        expected = render(validate_database(document))
        document['schema_version'] = 3
        self.assertEqual(expected, render(validate_database(document)))

    def remove_bitmask_operands(self, document):
        """Retain earlier production recipes when comparing v1–v4 emission."""
        document['encodings'] = [entry for entry in document['encodings']
                                 if not any(op['kind'] == 'bitmask_immediate'
                                            for op in entry['operands'])]
        document['roots'][0]['children'] = [node for node in document['roots'][0]['children']
                                             if node['name'] != 'logical_immediate']

    def remove_simd_operands(self, document):
        """Retain only pre-v8 recipes and prune their empty dispatch nodes."""
        remove_system_access(document)
        removed = {entry['id'] for entry in document['encodings']
                   if any(op['kind'] == 'simd_register' or
                          (op['kind'] == 'memory' and op['access_width'] == 256)
                          for op in entry['operands'])}
        document['encodings'] = [entry for entry in document['encodings'] if entry['id'] not in removed]
        def keep(node):
            """Prune references recursively without changing surviving patterns."""
            if 'encodings' in node:
                node['encodings'] = [name for name in node['encodings'] if name not in removed]
                return bool(node['encodings'])
            node['children'] = [child for child in node['children'] if keep(child)]
            return bool(node['children'])
        document['roots'] = [node for node in document['roots'] if keep(node)]

    def test_version_seven_compatibility(self):
        """V8 preserves all previously accepted recipe emission byte for byte."""
        document = copy.deepcopy(self.document)
        self.remove_simd_operands(document)
        expected = render(validate_database(document))
        document['schema_version'] = 7
        self.assertEqual(expected, render(validate_database(document)))

    def test_version_eight_compatibility(self):
        """V9 leaves every v8 recipe and emitted interpretation unchanged."""
        document = copy.deepcopy(self.document)
        remove_modified_operands(document)
        expected = render(validate_database(document))
        document['schema_version'] = 8
        self.assertEqual(expected, render(validate_database(document)))

    def test_version_nine_compatibility(self):
        """V10 leaves emission of earlier production recipes byte for byte identical."""
        document = copy.deepcopy(self.document)
        remove_system_access(document)
        expected = render(validate_database(document))
        document['schema_version'] = 9
        self.assertEqual(expected, render(validate_database(document)))

    def test_version_ten_compatibility(self):
        """V11 emits pre-existing v10 recipes identically."""
        document = copy.deepcopy(self.document)
        remove_system_operations(document)
        expected = render(validate_database(document))
        document['schema_version'] = 10
        self.assertEqual(expected, render(validate_database(document)))

    def test_version_eleven_compatibility(self):
        """V12 preserves emission of earlier memory and instruction recipes."""
        document = copy.deepcopy(self.document)
        remove_exclusive_memory(document)
        expected = render(validate_database(document))
        document['schema_version'] = 11
        self.assertEqual(expected, render(validate_database(document)))

    def test_base_only_memory_schema(self):
        """Require no offset bits or writeback, and gate new metadata on v12."""
        memory = self.memory_operand()
        memory['offset'] = dict(kind='none')
        entry = self.single_encoding([memory])
        self.document['schema_version'] = 12
        validate_database(self.document)
        self.reject(['schema_version'], 11, 'expected one of')
        base = ['encodings', 0, 'operands', 0]
        self.reject(base + ['offset'], dict(kind='none', lsb=10, width=1), 'unknown fields')
        self.reject(base + ['base_access'], 'read_write', 'expected one of')
        memory.update(mode='pre_index', base_access='read_write')
        with self.assertRaisesRegex(ValidationError, 'base-only memory cannot use writeback'):
            validate_database(self.document)
        memory.update(mode='offset', base_access='read', offset=dict(kind='immediate', lsb=10, width=1))

        entry['attributes'] = ['LOAD', 'ACQUIRE', 'EXCLUSIVE']
        validate_database(self.document)
        self.reject(['schema_version'], 11, 'expected one of')
        entry['attributes'] = []
        entry['hook'] = 'complete_ldaxr'
        validate_database(self.document)
        self.reject(['schema_version'], 11, 'expected one of')

    def test_fixed_immediate_schema(self):
        """Derive constants from fixed bits and reject variable or authored values."""
        recipe = dict(kind='fixed_immediate', access='read', lsb=8, width=4)
        self.single_encoding([recipe], '0xffffffff', '0xd5033b9f')
        self.document['schema_version'] = 11
        parsed = validate_database(self.document)
        self.assertEqual(parsed['encodings'][0]['operands'][0]['literal'], 11)
        self.assertNotIn('literal', recipe)
        base = ['encodings', 0, 'operands', 0]
        self.reject(['schema_version'], 10, 'expected one of')
        self.reject(base + ['access'], 'write', 'expected one of')
        self.reject(base + ['lsb'], 31, 'extends beyond')
        self.reject(base + ['literal'], 15, 'unknown fields')
        # Removing bit 10 from the local mask leaves a variable option bit,
        # even though the enclosing dispatch node currently fixes it.
        self.reject(['encodings', 0, 'mask'], '0xfffffbff', 'fixed by the encoding mask')

    def test_control_register_schema(self):
        """Require four read-only Cn/Cm selector bits in v11 inputs."""
        recipe = dict(kind='control_register', access='read', lsb=12, width=4)
        self.single_encoding([recipe])
        self.document['schema_version'] = 11
        validate_database(self.document)
        base = ['encodings', 0, 'operands', 0]
        self.reject(['schema_version'], 10, 'expected one of')
        self.reject(base + ['width'], 5, 'width must be 4')
        self.reject(base + ['access'], 'write', 'expected one of')
        self.reject(base + ['lsb'], 23, 'fixed instruction bit')
        self.document['encodings'][0]['operands'].append(copy.deepcopy(recipe))
        with self.assertRaisesRegex(ValidationError, 'overlapping'):
            validate_database(self.document)

    def test_system_access_schema(self):
        """Validate selector widths and overlaps plus fixed PSTATE fields and roles."""
        recipe = dict(kind='system_register', access='read', lsb=5, width=15)
        self.single_encoding([recipe])
        self.document['schema_version'] = 10
        validate_database(self.document)
        for version in range(1, 10):
            self.reject(['schema_version'], version, 'expected one of')
        base = ['encodings', 0, 'operands', 0]
        self.reject(base + ['width'], 16, 'width must be 15')
        self.reject(base + ['lsb'], 20, 'extends beyond')
        self.reject(base + ['lsb'], 10, 'fixed instruction bit')
        self.reject(base + ['access'], 'read_write', 'expected one of')
        self.document['encodings'][0]['operands'].append(
            dict(kind='register', access='write', lsb=5, width=5, width_rule='64', reg31='zero'))
        with self.assertRaisesRegex(ValidationError, 'overlapping'):
            validate_database(self.document)

        target = dict(kind='pstate_field', access='write', field='spsel')
        immediate = dict(kind='immediate', access='read', lsb=8, width=1)
        self.single_encoding([target, immediate])
        self.document['schema_version'] = 10
        validate_database(self.document)
        self.reject(['schema_version'], 9, 'expected one of')
        self.reject(base + ['access'], 'read', 'expected one of')
        self.reject(base + ['field'], 'daifset', 'expected one of')
        self.reject(base + ['field'], 'daifclr', 'expected one of')
        target.update(field='daifclr', access='read_write')
        immediate['width'] = 4
        validate_database(self.document)

    def test_simd_modified_immediate_schema(self):
        """Reject malformed split fields and transformations, and freeze older versions."""
        recipe = dict(kind='simd_modified_immediate', access='read',
                      low=dict(lsb=5, width=5), high=dict(lsb=16, width=3),
                      mode='lsl', element_width=32, shift=24, invert=True)
        self.single_encoding([recipe])
        self.document['schema_version'] = 9
        validate_database(self.document)
        for version in range(1, 9):
            self.reject(['schema_version'], version, 'expected one of')
        base = ['encodings', 0, 'operands', 0]
        for path, value, message in [
            (['access'], 'write', 'expected one of'),
            (['low', 'width'], 4, 'width must be 5'),
            (['high', 'width'], 4, 'width must be 3'),
            (['low', 'lsb'], 30, 'extends beyond'),
            (['high', 'lsb'], 6, 'overlapping'),
            (['high', 'lsb'], 24, 'fixed instruction bit'),
            (['low', 'signed'], True, 'unknown fields'),
            (['invert'], 1, 'expected a boolean'),
            (['shift'], True, 'expected an integer'),
            (['shift'], 32, 'expected an integer'),
            (['shift'], 7, 'invalid SIMD immediate transformation'),
            (['element_width'], 8, 'invalid SIMD immediate transformation'),
            (['mode'], 'msl', 'invalid SIMD immediate transformation'),
            (['mode'], 'unknown', 'expected one of'),
        ]:
            self.reject(base + path, value, message)
        for mode, width, shift, invert in [('lsl', 8, 0, False),
                ('lsl', 16, 8, True), ('msl', 32, 8, True),
                ('msl', 32, 16, False), ('byte_mask', 64, 0, False)]:
            recipe.update(mode=mode, element_width=width, shift=shift, invert=invert)
            self.document['encodings'][0]['operands'][0] = copy.deepcopy(recipe)
            validate_database(self.document)
        self.reject(base + ['invert'], True, 'invalid SIMD immediate transformation')
        self.reject(base + ['shift'], 8, 'invalid SIMD immediate transformation')

    def test_simd_register_schema(self):
        """Validate view/arrangement and 256-bit pairs only in v8 inputs."""
        recipe = dict(kind='simd_register', access='write', lsb=0, width=5,
                      view='vector', register_width=128, element_width=32)
        self.single_encoding([recipe])
        self.document['schema_version'] = 8
        validate_database(self.document)
        for version in range(1, 8):
            self.reject(['schema_version'], version, 'expected one of')
        base = ['encodings', 0, 'operands', 0]
        for key, value, message in [('width', 4, 'width must be 5'), ('lsb', 28, 'beyond'),
                                     ('view', 'unknown', 'expected one of'),
                                     ('element_width', 24, 'invalid SIMD'),
                                     ('element_width', 128, 'invalid SIMD'),
                                     ('register_width', 32, 'invalid SIMD'),
                                     ('view', 'scalar', 'invalid SIMD')]:
            self.reject(base + [key], value, message)
        self.reject(base + ['lsb'], 24, 'fixed instruction bit')
        self.reject(base + ['reg31'], 'zero', 'unknown fields')
        memory = self.memory_operand()
        memory['access_width'] = 256
        self.single_encoding([memory])
        self.document['schema_version'] = 8
        validate_database(self.document)
        for version in range(1, 8):
            self.reject(['schema_version'], version, 'expected an integer')

    def remove_zero_scaled_memory(self, document):
        """Keep pre-v7 scale recipes and their tree references for comparisons."""
        self.remove_simd_operands(document)
        removed = {entry['id'] for entry in document['encodings']
                   if any(op['kind'] == 'memory' and op['offset']['kind'] == 'register'
                          and op['offset']['scaled_shift']['amount'] == 0
                          for op in entry['operands'])}
        document['encodings'] = [entry for entry in document['encodings']
                                 if entry['id'] not in removed]
        for root in document['roots']:
            for child in root['children']:
                if 'encodings' in child:
                    child['encodings'] = [name for name in child['encodings'] if name not in removed]

    def test_version_six_compatibility(self):
        """V7 keeps every previously accepted operand's generated representation."""
        document = copy.deepcopy(self.document)
        self.remove_zero_scaled_memory(document)
        expected = render(validate_database(document))
        document['schema_version'] = 6
        self.assertEqual(expected, render(validate_database(document)))

    def test_zero_scaled_memory_schema(self):
        """Only v7 admits zero memory scales; selector and immediate rules remain."""
        memory = self.memory_operand(True)
        memory['access_width'] = 8
        memory['offset']['scaled_shift']['amount'] = 0
        self.single_encoding([memory])
        self.document['schema_version'] = 7
        validate_database(self.document)
        for version in range(1, 7):
            self.reject(['schema_version'], version, 'expected an integer from 1')
        base = ['encodings', 0, 'operands', 0, 'offset', 'scaled_shift']
        for amount in (-1, True, 5):
            self.reject(base + ['amount'], amount, 'expected an integer')
        for mask in ('0x00000000', '0x00003000'):
            self.reject(base + ['mask'], mask, 'exactly one bit')
        self.reject(base + ['mask'], '0x00010000', 'overlapping')
        self.reject(base + ['mask'], '0x01000000', 'fixed instruction bit')
        self.reject(base + ['mask'], '0x00000020', 'overlapping')
        immediate = dict(kind='immediate', access='read', lsb=5, width=12,
                         conditional_shift=dict(mask='0x00400000', amount=0))
        self.single_encoding([immediate])
        self.document['schema_version'] = 7
        self.reject(['encodings', 0, 'operands', 0, 'conditional_shift', 'amount'],
                    0, 'expected an integer from 1')

    def remove_extended_operands(self, document):
        """Remove only v6 arithmetic-source recipes for older-version controls."""
        self.remove_zero_scaled_memory(document)
        document['encodings'] = [entry for entry in document['encodings']
                                 if not any(op['kind'] == 'extended_register'
                                            for op in entry['operands'])]
        for root in document['roots']:
            root['children'] = [node for node in root['children']
                                if node['name'] != 'add_sub_extended_register']

    def test_version_five_compatibility(self):
        """V6 keeps every pre-extension recipe's generated representation."""
        document = copy.deepcopy(self.document)
        self.remove_extended_operands(document)
        expected = render(validate_database(document))
        document['schema_version'] = 5
        self.assertEqual(expected, render(validate_database(document)))

    def test_extended_register_schema(self):
        """Validate arithmetic sources and reject metadata before C emission."""
        recipe = dict(kind='extended_register', access='read', extend='sxtx',
                      register=dict(lsb=16, width=5, width_rule='sf', reg31='zero'),
                      amount=dict(lsb=10, width=3))
        self.single_encoding([recipe], '0x1f200000', '0x0b200000')
        self.document['schema_version'] = 6
        validate_database(self.document)
        for version in range(1, 6):
            self.reject(['schema_version'], version, 'expected one of')
        base = ['encodings', 0, 'operands', 0]
        for path, value, message in [
            (['access'], 'write', 'expected one of'),
            (['extend'], 'lsl', 'expected one of'),
            (['register', 'width'], 4, 'field width must be 5'),
            (['register', 'reg31'], 'sp', 'expected one of'),
            (['register', 'width_rule'], 'none', 'expected one of'),
            (['amount', 'width'], 4, 'field width must be 3'),
            (['amount', 'lsb'], 30, 'beyond the 32-bit'),
            (['amount', 'lsb'], 16, 'overlapping'),
            (['amount', 'lsb'], 29, 'sf width selector'),
            (['amount', 'lsb'], 22, 'fixed instruction bit'),
            (['amount'], dict(lsb=10, width=3, signed=False), 'unknown fields'),
        ]:
            with self.subTest(path=path, value=value):
                self.reject(base + path, value, message)
        for extension in ('uxtb', 'uxth', 'uxtw', 'uxtx', 'sxtb', 'sxth', 'sxtw', 'sxtx'):
            self.document['encodings'][0]['operands'][0]['extend'] = extension
            validate_database(self.document)
        self.document['encodings'][0]['operands'].append(
            dict(kind='register', access='read', lsb=16, width=5, width_rule='32', reg31='zero'))
        with self.assertRaisesRegex(ValidationError, 'overlapping'):
            validate_database(self.document)

    def test_version_four_compatibility(self):
        """Current generation preserves every v4 recipe byte for byte."""
        document = copy.deepcopy(self.document)
        self.remove_extended_operands(document)
        self.remove_bitmask_operands(document)
        expected = render(validate_database(document))
        document['schema_version'] = 4
        self.assertEqual(expected, render(validate_database(document)))

    def test_bitmask_immediate_schema(self):
        """Require v5 and reject wrong widths, overlaps, access, and fixed bits."""
        recipe = dict(kind='bitmask_immediate', access='read', width_rule='sf',
                      n=dict(lsb=22, width=1), immr=dict(lsb=16, width=6),
                      imms=dict(lsb=10, width=6))
        self.single_encoding([recipe], '0x7f800000', '0x12000000')
        self.document['schema_version'] = 5
        validate_database(self.document)
        for version in (1, 2, 3, 4):
            self.reject(['schema_version'], version, 'expected one of')
        base = ['encodings', 0, 'operands', 0]
        for path, value, message in [
            (['access'], 'write', 'expected one of'),
            (['width_rule'], 'none', 'expected one of'),
            (['n', 'width'], 2, 'field width must be 1'),
            (['immr', 'width'], 5, 'field width must be 6'),
            (['imms', 'width'], 7, 'field width must be 6'),
            (['immr', 'lsb'], 28, 'beyond the 32-bit'),
            (['imms', 'lsb'], 16, 'overlapping'),
            (['n', 'lsb'], 31, 'sf width selector'),
            (['n', 'lsb'], 24, 'fixed instruction bit'),
            (['n'], dict(lsb=22, width=1, signed=False), 'unknown fields'),
        ]:
            with self.subTest(path=path, value=value):
                self.reject(base + path, value, message)
        for width in ('32', '64'):
            self.document['encodings'][0]['operands'][0]['width_rule'] = width
            validate_database(self.document)
        self.document['encodings'][0]['operands'].append(
            dict(kind='register', access='read', lsb=10, width=5, width_rule='64', reg31='zero'))
        with self.assertRaisesRegex(ValidationError, 'overlapping'):
            validate_database(self.document)

    def test_shifted_immediate_schema(self):
        """V4 keeps literals unshifted and rejects invalid selector metadata."""
        recipe = dict(kind='shifted_immediate', access='read',
                      immediate=dict(lsb=5, width=16), shift=dict(lsb=21, width=2),
                      shift_scale=16)
        self.single_encoding([recipe], '0xff800000', '0x52800000')
        self.document['schema_version'] = 4
        self.assertEqual(validate_database(self.document)['encodings'][0]['operands'][0], recipe)
        for version in (1, 2, 3):
            self.reject(['schema_version'], version, 'expected one of')
        base = ['encodings', 0, 'operands', 0]
        for path, value, message in [
            (['access'], 'write', 'expected one of'),
            (['immediate', 'width'], 0, 'expected an integer'),
            (['immediate', 'width'], 32, 'beyond the 32-bit'),
            (['immediate', 'signed'], True, 'unknown fields'),
            (['shift', 'lsb'], 20, 'overlapping operand fields'),
            (['shift', 'lsb'], 23, 'extracts a fixed instruction bit'),
            (['shift', 'width'], 7, 'expected an integer'),
            (['shift_scale'], 0, 'expected an integer'),
            (['shift_scale'], True, 'expected an integer'),
            (['shift_scale'], 22, 'exceeds 63 bits'),
        ]:
            with self.subTest(path=path, value=value):
                self.reject(base + path, value, message)
        self.document['encodings'][0]['operands'][0]['shift_scale'] = 21
        validate_database(self.document)  # Selector 3 * 21 = 63 remains valid.

    def test_real_input_and_normalization(self):
        """Preserve authored ordering and input objects while resolving defaults."""
        original = copy.deepcopy(self.document)
        # Omitted defaults should normalize identically to explicitly authored
        # defaults, without reinserting those keys into the original object.
        first = self.document['encodings'][0]['operands'][2]
        del first['signed']
        del first['left_shift']
        before = copy.deepcopy(self.document)
        result = validate_database(self.document)
        self.assertEqual(result, load_database(REPO / 'isa/a64/encodings.json'))
        self.assertEqual(self.document, before)
        self.assertEqual(
            result['opcodes'],
            ['ADD', 'ADDS', 'SUB', 'SUBS', 'B', 'BL', 'LDR', 'STR', 'CBZ', 'CBNZ', 'LDUR', 'STUR',
             'BR', 'BLR', 'RET', 'ADR', 'ADRP', 'MOVZ', 'MOVN', 'MOVK', 'LDP', 'STP', 'NOP', 'LDRB',
             'STRB', 'LDRH', 'STRH', 'AND', 'ORR', 'EOR', 'ANDS', 'BIC', 'ORN', 'EON', 'BICS', 'SBFM',
             'BFM', 'UBFM', 'TBZ', 'TBNZ', 'CSEL', 'CSINC', 'MADD', 'MSUB', 'UMADDL', 'UMULH', 'SDIV',
             'UDIV', 'LDRSW', 'FMOV', 'FADD', 'FMUL', 'SCVTF', 'UCVTF', 'FCVTZS', 'MOVI', 'MVNI',
             'ADDV', 'ADDP', 'SSHLL', 'SSHLL2', 'USHLL', 'USHLL2', 'UADDW', 'UADDW2', 'MRS', 'MSR',
             'ISB', 'DSB', 'HINT', 'SYS', 'ERET', 'CCMP', 'CCMN', 'CSINV', 'LSLV', 'LSRV',
             'CLZ', 'RBIT', 'SMADDL', 'LDAXR', 'STXR', 'STLR', 'UDF', 'SMC']
        )
        self.assertEqual(result['encodings'][0]['mask'], 0x7f800000)
        self.assertEqual(result['encodings'][0]['operands'][2]['signed'], False)
        self.assertEqual(result['encodings'][0]['operands'][2]['left_shift'], 0)
        self.assertEqual(result, validate_database(original))
        # The Python limit is duplicated from C; catch drift if the public
        # instruction representation's operand capacity changes later.
        header = (REPO / 'include/a64/a64.h').read_text()
        self.assertEqual(MAX_OPERANDS, int(re.search(r'#define A64_MAX_OPERANDS (\d+)', header)[1]))

    def test_object_types_and_identifiers(self):
        """Reject malformed containers, unknown fields, and invalid symbols."""
        # Each case is (location to replace, malformed value, diagnostic text).
        # subTest labels failures while allowing the remaining cases to run.
        cases = [
            (['schema_version'], True, 'expected an integer'),
            (['schema_version'], 13, 'expected an integer'),
            (['roots'], {}, 'expected an array'),
            (['opcodes'], [], 'must not be empty'),
            (['opcodes'], ['ADD', 'ADD'], 'duplicate opcode'),
            (['opcodes'], ['COUNT'], 'reserved generated identifier'),
            (['opcodes'], ['add'], 'uppercase identifier'),
            (['opcodes'], [[]], 'uppercase identifier'),
            (['encodings', 0, 'opcode'], 'UNKNOWN', 'expected one of'),
            (['encodings', 1, 'id'], 'ADD_IMMEDIATE', 'duplicate encoding'),
            (['encodings', 0, 'attributes'], ['UNKNOWN'], 'expected one of'),
            (['encodings', 0, 'attributes'], ['LOAD', 'LOAD'], 'duplicate attribute'),
            (['encodings', 0, 'hook'], 'arbitrary_c', 'expected one of'),
            (['encodings', 0, 'operandz'], [], 'unknown fields'),
            (['encodings', 0, 'operands'], [{}], 'kind and access'),
            (['encodings', 0, 'operands'], [None], 'kind and access'),
            (['encodings', 0, 'operands'], [{}] * (MAX_OPERANDS + 1), 'operand count'),
        ]
        for path, value, message in cases:
            with self.subTest(path=path, value=value):
                self.reject(path, value, message)
        del self.document['encodings'][0]['value']
        with self.assertRaisesRegex(ValidationError, 'missing fields: value'):
            validate_database(self.document)

    def test_pattern_and_dispatch_errors(self):
        """Check ambiguity, ancestor conflicts, and exactly-once reachability."""
        leaf = ['roots', 0, 'children', 0]
        cases = [
            (['encodings', 0, 'mask'], '0x0', 'empty pattern mask'),
            (['encodings', 0, 'mask'], '0x100000000', 'expected an integer'),
            (['encodings', 0, 'mask'], 0x7f800000, 'hexadecimal string'),
            (['encodings', 0, 'value'], '0x11000001', 'outside its mask'),
            (['encodings', 1, 'value'], '0x11000000', 'pattern overlaps'),
            (['encodings', 0, 'value'], '0x12000000', 'conflicts with its ancestors'),
            (['roots', 0, 'value'], '0x14000000', 'conflicts with its ancestors'),
            (['roots', 0, 'children'], [], 'must not be empty'),
            (['roots', 0, 'encodings'], [], 'exactly one'),
            (leaf + ['name'], 'data_processing_immediate', 'duplicate node name'),
            (leaf + ['encodings'], [], 'must not be empty'),
            (leaf + ['encodings'], ['MISSING'], 'expected one of'),
            (leaf + ['encodings'], ['ADD_IMMEDIATE'] * 2, 'more than once'),
            (leaf + ['encodings'], ['ADD_IMMEDIATE'], 'unreferenced encodings'),
        ]
        for path, value, message in cases:
            with self.subTest(path=path, value=value):
                self.reject(path, value, message)
        sibling = copy.deepcopy(self.document['roots'][0])
        # Give the copy a unique name so failure comes from overlapping
        # patterns, rather than the earlier duplicate-name check.
        sibling['name'] = 'other_root'
        self.document['roots'].append(sibling)
        with self.assertRaisesRegex(ValidationError, 'pattern overlaps'):
            validate_database(self.document)

    def test_operand_errors(self):
        """Catch field bounds, fixed bits, overlaps, and invalid transforms."""
        # Suffix paths below start at the operand array: 0=Rd, 1=Rn, 2=imm12.
        operand = ['encodings', 0, 'operands']
        cases = [
            ([0, 'lsb'], 30, 'extends beyond'),
            ([0, 'width'], 4, 'width must be 5'),
            ([0, 'width'], True, 'expected an integer'),
            ([0, 'width_rule'], '128', 'expected one of'),
            ([0, 'reg31'], 'invalid', 'expected one of'),
            ([0, 'access'], [], 'expected one of'),
            ([0, 'kind'], 'vector', 'expected one of'),
            ([1, 'lsb'], 0, 'overlapping operand fields'),
            ([0, 'lsb'], 23, 'fixed instruction bit'),
            ([2, 'signed'], 1, 'expected a boolean'),
            ([2, 'conditional_shift', 'mask'], '0x3', 'exactly one bit'),
            ([2, 'conditional_shift', 'mask'], '0x0', 'exactly one bit'),
            ([2, 'conditional_shift', 'mask'], '0x00000400', 'overlapping operand fields'),
            ([2, 'conditional_shift', 'amount'], 0, 'expected an integer'),
            ([2, 'left_shift'], 52, '63-bit limit'),
        ]
        for path, value, message in cases:
            with self.subTest(path=path, value=value):
                self.reject(operand + path, value, message)

    def test_examples(self):
        """Examples must have valid types, be unique, and match their path."""
        example = ['encodings', 0, 'examples', 0]
        self.reject(example + ['word'], '0x02000000', 'does not match')
        self.reject(example + ['address'], '0x10000000000000000', 'expected an integer')
        self.reject(example + ['assembly'], '', 'nonempty assembly')
        self.reject(['encodings', 1, 'examples'], self.document['encodings'][0]['examples'],
                    'duplicate or contradictory example word')

    def test_branch_and_condition(self):
        """Accept signed PC-relative extraction and four-bit conditions."""
        branch = dict(kind='branch_target', access='read', lsb=5, width=19,
                      signed=True, left_shift=2)
        condition = dict(kind='condition', access='read', lsb=0, width=4)
        self.single_encoding([branch, condition], '0xff000010', '0x54000000')
        validate_database(self.document)
        self.reject(['encodings', 0, 'operands', 1, 'width'], 5, 'width must be 4')

    def test_memory_modes(self):
        """Accept immediate/writeback and register-offset recipes and hooks."""
        for mode in ['offset', 'pre_index', 'post_index']:
            with self.subTest(mode=mode):
                memory = self.memory_operand()
                memory['mode'] = mode
                memory['base_access'] = 'read' if mode == 'offset' else 'read_write'
                entry = self.single_encoding([memory])
                if mode != 'offset':
                    entry['hook'] = 'validate_ldr_writeback'
                validate_database(self.document)
                self.reject(['encodings', 0, 'operands', 0, 'base_access'],
                            'write', 'expected one of')
        self.single_encoding([self.memory_operand(True)])
        validate_database(self.document)
        base = ['encodings', 0, 'operands', 0]
        self.reject(base + ['access_width'], 24, 'expected 8, 16')
        self.reject(base + ['offset', 'kind'], 'unknown', 'expected one of')
        self.reject(base + ['offset', 'extend'], 'none', 'expected one of')
        self.reject(base + ['offset', 'scaled_shift', 'amount'], 5, 'expected an integer')
        self.reject(base + ['offset', 'register', 'lsb'], 5, 'overlapping operand fields')
        # Make base access valid for writeback first, so the final assertion
        # specifically reaches the forbidden register-offset/writeback pairing.
        self.document['encodings'][0]['operands'][0]['base_access'] = 'read_write'
        self.reject(base + ['mode'], 'pre_index', 'requires an immediate offset')

    def test_local_constraints_and_depth(self):
        """Leaves can own partial masks; ancestry supplies remaining fixed bits."""
        self.single_encoding([], '0x0f000000', '0x02000000')
        root = self.document['roots'][0]
        # The root fixes the high nibble to 1; the descriptor fixes the next
        # nibble to 2. Together they accept 0x12......, so 0x22...... below
        # matches the descriptor alone but must fail the complete path check.
        root['mask'], root['value'] = '0xf0000000', '0x10000000'
        validate_database(self.document)
        self.document['encodings'][0]['examples'] = [
            dict(word='0x22000000', address='0x0', assembly='test')]
        with self.assertRaisesRegex(ValidationError, 'does not match'):
            validate_database(self.document)
        del self.document['encodings'][0]['examples']
        # First prove recursion works beyond the original two-level example.
        # Then add enough ancestors to exceed the C validator's depth limit.
        for index in range(2):
            root = dict(name=f'ancestor_{index}', mask='0xf0000000', value='0x10000000',
                        children=[root])
        self.document['roots'] = [root]
        validate_database(self.document)
        for index in range(32):
            root = dict(name=f'level_{index}', mask='0xf0000000', value='0x10000000',
                        children=[root])
        self.document['roots'] = [root]
        with self.assertRaisesRegex(ValidationError, 'depth limit'):
            validate_database(self.document)

    def test_cli_and_strict_json(self):
        """Run from another directory and report input failures without traceback."""
        cli = [sys.executable, '-B', str(REPO / 'tools/a64/gen_decoder.py'), '--validate-only']
        with tempfile.TemporaryDirectory() as directory:
            # A different cwd must not change where the default input resolves.
            result = subprocess.run(cli, cwd=directory, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertIn('validated 335 encodings, 6 roots', result.stdout)
            source = Path(directory) / 'input.json'
            # These go through the actual JSON reader and CLI, because a
            # Python dict cannot represent duplicate keys or broken JSON syntax.
            for contents, diagnostic in [
                ('{"schema_version":1,"schema_version":1}', 'duplicate JSON object key'),
                ('{"schema_version":NaN}', 'invalid JSON constant'),
                ('{', 'Expecting property name'),
                ('{}', 'missing fields'),
            ]:
                with self.subTest(contents=contents):
                    source.write_text(contents)
                    result = subprocess.run(cli + ['--input', str(source)], cwd=directory,
                                            capture_output=True, text=True)
                    self.assertEqual(result.returncode, 1)
                    self.assertIn(diagnostic, result.stderr)
                    self.assertNotIn('Traceback', result.stderr)
                    self.assertEqual(result.stdout, '')
            result = subprocess.run(cli + ['--input', str(Path(directory) / 'missing.json')],
                                    capture_output=True, text=True)
            self.assertEqual(result.returncode, 1)
            self.assertNotIn('Traceback', result.stderr)
            # Validation should create no output alongside the temporary input.
            self.assertEqual(list(Path(directory).iterdir()), [source])


class EmitterTests(unittest.TestCase):
    """Check C rendering and CLI behavior without changing committed outputs.

    Read test_determinism_and_sharing() for in-memory rendering, then
    test_cli_generation_and_check() for the transition from strings to files.
    The remaining cases test unusual tree shapes, empty data, and text escaping.
    """

    def setUp(self):
        """Keep normalized input for direct tests and raw input for CLI fixtures."""
        self.raw = json.loads((REPO / 'isa/a64/encodings.json').read_text())
        self.document = validate_database(self.raw)
        self.cli = [sys.executable, '-B', str(REPO / 'tools/a64/gen_decoder.py')]

    def invoke(self, directory, *arguments, success=True):
        """Run generation from outside the checkout and capture its diagnostic."""
        result = subprocess.run(self.cli + ['--output-dir', str(directory), *arguments],
                                cwd=directory, text=True, capture_output=True)
        self.assertEqual(result.returncode, 0 if success else 1, result.stderr)
        self.assertNotIn('Traceback', result.stderr)
        return result

    def compile_outputs(self, directory, outputs):
        """Ask GCC to check generated declarations against the real C headers.

        The temporary include path precedes the repository path so freshly
        generated declarations are used with the existing internal C types.
        -fsyntax-only checks parsing/types and warnings without linking: this
        catches malformed initializers, but cannot prove cross-file linkage or
        decoder behavior. The production table test checks those for real input.
        """
        for name, content in outputs.items():
            path = Path(directory) / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(content)
        sources = [str(Path(directory) / name) for name in outputs if name.endswith('.c')]
        # Compile the vector header too, including any escaped example text.
        harness = Path(directory) / 'vectors_check.c'
        harness.write_text('#include "tests/unit/a64/generated_vectors.h"\n'
                           'int main(void) {\n'
                           '    return (int)(a64_generated_vector_count +\n'
                           '                 a64_generated_vectors[0].word);\n'
                           '}\n')
        sources.append(str(harness))
        result = subprocess.run(
            ['gcc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-pedantic-errors',
             '-fsyntax-only', '-I' + str(Path(directory) / 'include'),
             '-I' + str(REPO / 'include'), *sources], text=True, capture_output=True)
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_generated_license_notices(self):
        """License production outputs while keeping test artifacts header-free.

        A file emitted before license headers existed must remain recognized as
        generator-owned. Check mode reports the missing notice without writing;
        ordinary generation upgrades it without weakening the unmarked-file guard.
        """
        outputs = render(self.document)
        notice = ('/*\n'
                  ' * Copyright 2026 Maximilian Kallas (maxcka)\n'
                  ' * SPDX-License-Identifier: Apache-2.0\n'
                  ' */\n')
        marker = '/* Generated by tools/a64/gen_decoder.py. DO NOT EDIT. */\n'
        for name, text in outputs.items():
            with self.subTest(path=name):
                self.assertTrue(text.startswith(marker))
                if name.startswith('tests/'):
                    self.assertNotIn('SPDX-License-Identifier:', text)
                else:
                    self.assertTrue(text.startswith(marker + notice))
                    self.assertEqual(text.count('SPDX-License-Identifier: Apache-2.0'), 1)

        with tempfile.TemporaryDirectory() as directory:
            self.invoke(directory)
            path = Path(directory) / 'include/a64/generated/a64_ids.h'
            current = path.read_bytes()
            legacy = current.replace(notice.encode(), b'', 1)
            path.write_bytes(legacy)
            result = self.invoke(directory, '--check', success=False)
            self.assertIn('out of date', result.stderr)
            self.assertEqual(path.read_bytes(), legacy)
            self.invoke(directory)
            self.assertEqual(path.read_bytes(), current)
            self.invoke(directory, '--check')

    def test_determinism_and_sharing(self):
        """Equivalent input produces identical C and reuses equivalent recipes."""
        before = copy.deepcopy(self.document)
        outputs = render(self.document)
        self.assertEqual(before, self.document)
        # Same input twice checks determinism. These output-shape assertions
        # additionally pin the intended sharing/layout; they may need adjustment
        # after a deliberate style change even when decoding stays equivalent.
        self.assertEqual(outputs, render(self.document))
        source = outputs['src/a64/generated/a64_tables_data_processing_immediate.c']
        self.assertEqual(source.count('static const a64_operand_desc_t '), 10)
        self.assertEqual(source.count('.operand_descs = a64_generated_operands_add_immediate,'), 2)
        self.assertEqual(source.count('.operand_descs = a64_generated_operands_adds_immediate,'), 2)
        self.assertIn('31=sf | 30:23=00100010 | 22=op2_shift | 21:10=op2 | 9:5=op1 | 4:0=op0', source)
        branch_source = outputs['src/a64/generated/a64_tables_branch_system.c']
        self.assertEqual(branch_source.count('static const a64_operand_desc_t '), 19)
        self.assertEqual(branch_source.count('.operand_descs = a64_generated_operands_b_immediate,'), 2)
        self.assertIn('31:26=000101 | 25:0=op0', branch_source)
        self.assertIn('31:26=100101 | 25:0=op0', branch_source)
        self.assertIn('31:24=01010100 | 23:5=op0 | 4=0 | 3:0=op1', branch_source)
        # Conditions use only a field location, with no integer transform members.
        self.assertIn('.data.condition = {\n'
                      '            .lsb = B_CONDITIONAL_OP1_LSB,\n'
                      '            .width = B_CONDITIONAL_OP1_WIDTH,\n'
                      '        },', branch_source)
        memory_source = outputs['src/a64/generated/a64_tables_load_store.c']
        self.assertEqual(memory_source.count('static const a64_operand_desc_t '), 128)
        self.assertIn('21:10=op1_offset | 9:5=op1_base | 4:0=op0', memory_source)
        self.assertIn('20:12=op1_offset | 11:10=01 | 9:5=op1_base | 4:0=op0', memory_source)
        self.assertEqual(memory_source.count('.hook = a64_validate_ldr_writeback,'), 8)
        self.assertEqual(memory_source.count('.hook = a64_validate_str_writeback,'), 8)
        self.assertIn('20:16=op1_offset | 15:13=011 | 12=op1_offset_shift', memory_source)
        with tempfile.TemporaryDirectory() as directory:
            self.compile_outputs(directory, outputs)

    def test_simd_emission(self):
        """Compile new operand metadata and a 256-bit memory recipe in generated C."""
        document = copy.deepcopy(self.raw)
        remove_modified_operands(document)
        document['schema_version'] = 8
        entry = document['encodings'][0]
        entry['operands'] = [dict(kind='simd_register', access='write', lsb=0, width=5,
                                  view='vector', register_width=128, element_width=32)]
        entry.pop('examples', None)
        pair = next(e for e in document['encodings'] if e['id'] == 'LDP_IMMEDIATE_SIGNED_OFFSET_64')
        pair['operands'][2]['access_width'] = 256
        pair.pop('examples', None)
        outputs = render(validate_database(document))
        source = outputs['src/a64/generated/a64_tables_data_processing_immediate.c']
        self.assertIn('.data.simd_reg = {', source)
        with tempfile.TemporaryDirectory() as directory:
            self.compile_outputs(directory, outputs)

    def test_modified_immediate_emission(self):
        """Compile split literals and inspect modifier/inversion metadata and bit labels."""
        outputs = render(self.document)
        source = outputs['src/a64/generated/a64_tables_simd_fp.c']
        self.assertIn('.data.simd_modified_imm = {', source)
        self.assertIn('.mode = A64_SIMD_IMMEDIATE_MSL,', source)
        self.assertIn('.mode = A64_SIMD_IMMEDIATE_BYTE_MASK,', source)
        self.assertIn('18:16=op1_high', source)
        self.assertIn('9:5=op1_low', source)
        with tempfile.TemporaryDirectory() as directory:
            self.compile_outputs(directory, outputs)

    def test_generated_ids_and_new_instruction(self):
        """Appending JSON entries adds usable IDs without changing existing IDs.

        Compile a previously unknown opcode/encoding with the repository's
        unchanged public header. This detects accidentally falling back to the
        committed ID header instead of including the freshly generated one.
        Numeric compatibility with the handwritten IDs is separately pinned
        by test_ids.c; this test checks growth of any valid input database.
        """
        name = 'include/a64/generated/a64_ids.h'
        original = render(self.document)[name]
        raw = copy.deepcopy(self.raw)
        raw['opcodes'].append('FUTURE')
        raw['encodings'].append(dict(id='FUTURE_ENCODING', opcode='FUTURE',
                                     mask='0xff000000', value='0x02000000',
                                     attributes=[], operands=[]))
        raw['roots'].append(dict(name='future', mask='0xff000000', value='0x02000000',
                                 encodings=['FUTURE_ENCODING']))
        outputs = render(validate_database(raw))
        grown = outputs[name]
        # Existing assignments, excluding the intentionally growing COUNTs,
        # must survive byte for byte when the input arrays are appended to.
        for line in original.splitlines():
            if re.match(r'    A64_(?:OPCODE|ENCODING)_\w+ = ', line) and '_COUNT =' not in line:
                self.assertIn(line, grown)
        self.assertIn(f'A64_OPCODE_FUTURE = {len(self.raw["opcodes"]) + 1},', grown)
        self.assertIn(f'A64_ENCODING_FUTURE_ENCODING = {len(self.raw["encodings"]) + 1},', grown)
        with tempfile.TemporaryDirectory() as directory:
            self.compile_outputs(directory, outputs)
        # Public ID order is independent of the runtime dispatch tree's order.
        reordered = copy.deepcopy(self.raw)
        reordered['roots'].reverse()
        self.assertEqual(render(validate_database(reordered))[name], original)

    def test_id_header_freshness(self):
        """Missing or stale public IDs fail --check without being repaired."""
        with tempfile.TemporaryDirectory() as directory:
            self.invoke(directory)
            header = Path(directory) / 'include/a64/generated/a64_ids.h'
            header.unlink()
            result = self.invoke(directory, '--check', success=False)
            self.assertIn('a64_ids.h', result.stderr)
            self.assertFalse(header.exists())
            self.invoke(directory)
            header.write_text(header.read_text().replace('A64_OPCODE_ADD = 1,',
                                                        'A64_OPCODE_ADD = 999,'))
            stale = header.read_bytes()
            result = self.invoke(directory, '--check', success=False)
            self.assertIn('a64_ids.h', result.stderr)
            self.assertEqual(header.read_bytes(), stale)
            self.invoke(directory)
            self.invoke(directory, '--check')

    def test_shifted_register_arrays_keep_distinct_names(self):
        """Nested field labels must not overwrite an operand array's C name."""
        # Make two distinct shifted-register recipes in the same family. The
        # old local loop variable 'name' could name both arrays 'amount', causing
        # a duplicate declaration even though the input passed validation.
        entry = next(entry for entry in self.raw['encodings']
                     if entry['id'] == 'ADD_SHIFTED_REGISTER')
        entry['operands'][2]['allowed_shifts'] = ['lsl']
        outputs = render(validate_database(self.raw))
        source = outputs['src/a64/generated/a64_tables_data_processing_register.c']
        self.assertIn('static const a64_operand_desc_t a64_generated_operands_add_shifted_register[]', source)
        self.assertIn('static const a64_operand_desc_t a64_generated_operands_adds_shifted_register[]', source)
        with tempfile.TemporaryDirectory() as directory:
            self.compile_outputs(directory, outputs)

    def test_cli_generation_and_check(self):
        """Check mode detects drift without repairing it; generation repairs it."""
        with tempfile.TemporaryDirectory() as directory:
            # Missing files fail check mode without creating an output tree.
            self.invoke(directory, '--check', success=False)
            self.assertEqual(list(Path(directory).iterdir()), [])
            self.invoke(directory)
            expected = render(self.document)
            for name, content in expected.items():
                self.assertEqual((Path(directory) / name).read_bytes(), content.encode())
            paths = [Path(directory) / name for name in expected]
            # Repeating generation should preserve timestamps for identical
            # output. This matters because Make uses them to decide rebuilds.
            mtimes = [path.stat().st_mtime_ns for path in paths]
            self.invoke(directory, '--check')
            self.invoke(directory)
            self.assertEqual(mtimes, [path.stat().st_mtime_ns for path in paths])
            # Deliberately alter a generated file. --check must fail and leave
            # the bytes alone; normal generation must restore expected contents.
            target = paths[0]
            target.write_text(target.read_text() + '\n/* stale */\n')
            stale = target.read_bytes()
            self.invoke(directory, '--check', success=False)
            self.assertEqual(stale, target.read_bytes())
            self.invoke(directory)
            self.invoke(directory, '--check')
            # A renamed/removed family can leave obsolete C behind. The CLI
            # reports it rather than silently deleting files or ignoring it.
            obsolete = Path(directory) / 'src/a64/generated/a64_tables_old.c'
            obsolete.write_text('/* Obsolete family. */\n')
            result = self.invoke(directory, '--check', success=False)
            self.assertIn('obsolete output files', result.stderr)
            self.invoke(directory, success=False)
            self.assertTrue(obsolete.exists())
            obsolete.unlink()
            # Losing the generated marker changes this into an unowned file.
            # Generation must refuse to overwrite it even inside the output tree.
            target.write_text('/* Handwritten file. */\n')
            result = self.invoke(directory, success=False)
            self.assertIn('unmarked file', result.stderr)
            self.assertEqual(target.read_text(), '/* Handwritten file. */\n')

    def test_failed_input_writes_nothing(self):
        """Schema errors and unregistered hook names fail before output writes."""
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory) / 'input.json'
            source.write_text('{}')
            self.invoke(directory, '--input', str(source), success=False)
            self.raw['encodings'][0]['hook'] = 'arbitrary_c_symbol'
            source.write_text(json.dumps(self.raw))
            result = self.invoke(directory, '--input', str(source), success=False)
            self.assertIn('expected one of', result.stderr)
            self.assertEqual(list(Path(directory).iterdir()), [source])
        # render() has a normalized-input contract, but still rejects unknown
        # hook names directly instead of treating JSON text as a C expression.
        document = copy.deepcopy(self.document)
        document['encodings'][0]['hook'] = 'arbitrary_c_symbol'
        with self.assertRaisesRegex(ValidationError, 'unknown hook'):
            render(document)

    def test_register_offset_metadata_variants(self):
        """Translate all schema extension names and nested register widths to C."""
        # These temporary variants test emission/type compatibility only. They
        # keep the current encoding pattern and do not claim extra ISA coverage.
        for extend, width in [('lsl', '64'), ('uxtw', '32'), ('sxtw', '32'), ('sxtx', '64')]:
            with self.subTest(extend=extend, width=width):
                raw = copy.deepcopy(self.raw)
                entry = next(entry for entry in raw['encodings']
                             if entry['id'] == 'LDR_REGISTER_OFFSET_64')
                offset = entry['operands'][1]['offset']
                offset['extend'] = extend
                offset['register']['width_rule'] = width
                outputs = render(validate_database(raw))
                source = outputs['src/a64/generated/a64_tables_load_store.c']
                self.assertIn(f'.extend = A64_EXTEND_{extend.upper()},', source)
                with tempfile.TemporaryDirectory() as directory:
                    self.compile_outputs(directory, outputs)

    def test_recursive_and_leaf_roots(self):
        """Compile deeper trees, multiple families, and a root that is a leaf."""
        # Synthetic dispatch shape: ADD and ADDS get separate roots, with extra
        # levels beneath ADDS; SUB/SUBS share a third root. These are not proposed
        # architectural classes. They stress emitter recursion and declarations
        # across multiple family files without requiring new public C IDs.
        self.raw['encodings'] = self.raw['encodings'][:4]
        self.raw['roots'] = [
            dict(name='add', mask='0x60000000', value='0x00000000',
                 encodings=['ADD_IMMEDIATE']),
            dict(name='others', mask='0x60000000', value='0x20000000',
                 children=[dict(name='nested', mask='0x60000000', value='0x20000000',
                                children=[dict(name='adds', mask='0x60000000', value='0x20000000',
                                               encodings=['ADDS_IMMEDIATE'])])]),
            dict(name='sub', mask='0x40000000', value='0x40000000',
                 encodings=['SUB_IMMEDIATE', 'SUBS_IMMEDIATE']),
        ]
        with tempfile.TemporaryDirectory() as directory:
            self.compile_outputs(directory, render(validate_database(self.raw)))

    def test_empty_operands_and_examples(self):
        """Zero-operand descriptions and absent examples must still emit valid C."""
        # Removing ADD's operands creates an artificial metadata fixture, not a
        # correct ADD description. It checks that empty lists produce portable C
        # (no zero-length arrays), rather than testing architectural semantics.
        self.raw['encodings'] = self.raw['encodings'][:1]
        self.raw['roots'] = self.raw['roots'][:1]
        self.raw['roots'][0]['children'] = self.raw['roots'][0]['children'][:1]
        self.raw['encodings'][0]['operands'] = []
        self.raw['encodings'][0].pop('examples')
        self.raw['roots'][0]['children'][0]['encodings'] = ['ADD_IMMEDIATE']
        outputs = render(validate_database(self.raw))
        self.assertIn('a64_generated_vector_count = 0', outputs['tests/unit/a64/generated_vectors.h'])
        with tempfile.TemporaryDirectory() as directory:
            self.compile_outputs(directory, outputs)

    def test_example_text_is_c_data(self):
        """Quotes, backslashes, comments, Unicode, and newlines remain inert text."""
        # This intentionally is not assembly. The assertion is that its emitted
        # string/comment spelling passes strict C compilation, not that decoding
        # could ever produce this text or that a C runtime round-trip was tested.
        self.raw['encodings'][0]['examples'][0]['assembly'] = '"\\\n*/ ??/ café'
        outputs = render(validate_database(self.raw))
        with tempfile.TemporaryDirectory() as directory:
            self.compile_outputs(directory, outputs)


if __name__ == '__main__':
    unittest.main()
