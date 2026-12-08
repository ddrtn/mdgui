"""Protocol, incomplete-output and preservation checks for the font probe."""
import json
from pathlib import Path
import runpy
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

API = runpy.run_path(str(Path(__file__).resolve().parents[2] / 'tools/check-code-font.py'))


def metrics():
    # A different upright baseline ensures mixed styles use that reference.
    return '\n'.join(f'{index}|100|100|100|120|120|Face-{index // 4}'
                     for index in range(16))


class CodeFontProbeTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory(prefix='mdgui font кириллица ')
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.output = self.root / 'report'

    def test_font_expressions_are_rejected_before_writes_or_launch(self):
        for value in ['', ' bad', 'Font\\input{x}', 'Font%comment', 'Font\nname',
                      '$(touch unwanted)', '`touch unwanted`', 'Font;command']:
            with self.subTest(value=value), patch('subprocess.run') as command:
                with self.assertRaises(ValueError):
                    API['probe'](value, self.output, sys.executable)
                self.assertFalse(self.output.exists())
                command.assert_not_called()

    def test_existing_results_are_preserved(self):
        self.output.mkdir()
        original = self.output / 'report.json'
        original.write_bytes(b'original report')
        with patch('subprocess.run') as command, self.assertRaises(FileExistsError):
            API['probe']('Liberation Mono', self.output, sys.executable)
        self.assertEqual(original.read_bytes(), b'original report')
        command.assert_not_called()

    def test_missing_compiler_does_not_create_output(self):
        with patch('shutil.which', return_value=None), self.assertRaises(ValueError):
            API['probe']('Liberation Mono', self.output)
        self.assertFalse(self.output.exists())

    def test_compiler_failure_has_an_incomplete_atomic_report(self):
        result = subprocess.CompletedProcess([], 9, b'controlled failure', b'')
        with patch('subprocess.run', return_value=result) as command:
            report = API['probe']('Liberation Mono', self.output, sys.executable)
        self.assertFalse(report['complete'])
        self.assertEqual(report['return_code'], 9)
        self.assertIn('-no-shell-escape', command.call_args.args[0])
        self.assertEqual(command.call_args.kwargs['cwd'], self.output)
        self.assertFalse(command.call_args.kwargs.get('shell', False))
        self.assertEqual(json.loads((self.output / 'report.json').read_text()), report)
        self.assertEqual((self.output / 'console.log').read_bytes(), b'controlled failure')
        self.assertFalse(list(self.output.glob('.report-*')))

    def test_success_without_pdf_is_not_accepted(self):
        with patch('subprocess.run', return_value=subprocess.CompletedProcess([], 0, b'', b'')):
            report = API['probe']('Liberation Mono', self.output, sys.executable)
        self.assertFalse(report['complete'])
        self.assertIn('error', report)

    def test_timeout_keeps_a_partial_report(self):
        with patch('subprocess.run', side_effect=subprocess.TimeoutExpired('xelatex', 1)):
            report = API['probe']('Liberation Mono', self.output, sys.executable, 1)
        self.assertFalse(report['complete'])
        self.assertEqual(json.loads((self.output / 'report.json').read_text()), report)

    def test_truncated_duplicate_and_invalid_dimensions_are_rejected(self):
        lines = metrics().splitlines()
        for value in ['\n'.join(lines[:-1]), metrics() + '\n' + lines[0],
                      metrics().replace('|100|', '|2147483648|', 1),
                      metrics().replace('|100|', '|wrong|', 1)]:
            with self.subTest(value=value[:45]), self.assertRaises(ValueError):
                API['parse_metrics'](value, '')

    def test_equal_advance_does_not_claim_visual_acceptance(self):
        rows = API['parse_metrics'](metrics(), '')
        self.assertEqual(len(rows), 16)
        self.assertTrue(all(row['advance_matches_base'] for row in rows))
        self.assertTrue(all(not row['visual_alignment_verified'] for row in rows))
        self.assertEqual({row['shape'] for row in rows},
                         {'regular', 'bold', 'italic', 'bolditalic'})

    def test_missing_glyphs_cannot_pass_on_matching_width(self):
        rows = API['parse_metrics'](metrics(),
            'MDGUI-BEGIN:0\nMissing character: no glyph in font\nMDGUI-END:0\n')
        self.assertFalse(rows[0]['advance_matches_base'])
        self.assertTrue(rows[0]['missing_glyphs'])
        self.assertTrue(rows[1]['advance_matches_base'])

    def test_color_model_substitution_is_not_a_font_warning(self):
        font = 'LaTeX Font Warning: Some font shapes were not available.'
        package = 'Package fontspec Warning: Requested script is unavailable.'
        color = "Package xcolor Info: Model `HTML' substituted by `rgb'."
        self.assertEqual(API['font_warnings'](color + '\n' + font + '\n' + package),
                         [font, package])


if __name__ == '__main__':
    unittest.main()
