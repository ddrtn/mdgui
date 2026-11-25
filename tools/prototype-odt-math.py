#!/usr/bin/env python3
"""Isolated editable ODT formula prototype; normal MDGUI export is unchanged."""

import argparse
from collections import Counter
import hashlib
import json
import os
from pathlib import Path
import posixpath
import runpy
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET
import zipfile


shared = runpy.run_path(str(Path(__file__).with_name("prototype-mathml.py")))
NS = {name: "urn:oasis:names:tc:opendocument:xmlns:" + suffix + ":1.0" for name, suffix in
      (("office", "office"), ("text", "text"), ("draw", "drawing"), ("style", "style"),
       ("meta", "meta"), ("config", "config"), ("manifest", "manifest"),
       ("fo", "xsl-fo-compatible"), ("svg", "svg-compatible"))}
NS.update(math=shared["MATH_NS"], xlink="http://www.w3.org/1999/xlink")
for prefix, uri in NS.items():
    ET.register_namespace(prefix, uri)
SOURCE_PROPERTY = "MDGUI.OriginalMath"


def tag(prefix, local):
    return "{" + NS[prefix] + "}" + local


def embedded_formulas(archive):
    content = ET.fromstring(archive.read("content.xml"))
    manifest = ET.fromstring(archive.read("META-INF/manifest.xml"))
    media = {entry.get(tag("manifest", "full-path")): entry.get(tag("manifest", "media-type"))
             for entry in manifest}
    result = []
    for frame in content.iter(tag("draw", "frame")):
        obj = frame.find(tag("draw", "object"))
        if obj is None:
            continue
        href = obj.get(tag("xlink", "href"), "")
        path = posixpath.normpath(href)
        if not path or path.startswith(("/", "../")) or ":" in path:
            raise ValueError("formula object is not an embedded package resource")
        if media.get(path + "/") != "application/vnd.oasis.opendocument.formula":
            raise ValueError("formula object has an unexpected manifest type")
        math = ET.fromstring(archive.read(path + "/content.xml"))
        annotations = [node for node in math.iter(tag("math", "annotation"))
                       if node.get("encoding") == "StarMath 5.0"]
        if math.tag != tag("math", "math") or len(annotations) != 1 or not annotations[0].text:
            raise ValueError("editable StarMath annotation is missing")
        if math.findall(".//" + tag("math", "merror")):
            raise ValueError("formula contains MathML errors")
        result.append({"path": path, "name": frame.get(tag("draw", "name")),
                       "starMath": annotations[0].text, "math": math})
    if len({item["path"] for item in result}) != len(result):
        raise ValueError("formula object unexpectedly reused")
    return result


def source_snapshot(archive):
    meta = ET.fromstring(archive.read("meta.xml"))
    matches = [node for node in meta.iter(tag("meta", "user-defined"))
               if node.get(tag("meta", "name")) == SOURCE_PROPERTY]
    if len(matches) != 1:
        raise ValueError("original source metadata is missing or duplicated")
    return json.loads(matches[0].text)


def prepare_package(path, formulas, source_hash, raster, input_directory):
    replacements = {}
    expected = {"mdgui-" + item["name"]: item for item in formulas}
    with zipfile.ZipFile(path) as archive:
        content = ET.fromstring(archive.read("content.xml"))
        parents = {child: parent for parent in content.iter() for child in parent}
        automatic = content.find(tag("office", "automatic-styles"))
        if automatic is None:
            raise ValueError("automatic styles missing")
        display_style = ET.SubElement(automatic, tag("style", "style"),
            {tag("style", "name"): "MDGUIFormulaDisplay", tag("style", "family"): "paragraph"})
        ET.SubElement(display_style, tag("style", "paragraph-properties"),
            {tag("fo", "text-align"): "center", tag("fo", "margin-top"): "0.15cm",
             tag("fo", "margin-bottom"): "0.15cm", tag("fo", "keep-together"): "always"})
        for name, parent in (("MDGUIFormulaObject", "Formula"), ("MDGUIFormulaImage", "Graphics")):
            graphic = ET.SubElement(automatic, tag("style", "style"),
                {tag("style", "name"): name, tag("style", "family"): "graphic",
                 tag("style", "parent-style-name"): parent})
            ET.SubElement(graphic, tag("style", "graphic-properties"),
                {tag("style", "vertical-pos"): "middle", tag("style", "vertical-rel"): "text"})
        active = None
        seen = set()
        native = []
        for node in content.iter():
            if node.tag == tag("text", "bookmark-start"):
                active = node.get(tag("text", "name"))
            elif node.tag == tag("text", "bookmark-end"):
                active = None
            elif node.tag == tag("draw", "frame"):
                if active not in expected or active in seen:
                    raise ValueError("formula identity lost or duplicated in ODT")
                seen.add(active)
                item = expected[active]
                is_png = raster or item["mode"] == "png"
                if (node.find(tag("draw", "image")) is not None) != is_png:
                    raise ValueError("formula representation changed in the ODT writer")
                node.set(tag("draw", "name"), active)
                # Floating paragraph anchors are relocated by Writer when the
                # Math editor updates an object. Inline anchors reserve actual
                # height in the text flow before and after editing/resaving.
                node.set(tag("text", "anchor-type"), "as-char")
                node.set(tag("draw", "style-name"), "MDGUIFormulaImage" if is_png else "MDGUIFormulaObject")
                if item["display"]:
                    paragraph = parents.get(node)
                    while paragraph is not None and paragraph.tag != tag("text", "p"):
                        paragraph = parents.get(paragraph)
                    if paragraph is None:
                        raise ValueError("display formula paragraph missing")
                    paragraph.set(tag("text", "style-name"), "MDGUIFormulaDisplay")
                description = ET.SubElement(node, tag("svg", "desc"))
                description.text = "Original export TeX: " + item["tex"]
                if not is_png:
                    obj = node.find(tag("draw", "object"))
                    if obj is None:
                        raise ValueError("formula object missing")
                    obj_path = posixpath.normpath(obj.get(tag("xlink", "href")))
                    settings = ET.fromstring(archive.read(obj_path + "/settings.xml"))
                    # QName-valued config:name needs this declaration even though
                    # ElementTree cannot see its use in attribute text.
                    settings.set("xmlns:ooo", "http://openoffice.org/2004/office")
                    config = settings.find(".//" + tag("config", "config-item-set"))
                    if config is None:
                        raise ValueError("formula configuration missing")
                    for name, value, kind in (("BaseFontHeight", "15", "short"),
                                              ("IsTextMode", "false" if item["display"] else "true", "boolean")):
                        entries = [entry for entry in config if entry.get(tag("config", "name")) == name]
                        if len(entries) > 1:
                            raise ValueError("duplicate formula setting")
                        entry = entries[0] if entries else ET.SubElement(config, tag("config", "config-item"))
                        entry.set(tag("config", "name"), name)
                        entry.set(tag("config", "type"), kind)
                        entry.text = value
                    replacements[obj_path + "/settings.xml"] = ET.tostring(settings, encoding="utf-8", xml_declaration=True)
                    math = ET.fromstring(archive.read(obj_path + "/content.xml"))
                    semantics = math.find(tag("math", "semantics"))
                    if semantics is None:
                        raise ValueError("formula semantics missing")
                    annotation = ET.SubElement(semantics, tag("math", "annotation"),
                                               {"encoding": "application/x-tex"})
                    annotation.text = item["tex"]
                    replacements[obj_path + "/content.xml"] = ET.tostring(math, encoding="utf-8", xml_declaration=True)
                    native.append(active)
        if seen != expected.keys():
            raise ValueError("formula frames were lost")
        replacements["content.xml"] = ET.tostring(content, encoding="utf-8", xml_declaration=True)
        meta = ET.fromstring(archive.read("meta.xml"))
        container = meta.find(tag("office", "meta"))
        if container is None:
            raise ValueError("document metadata missing")
        snapshot = {"kind": "original-export-source", "sourceSha256": source_hash,
                    "formulas": [{"name": item["name"], "tex": item["tex"], "display": item["display"],
                                  "mode": "png" if raster else item["mode"]} for item in formulas]}
        entry = ET.SubElement(container, tag("meta", "user-defined"),
            {tag("meta", "name"): SOURCE_PROPERTY, tag("meta", "value-type"): "string"})
        entry.text = json.dumps(snapshot, ensure_ascii=False)
        replacements["meta.xml"] = ET.tostring(meta, encoding="utf-8", xml_declaration=True)
        styles = ET.fromstring(archive.read("styles.xml"))
        pages = styles.findall(".//" + tag("style", "page-layout-properties"))
        if not pages:
            raise ValueError("page style missing")
        for page in pages:
            for name, value in (("page-width", "21cm"), ("page-height", "29.7cm"),
                                ("margin-top", "2.5cm"), ("margin-bottom", "2.5cm"),
                                ("margin-left", "2.5cm"), ("margin-right", "2.5cm")):
                page.set(tag("fo", name), value)
            page.set(tag("style", "print-orientation"), "portrait")
        replacements["styles.xml"] = ET.tostring(styles, encoding="utf-8", xml_declaration=True)
        temporary = path.with_suffix(".staging")
        with zipfile.ZipFile(temporary, "w") as target:
            for info in archive.infolist():
                target.writestr(info, replacements.get(info.filename, archive.read(info.filename)))
    with zipfile.ZipFile(temporary) as archive:
        objects = embedded_formulas(archive)
        if {item["name"] for item in objects} != set(native) or source_snapshot(archive) != snapshot:
            raise ValueError("prepared ODT objects or source snapshot changed")
        expected_pngs = [hashlib.sha256((input_directory / (item["name"] + ".png")).read_bytes()).hexdigest()
                         for item in formulas if raster or item["mode"] == "png"]
        actual_pngs = [hashlib.sha256(archive.read(name)).hexdigest()
                       for name in archive.namelist() if name.lower().endswith(".png")]
        if Counter(actual_pngs) != Counter(expected_pngs):
            raise ValueError("PNG resources were changed or lost")
    os.replace(temporary, path)
    return {"file": path.name, "editableCount": len(native), "verifiedPngCount": len(expected_pngs)}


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
              "commands": [], "formulas": [], "readerAcceptanceRequired": True}

    def run(command, stdin=None):
        process = subprocess.run(command, input=stdin, capture_output=True, text=True, encoding="utf-8",
            env={**os.environ, "QT_QPA_PLATFORM": "offscreen"}, start_new_session=True, timeout=45)
        report["commands"].append({"argv": [str(x) for x in command], "exit": process.returncode,
                                   "stderr": process.stderr})
        if process.returncode:
            raise RuntimeError(f"{command[0]} failed; see commands and input/input.json")
        return process.stdout, process.stderr

    try:
        version, _ = run([args.pandoc, "--version"])
        report["pandoc"] = version.splitlines()[0]
        run([args.input_generator, str(source), str(output / "input")])
        data = json.loads((output / "input/input.json").read_text(encoding="utf-8"))
        if not data["success"] or data["sourceSha256"] != source_hash:
            raise ValueError("input failed or the source changed")
        text, _ = run([args.pandoc, "--from=gfm-raw_html", "--to=json"],
                      (output / "input/prepared.md").read_text(encoding="utf-8"))
        ast = json.loads(text)
        with tempfile.TemporaryDirectory(prefix="probe-", dir=output) as temporary:
            for item in data["formulas"]:
                probe = {"pandoc-api-version": ast["pandoc-api-version"], "meta": {},
                         "blocks": [{"t": "Para", "c": [shared["math_node"](item)]}]}
                path = Path(temporary) / (item["name"] + ".odt")
                _, warning = run([args.pandoc, "--from=json", "--to=odt", "--output=" + str(path)],
                                 json.dumps(probe, ensure_ascii=False))
                diagnostic = warning.strip()
                try:
                    with zipfile.ZipFile(path) as archive:
                        if len(embedded_formulas(archive)) != 1:
                            raise ValueError("Pandoc returned text instead of an editable formula")
                except (ValueError, ET.ParseError) as error:
                    diagnostic += "\n" + str(error)
                item.update(mode="png" if diagnostic else "starmath", diagnostic=diagnostic.strip())
                report["formulas"].append(item)
        report["outputs"] = []
        for raster in (False, True):
            target = output / ("raster.odt" if raster else "editable.odt")
            converted = shared["replace_tokens"](ast, report["formulas"], output / "input", raster)
            _, warning = run([args.pandoc, "--from=json", "--to=odt", "--standalone",
                "--metadata=title:MDGUI editable ODT prototype", "--output=" + str(target)],
                json.dumps(converted, ensure_ascii=False))
            if warning.strip():
                raise ValueError(warning.strip())
            report["outputs"].append(prepare_package(target, report["formulas"], source_hash, raster,
                                                       output / "input"))
        report.update(success=True, complete=True)
    except (OSError, ValueError, KeyError, TypeError, RuntimeError, subprocess.TimeoutExpired,
            ET.ParseError, zipfile.BadZipFile) as error:
        report["error"] = str(error)
    try:
        if hashlib.sha256(source.read_bytes()).hexdigest() != source_hash:
            report.update(success=False, error="source changed during preparation")
    except OSError as error:
        report.update(success=False, error=str(error))
    (output / "odt-math-report.json").write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n",
                                               encoding="utf-8")
    print(json.dumps({key: value for key, value in report.items() if key != "commands"}, ensure_ascii=False))
    return 0 if report["success"] else 1


if __name__ == "__main__":
    sys.exit(main())
