"""Check inventory boundaries, external-control failures, and real compiled code.

Strict acceptance requires complete default/integer support at every optimization with
the reviewed toolchain. Do not pin compiler-dependent counts in the tests; stable
assembly controls have a fixed size. Retain all words, independently compare
objdump, and prove that unsupported/invalid/wrong/missing results fail the gate.
"""

from contextlib import redirect_stdout
import copy
import io
import json
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch


REPO = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(REPO / 'tools/a64'))
import survey_instructions as survey


class SurveyParserTests(unittest.TestCase):
    """Prove that unsupported forms and corrupted oracle records stay visible."""

    def test_symbol_boundaries_exclude_runtime_and_padding(self):
        """Only bytes inside sized workload symbols contribute to the inventory."""
        symbols = ('00001000 00000004 T _start\n'
                   '00001010 00000008 T survey_sort\n'
                   '00001020 00000004 t survey_sort.constprop.0\n')
        disassembly = (' 1000: d503201f hint #0x0\n'
                       ' 1010: 91000400 add x0, x0, #0x1\n'
                       ' 1014: d65f03c0 ret\n'
                       ' 1018: d503201f hint #0x0\n'
                       ' 1020: d65f03c0 ret\n')
        rows = survey.read_instructions(disassembly, survey.application_functions(symbols))
        self.assertEqual([row.address for row in rows], [0x1010, 0x1014, 0x1020])
        self.assertEqual(rows[-1].function, 'survey_sort.constprop.0')
        with self.assertRaisesRegex(ValueError, 'missing objdump word'):
            survey.read_instructions(disassembly.replace('1014:', '101c:'),
                                     survey.application_functions(symbols))
        with self.assertRaisesRegex(ValueError, 'function extent'):
            survey.application_functions('1000 0003 T survey_sort')
        with self.assertRaisesRegex(ValueError, 'missing size'):
            survey.application_functions('1000 T survey_unsized\n1010 0004 T main')
        with self.assertRaisesRegex(ValueError, 'duplicate'):
            survey.read_instructions(disassembly + ' 1010: 91000400 add x0, x0, #1\n',
                                     survey.application_functions(symbols))
        with self.assertRaisesRegex(ValueError, 'no sized'):
            survey.application_functions('1000 0004 T _start')
        with self.assertRaisesRegex(ValueError, 'overlapping'):
            survey.read_instructions(disassembly, [(0x1010, 0x1018, 'main'),
                                                   (0x1014, 0x1018, 'survey_alias')])
        with self.assertRaisesRegex(ValueError, 'data/unknown'):
            survey.read_instructions(' 1010: 00000000 .word 0x0', [(0x1010, 0x1014, 'main')])

    def test_wrong_successes_and_missing_results_fail(self):
        """A wrong register/value/branch address cannot be counted as coverage."""
        row = survey.Instruction('survey_test', 0x1000, 0x91000400, 'add x0, x0, #0x1')
        survey.check_decoding([row], 'unsupported\n')
        self.assertFalse(row.supported)
        for output in ('ok\tadd x1, x0, #1\n', 'ok\tadd x0, x0, #2\n',
                       '', 'unallocated\n'):
            with self.subTest(output=output), self.assertRaises(ValueError):
                survey.check_decoding([row], output)
        survey.check_decoding([row], 'ok\tadd x0, x0, #1\n')
        self.assertTrue(row.supported)
        branch = survey.Instruction('survey_test', 0x1000, 0x14000001, 'b 1004 <next>')
        with self.assertRaises(ValueError):
            survey.check_decoding([branch], 'ok\tb 0x1008\n')

    def test_strict_word_results(self):
        """Strict mode rejects gaps, bad text, decoder errors, and missing/extra rows."""
        row = survey.Instruction('survey_test', 0x1000, 0x91000400, 'add x0, x0, #0x1')
        survey.check_decoding([row], 'ok\tadd x0, x0, #1\n', require_supported=True)
        self.assertTrue(row.supported)
        # A repeated exploratory check must clear the preceding success.
        survey.check_decoding([row], 'unsupported\n')
        self.assertFalse(row.supported)
        self.assertEqual(row.decoded, '')
        for output in ('unsupported\n', 'ok\tadd x1, x0, #1\n',
                       'ok\tadd x0, x0, #2\n', 'unallocated\n', 'unpredictable\n',
                       'internal\n', 'format_error\n', '',
                       'ok\tadd x0, x0, #1\nunsupported\n'):
            with self.subTest(output=output), self.assertRaises(ValueError):
                survey.check_decoding([row], output, require_supported=True)
        with self.assertRaisesRegex(ValueError, 'empty'):
            survey.check_decoding([], '', require_supported=True)

    def test_all_four_integer_builds_required(self):
        """Default coverage, duplicate builds, and empty inventories cannot satisfy acceptance."""
        row = survey.Instruction('main', 0x1000, 0x91000400, 'add x0, x0, #1',
                                 supported=True, decoded='add x0, x0, #0x1')
        complete = [dict(profile='integer', optimization=level, instructions=[row])
                    for level in range(4)]
        default = dict(profile='default', optimization=0,
                       instructions=[survey.Instruction('main', 0x1000, 0, 'fmov d0, x0')])
        survey.check_integer_coverage(complete + [default])
        for runs in (complete[:-1], complete + [complete[0]],
                     [dict(run, profile='default') for run in complete]):
            with self.subTest(runs=runs), self.assertRaisesRegex(ValueError, 'exactly one'):
                survey.check_integer_coverage(runs)
        for instructions in ([], [survey.Instruction('main', 0x1000, 0, 'svc #0')],
                             [survey.Instruction('main', 0x1000, 0, 'nop', supported=True)]):
            runs = copy.deepcopy(complete)
            runs[2]['instructions'] = instructions
            with self.subTest(instructions=instructions), self.assertRaises(ValueError):
                survey.check_integer_coverage(runs)

    def test_all_eight_builds_required(self):
        """Neither missing/duplicate builds nor stale checked-text flags can pass."""
        row = survey.Instruction('main', 0x1000, 0x1e622820, 'fadd d0, d1, d2',
                                 supported=True, decoded='fadd d0, d1, d2')
        complete = [dict(profile=profile, optimization=level, instructions=[copy.deepcopy(row)])
                    for profile in ('default', 'integer') for level in range(4)]
        survey.check_full_coverage(complete)
        for index in range(8):
            for runs in (complete[:index] + complete[index+1:], complete + [complete[index]]):
                with self.subTest(index=index), self.assertRaises(ValueError):
                    survey.check_full_coverage(runs)
            for instructions in ([], [survey.Instruction('main', 0x1000, 0, 'fdiv d0, d1, d2')],
                                 [survey.Instruction('main', 0x1000, 0, 'fadd d0, d1, d2', supported=True)],
                                 [survey.Instruction('main', 0x1000, 0, 'fadd d0, d1, d2',
                                                     supported=True, decoded='fadd s0, s1, s2')]):
                runs = copy.deepcopy(complete)
                runs[index]['instructions'] = instructions
                with self.subTest(index=index, instructions=instructions), self.assertRaises(ValueError):
                    survey.check_full_coverage(runs)
        for profile in ('default', 'integer'):
            with self.subTest(profile=profile), self.assertRaisesRegex(ValueError, 'profiles'):
                survey.check_full_coverage([run for run in complete if run['profile'] == profile])
        with self.assertRaisesRegex(ValueError, 'profiles'):
            survey.check_full_coverage(complete + [dict(profile='unknown', optimization=0, instructions=[row])])

    def test_fp_simd_text_and_status_failures(self):
        """Strict checks preserve precision, banks, arrangement, reduction, half, and modifiers."""
        cases = [
            (0x1e622820, 'fadd d0, d1, d2', 'fadd s0, s1, s2'),
            (0x9e780000, 'fcvtzs x0, d0', 'fcvtzs d0, d0'),
            (0x4ea28420, 'add v0.4s, v1.4s, v2.4s', 'add v0.2s, v1.2s, v2.2s'),
            (0x4eb1b800, 'addv s0, v0.4s', 'addp d0, v0.2d'),
            (0x4f20a420, 'sshll2 v0.2d, v1.4s, #0', 'sshll v0.2d, v1.2s, #0'),
            (0x6ea11000, 'uaddw2 v0.2d, v0.2d, v1.4s', 'uaddw v0.2d, v0.2d, v1.2s'),
            (0x4f00d420, 'movi v0.4s, #1, msl #16', 'movi v0.4s, #1, lsl #16'),
            (0x6f000400, 'mvni v0.4s, #0', 'movi v0.4s, #0'),
            (0x2f04e400, 'movi d0, #0xff00000000000000', 'movi d0, #0x7f00000000000000'),
        ]
        for word, good, bad in cases:
            row = survey.Instruction('survey_fp', 0x1000, word, good)
            survey.check_decoding([row], 'ok\t' + good + '\n', require_supported=True)
            for output in ('ok\t' + bad + '\n', 'unsupported\n', 'unallocated\n',
                           'unpredictable\n', 'internal\n', 'format_error\n', '',
                           'ok\t' + good + '\nunsupported\n'):
                with self.subTest(word=hex(word), output=output), self.assertRaises(ValueError):
                    survey.check_decoding([row], output, require_supported=True)

    def test_reviewed_toolchain(self):
        """Packaging text is retained; a changed/missing cross-tool version requires review."""
        versions = {'aarch64-linux-gnu-gcc': 'aarch64-linux-gnu-gcc (Debian 12.2.0-14) 12.2.0',
                    'aarch64-linux-gnu-objdump': 'GNU objdump (GNU Binutils for Debian) 2.40',
                    'aarch64-linux-gnu-nm': 'GNU nm (GNU Binutils for Debian) 2.40'}
        survey.check_reviewed_toolchain(versions)
        for tool in versions:
            for version in ('unrecognized', '13.1.0', '2.41', ''):
                with self.subTest(tool=tool, version=version), self.assertRaisesRegex(
                        ValueError, 'unreviewed toolchain'):
                    survey.check_reviewed_toolchain(dict(versions, **{tool: version}))
        with self.assertRaises(ValueError):
            survey.check_reviewed_toolchain({})

    def test_failed_run_removes_old_acceptance(self):
        """An early gate failure cannot leave a previous passing summary in place."""
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory)
            for name in ('inventory.json', 'report.md'):
                (output / name).write_text('stale passed result')
            with patch.object(survey, 'run', return_value='unreviewed compiler 99.0\n'):
                with self.assertRaisesRegex(ValueError, 'unreviewed toolchain'):
                    survey.main(['--output', directory, '--require-coverage'])
            self.assertFalse((output / 'inventory.json').exists())
            self.assertFalse((output / 'report.md').exists())

    def test_byte_zero_shift_spelling(self):
        """Byte S may change optional #0 text, never extension or effective scale."""
        normalize = survey.normalize_assembly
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

    def test_normalization_preserves_encoding_distinctions(self):
        """Only documented alternate spellings collapse; operand forms survive."""
        normalize = survey.normalize_assembly
        self.assertEqual(normalize('add x0, x1, #1, lsl #12'), normalize('add x0, x1, #0x1000'))
        self.assertEqual(normalize('b.eq 1000 <target> // b.none'), normalize('b.eq 0x1000'))
        self.assertEqual(normalize('tbz w0, #1, 1000 <target>'), normalize('tbz w0, #1, 0x1000'))
        self.assertEqual(normalize('hint #0x0'), normalize('nop'))
        for left, right in [('hint #1', 'nop'), ('add x0, x1, x2, lsl #3', 'add x0, x1, x2'),
                            ('ldr x0, [x1, #8]!', 'ldr x0, [x1], #8'),
                            ('add x0, x1, w2, uxtw', 'add x0, x1, w2, sxtw'),
                            ('ldp w0, w1, [x2]', 'ldp x0, x1, [x2]')]:
            with self.subTest(left=left, right=right):
                self.assertNotEqual(normalize(left), normalize(right))
                self.assertNotEqual(survey.instruction_form(left), survey.instruction_form(right))


class CompiledSurveyTests(unittest.TestCase):
    """Build real cross/native code; require no AArch64 execution environment."""

    def test_full_acceptance_and_decoder_stream(self):
        """Require real strict CLI acceptance, stable controls, and loader/CLI checks."""
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory)
            log = survey.run([sys.executable, '-B', str(REPO / 'tools/a64/survey_instructions.py'),
                              '--output', str(output), '--require-coverage'])
            self.assertIn('Default and integer coverage gate: PASSED', log)
            inventory = json.loads((output / 'inventory.json').read_text())
            self.assertEqual(len(inventory['runs']), 8)
            self.assertEqual(inventory['acceptance']['status'], 'passed')
            self.assertTrue(inventory['acceptance']['required'])
            self.assertEqual(inventory['acceptance']['profiles'], ['default', 'integer'])
            survey.check_reviewed_toolchain(inventory['tools'])
            controls = inventory['controls']['instructions']
            self.assertEqual(len(controls), 236)  # Authored assembly, not compiler output.
            self.assertEqual(controls[0]['word'], 0x1100a820)
            self.assertEqual(controls[-1]['word'], 0xd65f03c0)
            self.assertTrue(all(row['supported'] and row['decoded'] for row in controls))
            expected_mnemonics = {
                'add', 'adds', 'sub', 'subs', 'and', 'orr', 'eor', 'ands', 'bic', 'orn', 'eon', 'bics',
                'sbfm', 'bfm', 'ubfm', 'csel', 'csinc', 'madd', 'msub', 'umaddl', 'umulh', 'sdiv', 'udiv',
                'adr', 'adrp', 'movz', 'movn', 'movk', 'ldr', 'str', 'ldur', 'stur', 'ldp', 'stp',
                'ldrb', 'strb', 'ldrh', 'strh', 'ldrsw', 'b', 'bl', 'b.eq', 'b.nv', 'cbz', 'cbnz',
                'tbz', 'tbnz', 'br', 'blr', 'ret', 'hint', 'fmov', 'fadd', 'fmul',
                'scvtf', 'ucvtf', 'fcvtzs', 'movi', 'mvni', 'addv', 'addp',
                'sshll', 'sshll2', 'ushll', 'ushll2', 'uaddw', 'uaddw2'}
            self.assertEqual({row['assembly'].split()[0] for row in controls}, expected_mnemonics)
            self.assertTrue(all(row['supported'] for result in inventory['runs']
                                if result['profile'] == 'default' for row in result['instructions']))
            levels = [result['optimization'] for result in inventory['runs']
                      if result['profile'] == 'integer']
            self.assertEqual(sorted(levels), [0, 1, 2, 3])
            expected_functions = {'main', 'survey_sort', 'survey_search', 'survey_crc',
                                  'survey_dijkstra', 'survey_heap_pop', 'survey_run',
                                  'survey_unsigned_divide'}
            for result in inventory['runs']:
                rows = result['instructions']
                functions = result['functions']
                self.assertTrue(expected_functions <= {entry['name'] for entry in functions})
                self.assertEqual(len(rows), sum(entry['size'] // 4 for entry in functions))
                self.assertTrue(any(row['supported'] for row in rows))
                self.assertTrue(all(row['supported'] for row in rows))
                self.assertEqual(any(entry['name'].startswith('survey_dot') for entry in functions),
                                 result['profile'] == 'default')
                self.assertTrue(all(row['decoded'] for row in rows if row['supported']))
                self.assertTrue((output / f"{result['profile']}-O{result['optimization']}.objdump").exists())
            integration = REPO / 'tests/integration/test_instruction_coverage.sh'
            survey.run(['bash', str(integration), str(output / 'inventory.json')])
            wrong = copy.deepcopy(inventory)
            wrong['controls']['instructions'][0]['word'] ^= 1
            (output / 'wrong.json').write_text(json.dumps(wrong))
            mismatch = subprocess.run(['bash', str(integration), str(output / 'wrong.json')],
                                      text=True, capture_output=True)
            self.assertNotEqual(mismatch.returncode, 0)
            self.assertIn('CLI mismatch', mismatch.stderr)
            for change in ('missing_build', 'duplicate_build', 'missing_word', 'duplicate_word',
                           'wrong_precision', 'wrong_arrangement', 'wrong_modifier', 'wrong_upper_half',
                           'stale_decoded_text', 'integer_only_claim'):
                wrong = copy.deepcopy(inventory)
                if change == 'missing_build':
                    wrong['runs'].pop(0)
                elif change == 'duplicate_build':
                    wrong['runs'].append(copy.deepcopy(wrong['runs'][0]))
                elif change == 'missing_word':
                    wrong['runs'][0]['instructions'].pop()
                elif change == 'duplicate_word':
                    wrong['runs'][0]['instructions'].append(wrong['runs'][0]['instructions'][0])
                elif change == 'integer_only_claim':
                    wrong['acceptance']['profiles'] = ['integer']
                else:
                    prefix, old, new = {
                        'wrong_precision': ('fadd d', 'd', 's'),
                        'wrong_arrangement': ('add v31.4s', '.4s', '.2s'),
                        'wrong_modifier': ('movi v31.4s, #0x20, msl', 'msl', 'lsl'),
                        'wrong_upper_half': ('sshll2 ', 'sshll2', 'sshll'),
                        'stale_decoded_text': ('fadd d', 'd', 's'),
                    }[change]
                    row = next(row for row in wrong['controls']['instructions']
                               if row['decoded'].startswith(prefix))
                    if change in ('wrong_precision', 'stale_decoded_text'):
                        row['decoded'] = re.sub(r'\bd(\d+)\b', r's\1', row['decoded'])
                    else:
                        row['decoded'] = row['decoded'].replace(old, new)
                    if change != 'stale_decoded_text':
                        row['assembly'] = row['decoded']
                path = output / 'wrong.json'
                path.write_text(json.dumps(wrong))
                mismatch = subprocess.run(['bash', str(integration), str(path)], text=True, capture_output=True)
                with self.subTest(change=change):
                    self.assertNotEqual(mismatch.returncode, 0, mismatch.stdout)
            adapter = output / 'survey_decode'
            self.assertEqual(survey.run([str(adapter)], input='1000 91000400\n1004 d4000001\n'),
                             'ok\tadd x0, x0, #0x1\nunsupported\n')
            # SVC is assembled independently, not a JSON-derived expected word.
            source = output / 'unsupported.S'
            source.write_text('.text\n.global survey_unsupported\n'
                              '.type survey_unsupported, %function\n'
                              'survey_unsupported:\n svc #0\n'
                              '.size survey_unsupported, .-survey_unsupported\n')
            unsupported_elf = output / 'unsupported.elf'
            survey.run(['aarch64-linux-gnu-gcc', '-nostdlib', '-static', '-no-pie',
                        '-Wl,-e,survey_unsupported', str(source), '-o', str(unsupported_elf)])
            args = (unsupported_elf, 'aarch64-linux-gnu-objdump', 'aarch64-linux-gnu-nm',
                    adapter, output / 'unsupported.objdump')
            _, rows = survey.inspect_elf(*args)
            self.assertEqual(len(rows), 1)
            self.assertFalse(rows[0].supported)
            with self.assertRaisesRegex(ValueError, 'unsupported instruction in survey_unsupported'):
                survey.inspect_elf(*args, require_supported=True)
            # Reserved W shifted-add amount 32 is recognized-unallocated, not
            # a coverage gap. SVC above is deliberately outside the integer plan.
            for word in ('0b028020', 'f8400c00', '6d400000'):
                invalid = subprocess.run([str(adapter)], input=f'1000 {word}\n',
                                         text=True, capture_output=True)
                self.assertNotEqual(invalid.returncode, 0)
                self.assertIn('decode failed', invalid.stderr)
            malformed = subprocess.run([str(adapter)], input='not-a-word\n',
                                       text=True, capture_output=True)
            self.assertNotEqual(malformed.returncode, 0)

    def test_strict_command_rejects_real_unsupported_workload(self):
        """A real assembled SVC is a measured gap in exploration and a strict failure."""
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory)
            workload = output / 'deliberately_unsupported.c'
            workload.write_text('int main(void) { __asm__ volatile ("svc #0"); return 0; }\n')
            with patch.object(survey, 'WORKLOAD', workload), redirect_stdout(io.StringIO()):
                survey.main(['--output', directory])
                inventory = json.loads((output / 'inventory.json').read_text())
                self.assertEqual(inventory['acceptance']['status'], 'not_requested')
                self.assertTrue(all(any(not row['supported'] for row in run['instructions'])
                                    for run in inventory['runs']))
                with self.assertRaisesRegex(ValueError, 'unsupported instruction in main'):
                    survey.main(['--output', directory, '--require-coverage'])
            self.assertFalse((output / 'inventory.json').exists())
            self.assertFalse((output / 'report.md').exists())

    def test_full_gate_rejects_real_default_only_fp_gap(self):
        """A default-only FDIV gap passes the legacy integer milestone, never v0.1 acceptance."""
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory)
            workload = output / 'unsupported_fp.c'
            workload.write_text('int main(void) {\n#ifndef SURVEY_INTEGER_ONLY\n'
                                '__asm__ volatile ("fdiv d0, d1, d2" ::: "v0");\n'
                                '#endif\nreturn 0; }\n')
            with patch.object(survey, 'WORKLOAD', workload), redirect_stdout(io.StringIO()):
                survey.main(['--output', directory, '--require-integer-coverage'])
                inventory = json.loads((output / 'inventory.json').read_text())
                self.assertEqual(inventory['acceptance']['profiles'], ['integer'])
                for result in inventory['runs']:
                    if result['profile'] == 'default':
                        self.assertTrue(any(not row['supported'] and row['assembly'].split()[0] == 'fdiv'
                                            for row in result['instructions']))
                    else:
                        self.assertTrue(all(row['supported'] for row in result['instructions']))
                integration = REPO / 'tests/integration/test_instruction_coverage.sh'
                failed = subprocess.run(['bash', str(integration), str(output / 'inventory.json')],
                                         text=True, capture_output=True)
                self.assertNotEqual(failed.returncode, 0)
                self.assertIn('both profiles', failed.stderr)
                with self.assertRaisesRegex(ValueError, 'unsupported instruction in main'):
                    survey.main(['--output', directory, '--require-coverage'])
            self.assertFalse((output / 'inventory.json').exists())
            self.assertFalse((output / 'report.md').exists())

    def test_omitted_profile_cannot_publish_acceptance(self):
        """Dropping a build profile cannot silently shrink the full gate's contract."""
        with tempfile.TemporaryDirectory() as directory:
            with patch.object(survey, 'PROFILES', {'integer': survey.PROFILES['integer']}), \
                    redirect_stdout(io.StringIO()), self.assertRaisesRegex(ValueError, 'profiles'):
                survey.main(['--output', directory, '--require-coverage'])
            self.assertFalse((Path(directory) / 'inventory.json').exists())
            self.assertFalse((Path(directory) / 'report.md').exists())

    def test_native_checksums_agree_across_optimization(self):
        """Runtime seeds keep work observable, with host -O0 as a consistency control.

        Algorithm correctness has separate hand-worked C assertions. Comparing
        host checksums across optimizations is supplementary and does not claim
        to execute or validate the cross-compiled AArch64 instruction semantics.
        """
        with tempfile.TemporaryDirectory() as directory:
            for profile in ('default', 'integer'):
                expected = None
                for optimization in range(4):
                    executable = Path(directory) / f'{profile}-O{optimization}'
                    flags = ['-DSURVEY_INTEGER_ONLY'] if profile == 'integer' else []
                    survey.run(['gcc', '-std=c11', '-Wall', '-Wextra', '-Werror',
                                f'-O{optimization}', *flags, str(survey.WORKLOAD), '-o', str(executable)])
                    checksums = [survey.run([str(executable), seed]).strip()
                                 for seed in ('0', '1', '12345', '4294967295')]
                    if expected is None:
                        expected = checksums
                        self.assertGreater(len(set(checksums)), 1)
                    self.assertEqual(checksums, expected)


if __name__ == '__main__':
    unittest.main()
