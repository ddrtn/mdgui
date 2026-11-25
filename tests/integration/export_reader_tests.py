"""Run with python3 -B tests/integration/export_reader_tests.py; no reader needed."""

from pathlib import Path
import runpy
from tempfile import TemporaryDirectory
import unittest
import xml.etree.ElementTree as ET
import zipfile


reader = runpy.run_path(str(Path(__file__).resolve().parents[2] / "tools/check-export-reader.py"))


class ExportReaderTests(unittest.TestCase):
    def test_fb2_captions_include_emphasis_and_ignore_resources(self):
        with TemporaryDirectory(prefix="mdgui-reader-test-") as directory:
            source = Path(directory) / "book.fb2"
            source.write_text(
                '<FictionBook xmlns="http://www.gribuser.ru/xml/fictionbook/2.0">'
                '<body><section><p><emphasis>Диаграмма Mermaid 1 — обзор</emphasis></p>'
                '<p>Обычный текст</p></section></body><binary id="image">AAAA</binary>'
                '</FictionBook>', encoding="utf-8")
            self.assertEqual(reader["captions"](source), ["Диаграмма Mermaid 1 — обзор"])

    def test_odt_and_epub_captions_remain_supported(self):
        with TemporaryDirectory(prefix="mdgui-reader-test-") as directory:
            for suffix, path in (("odt", "content.xml"), ("epub", "EPUB/text/ch001.xhtml")):
                with self.subTest(suffix=suffix):
                    source = Path(directory) / f"book.{suffix}"
                    with zipfile.ZipFile(source, "w") as archive:
                        archive.writestr(path, '<root xmlns="urn:test"><p><span>'
                                         'Диаграмма Mermaid 2 — фрагмент 1/2'
                                         '</span></p></root>')
                    self.assertEqual(reader["captions"](source),
                                     ["Диаграмма Mermaid 2 — фрагмент 1/2"])

    def test_corrupt_fb2_is_rejected(self):
        with TemporaryDirectory(prefix="mdgui-reader-test-") as directory:
            source = Path(directory) / "book.fb2"
            source.write_text("<FictionBook>", encoding="utf-8")
            with self.assertRaises(ET.ParseError):
                reader["captions"](source)

    def test_tall_image_is_rejected_even_if_caption_is_on_last_page(self):
        # Real MuPDF placement: one 1375px PNG at 96 PPI appears on two pages.
        listing = ("4 16 image 386 1375 rgb 3 8 image no 46 0 96 96 1555K 100%\n"
                   "4 17 smask 386 1375 gray 1 1 image no 46 0 96 96 65K 100%\n"
                   "5 18 image 386 1375 rgb 3 8 image no 46 0 96 96 1555K 100%\n")
        pages = [ET.Element("page", height="720")] * 5
        images, oversized, repeated = reader["image_layout"](listing, pages)
        self.assertEqual(len(images), 2)  # Alpha masks are not figures.
        self.assertEqual([item["page"] for item in oversized], [4, 5])
        self.assertEqual(repeated, [{"objectId": "46 0", "pages": [4, 5]}])

    def test_intentional_image_reuse_is_not_itself_a_failure(self):
        listing = ("1 0 image 400 300 rgb 3 8 image no 20 0 150 150 1K 1%\n"
                   "2 1 image 400 300 rgb 3 8 image no 20 0 150 150 1K 1%\n")
        pages = [ET.Element("page", height="720")] * 2
        images, oversized, repeated = reader["image_layout"](listing, pages)
        self.assertEqual(len(images), 2)
        self.assertEqual(oversized, [])
        self.assertEqual(repeated, [{"objectId": "20 0", "pages": [1, 2]}])

    def test_rounded_ppi_does_not_reject_a_fitting_image(self):
        # An actual 100.49 PPI rounds to 100; dividing by 100 falsely overflows.
        listing = "1 0 image 400 1003 rgb 3 8 image no 20 0 100 100 1K 1%"
        pages = [ET.Element("page", height="720")]
        _, oversized, _ = reader["image_layout"](listing, pages)
        self.assertEqual(oversized, [])

    def test_invalid_placement_metrics_cannot_pass_silently(self):
        pages = [ET.Element("page", height="720")]
        for page, ppi in ((0, 150), (2, 150), (1, 0)):
            with self.subTest(page=page, ppi=ppi):
                listing = f"{page} 0 image 400 300 rgb 3 8 image no 20 0 150 {ppi} 1K 1%"
                with self.assertRaisesRegex(ValueError, "invalid image placement"):
                    reader["image_layout"](listing, pages)


if __name__ == "__main__":
    unittest.main()
