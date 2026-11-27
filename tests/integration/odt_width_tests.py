"""Pure regressions for the office width audit; no Office installation required."""

from pathlib import Path
import runpy
import unittest

audit = runpy.run_path(str(Path(__file__).resolve().parents[2] / "tools/check-odt-math.py"))
issues = audit["width_issues"]


class WidthTests(unittest.TestCase):
    def test_fitting_object(self):
        self.assertEqual(issues({"math": {"width": 9800}}, 9800, "before"), [])

    def test_rounding(self):
        self.assertEqual(issues({"math": {"width": 9820}}, 9800, "before"), [])
        self.assertEqual(len(issues({"math": {"width": 9821}}, 9800, "before")), 1)

    def test_overflow_is_not_silently_accepted(self):
        result = issues({"math": {"width": 14242}}, 9803, "after")
        self.assertEqual(result, [{"phase": "after", "name": "math", "width": 14242,
                                   "availableWidth": 9803}])

    def test_paragraph_indents(self):
        self.assertEqual(len(issues({"math": {"width": 9500, "leftMargin": 1000}}, 9800, "before")), 1)

    def test_invalid_sizes(self):
        for value in (0, -1, float("nan"), float("inf")):
            with self.subTest(value=value), self.assertRaises(ValueError):
                issues({"math": {"width": value}}, 9800, "before")
            with self.subTest(area=value), self.assertRaises(ValueError):
                issues({"math": {"width": 100}}, value, "before")


if __name__ == "__main__":
    unittest.main()
