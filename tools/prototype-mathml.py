#!/usr/bin/env python3
"""Isolated HTML/EPUB MathML prototype using MDGUI boundaries and PNG fallbacks.

Requires Pandoc 3.11 and the optional mdgui_mathml_input target. No user Lua,
JavaScript or TeX executable is run. Existing output directories are preserved.
"""

import argparse
import base64
import copy
import hashlib
from html.parser import HTMLParser
import json
import os
from pathlib import Path
import posixpath
import re
import subprocess
import sys
from urllib.parse import unquote
import xml.etree.ElementTree as ET
import zipfile


MATH_NS = "http://www.w3.org/1998/Math/MathML"
MATH_TAGS = set("math semantics annotation mrow mi mn mo mtext mspace ms msqrt mroot "
                "mfrac msub msup msubsup munder mover munderover mtable mtr mtd "
                "menclose mpadded mstyle mphantom".split())
CSS = """<style>
body { font-size:18px; }
.mdgui-math { font-size:20px; }
.mdgui-math math { font-family:"DejaVu Math TeX Gyre", "Cambria Math", "STIX Two Math", math; }
.mdgui-math-display { display:block; text-align:center; margin:.6em 0; }
.mdgui-math img { max-width:100%; }
</style>
"""


class FormulaParser(HTMLParser):
    def __init__(self):
        super().__init__()
        self.formulas = {}
        self.spans = []

    def handle_starttag(self, tag, attrs):
        attrs = dict(attrs)
        if tag == "span":
            current = self.spans[-1] if self.spans else None
            if "mdgui-math" in attrs.get("class", "").split():
                current = attrs.get("id")
                if not current or current in self.formulas:
                    raise ValueError("duplicate or missing formula id")
                self.formulas[current] = {"mode": attrs.get("data-mdgui-mode"), "images": []}
            self.spans.append(current)
        if tag == "img" and self.spans and self.spans[-1]:
            self.formulas[self.spans[-1]]["images"].append(attrs)

    def handle_endtag(self, tag):
        if tag == "span" and self.spans:
            self.spans.pop()


def validate_images(texts, formulas, raster, input_directory, archive=None):
    found = {}
    for path, text in texts:
        parser = FormulaParser()
        parser.feed(text)
        for key, value in parser.formulas.items():
            if key in found:
                raise ValueError("formula repeated between output chapters")
            found[key] = value
            value["path"] = path
    expected = {"mdgui-" + item["name"]: item for item in formulas}
    if found.keys() != expected.keys():
        raise ValueError("formula wrappers were lost or changed")
    count = 0
    for key, item in expected.items():
        mode = "png" if raster else item["mode"]
        actual = found[key]
        if actual["mode"] != mode or len(actual["images"]) != (1 if mode == "png" else 0):
            raise ValueError("formula rendering mode or PNG count changed")
        if mode == "png":
            image = actual["images"][0]
            if archive is None:
                prefix = "data:image/png;base64,"
                if not image["src"].startswith(prefix):
                    raise ValueError("HTML PNG was not embedded")
                png = base64.b64decode("".join(image["src"][len(prefix):].split()), validate=True)
            else:
                name = posixpath.normpath(posixpath.join(posixpath.dirname(actual["path"]),
                                                       unquote(image["src"])))
                png = archive.read(name)
            if png != (input_directory / (item["name"] + ".png")).read_bytes():
                raise ValueError("fallback PNG resource changed")
            if " ".join(image.get("alt", "").split()) != " ".join(item["tex"].split()):
                raise ValueError("fallback source TeX alternative was lost")
            count += 1
    return count


def validate_mathml(fragment, tex):
    root = ET.fromstring("<root>" + fragment + "</root>")
    maths = list(root.iter("{" + MATH_NS + "}math"))
    if len(maths) != 1:
        raise ValueError("expected one MathML formula; Pandoc may have returned raw TeX")
    math = maths[0]
    for node in math.iter():
        if node.tag not in {"{" + MATH_NS + "}" + tag for tag in MATH_TAGS}:
            raise ValueError("unsupported MathML element: " + node.tag)
        if any(key.rsplit("}", 1)[-1].lower().startswith("on")
               or key.rsplit("}", 1)[-1].lower() in ("href", "src")
               for key in node.attrib):
            raise ValueError("active/link MathML attributes are not accepted")
        style = node.get("style")
        if style is not None and (node.tag != "{" + MATH_NS + "}mtd" or not re.fullmatch(
                r"text-align: (left|right|center)(; padding-(left|right): 0)?", style)):
            raise ValueError("unexpected MathML styling")
    annotations = [node for node in math.iter("{" + MATH_NS + "}annotation")
                   if node.get("encoding") == "application/x-tex"]
    if len(annotations) != 1 or "".join(annotations[0].itertext()) != tex:
        raise ValueError("the exact source TeX annotation was lost")
    return math


def math_node(formula):
    return {"t": "Math", "c": [{"t": "DisplayMath" if formula["display"] else "InlineMath"},
                                formula["tex"]]}


def replace_tokens(ast, formulas, directory, raster=False):
    by_token = {item["token"]: item for item in formulas}
    if len(by_token) != len(formulas):
        raise ValueError("duplicate formula token")
    pattern = re.compile("(" + "|".join(re.escape(token) for token in by_token) + ")")
    seen = {token: 0 for token in by_token}

    def replacement(item):
        use_png = raster or item["mode"] == "png"
        if use_png:
            content = {"t": "Image", "c": [["", [], [
                ["width", f"{item['width']:.6f}px"], ["height", f"{item['height']:.6f}px"],
                ["style", f"vertical-align:-{item['descent']:.6f}px"]]],
                [{"t": "Str", "c": item["tex"]}],
                [str(directory / (item["name"] + ".png")), ""]]}
        else:
            content = math_node(item)
        classes = ["mdgui-math"] + (["mdgui-math-display"] if item["display"] else [])
        return {"t": "Span", "c": [["mdgui-" + item["name"], classes,
            [["data-mdgui-mode", "png" if use_png else "mathml"]]], [content]]}

    def walk(value):
        if isinstance(value, list):
            result = []
            for child in value:
                if isinstance(child, dict) and child.get("t") == "Str":
                    for part in pattern.split(child["c"]):
                        if part in by_token:
                            seen[part] += 1
                            result.append(replacement(by_token[part]))
                        elif part:
                            result.append({"t": "Str", "c": part})
                else:
                    result.append(walk(child))
            return result
        if isinstance(value, dict):
            if value.get("t") in ("RawInline", "RawBlock", "Image"):
                raise ValueError("prototype accepts no source raw HTML or ordinary images")
            return {key: walk(child) for key, child in value.items()}
        return value

    result = walk(copy.deepcopy(ast))
    if any(count != 1 for count in seen.values()):
        raise ValueError("a formula token was lost or duplicated by the Markdown reader")
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path, help="new output directory")
    parser.add_argument("--input-generator", required=True)
    parser.add_argument("--pandoc", default="pandoc")
    args = parser.parse_args()
    source = args.source.resolve(strict=True)
    if args.output.exists() or args.output.is_symlink():
        parser.error("output directory must not exist")
    args.output.mkdir()
    output = args.output.resolve()
    source_hash = hashlib.sha256(source.read_bytes()).hexdigest()
    report = {"success": False, "complete": False, "sourceSha256": source_hash,
              "formulas": [], "commands": [], "readerAcceptanceRequired": True}

    def run(command, stdin=None):
        env = os.environ.copy()
        env["QT_QPA_PLATFORM"] = "offscreen"
        process = subprocess.run(command, input=stdin, capture_output=True, text=True,
            encoding="utf-8", env=env, start_new_session=True, timeout=45, check=False)
        report["commands"].append({"argv": [str(x) for x in command], "exit": process.returncode,
                                   "stderr": process.stderr})
        if process.returncode:
            raise RuntimeError(f"{command[0]} failed: {process.stderr[:1000]}")
        return process.stdout, process.stderr

    try:
        version, _ = run([args.pandoc, "--version"])
        report["pandoc"] = version.splitlines()[0]
        try:
            run([args.input_generator, str(source), str(output / "input")])
        except RuntimeError:
            diagnostic = output / "input/input.json"
            if diagnostic.is_file():
                failed = json.loads(diagnostic.read_text(encoding="utf-8"))
                messages = [item["error"] for item in failed["formulas"] if item.get("error")]
                if messages:
                    raise ValueError("MicroTeX: " + "; ".join(messages))
            raise
        data = json.loads((output / "input/input.json").read_text(encoding="utf-8"))
        if not data["success"] or data["sourceSha256"] != source_hash:
            raise ValueError("raster preparation failed or the source changed")
        report["qtVersion"] = data["qtVersion"]
        ast_text, _ = run([args.pandoc, "--from=gfm-raw_html", "--to=json"],
                         (output / "input/prepared.md").read_text(encoding="utf-8"))
        ast = json.loads(ast_text)
        for item in data["formulas"]:
            probe = {"pandoc-api-version": ast["pandoc-api-version"], "meta": {},
                     "blocks": [{"t": "Para", "c": [math_node(item)]}]}
            fragment, warning = run([args.pandoc, "--from=json", "--to=html5",
                "--math-method=mathml"], json.dumps(probe, ensure_ascii=False))
            diagnostic = ""
            try:
                validate_mathml(fragment, item["tex"])
                if warning.strip():
                    raise ValueError(warning.strip())
            except (ValueError, ET.ParseError) as error:
                diagnostic = str(error)
                if warning.strip():
                    diagnostic += "\n" + warning.strip()
            item.update(mode="png" if diagnostic else "mathml", diagnostic=diagnostic)
            report["formulas"].append(item)
        (output / "mathml.css.html").write_text(CSS, encoding="utf-8")
        for raster in (False, True):
            name = "raster" if raster else "native"
            converted = replace_tokens(ast, report["formulas"], output / "input", raster)
            encoded = json.dumps(converted, ensure_ascii=False)
            for suffix, writer in (("html", "html5"), ("epub", "epub3")):
                target = output / (name + "." + suffix)
                options = [args.pandoc, "--from=json", "--to=" + writer, "--standalone",
                    "--math-method=mathml", "--metadata=title:MDGUI MathML prototype",
                    "--include-in-header=" + str(output / "mathml.css.html"), "--output=" + str(target)]
                options += ["--embed-resources"] if suffix == "html" else ["--split-level=2"]
                _, warning = run(options, encoded)
                if warning.strip():
                    raise ValueError("unexpected writer warning: " + warning.strip())
                if suffix == "html":
                    named_texts = [(target.name, target.read_text(encoding="utf-8"))]
                    png_count = validate_images(named_texts, report["formulas"], raster, output / "input")
                else:
                    with zipfile.ZipFile(target) as archive:
                        named_texts = [(path, archive.read(path).decode("utf-8"))
                                       for path in archive.namelist() if path.endswith(".xhtml")]
                        png_count = validate_images(named_texts, report["formulas"], raster,
                                                    output / "input", archive)
                        math_files = {path for path in archive.namelist() if path.endswith(".xhtml")
                                      and re.search(rb"<math\b", archive.read(path))}
                        package = ET.fromstring(archive.read("EPUB/content.opf"))
                        flagged = {"EPUB/" + item.get("href") for item in package.findall(".//{*}item")
                                   if "mathml" in item.get("properties", "").split()}
                        if math_files != flagged:
                            raise ValueError("EPUB MathML manifest properties do not match content")
                fragments = [fragment for _, text in named_texts for fragment in
                             re.findall(r"<math\b.*?</math>", text, re.DOTALL)]
                expected = [] if raster else [item for item in report["formulas"] if item["mode"] == "mathml"]
                if len(fragments) != len(expected):
                    raise ValueError("MathML formula count changed in final output")
                for fragment, item in zip(fragments, expected):
                    validate_mathml(fragment, item["tex"])
                report.setdefault("outputs", []).append({"file": target.name,
                    "mathmlCount": len(fragments), "verifiedPngCount": png_count})
        report["nativeCount"] = sum(item["mode"] == "mathml" for item in report["formulas"])
        report["fallbackCount"] = len(report["formulas"]) - report["nativeCount"]
        report["nativeMathFontRequired"] = ["DejaVu Math TeX Gyre", "Cambria Math", "STIX Two Math"]
        report.update(complete=True, success=True)
    except (OSError, ValueError, KeyError, TypeError, RuntimeError,
            subprocess.TimeoutExpired, ET.ParseError, zipfile.BadZipFile) as error:
        report["error"] = str(error)
    try:
        if hashlib.sha256(source.read_bytes()).hexdigest() != source_hash:
            report.update(success=False, error="source changed during prototype generation")
    except OSError as error:
        report.update(success=False, error=str(error))
    (output / "mathml-report.json").write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n",
                                               encoding="utf-8")
    print(json.dumps({key: value for key, value in report.items() if key != "commands"}, ensure_ascii=False))
    return 0 if report["success"] else 1


if __name__ == "__main__":
    sys.exit(main())
