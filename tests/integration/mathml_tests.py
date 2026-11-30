"""Run with python3 -B tests/integration/mathml_tests.py.

Set MDGUI_MATHML_INPUT to run the optional native boundary/PNG checks too.
"""

import base64
import json
import os
from pathlib import Path
import runpy
import subprocess
from tempfile import TemporaryDirectory
import unittest


prototype = runpy.run_path(str(Path(__file__).resolve().parents[2] / "tools/prototype-mathml.py"))
reader = runpy.run_path(str(Path(__file__).resolve().parents[2] / "tools/check-mathml-reader.py"))


def fragment(tex="x", content="<mi>x</mi>", attributes=""):
    return ('<math xmlns="http://www.w3.org/1998/Math/MathML" ' + attributes + '><semantics>'
            + content + '<annotation encoding="application/x-tex">' + tex
            + '</annotation></semantics></math>')


class MathmlTests(unittest.TestCase):
    def test_annotation_preserves_cyrillic_and_xml_characters(self):
        tex = r"\text{Имя} < x & y"
        prototype["validate_mathml"](fragment(r"\text{Имя} &lt; x &amp; y"), tex)

    def test_plain_tex_cannot_be_accepted_as_mathml(self):
        with self.assertRaisesRegex(ValueError, "expected one MathML"):
            prototype["validate_mathml"]('<span class="math">$x$</span>', "x")

    def test_error_element_is_not_a_valid_conversion(self):
        with self.assertRaisesRegex(ValueError, "unsupported MathML"):
            prototype["validate_mathml"](fragment(content="<merror>bad</merror>"), "x")

    def test_changed_annotation_is_rejected(self):
        with self.assertRaisesRegex(ValueError, "source TeX"):
            prototype["validate_mathml"](fragment(), "y")

    def test_matrix_alignment_styles_are_accepted(self):
        prototype["validate_mathml"](fragment(content='<mtable><mtr><mtd '
            'style="text-align: right; padding-right: 0"><mi>x</mi></mtd></mtr></mtable>'), "x")

    def test_active_content_and_unexpected_styles_are_rejected(self):
        for attributes in ('onclick="run()"', 'href="https://example.org"',
                           'style="background:url(https://example.org)"'):
            with self.subTest(attributes=attributes), self.assertRaises(ValueError):
                prototype["validate_mathml"](fragment(attributes=attributes), "x")

    def formula(self):
        return {"name": "formula-01", "token": "MDGUITOKENEND", "tex": "x_1", "display": False,
                "mode": "mathml", "width": 20, "height": 16, "descent": 4}

    def ast(self, content):
        return {"blocks": [{"t": "Para", "c": content}], "meta": {}}

    def test_adjacent_text_and_unicode_are_preserved(self):
        ast = self.ast([{"t": "Str", "c": "🧮ДоMDGUITOKENENDпосле"}])
        result = prototype["replace_tokens"](ast, [self.formula()], Path("/tmp"))
        content = result["blocks"][0]["c"]
        self.assertEqual(content[0]["c"], "🧮До")
        self.assertEqual(content[1]["c"][1][0]["t"], "Math")
        self.assertEqual(content[2]["c"], "после")
        self.assertEqual(ast["blocks"][0]["c"][0]["c"], "🧮ДоMDGUITOKENENDпосле")

    def test_png_fallback_keeps_source_and_descent(self):
        item = self.formula()
        item["mode"] = "png"
        ast = self.ast([{"t": "Str", "c": item["token"]}])
        result = prototype["replace_tokens"](ast, [item], Path("/tmp"))
        image = result["blocks"][0]["c"][0]["c"][1][0]
        self.assertEqual(image["t"], "Image")
        self.assertEqual(image["c"][1][0]["c"], "x_1")
        self.assertIn(["style", "vertical-align:-4.000000px"], image["c"][0][2])

    def test_missing_or_duplicate_tokens_fail(self):
        for text in ("ordinary", "MDGUITOKENENDMDGUITOKENEND"):
            with self.subTest(text=text), self.assertRaisesRegex(ValueError, "lost or duplicated"):
                prototype["replace_tokens"](self.ast([{"t": "Str", "c": text}]),
                                             [self.formula()], Path("/tmp"))

    def test_original_images_are_not_fetched(self):
        ast = self.ast([{"t": "Str", "c": "MDGUITOKENEND"},
                        {"t": "Image", "c": [[], [], ["https://example.org/private.png", ""]]}])
        with self.assertRaisesRegex(ValueError, "ordinary images"):
            prototype["replace_tokens"](ast, [self.formula()], Path("/tmp"))

    def test_fallback_resource_bytes_and_source_are_preserved(self):
        with TemporaryDirectory(prefix="mdgui-mathml-png-") as directory:
            root = Path(directory)
            (root / "formula-01.png").write_bytes(b"expected resource bytes")
            encoded = base64.b64encode(b"expected resource bytes").decode()
            text = '<span id="mdgui-formula-01" class="mdgui-math" data-mdgui-mode="png">' \
                '<img src="data:image/png;base64,' + encoded + '" alt="x_1" /></span>'
            item = self.formula()
            item["mode"] = "png"
            self.assertEqual(prototype["validate_images"]([("test.html", text)], [item], False, root), 1)
            (root / "formula-01.png").write_bytes(b"changed resource")
            with self.assertRaisesRegex(ValueError, "resource changed"):
                prototype["validate_images"]([("test.html", text)], [item], False, root)

    def test_lost_fallback_image_is_rejected(self):
        item = self.formula()
        item["mode"] = "png"
        text = '<span id="mdgui-formula-01" class="mdgui-math" data-mdgui-mode="png"></span>'
        with self.assertRaisesRegex(ValueError, "PNG count"):
            prototype["validate_images"]([("test.html", text)], [item], False, Path("/tmp"))

    def test_reader_mathjax_is_distinguished_from_native_mathml(self):
        formula = {"id": "test", "mode": "mathml", "rect": {"x": 0, "y": 0, "width": 100, "height": 40},
                   "mathCount": 0, "annotations": [], "mathJaxCount": 1, "sourceAnnotation": "x_1",
                   "fractions": [], "tables": [], "texts": []}
        data = {"formulas": [formula], "viewport": [640, 960]}
        self.assertEqual(reader["audit"](data, True, 640), [])
        del formula["sourceAnnotation"]
        self.assertEqual(len(reader["audit"](data, True, 640)), 1)

    def test_reader_rejects_radical_without_extra_ink_space(self):
        box = {"x": 0, "y": 0, "width": 100, "height": 40}
        formula = {"id": "test", "mode": "mathml", "rect": box, "mathCount": 1,
                   "annotations": ["sqrt"], "fractions": [], "tables": [], "texts": [],
                   "roots": [{"rect": box, "base": box}]}
        errors = reader["audit"]({"formulas": [formula], "viewport": [640, 960]}, True, 640)
        self.assertEqual([error["reason"] for error in errors],
                         ["radical missing or not laid out above its base"])

    def test_reader_reports_missing_math_font_for_native_mathml(self):
        formula = {"id": "test", "mode": "mathml", "rect": {"x": 0, "y": 0, "width": 100, "height": 40},
                   "mathCount": 1, "annotations": ["x"], "fractions": [], "tables": [], "texts": []}
        errors = reader["audit"]({"formulas": [formula], "viewport": [640, 960],
                                  "availableMathFonts": []}, True, 640)
        self.assertEqual([error["reason"] for error in errors],
                         ["no mathematical font from the export stack is available"])

    def test_reader_detects_collapsed_cyrillic_and_unstacked_fraction(self):
        formula = {"id": "test", "mode": "mathml", "rect": {"x": 0, "y": 0, "width": 100, "height": 40},
                   "mathCount": 1, "annotations": ["x"], "tables": [], "image": None,
                   "fractions": [{"children": [{"y": 1}, {"y": 1}]}],
                   "texts": [{"text": "КодОбучения", "fontSize": 16, "rect": {"width": 8}}]}
        errors = reader["audit"]({"formulas": [formula], "viewport": [640, 960]}, True, 640)
        self.assertEqual({item["reason"] for item in errors},
                         {"Cyrillic text collapsed", "fraction is not stacked"})

    def test_reader_accepts_loaded_embedded_font_without_system_font(self):
        formula = {"id": "test", "mode": "mathml", "rendering": "native-mathml",
                   "rect": {"x": 0, "y": 0, "width": 100, "height": 40}, "mathCount": 1,
                   "annotations": ["x"], "fractions": [], "tables": [], "texts": []}
        data = {"formulas": [formula], "viewport": [640, 960], "availableMathFonts": [],
                "embeddedMathFonts": [{"family": "MDGUI Math", "status": "loaded"}]}
        self.assertEqual(reader["audit"](data, False, 640), [])
        data["embeddedMathFonts"][0]["status"] = "error"
        self.assertEqual(reader["audit"](data, False, 640)[0]["reason"],
                         "embedded mathematical font has not loaded")

    def test_reader_accepts_visible_png_when_native_mathml_is_hidden(self):
        formula = {"id": "test", "mode": "mathml", "rendering": "png-fallback",
                   "rect": {"x": 0, "y": 0, "width": 100, "height": 40}, "mathCount": 1,
                   "image": {"native": [200, 80]}}
        data = {"formulas": [formula], "viewport": [640, 960], "availableMathFonts": []}
        self.assertEqual(reader["audit"](data, False, 640), [])
        formula["image"]["native"] = [0, 0]
        self.assertEqual(reader["audit"](data, False, 640)[0]["reason"], "PNG fallback not loaded")

    def test_reader_rejects_duplicate_png_and_vertical_clipping(self):
        formula = {"id": "test", "mode": "mathml", "rect": {"x": 0, "y": 0, "width": 100, "height": 40},
                   "mathCount": 1, "annotations": ["x"], "fractions": [], "tables": [], "texts": [],
                   "image": {"native": [200, 80]},
                   "nativeContainer": {"rect": {"x": 0, "y": 0, "width": 100, "height": 20}, "scrollHeight": 60,
                                       "clientHeight": 40, "overflowY": "auto"}}
        errors = reader["audit"]({"formulas": [formula], "viewport": [640, 960]}, False, 640)
        self.assertEqual({e["reason"] for e in errors}, {"native formula and PNG are both visible",
                         "native formula is clipped vertically", "native formula may show a vertical scrollbar"})

    def scrolling_formula(self):
        return {"id": "test", "mode": "mathml", "rect": {"x": -300, "y": 0, "width": 600, "height": 40},
                "mathCount": 1, "annotations": ["x"], "fractions": [], "tables": [], "texts": [],
                "horizontal": {"moved": True, "edgesReachable": True},
                "nativeContainer": {"rect": {"x": 0, "y": 0, "width": 300, "height": 40},
                                    "overflowY": "hidden", "overflowX": "auto"}}

    def test_reader_accepts_scrollable_formula_with_both_ends_reachable(self):
        data = {"formulas": [self.scrolling_formula()], "viewport": [360, 640], "clientWidth": 360,
                "documentWidth": 360, "allowScroll": True}
        self.assertEqual(reader["audit"](data, False, 360), [])
        data["allowScroll"] = False
        self.assertTrue(reader["audit"](data, False, 360))

    def test_reader_rejects_hidden_end_or_disabled_scrolling(self):
        f = self.scrolling_formula()
        data = {"formulas": [f], "viewport": [360, 640], "allowScroll": True}
        f["horizontal"]["edgesReachable"] = False
        self.assertIn("horizontal formula cannot be read to both ends", [e["reason"] for e in reader["audit"](data, False, 360)])
        f["horizontal"]["edgesReachable"] = True
        f["nativeContainer"]["overflowX"] = "hidden"
        self.assertTrue(reader["audit"](data, False, 360))

    def test_reader_rejects_formula_hidden_under_horizontal_scrollbar(self):
        f = self.scrolling_formula()
        f["nativeContainer"]["clientHeight"] = 20
        errors = reader["audit"]({"formulas": [f], "viewport": [360, 640], "allowScroll": True}, False, 360)
        self.assertEqual([e["reason"] for e in errors], ["native formula is clipped vertically"])

    def test_reader_checks_scrollable_png_without_shrinking_it(self):
        f = self.scrolling_formula()
        f.update(mode="png", rendering="png", image={"native": [1875, 125]})
        data = {"formulas": [f], "viewport": [360, 640], "allowScroll": True}
        self.assertEqual(reader["audit"](data, False, 360), [])
        f["nativeContainer"]["clientHeight"] = 20
        self.assertEqual([e["reason"] for e in reader["audit"](data, False, 360)], ["PNG formula is clipped vertically"])

    def test_reader_rejects_rescaled_png_even_when_it_fits(self):
        f = {"id": "test", "mode": "png", "rendering": "png",
             "rect": {"x": 0, "y": 0, "width": 100, "height": 40},
             "image": {"native": [1875, 125]}, "mathCount": 0}
        errors = reader["audit"]({"formulas": [f], "viewport": [360, 640], "allowScroll": True}, False, 360)
        self.assertEqual([e["reason"] for e in errors], ["PNG formula was rescaled"])

    def test_reader_accepts_explicit_proportional_legacy_png_fit(self):
        f = {"id": "test", "mode": "png", "rendering": "png",
             "rect": {"x": 0, "y": 0, "width": 100, "height": 20},
             "image": {"native": [1875, 375]}, "mathCount": 0}
        data = {"formulas": [f], "viewport": [360, 640], "allowScroll": True, "allowPngFit": True}
        self.assertEqual(reader["audit"](data, False, 360), [])
        f["rect"]["height"] = 40
        self.assertEqual(reader["audit"](data, False, 360)[0]["reason"], "PNG fit enlarged or distorted the formula")
        f["rect"].update(width=650, height=130)
        self.assertIn("PNG fit enlarged or distorted the formula", [e["reason"] for e in reader["audit"](data, True, 1000)])

    def test_reader_requires_focusable_png_table_scroller(self):
        f = {"id": "test", "mode": "png", "rendering": "png", "inTable": True,
             "rect": {"x": 0, "y": 0, "width": 100, "height": 20},
             "image": {"native": [1875, 375]}, "mathCount": 0}
        data = {"formulas": [f], "viewport": [360, 640], "allowScroll": True,
                "allowPngFit": True, "requirePngTableScroll": True}
        self.assertIn("PNG table formula has no focusable scroll container", [e["reason"] for e in reader["audit"](data, False, 360)])
        f["scrollContainer"] = {"rect": f["rect"], "tabIndex": -1, "overflowX": "auto"}
        self.assertIn("PNG table formula has no focusable scroll container", [e["reason"] for e in reader["audit"](data, False, 360)])
        f["scrollContainer"]["tabIndex"] = 0
        f["image"]["native"] = [313, 63]
        self.assertEqual(reader["audit"](data, False, 360), [])

    def test_reader_checks_original_png_enlargement(self):
        self.assertTrue(reader["audit_zoom"]([1200, 80], [1500, 100], [1200, 80], True))
        self.assertFalse(reader["audit_zoom"]([1200, 80], [600, 40], [1200, 80], True))
        self.assertFalse(reader["audit_zoom"]([1200, 80], [1500, 100], [1200, 80], False))
        self.assertFalse(reader["audit_zoom"]([100, 10], [200, 20], [1200, 80], True))
        self.assertFalse(reader["audit_zoom"]([0, 80], [1500, 100], [0, 80], True))

    def test_reader_rejects_wide_math_table_and_document(self):
        data = {"formulas": [], "viewport": [360, 640], "allowScroll": True,
                "clientWidth": 360, "documentWidth": 700,
                "tables": [{"rects": [{"width": 700}]}]}
        errors = reader["audit"](data, False, 360)
        self.assertEqual({e["reason"] for e in errors},
                         {"math table overflows the page", "document overflows the viewport"})

    def test_reader_checks_all_tall_table_row_fragments(self):
        data = {"formulas": [], "viewport": [360, 640], "expectedRows": 1,
                "rows": [{"label": "T001", "rects": [{"x": 720, "y": 10, "width": 330, "height": 60}]}]}
        self.assertEqual(reader["audit"](data, True, 360), [])
        data["rows"][0]["rects"][0]["height"] = 650
        self.assertIn("table row outside page bounds", [e["reason"] for e in reader["audit"](data, True, 360)])

    def test_reader_rejects_missing_or_duplicate_table_rows(self):
        data = {"formulas": [], "viewport": [360, 640], "expectedRows": 2,
                "rows": [{"label": "T001", "rects": [{"y": 10, "width": 330, "height": 60}]}]}
        self.assertIn("table rows missing or duplicated", [e["reason"] for e in reader["audit"](data, True, 360)])
        data["rows"].append(data["rows"][0])
        self.assertIn("table rows missing or duplicated", [e["reason"] for e in reader["audit"](data, True, 360)])


@unittest.skipUnless(os.environ.get("MDGUI_MATHML_INPUT"), "set MDGUI_MATHML_INPUT for native checks")
class NativeInputTests(unittest.TestCase):
    def generate(self, text):
        temporary = TemporaryDirectory(prefix="mdgui-mathml-test-")
        self.addCleanup(temporary.cleanup)
        root = Path(temporary.name)
        source = root / "source.md"
        source.write_text(text, encoding="utf-8")
        result = subprocess.run([os.environ["MDGUI_MATHML_INPUT"], str(source), str(root / "out")],
            capture_output=True, env={**os.environ, "QT_QPA_PLATFORM": "offscreen"}, timeout=20)
        self.assertEqual(source.read_text(encoding="utf-8"), text)
        return root, result

    def test_utf16_boundaries_and_code_exclusion(self):
        root, result = self.generate('🧮До$x_1$после и `$not_math$`.\n')
        self.assertEqual(result.returncode, 0, result.stderr)
        data = json.loads((root / "out/input.json").read_text())
        self.assertEqual(len(data["formulas"]), 1)
        self.assertEqual(data["formulas"][0]["tex"], "x_1")
        self.assertEqual((root / "out/prepared.md").read_text(),
                         '🧮До' + data["formulas"][0]["token"] + 'после и `$not_math$`.\n')

    def test_existing_output_is_preserved(self):
        root, result = self.generate('$x$\n')
        self.assertEqual(result.returncode, 0)
        report = (root / "out/input.json").read_bytes()
        repeated = subprocess.run([os.environ["MDGUI_MATHML_INPUT"], str(root / "source.md"),
            str(root / "out")], capture_output=True,
            env={**os.environ, "QT_QPA_PLATFORM": "offscreen"}, timeout=20)
        self.assertEqual(repeated.returncode, 2)
        self.assertEqual((root / "out/input.json").read_bytes(), report)

    def test_external_tex_is_rejected_without_png(self):
        root, result = self.generate('$\\input{private}$\n')
        self.assertEqual(result.returncode, 1)
        self.assertFalse(json.loads((root / "out/input.json").read_text())["success"])
        self.assertEqual(list((root / "out").glob("*.png")), [])

    def test_formula_count_limit(self):
        root, result = self.generate('$x$\n\n' * 17)
        self.assertEqual(result.returncode, 2)
        self.assertFalse((root / "out").exists())


if __name__ == "__main__":
    unittest.main()
