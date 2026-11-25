#!/usr/bin/env python3
"""Audit the isolated MicroTeX PDF prototype; requires Poppler and Pillow.

Source and prototype files are read-only. Use a fresh audit directory. The script
does not execute TeX; --proof-pdf accepts a separately compiled fixed proof.
"""

import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys
import xml.etree.ElementTree as ET

from PIL import Image, ImageChops, ImageFilter


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def white_image(path):
    image = Image.open(path).convert("RGBA")
    background = Image.new("RGBA", image.size, "white")
    return Image.alpha_composite(background, image).convert("L")


def ink(image):
    return image.point(lambda value: 255 if value < 160 else 0)


def glyph_coverage(expected, actual):
    shared = ImageChops.multiply(actual, expected).histogram()[255]
    total = ImageChops.lighter(actual, expected).histogram()[255]
    overlap = shared / total if total else 0
    # Qt and Poppler can put a thin stroke on adjacent pixel columns.
    # At 384 DPI allow one pixel (0.1875pt), in both directions, rather
    # than demanding identical antialiasing from two different engines.
    expected_ink = expected.histogram()[255]
    actual_ink = actual.histogram()[255]
    covered_expected = ImageChops.multiply(expected,
        actual.filter(ImageFilter.MaxFilter(3))).histogram()[255]
    covered_actual = ImageChops.multiply(actual,
        expected.filter(ImageFilter.MaxFilter(3))).histogram()[255]
    coverage = min(covered_expected / expected_ink if expected_ink else 0,
                   covered_actual / actual_ink if actual_ink else 0)
    return overlap, coverage


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("prototype", type=Path)
    parser.add_argument("output", type=Path, help="new audit directory")
    parser.add_argument("--baseline", type=Path, help="raster output made before engine changes")
    parser.add_argument("--proof-pdf", type=Path, help="separately compiled proof.tex PDF")
    args = parser.parse_args()
    source = args.source.resolve(strict=True)
    prototype = args.prototype.resolve(strict=True)
    if args.output.exists() or args.output.is_symlink():
        parser.error("output directory must not exist")
    args.output.mkdir()
    output = args.output.resolve()
    report = {"success": False, "commands": [], "formulas": [], "visualReviewRequired": True}
    preserved = {source: digest(source)}

    def read_only(path):
        preserved[path] = digest(path)
        return path

    def run(command):
        result = subprocess.run(command, capture_output=True, text=True, encoding="utf-8",
                                errors="replace", timeout=60, start_new_session=True, check=False)
        report["commands"].append({"argv": [str(x) for x in command], "exit": result.returncode,
                                   "stdout": result.stdout, "stderr": result.stderr})
        if result.returncode:
            raise RuntimeError(f"{command[0]} exited with {result.returncode}")
        return result.stdout

    def pdf_audit(pdf, stem):
        read_only(pdf)
        info = run(["pdfinfo", str(pdf)])
        images = run(["pdfimages", "-list", str(pdf)])
        fonts = run(["pdffonts", str(pdf)])
        (output / (stem + "-fonts.txt")).write_text(fonts, encoding="utf-8")
        if any(line.split() and line.split()[0].isdigit() for line in images.splitlines()):
            raise ValueError(f"{stem}: PDF contains raster images")
        rows = [line.split() for line in fonts.splitlines()[2:] if line.strip()]
        if not rows or any(len(row) < 6 or row[-5] != "yes" for row in rows):
            raise ValueError(f"{stem}: fonts are missing or not embedded")
        return info, [row[0] for row in rows]

    try:
        data = json.loads(read_only(prototype / "vector-report.json").read_text(encoding="utf-8"))
        if not data.get("success") or not data.get("complete") or data["sourceSha256"] != digest(source):
            raise ValueError("prototype failed, is incomplete or belongs to a different source")
        formulas = data["formulas"]
        if not 1 <= len(formulas) <= 16:
            raise ValueError("expected one to sixteen formulas")
        seen = set()
        for formula in formulas:
            name = formula["name"]
            if not re.fullmatch(r"formula-[0-9]{2}", name) or name in seen or not formula["success"]:
                raise ValueError("invalid or duplicate formula entry")
            seen.add(name)
            info, fonts = pdf_audit(prototype / (name + ".pdf"), name)
            size = re.search(r"Page size:\s+([\d.]+) x ([\d.]+) pts", info)
            if (not re.search(r"Pages:\s+1\s", info) or not size
                    or abs(float(size[1]) - formula["pdfWidthPt"]) > 0.01
                    or abs(float(size[2]) - formula["pdfHeightPt"]) > 0.01):
                raise ValueError(f"{name}: unexpected PDF canvas size")
            reference = read_only(prototype / (name + ".png"))
            baseline_equal = None
            if args.baseline:
                baseline = read_only(args.baseline.resolve(strict=True) / (name + ".png"))
                baseline_equal = digest(reference) == digest(baseline)
                if not baseline_equal:
                    raise ValueError(f"{name}: normal raster rendering changed")
            run(["pdftoppm", "-singlefile", "-r", "384", "-png",
                 str(prototype / (name + ".pdf")), str(output / name)])
            expected = ink(white_image(reference))
            actual = ink(white_image(output / (name + ".png")))
            if actual.width < expected.width or actual.height < expected.height:
                raise ValueError(f"{name}: PDF canvas clipped the formula")
            box, expected_box = actual.getbbox(), expected.getbbox()
            if (not box or not expected_box
                    or any(abs(a - b) > 2 for a, b in zip(box, expected_box))):
                raise ValueError(f"{name}: painted bounds changed or glyphs were clipped")
            cropped = actual.crop((0, 0, expected.width, expected.height))
            overlap, coverage = glyph_coverage(expected, cropped)
            if coverage < 0.995:
                raise ValueError(f"{name}: glyph coverage within one pixel {coverage:.4f} is below 0.995")
            report["formulas"].append({"name": name, "fonts": fonts, "glyphOverlap": overlap,
                "glyphCoverageWithinOnePixel": coverage, "bounds": box,
                "rasterUnchanged": baseline_equal, "rasterImagesInPdf": 0})
        if args.proof_pdf:
            pdf = args.proof_pdf.resolve(strict=True)
            info, fonts = pdf_audit(pdf, "proof")
            if "A4" not in info:
                raise ValueError("proof is not A4")
            bbox = run(["pdftotext", "-bbox", str(pdf), "-"])
            (output / "proof-bbox.html").write_text(bbox, encoding="utf-8")
            pages = ET.fromstring(bbox).findall(".//{*}page")
            pairs = []
            for index in range(1, len(formulas) + 1):
                matches = []
                for page, node in enumerate(pages, 1):
                    words = node.findall(".//{*}word")
                    before = [word for word in words if word.text == f"VectorBefore{index}"]
                    after = [word for word in words if word.text == f"VectorAfter{index}"]
                    if len(before) == len(after) == 1:
                        a, b = before[0].attrib, after[0].attrib
                        if (abs(float(a["yMin"]) - float(b["yMin"])) > 0.1
                                or float(a["xMax"]) >= float(b["xMin"])):
                            raise ValueError(f"proof formula {index}: inline baseline/order changed")
                        matches.append(page)
                if len(matches) != 1:
                    raise ValueError(f"proof formula {index}: inline markers missing or separated")
                pairs.append({"formula": index, "page": matches[0]})
            report["proof"] = {"pages": len(pages), "fonts": fonts, "baselinePairs": pairs,
                               "rasterImagesInPdf": 0}
        report["success"] = True
    except (OSError, ValueError, KeyError, TypeError, RuntimeError,
            subprocess.TimeoutExpired, ET.ParseError) as error:
        report["error"] = str(error)
    try:
        if any(digest(path) != value for path, value in preserved.items()):
            report.update(success=False, error="input changed during verification")
    except OSError as error:
        report.update(success=False, error=str(error))
    (output / "audit.json").write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n",
                                        encoding="utf-8")
    print(json.dumps({key: value for key, value in report.items() if key != "commands"},
                     ensure_ascii=False))
    return 0 if report["success"] else 1


if __name__ == "__main__":
    sys.exit(main())
