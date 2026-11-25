#!/usr/bin/env python3
"""Render one exported ODT/EPUB/FB2 in an external reader; retain review artifacts.

Only a fresh output directory is accepted. No packages are installed, settings
changed or source files rewritten. A successful audit still needs visual review.
"""

import argparse
from collections import Counter
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET
import zipfile


def compact(text):
    return "".join(text.split())


def captions(source):
    """Exact generated captions, independent of the reader's line wrapping."""
    result = []
    if source.suffix.lower() == ".fb2":
        roots = [ET.parse(source).getroot()]
    else:
        with zipfile.ZipFile(source) as archive:
            paths = ["content.xml"] if source.suffix.lower() == ".odt" else [
                name for name in archive.namelist() if name.endswith(".xhtml")
            ]
            roots = [ET.fromstring(archive.read(path)) for path in paths]
    for root in roots:
        for node in root.iter():
            if node.tag.rsplit("}", 1)[-1] != "p":
                continue
            text = "".join(node.itertext()).strip()
            if text.startswith("Диаграмма Mermaid "):
                result.append(text)
    return result


def image_layout(listing, pages):
    """Audit placed raster sizes, not only the page holding their captions.

    Poppler rounds PPI to integers. Use the upper rounding boundary to avoid
    flagging an image that could actually fit. Reused PDF objects alone are not
    failures: a document may intentionally repeat an ordinary image.
    """
    images, oversized = [], []
    object_pages = {}
    for line in listing.splitlines():
        fields = line.split()
        if len(fields) < 16 or not fields[0].isdigit() or fields[2] != "image":
            continue  # Skip the header and alpha/colour masks.
        page = int(fields[0])
        width, height = int(fields[3]), int(fields[4])
        x_ppi, y_ppi = int(fields[12]), int(fields[13])
        if not 1 <= page <= len(pages) or min(width, height, x_ppi, y_ppi) <= 0:
            raise ValueError("invalid image placement metrics")
        info = {"page": page, "width": width, "height": height,
                "xPpi": x_ppi, "yPpi": y_ppi}
        images.append(info)
        page_height = float(pages[page - 1].attrib["height"])
        if height * 72 / (y_ppi + 0.5) > page_height + 1:
            oversized.append(info)
        if fields[10].isdigit() and fields[11].isdigit():
            object_id = f"{fields[10]} {fields[11]}"
            object_pages.setdefault(object_id, set()).add(page)
    repeated = [{"objectId": key, "pages": sorted(value)}
                for key, value in object_pages.items() if len(value) > 1]
    return images, oversized, repeated


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path, help="new output directory")
    parser.add_argument("--libreoffice", default="libreoffice")
    parser.add_argument("--mutool", default="mutool")
    parser.add_argument("--width", type=int, default=480, help="EPUB/FB2 page width in points")
    parser.add_argument("--height", type=int, default=720, help="EPUB/FB2 page height in points")
    parser.add_argument("--ignore-document-styles", action="store_true")
    parser.add_argument("--stylesheet", type=Path)
    parser.add_argument("--expect", action="append", default=[], help="required text marker")
    args = parser.parse_args()
    source = args.source.resolve(strict=True)
    suffix = source.suffix.lower()
    if suffix not in (".odt", ".epub", ".fb2") or args.width < 100 or args.height < 100:
        parser.error("ODT/EPUB/FB2 required; EPUB/FB2 dimensions must be at least 100 pt")
    if args.output.is_symlink() or args.output.exists():
        parser.error("output directory must not exist")
    args.output.mkdir()
    output = args.output.resolve()
    report = {"source": str(source), "sourceSha256": hashlib.sha256(source.read_bytes()).hexdigest(),
              "success": False, "commands": [], "visualReviewRequired": True}

    def run(command, timeout=90, extra_env=None):
        env = os.environ.copy()
        env.update(extra_env or {})
        # Isolate each external tool from the calling shell's process group.
        process = subprocess.run(command, env=env, start_new_session=True, timeout=timeout,
                                 stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
                                 encoding="utf-8", errors="replace", check=False)
        report["commands"].append({"argv": [str(x) for x in command], "exit": process.returncode,
                                   "stdout": process.stdout, "stderr": process.stderr})
        if process.returncode:
            raise RuntimeError(f"{command[0]} exited with {process.returncode}")
        return process.stdout

    try:
        pdf = output / (source.stem + ".pdf")
        if suffix == ".odt":
            run([args.libreoffice, "--version"])
            with tempfile.TemporaryDirectory(prefix="mdgui-reader-") as profile:
                run([args.libreoffice, "-env:UserInstallation=" + Path(profile).as_uri(),
                     "--headless", "--convert-to", "pdf:writer_pdf_Export", "--outdir",
                     str(output), str(source)], extra_env={"SAL_USE_VCLPLUGIN": "svp",
                                                         "GSETTINGS_BACKEND": "memory"})
        else:
            run([args.mutool, "-v"])
            # No -P/-T: sequential interpretation/rendering; -T is banding-only.
            command = [args.mutool, "draw", "-W", str(args.width),
                       "-H", str(args.height), "-S", "12"]
            if args.ignore_document_styles:
                command.append("-X")
            if args.stylesheet:
                command.extend(["-U", str(args.stylesheet.resolve(strict=True))])
            run(command + ["-F", "pdf", "-o", str(pdf), str(source)])
        if not pdf.is_file() or pdf.stat().st_size == 0:
            raise RuntimeError("reader did not create a PDF")
        bbox = run(["pdftotext", "-bbox", str(pdf), "-"])
        (output / "bbox.html").write_text(bbox, encoding="utf-8")
        pages = ET.fromstring(bbox).findall(".//{*}page")
        page_text = [compact(" ".join(word.text or "" for word in page.findall(".//{*}word")))
                     for page in pages]
        missing = [marker for marker in args.expect if compact(marker) not in "".join(page_text)]
        expected = captions(source)
        caption_pages = [[i + 1 for i, text in enumerate(page_text) if compact(caption) in text]
                         for caption in expected]
        images = run(["pdfimages", "-list", str(pdf)])
        fonts = run(["pdffonts", str(pdf)])
        (output / "images.txt").write_text(images, encoding="utf-8")
        (output / "fonts.txt").write_text(fonts, encoding="utf-8")
        image_info, oversized, repeated = image_layout(images, pages)
        image_pages = Counter(info["page"] for info in image_info)
        caption_counts = Counter(found[0] for found in caption_pages if len(found) == 1)
        unbound = [i + 1 for i, found in enumerate(caption_pages)
                   if len(found) != 1 or image_pages[found[0]] < caption_counts[found[0]]]
        overflow = []
        for index, page in enumerate(pages):
            width, height = float(page.attrib["width"]), float(page.attrib["height"])
            for word in page.findall(".//{*}word"):
                a = word.attrib
                if (float(a["xMin"]) < -1 or float(a["yMin"]) < -1
                        or float(a["xMax"]) > width + 1 or float(a["yMax"]) > height + 1):
                    overflow.append({"page": index + 1, "text": word.text})
        report.update(pages=len(pages), pageSizes=[dict(p.attrib) for p in pages],
                      expectedCaptions=len(expected), captionPages=caption_pages,
                      unboundCaptions=unbound, images=image_info, missingMarkers=missing,
                      oversizedImages=oversized, repeatedImagePages=repeated,
                      overflowingWords=overflow)
        report["success"] = bool(pages) and not (missing or unbound or overflow or oversized)
        if hashlib.sha256(source.read_bytes()).hexdigest() != report["sourceSha256"]:
            raise RuntimeError("input changed during reader verification")
    except (OSError, ValueError, RuntimeError, subprocess.TimeoutExpired,
            ET.ParseError, zipfile.BadZipFile) as error:
        report["success"] = False
        report["error"] = str(error)
    (output / "reader-report.json").write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n",
                                               encoding="utf-8")
    print(json.dumps({k: v for k, v in report.items() if k != "commands"}, ensure_ascii=False))
    return 0 if report["success"] else 1


if __name__ == "__main__":
    sys.exit(main())
