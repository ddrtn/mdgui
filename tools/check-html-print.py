#!/usr/bin/env python3
"""Print self-contained MDGUI HTML in isolated Qt WebEngine; audit the real PDF.

Calibre supplies optional test infrastructure, never an application dependency.
Requires Poppler, MuPDF and Pillow. Output must be a new directory.
"""
import argparse
import base64
from collections import Counter
import hashlib
from html.parser import HTMLParser
from io import BytesIO
import json
import math
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import xml.etree.ElementTree as ET


def digest(data):
    return hashlib.sha256(data).hexdigest()


class Source(HTMLParser):
    def __init__(self, text):
        super().__init__()
        self.images = []
        self.page_css = ""
        self.in_page = False
        self.feed(text)

    def handle_starttag(self, tag, attributes):
        a = dict(attributes)
        if tag == "style":
            self.in_page = a.get("id") == "mdgui-print-page"
        if tag == "img":
            url = a.get("src", "")
            if not url.startswith("data:image/png;base64,"):
                raise ValueError("audit requires embedded PNG images")
            from PIL import Image
            image = Image.open(BytesIO(base64.b64decode(url.split(",", 1)[1], validate=True))).convert("RGB")
            self.images.append({"size": list(image.size), "pixels": digest(image.tobytes())})

    def handle_endtag(self, tag):
        if tag == "style":
            self.in_page = False

    def handle_data(self, text):
        if self.in_page:
            self.page_css += text

    def page(self):
        size = re.search(r"size:\s*([\d.]+)mm\s+([\d.]+)mm", self.page_css)
        margins = [re.search(r"margin-" + side + r":\s*([\d.]+)mm", self.page_css)
                   for side in ("left", "top", "right", "bottom")]
        if not size or not all(margins):
            raise ValueError("missing MDGUI print page profile")
        values = [float(v) for v in size.groups()] + [float(m[1]) for m in margins]
        if not all(math.isfinite(v) for v in values) or min(values[:2]) < 50 or min(values[2:]) < 0:
            raise ValueError("invalid page profile")
        return values


def rectangle(element):
    """Axis-aligned rectangular clipping only; unsupported clips fail closed."""
    if any(c.tag not in ("moveto", "lineto", "closepath") for c in element):
        return None
    matrix = [float(v) for v in element.get("transform", "1 0 0 1 0 0").split()]
    if len(matrix) != 6:
        return None
    a, b, c, d, e, f = matrix
    points = [(a * float(p.get("x")) + c * float(p.get("y")) + e,
               b * float(p.get("x")) + d * float(p.get("y")) + f)
              for p in element if p.tag in ("moveto", "lineto")]
    if not points:
        return None
    xs, ys = zip(*points)
    box = min(xs), min(ys), max(xs), max(ys)
    corners = {(round(x, 3), round(y, 3)) for x, y in points}
    expected = {(round(x, 3), round(y, 3)) for x in (box[0], box[2]) for y in (box[1], box[3])}
    return box if corners == expected else None


def placements(trace):
    result = []
    for number, page in enumerate(ET.fromstring(trace).findall("page"), 1):
        media = tuple(float(v) for v in page.get("mediabox").split())
        clips = [media]
        for node in page.iter():
            if node.tag == "clip_path":
                clips.append(rectangle(node))
            elif node.tag.startswith("clip_"):
                clips.append(None)
            elif node.tag == "pop_clip":
                if len(clips) == 1:
                    raise ValueError("unbalanced PDF clip stack")
                clips.pop()
            elif node.tag == "fill_image":
                v = [float(n) for n in node.get("transform").split()]
                if len(v) != 6 or abs(v[1]) > .01 or abs(v[2]) > .01:
                    raise ValueError("unsupported image transform")
                box = [min(v[4], v[4] + v[0]), min(v[5], v[5] + v[3]),
                       max(v[4], v[4] + v[0]), max(v[5], v[5] + v[3])]
                clipped = any(c is None or box[0] < c[0] - .75 or box[1] < c[1] - .75
                              or box[2] > c[2] + .75 or box[3] > c[3] + .75 for c in clips)
                result.append({"page": number, "rect": box, "clipped": clipped,
                               "size": [int(node.get("width")), int(node.get("height"))]})
    return result


def audit(words, images, expected, page, groups, header, required):
    failures = []
    all_words = [w["text"] for sheet in words for w in sheet["words"]]
    for text in required + [f"{prefix}{i:03d}" for prefix, n in groups for i in range(1, n + 1)]:
        if all_words.count(text) != 1:
            failures.append("missing or duplicated marker: " + text)
    width, height, left, top, right, bottom = [v * 72 / 25.4 for v in page]
    for number, sheet in enumerate(words, 1):
        if abs(sheet["width"] - width) > 1 or abs(sheet["height"] - height) > 1:
            failures.append(f"page {number}: paper profile changed")
        labels = [w["text"] for w in sheet["words"]]
        if header and any(re.fullmatch(re.escape(p) + r"\d{3}", w) for p, _ in groups for w in labels):
            if header not in labels:
                failures.append(f"page {number}: table header is missing")
        for word in sheet["words"]:
            x0, y0, x1, y1 = word["rect"]
            if x0 < left - 1 or y0 < top - 1 or x1 > width - right + 1 or y1 > height - bottom + 1:
                failures.append(f"page {number}: text outside print area: {word['text']}")
    if Counter(tuple(i["size"]) for i in images) != Counter(tuple(i["size"]) for i in expected):
        failures.append("PNG formula placements missing, duplicated or rasterized differently")
    for image in images:
        if image["clipped"]:
            failures.append(f"page {image['page']}: formula image is clipped")
        x0, y0, x1, y1 = image["rect"]
        if x0 < left - 1 or y0 < top - 1 or x1 > width - right + 1 or y1 > height - bottom + 1:
            failures.append(f"page {image['page']}: formula outside print area")
        for word in words[image["page"] - 1]["words"]:
            a, b, c, d = word["rect"]
            if min(x1, c) - max(x0, a) > 1 and min(y1, d) - max(y0, b) > 1:
                failures.append(f"page {image['page']}: formula overlaps text")
    return failures


def worker(output):
    from calibre.utils.webengine import setup_fake_protocol, setup_default_profile
    setup_fake_protocol()
    from calibre.gui2 import Application
    app = Application([sys.argv[0]], override_program_name="mdgui-print-check")
    setup_default_profile()
    app.load_builtin_fonts()
    from qt.core import QUrl, QTimer, QPageLayout, QPageSize, QMarginsF, QSizeF, qVersion
    from PyQt6.QtWebEngineWidgets import QWebEngineView
    from PyQt6.QtWebEngineCore import QWebEngineSettings
    request = json.loads((output / "request.json").read_text())
    w, h, left, top, right, bottom = request["page"]
    layout = QPageLayout(QPageSize(QSizeF(w, h), QPageSize.Unit.Millimeter), QPageLayout.Orientation.Portrait,
                         QMarginsF(left, top, right, bottom), QPageLayout.Unit.Millimeter)
    view = QWebEngineView()
    view.resize(800, 960)
    view.settings().setAttribute(QWebEngineSettings.WebAttribute.PreferCSSMarginsForPrinting, True)
    view.show()
    def saved(data):
        (output / "print.pdf").write_bytes(bytes(data))
        (output / "runtime.json").write_text(json.dumps({"qt": qVersion(), "bytes": len(data)}))
        QTimer.singleShot(100, lambda: app.exit(0 if data else 1))
    def check():
        view.page().runJavaScript("document.fonts.status==='loaded' && [...document.images].every(i=>i.complete&&i.naturalWidth>0)",
            lambda ready: view.page().printToPdf(saved, layout) if ready else QTimer.singleShot(250, check))
    view.loadFinished.connect(lambda ok: QTimer.singleShot(500, check) if ok else app.exit(1))
    view.load(QUrl.fromLocalFile(str(output / "input.html")))
    QTimer.singleShot(30000, lambda: app.exit(2))
    return app.exec()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--pdf", type=Path, help="audit an existing browser PDF instead of rendering it here")
    parser.add_argument("--calibre-debug", default="calibre-debug")
    parser.add_argument("--rows", action="append", default=[], help="marker prefix:count, e.g. T:60")
    parser.add_argument("--header", default="")
    parser.add_argument("--expect", action="append", default=[])
    args = parser.parse_args()
    if args.output.exists() or args.output.is_symlink():
        parser.error("output directory must be new")
    source = args.source.resolve(strict=True)
    raw = source.read_bytes()
    if source.suffix != ".html" or len(raw) > 32 * 1024 * 1024:
        parser.error("requires MDGUI HTML up to 32 MiB")
    groups = []
    for group in args.rows:
        match = re.fullmatch(r"([A-Za-z]+):(\d{1,3})", group)
        if not match or not 1 <= int(match[2]) <= 999:
            parser.error("invalid marker prefix/count")
        groups.append((match[1], int(match[2])))
    try:
        original = Source(raw.decode("utf-8"))
        page = original.page()
    except (ImportError, ValueError, UnicodeError) as error:
        parser.error(str(error) + "; requires Pillow (also available in calibre-debug -e)")
    output = args.output.resolve()
    output.mkdir(parents=True)
    shutil.copyfile(source, output / "input.html")
    (output / "request.json").write_text(json.dumps({"page": page, "sourceSha256": digest(raw)}))
    report = {"success": False, "failures": []}
    env = os.environ.copy()
    env.update(CALIBRE_CONFIG_DIRECTORY=str(output / "calibre-config"), CALIBRE_CACHE_DIRECTORY=str(output / "calibre-cache"),
               QT_QPA_PLATFORM="offscreen", QT_QUICK_BACKEND="software", QTWEBENGINE_CHROMIUM_FLAGS="--disable-gpu")
    def run(command):
        result = subprocess.run(command, capture_output=True, timeout=40, check=True)
        return result.stdout
    try:
        if args.pdf:
            provided = args.pdf.resolve(strict=True)
            pdf_before = digest(provided.read_bytes())
            shutil.copyfile(provided, output / "print.pdf")
        else:
            with (output / "viewer.log").open("w") as log:
                subprocess.run([args.calibre_debug, "-e", str(Path(__file__).resolve()), "--", "--worker", str(output)],
                    env=env, stdout=log, stderr=subprocess.STDOUT, timeout=40, check=True)
        pdf = str(output / "print.pdf")
        run(["pdftotext", "-bbox", pdf, str(output / "text.xml")])
        run(["mutool", "draw", "-F", "trace", "-o", str(output / "trace.xml"), pdf])
        run(["pdfimages", "-png", pdf, str(output / "image")])
        sheets = []
        for sheet in ET.parse(output / "text.xml").getroot().iter():
            if sheet.tag.rsplit("}", 1)[-1] != "page":
                continue
            sheets.append({"width": float(sheet.get("width")), "height": float(sheet.get("height")), "words": [
                {"text": w.text or "", "rect": [float(w.get(k)) for k in ("xMin", "yMin", "xMax", "yMax")]}
                for w in sheet.iter() if w.tag.rsplit("}", 1)[-1] == "word"]})
        images = placements((output / "trace.xml").read_bytes())
        report.update(pages=len(sheets), images=images, runtime={"externalPdf": True} if args.pdf else json.loads((output / "runtime.json").read_text()))
        report["failures"] = audit(sheets, images, original.images, page, groups, args.header, args.expect)
        from PIL import Image
        actual = []
        for path in sorted(output.glob("image-*.png")):
            im = Image.open(path).convert("RGB")
            actual.append((tuple(im.size), digest(im.tobytes())))
        expected = [(tuple(i["size"]), i["pixels"]) for i in original.images]
        if Counter(actual) != Counter(expected):
            report["failures"].append("formula PNG pixels changed or images missing")
        if args.pdf:
            report["pdfUnchanged"] = digest(provided.read_bytes()) == pdf_before
            if not report["pdfUnchanged"]:
                report["failures"].append("provided PDF changed during audit")
        report["sourceUnchanged"] = digest(source.read_bytes()) == digest(raw)
        report["copyUnchanged"] = digest((output / "input.html").read_bytes()) == digest(raw)
        report["success"] = not report["failures"] and report["sourceUnchanged"] and report["copyUnchanged"]
    except (OSError, ValueError, ET.ParseError, subprocess.SubprocessError) as error:
        report["failures"].append(str(error))
    (output / "print-report.json").write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n")
    print(json.dumps(report, ensure_ascii=False))
    return 0 if report["success"] else 1


if __name__ == "__main__":
    if len(sys.argv) == 3 and sys.argv[1] == "--worker":
        sys.exit(worker(Path(sys.argv[2]).resolve()))
    sys.exit(main())
