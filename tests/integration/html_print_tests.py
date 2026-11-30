"""Offline regressions for the real HTML print audit (no browser required)."""
from pathlib import Path
import runpy
import unittest

api = runpy.run_path(str(Path(__file__).resolve().parents[2] / 'tools/check-html-print.py'))


class HtmlPrintTests(unittest.TestCase):
    def trace(self, clip=''):
        return ('<document><page mediabox="0 0 600 840">' + clip
                + '<fill_image width="100" height="20" transform="100 0 0 20 80 100"/>'
                + ('<pop_clip/>' if clip else '') + '</page></document>')

    def test_whole_image_is_accepted(self):
        images = api['placements'](self.trace())
        self.assertEqual(images[0]['rect'], [80, 100, 180, 120])
        self.assertFalse(images[0]['clipped'])

    def test_scroller_clips_right_end(self):
        clip = '<clip_path><moveto x="80" y="100"/><lineto x="130" y="100"/><lineto x="130" y="120"/><lineto x="80" y="120"/><closepath/></clip_path>'
        self.assertTrue(api['placements'](self.trace(clip))[0]['clipped'])

    def test_clip_transform_is_applied(self):
        clip = '<clip_path transform="2 0 0 2 0 0"><moveto x="40" y="50"/><lineto x="90" y="50"/><lineto x="90" y="60"/><lineto x="40" y="60"/><closepath/></clip_path>'
        self.assertFalse(api['placements'](self.trace(clip))[0]['clipped'])

    def test_unknown_clipping_fails_closed(self):
        self.assertTrue(api['placements'](self.trace('<clip_text/>'))[0]['clipped'])

    def test_broken_clip_stack_is_rejected(self):
        with self.assertRaises(ValueError):
            api['placements']('<document><page mediabox="0 0 600 840"><pop_clip/></page></document>')

    def page(self, labels):
        return [{'width': 600, 'height': 840, 'words': [
            {'text': s, 'rect': [80, 130 + i * 20, 110, 140 + i * 20]} for i, s in enumerate(labels)]}]

    def audit(self, labels, images=None, expected=None):
        return api['audit'](self.page(labels), images or [], expected or [],
                            [600 * 25.4 / 72, 840 * 25.4 / 72, 25, 25, 25, 25],
                            [('T', 2)], 'Header', ['BodyEnd'])

    def test_all_rows_and_repeated_header_are_required(self):
        self.assertEqual(self.audit(['Header', 'T001', 'T002', 'BodyEnd']), [])
        self.assertTrue(any('missing or duplicated' in e for e in self.audit(['Header', 'T001', 'BodyEnd'])))
        self.assertTrue(any('header is missing' in e for e in self.audit(['T001', 'T002', 'BodyEnd'])))

    def test_duplicate_marker_is_rejected(self):
        self.assertTrue(any('duplicated' in e for e in self.audit(['Header', 'T001', 'T001', 'T002', 'BodyEnd'])))

    def test_missing_or_clipped_formula_is_rejected(self):
        e = [{'size': [100, 20]}]
        self.assertTrue(any('placements missing' in f for f in self.audit(['Header', 'T001', 'T002', 'BodyEnd'], expected=e)))
        image = {'page': 1, 'size': [100, 20], 'rect': [80, 90, 180, 110], 'clipped': True}
        self.assertTrue(any('is clipped' in f for f in self.audit(['Header', 'T001', 'T002', 'BodyEnd'], [image], e)))


if __name__ == '__main__':
    unittest.main()
