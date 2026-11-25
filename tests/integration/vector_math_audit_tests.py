"""Run with python3 -B tests/integration/vector_math_audit_tests.py (Pillow)."""

from pathlib import Path
import runpy
import unittest

from PIL import Image, ImageDraw


audit = runpy.run_path(str(Path(__file__).resolve().parents[2] / "tools/check-vector-math.py"))


def glyphs(offset=0, missing=False):
    image = Image.new("L", (100, 100))
    draw = ImageDraw.Draw(image)
    draw.line((20 + offset, 20, 20 + offset, 70), fill=255)
    draw.ellipse((30 + offset, 30, 50 + offset, 70), outline=255)
    if not missing:
        draw.line((60 + offset, 20, 80 + offset, 70), fill=255)
    return image


class VectorAuditTests(unittest.TestCase):
    def test_equal_glyphs(self):
        self.assertEqual(audit["glyph_coverage"](glyphs(), glyphs()), (1, 1))

    def test_one_pixel_hinting_difference_is_allowed(self):
        overlap, coverage = audit["glyph_coverage"](glyphs(), glyphs(offset=1))
        self.assertLess(overlap, 0.9)
        self.assertGreaterEqual(coverage, 0.995)

    def test_missing_glyph_cannot_be_hidden_by_tolerance(self):
        _, coverage = audit["glyph_coverage"](glyphs(), glyphs(missing=True))
        self.assertLess(coverage, 0.995)

    def test_displaced_glyphs_cannot_be_hidden_by_tolerance(self):
        _, coverage = audit["glyph_coverage"](glyphs(), glyphs(offset=4))
        self.assertLess(coverage, 0.995)


if __name__ == "__main__":
    unittest.main()
