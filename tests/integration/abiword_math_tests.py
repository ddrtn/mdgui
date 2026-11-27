"""Audit regressions; requires Pillow, does not launch AbiWord."""

from io import BytesIO
from pathlib import Path
import runpy
from tempfile import TemporaryDirectory
import unittest
import zipfile

from PIL import Image

audit = runpy.run_path(str(Path(__file__).resolve().parents[2] / "tools/check-abiword-math.py"))


class AbiWordAuditTests(unittest.TestCase):
    def test_unused_empty_thumbnail_is_not_a_formula(self):
        with TemporaryDirectory() as folder:
            path = Path(folder) / "test.odt"
            stream = BytesIO()
            Image.new("RGB", (3, 2), "red").save(stream, "PNG")
            with zipfile.ZipFile(path, "w") as archive:
                archive.writestr("content.xml", '<draw:frame xmlns:draw="urn:oasis:names:tc:opendocument:xmlns:drawing:1.0" xmlns:xlink="http://www.w3.org/1999/xlink"><draw:image xlink:href="./Pictures/one.png"/></draw:frame>')
                archive.writestr("Pictures/one.png", stream.getvalue())
                archive.writestr("Thumbnails/thumbnail.png", b"")
            counts, pixels = audit["package_info"](path)
            self.assertEqual(counts, {"objects": 0, "images": 1})
            self.assertEqual(sum(pixels.values()), 1)

    def test_math_source_metadata_does_not_count_as_a_formula(self):
        with TemporaryDirectory() as folder:
            path = Path(folder) / "test.abw"
            path.write_text('<abiword xmlns="http://www.abisource.com/awml.dtd"><metadata><m key="MDGUI.OriginalMath">source TeX</m></metadata><section><p>Before After</p></section></abiword>')
            self.assertEqual(audit["abw_info"](path), {"objects": 0, "images": 0})


if __name__ == "__main__":
    unittest.main()
