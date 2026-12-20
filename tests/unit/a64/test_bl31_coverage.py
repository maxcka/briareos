"""Check the BL31 acceptance gate without an external firmware checkout."""

from pathlib import Path
import sys
import unittest

REPO = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(REPO / 'tools/a64'))
from check_bl31_coverage import check_cfg, check_words, padding_words


class Bl31CoverageTests(unittest.TestCase):
    def setUp(self):
        """Provide independent expectations for code, mapping data, and fill."""
        self.reference = [(0x1000, 0xfa421800, 'ccmp x0, #2, #0, ne // ne = any'),
                          (0x1004, 0x885ffc02, '.word 0x885ffc02'),
                          (0x1008, 0, 'udf #0')]
        self.actual = [(0x1000, 0xfa421800, 'ccmp x0, #0x2, #0x0, ne'),
                       (0x1004, 0x885ffc02, 'ldaxr w2, [x0]'),
                       (0x1008, 0, '.inst 0x00000000 // unsupported')]
        self.padding = range(0x1008, 0x100c, 4)

    def test_counts(self):
        """Count code separately and still require bytes for data and fill."""
        self.assertEqual(check_words(self.reference, self.actual, self.padding), (1, 1, 1))
        self.actual[1] = (0x1004, 0x885ffc03, 'ldaxr w3, [x0]')
        with self.assertRaisesRegex(ValueError, 'expected 0x1004: 885ffc02'):
            check_words(self.reference, self.actual, self.padding)

    def test_reject_missing_address_and_unsupported(self):
        """A skipped address, unknown word, or changed operand fails coverage."""
        with self.assertRaisesRegex(ValueError, 'expected 3 CLI words, got 2'):
            check_words(self.reference, self.actual[:-1], self.padding)
        for row in [(0x1004, 0xfa421800, self.actual[0][2]),
                    (0x1000, 0xfa421800, '.inst 0xfa421800 // unsupported'),
                    (0x1000, 0xfa421800, 'ccmp x1, #0x2, #0x0, ne')]:
            with self.subTest(row=row), self.assertRaisesRegex(ValueError, '0x1000'):
                check_words(self.reference, [row, *self.actual[1:]], self.padding)
        self.reference[0] = (0x1000, 0xfa421800, '.inst 0xfa421800')
        with self.assertRaisesRegex(ValueError, 'objdump: .inst'):
            check_words(self.reference, self.actual, self.padding)

    def test_fill_requires_map_range_and_zero_word(self):
        """Only independently mapped zero words count as linker fill."""
        with self.assertRaisesRegex(ValueError, '0x1008'):
            check_words(self.reference, self.actual, range(0))
        self.reference[2] = (0x1008, 1, 'udf #1')
        self.actual[2] = (0x1008, 1, '.inst 0x00000001 // unsupported')
        with self.assertRaisesRegex(ValueError, 'nonzero word in linker fill'):
            check_words(self.reference, self.actual, self.padding)
        self.assertEqual(len(padding_words(' *fill*  0x000000000e097b74  0x48c\n')), 291)
        with self.assertRaisesRegex(ValueError, 'unexpected .text fill ranges'):
            padding_words(' *fill*  0x000000000e097b74  0x490\n')

    def test_cfg_smoke(self):
        """Require the former barrier and the exception edge in the full CFG."""
        graph = ('CFG at 0xe090000: 44 blocks, 180 words\n'
                 '  0xe090014: d51ec000  msr vbar_el3, x0\n'
                 '    exception return -> ELR_ELx (unresolved)\n')
        check_cfg(graph)
        with self.assertRaisesRegex(ValueError, 'unexpected BL31 entry CFG'):
            check_cfg(graph + '  .inst 0x00000000 // stops path: unsupported\n')


if __name__ == '__main__':
    unittest.main()
