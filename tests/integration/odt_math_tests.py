"""Run with python3 -B tests/integration/odt_math_tests.py; no Office required."""

from io import BytesIO
import json
from pathlib import Path
import runpy
from tempfile import TemporaryDirectory
import unittest
import xml.etree.ElementTree as ET
import zipfile


prototype = runpy.run_path(str(Path(__file__).resolve().parents[2] / "tools/prototype-odt-math.py"))
tag = prototype["tag"]


class OdtMathTests(unittest.TestCase):
    def setUp(self):
        temporary = TemporaryDirectory(prefix="mdgui-odt-math-test-")
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.path = self.root / "test.odt"
        self.item = {"name": "formula-01", "tex": r"\pi_{\text{Код}}", "mode": "starmath", "display": True}
        content = ET.Element(tag("office", "document-content"))
        ET.SubElement(content, tag("office", "automatic-styles"))
        paragraph = ET.SubElement(ET.SubElement(ET.SubElement(content, tag("office", "body")),
                                                tag("office", "text")), tag("text", "p"))
        ET.SubElement(paragraph, tag("text", "bookmark-start"), {tag("text", "name"): "mdgui-formula-01"})
        frame = ET.SubElement(paragraph, tag("draw", "frame"), {tag("text", "anchor-type"): "paragraph"})
        ET.SubElement(frame, tag("draw", "object"), {tag("xlink", "href"): "Formula-0/"})
        ET.SubElement(paragraph, tag("text", "bookmark-end"), {tag("text", "name"): "mdgui-formula-01"})
        manifest = ET.Element(tag("manifest", "manifest"))
        ET.SubElement(manifest, tag("manifest", "file-entry"),
            {tag("manifest", "full-path"): "Formula-0/", tag("manifest", "media-type"):
             "application/vnd.oasis.opendocument.formula"})
        math = ET.Element(tag("math", "math"))
        semantics = ET.SubElement(math, tag("math", "semantics"))
        ET.SubElement(semantics, tag("math", "mi")).text = "π"
        ET.SubElement(semantics, tag("math", "annotation"), {"encoding": "StarMath 5.0"}).text = '%ipi_"Код"'
        settings = ET.Element(tag("office", "document-settings"), {"xmlns:ooo": "http://openoffice.org/2004/office"})
        configuration = ET.SubElement(ET.SubElement(settings, tag("office", "settings")),
            tag("config", "config-item-set"), {tag("config", "name"): "ooo:configuration-settings"})
        ET.SubElement(configuration, tag("config", "config-item"),
            {tag("config", "name"): "IsTextMode", tag("config", "type"): "boolean"}).text = "true"
        meta = ET.Element(tag("office", "document-meta"))
        ET.SubElement(meta, tag("office", "meta"))
        styles = ET.Element(tag("office", "document-styles"))
        ET.SubElement(ET.SubElement(styles, tag("office", "automatic-styles")), tag("style", "page-layout-properties"))
        self.entries = {"content.xml": ET.tostring(content), "META-INF/manifest.xml": ET.tostring(manifest),
                        "Formula-0/content.xml": ET.tostring(math), "Formula-0/settings.xml": ET.tostring(settings),
                        "meta.xml": ET.tostring(meta), "styles.xml": ET.tostring(styles)}
        self.write()

    def write(self):
        with zipfile.ZipFile(self.path, "w") as archive:
            archive.writestr("mimetype", "application/vnd.oasis.opendocument.text", compress_type=zipfile.ZIP_STORED)
            for name, value in self.entries.items():
                archive.writestr(name, value)

    def prepare(self):
        return prototype["prepare_package"](self.path, [self.item], "source-hash", False, self.root)

    def test_formula_and_original_tex_survive_packaging(self):
        result = self.prepare()
        self.assertEqual(result["editableCount"], 1)
        with zipfile.ZipFile(self.path) as archive:
            self.assertEqual(archive.getinfo("mimetype").compress_type, zipfile.ZIP_STORED)
            objects = prototype["embedded_formulas"](archive)
            self.assertEqual(objects[0]["name"], "mdgui-formula-01")
            source = prototype["source_snapshot"](archive)
            self.assertEqual(source["kind"], "original-export-source")
            self.assertEqual(source["formulas"][0]["tex"], self.item["tex"])
            annotation = [n for n in objects[0]["math"].iter(tag("math", "annotation"))
                          if n.get("encoding") == "application/x-tex"]
            self.assertEqual(annotation[0].text, self.item["tex"])

    def test_qname_namespace_is_retained_for_office_settings(self):
        self.prepare()
        with zipfile.ZipFile(self.path) as archive:
            xml = archive.read("Formula-0/settings.xml")
            namespaces = dict(value for _, value in ET.iterparse(BytesIO(xml), events=("start-ns",)))
            self.assertEqual(namespaces["ooo"], "http://openoffice.org/2004/office")
            values = {n.get(tag("config", "name")): n.text for n in ET.fromstring(xml).iter(tag("config", "config-item"))}
            self.assertEqual(values["BaseFontHeight"], "15")
            self.assertEqual(values["IsTextMode"], "false")

    def test_inline_formula_uses_text_mode(self):
        self.item["display"] = False
        self.prepare()
        with zipfile.ZipFile(self.path) as archive:
            root = ET.fromstring(archive.read("Formula-0/settings.xml"))
            values = {n.get(tag("config", "name")): n.text for n in root.iter(tag("config", "config-item"))}
            self.assertEqual(values["IsTextMode"], "true")

    def test_display_formula_reserves_space_in_text_flow(self):
        self.prepare()
        with zipfile.ZipFile(self.path) as archive:
            content = ET.fromstring(archive.read("content.xml"))
            frame = next(content.iter(tag("draw", "frame")))
            self.assertEqual(frame.get(tag("text", "anchor-type")), "as-char")
            paragraph = next(content.iter(tag("text", "p")))
            self.assertEqual(paragraph.get(tag("text", "style-name")), "MDGUIFormulaDisplay")

    def test_external_formula_is_rejected(self):
        self.entries["content.xml"] = self.entries["content.xml"].replace(b"Formula-0/", b"https://example.org/formula")
        self.write()
        with zipfile.ZipFile(self.path) as archive, self.assertRaisesRegex(ValueError, "embedded package"):
            prototype["embedded_formulas"](archive)

    def test_wrong_object_type_is_rejected(self):
        self.entries["META-INF/manifest.xml"] = self.entries["META-INF/manifest.xml"].replace(
            b"application/vnd.oasis.opendocument.formula", b"application/unknown")
        self.write()
        with zipfile.ZipFile(self.path) as archive, self.assertRaisesRegex(ValueError, "manifest type"):
            prototype["embedded_formulas"](archive)

    def test_missing_starmath_source_is_rejected(self):
        self.entries["Formula-0/content.xml"] = self.entries["Formula-0/content.xml"].replace(b"StarMath 5.0", b"unknown")
        self.write()
        with zipfile.ZipFile(self.path) as archive, self.assertRaisesRegex(ValueError, "StarMath annotation"):
            prototype["embedded_formulas"](archive)

    def test_mathml_error_is_rejected(self):
        math = ET.fromstring(self.entries["Formula-0/content.xml"])
        ET.SubElement(math.find(tag("math", "semantics")), tag("math", "merror")).text = "bad formula"
        self.entries["Formula-0/content.xml"] = ET.tostring(math)
        self.write()
        with zipfile.ZipFile(self.path) as archive, self.assertRaisesRegex(ValueError, "MathML errors"):
            prototype["embedded_formulas"](archive)

    def test_changed_png_does_not_publish_the_staging_package(self):
        self.item["mode"] = "png"
        content = ET.fromstring(self.entries["content.xml"])
        frame = next(content.iter(tag("draw", "frame")))
        frame.remove(frame.find(tag("draw", "object")))
        ET.SubElement(frame, tag("draw", "image"), {tag("xlink", "href"): "Pictures/formula.png"})
        self.entries["content.xml"] = ET.tostring(content)
        self.entries["Pictures/formula.png"] = b"changed resource bytes"
        (self.root / "formula-01.png").write_bytes(b"expected resource bytes")
        self.write()
        original = self.path.read_bytes()
        with self.assertRaisesRegex(ValueError, "PNG resources"):
            self.prepare()
        self.assertEqual(self.path.read_bytes(), original)

    def test_missing_identity_does_not_replace_the_input(self):
        self.entries["content.xml"] = self.entries["content.xml"].replace(b"mdgui-formula-01", b"unexpected")
        self.write()
        original = self.path.read_bytes()
        with self.assertRaisesRegex(ValueError, "identity lost"):
            self.prepare()
        self.assertEqual(self.path.read_bytes(), original)

    def test_missing_source_metadata_is_rejected(self):
        with zipfile.ZipFile(self.path) as archive, self.assertRaisesRegex(ValueError, "metadata"):
            prototype["source_snapshot"](archive)

    def test_duplicate_source_metadata_is_rejected(self):
        self.prepare()
        with zipfile.ZipFile(self.path) as archive:
            self.entries = {n: archive.read(n) for n in archive.namelist() if n != "mimetype"}
        meta = ET.fromstring(self.entries["meta.xml"])
        entry = ET.SubElement(meta.find(tag("office", "meta")), tag("meta", "user-defined"),
                             {tag("meta", "name"): prototype["SOURCE_PROPERTY"]})
        entry.text = json.dumps({})
        self.entries["meta.xml"] = ET.tostring(meta)
        self.write()
        with zipfile.ZipFile(self.path) as archive, self.assertRaisesRegex(ValueError, "duplicated"):
            prototype["source_snapshot"](archive)


if __name__ == "__main__":
    unittest.main()
