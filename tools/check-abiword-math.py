#!/usr/bin/env python3
"""Audit AbiWord ODT import/export on a disposable copy; not a GUI editor audit."""

import argparse
from collections import Counter
import hashlib
from io import BytesIO
import json
import os
import posixpath
from pathlib import Path
import shutil
import signal
import subprocess
import xml.etree.ElementTree as ET
import zipfile

from PIL import Image

DRAW = "{urn:oasis:names:tc:opendocument:xmlns:drawing:1.0}"
XLINK = "{http://www.w3.org/1999/xlink}"


def package_info(path):
    with zipfile.ZipFile(path) as archive:
        content = ET.fromstring(archive.read("content.xml"))
        pixels = Counter()
        for node in content.iter(DRAW + "image"):
            name = posixpath.normpath(node.get(XLINK + "href", ""))
            if name.startswith(("/", "../")) or ":" in name or name == ".":
                raise ValueError("external or invalid image reference")
            image = Image.open(BytesIO(archive.read(name))).convert("RGBA")
            pixels[(image.size, hashlib.sha256(image.tobytes()).hexdigest())] += 1
        return {"objects": sum(1 for _ in content.iter(DRAW + "object")),
                "images": sum(1 for _ in content.iter(DRAW + "image"))}, pixels


def abw_info(path):
    root = ET.parse(path).getroot()
    return {"objects": sum(node.tag.rsplit("}", 1)[-1] == "math" for node in root.iter()),
            "images": sum(node.tag.rsplit("}", 1)[-1] == "image" for node in root.iter())}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--abiword", default="abiword")
    args = parser.parse_args()
    source = args.source.resolve(strict=True)
    if source.stat().st_size > 128 * 1024 * 1024 or args.output.exists() or args.output.is_symlink():
        parser.error("source must be bounded and output must be a new directory")
    args.output.mkdir(parents=False)
    output = args.output.resolve()
    original_hash = hashlib.sha256(source.read_bytes()).hexdigest()
    shutil.copy2(source, output / "input.odt")
    report = {"success": False, "complete": False, "sourceSha256": original_hash, "commands": []}

    def run(arguments):
        command = [args.abiword, "--userprofile=" + str(output / "profile.xml"), *arguments]
        process = subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                   start_new_session=True)
        try:
            data, _ = process.communicate(timeout=40)
        except subprocess.TimeoutExpired:
            os.killpg(process.pid, signal.SIGKILL)
            process.communicate()
            raise RuntimeError("AbiWord conversion timed out")
        report["commands"].append({"argv": command, "exit": process.returncode,
                                   "output": data.decode("utf-8", "replace")[:8192]})
        if process.returncode:
            raise RuntimeError("AbiWord conversion failed")

    try:
        report["version"] = subprocess.check_output([args.abiword, "--version"], timeout=10, text=True).strip()
        before, pixels_before = package_info(output / "input.odt")
        report["source"] = before
        run(["--to=abw", "--to-name=" + str(output / "imported.abw"), str(output / "input.odt")])
        imported = abw_info(output / "imported.abw")
        report["imported"] = imported
        run(["--to=odt", "--to-name=" + str(output / "roundtrip.odt"), str(output / "imported.abw")])
        after, pixels_after = package_info(output / "roundtrip.odt")
        report.update(source=before, imported=imported, roundtrip=after,
                      pixelsPreserved=pixels_before == pixels_after, complete=True)
        # A successful process or retained source metadata does not prove math survived.
        report["success"] = (before == imported == after and pixels_before == pixels_after)
        if not report["success"]:
            report["error"] = "formula objects, image references or pixels were lost in AbiWord"
    except (OSError, KeyError, RuntimeError, ValueError, ET.ParseError, zipfile.BadZipFile,
            subprocess.SubprocessError) as error:
        report["error"] = str(error)
    report["inputUnchanged"] = hashlib.sha256(source.read_bytes()).hexdigest() == original_hash
    report["copyUnchanged"] = hashlib.sha256((output / "input.odt").read_bytes()).hexdigest() == original_hash
    report["success"] &= report["inputUnchanged"] and report["copyUnchanged"]
    (output / "reader-report.json").write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n")
    print(json.dumps({k: v for k, v in report.items() if k != "commands"}, ensure_ascii=False))
    return 0 if report["success"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
