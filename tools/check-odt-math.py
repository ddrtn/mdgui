#!/usr/bin/env python3
"""Open, edit and resave prototype ODT formulas in isolated LibreOffice Math.

Requires LibreOffice Math, Python UNO and its UITest service. SVP exercises real
editor widgets without an X server. No user profile or original file is written.
"""

import argparse
from collections import Counter
import hashlib
import json
import math
import os
from pathlib import Path
import runpy
import shutil
import signal
import subprocess
import sys
import time
import uuid
import zipfile


package = runpy.run_path(str(Path(__file__).with_name("prototype-odt-math.py")))


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def width_issues(objects, available_width, phase):
    """Page/paragraph width only; table-cell and printer layout need separate acceptance."""
    if not math.isfinite(available_width) or available_width <= 0:
        raise ValueError("invalid page text width")
    issues = []
    for name, item in objects.items():
        width = item["width"]
        available = available_width - max(0, item.get("leftMargin", 0)) - max(0, item.get("rightMargin", 0))
        if not math.isfinite(width) or width <= 0 or available <= 0:
            raise ValueError("invalid formula dimensions")
        if width > available + 20:  # 0.2mm tolerance for unit conversion/rounding.
            issues.append({"phase": phase, "name": name, "width": width, "availableWidth": available})
    return issues


def worker(output):
    import uno
    from com.sun.star.beans import PropertyValue
    from com.sun.star.document.MacroExecMode import NEVER_EXECUTE
    from com.sun.star.document.UpdateDocMode import NO_UPDATE
    from com.sun.star.text.TextContentAnchorType import AS_CHARACTER

    request = json.loads((output / "request.json").read_text())
    report = {"success": False, "complete": False, "editors": [], "stages": []}

    def write():
        temporary = output / "worker-report.staging"
        temporary.write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        os.replace(temporary, output / "worker-report.json")

    def stage(name):
        report["stages"].append(name)
        write()

    def pv(name, value):
        prop = PropertyValue()
        prop.Name, prop.Value = name, value
        return prop

    office = None
    try:
        stage("starting isolated LibreOffice")
        pipe = "mdguimath" + uuid.uuid4().hex
        env = {**os.environ, "SAL_USE_VCLPLUGIN": "svp", "GSETTINGS_BACKEND": "memory"}
        with (output / "libreoffice.log").open("w") as log:
            office = subprocess.Popen([request["libreoffice"],
                "-env:UserInstallation=" + (output / "profile").as_uri(),
                "--nodefault", "--norestore", "--nofirststartwizard",
                "--accept=pipe,name=" + pipe + ";urp;StarOffice.ComponentContext"],
                env=env, stdout=log, stderr=log)
        local = uno.getComponentContext()
        resolver = local.ServiceManager.createInstanceWithContext("com.sun.star.bridge.UnoUrlResolver", local)
        deadline = time.monotonic() + 20
        while True:
            try:
                context = resolver.resolve("uno:pipe,name=" + pipe + ";urp;StarOffice.ComponentContext")
                break
            except Exception:
                if office.poll() is not None or time.monotonic() >= deadline:
                    raise RuntimeError("isolated LibreOffice did not start")
                time.sleep(0.1)
        manager = context.ServiceManager
        desktop = manager.createInstanceWithContext("com.sun.star.frame.Desktop", context)
        props = (pv("Hidden", False), pv("MacroExecutionMode", NEVER_EXECUTE), pv("UpdateDocMode", NO_UPDATE))
        stage("opening disposable input copy")
        doc = desktop.loadComponentFromURL((output / "input.odt").as_uri(), "_blank", 0, props)
        if doc is None:
            raise RuntimeError("Writer did not load the input")
        raster_count = request.get("rasterFormulas")
        with zipfile.ZipFile(output / "input.odt") as archive:
            original = package["source_snapshot"](archive) if raster_count is None else None
        native = {"mdgui-" + item["name"]: item for item in original["formulas"] if item["mode"] == "starmath"} if original else {}

        def models(document):
            objects = document.EmbeddedObjects
            if set(objects.ElementNames) != native.keys():
                raise ValueError("editable object identities/count changed")
            result = {}
            for name in objects.ElementNames:
                obj = objects.getByName(name)
                model = obj.Model
                if not model.supportsService("com.sun.star.formula.FormulaProperties") or not model.Formula:
                    raise ValueError("object is not an editable LibreOffice formula")
                font_height = request.get("fontPt", 15)
                if model.BaseFontHeight != font_height or model.IsTextMode == native[name]["display"]:
                    raise ValueError(f"{name}: formula font height {model.BaseFontHeight} or text mode "
                                     f"{model.IsTextMode} changed; expected {font_height}pt, text={not native[name]['display']}")
                if min(obj.Width, obj.Height) <= 0:
                    raise ValueError("formula has empty dimensions")
                if obj.AnchorType != AS_CHARACTER:
                    raise ValueError("floating formula anchor can overlap headings after editing")
                result[name] = {"formula": model.Formula, "width": obj.Width, "height": obj.Height,
                    "baseline": model.BaseLine, "implementation": model.ImplementationName,
                    "fontHeight": model.BaseFontHeight, "textMode": model.IsTextMode,
                    "leftMargin": obj.Anchor.ParaLeftMargin, "rightMargin": obj.Anchor.ParaRightMargin,
                    "anchor": obj.AnchorType.value}
            return result

        def graphics(document):
            result = {}
            expected = {"mdgui-" + item["name"] for item in original["formulas"] if item["mode"] == "png"} if original else None
            for name in document.GraphicObjects.ElementNames:
                if expected is not None and name not in expected:
                    continue
                obj = document.GraphicObjects.getByName(name)
                result[name] = {"width": obj.Width, "height": obj.Height,
                    "leftMargin": obj.Anchor.ParaLeftMargin, "rightMargin": obj.Anchor.ParaRightMargin}
            if expected is not None and set(result) != expected:
                raise ValueError("fallback formula identities changed")
            if raster_count is not None and len(result) != raster_count:
                raise ValueError("raster formula count changed")
            return result

        before = models(doc)
        report["before"] = before
        report["graphicsBefore"] = graphics(doc)
        body = doc.Text.String
        report["bodySha256"] = hashlib.sha256(body.encode("utf-8")).hexdigest()
        report["page"] = {"width": doc.StyleFamilies.getByName("PageStyles").getByName("Standard").Width,
                          "height": doc.StyleFamilies.getByName("PageStyles").getByName("Standard").Height}
        page_style = doc.StyleFamilies.getByName("PageStyles").getByName("Standard")
        available_width = page_style.Width - page_style.LeftMargin - page_style.RightMargin
        report["availableWidth"] = available_width
        report["layoutIssues"] = width_issues({**before, **report["graphicsBefore"]}, available_width, "before")
        paper = request.get("paper", "a4")
        width, height = (14800, 21000) if paper == "a5" else (21000, 29700)
        if request.get("landscape"):
            width, height = height, width
        if abs(report["page"]["width"] - width) > 10 or abs(report["page"]["height"] - height) > 10:
            raise ValueError(f"expected {paper.upper()} portrait")
        stage("exporting original rendering to PDF")
        doc.storeToURL((output / "before.pdf").as_uri(), (pv("FilterName", "writer_pdf_Export"),))
        ui = manager.createInstanceWithContext("org.libreoffice.uitest.UITest", context) if native else None
        if native and ui is None:
            raise RuntimeError("LibreOffice UITest service is required to confirm editor access")
        selected = request["editName"]
        if native and selected not in native:
            raise ValueError("requested editable formula is absent")
        for name in sorted(native):
            stage("opening formula editor: " + name)
            obj = doc.EmbeddedObjects.getByName(name)
            doc.CurrentController.select(obj)
            obj.ExtendedControlOverEmbeddedObject.doVerb(0)
            edit = ui.getTopFocusWindow().getChild("editview")
            state = {prop.Name: prop.Value for prop in edit.getState()}
            if (state.get("Visible") != "true" or state.get("ReallyVisible") != "true"
                    or state.get("Text") != before[name]["formula"]):
                raise ValueError("formula command editor is not visible or lost its source")
            entry = {"name": name, "state": state,
                     "objectState": obj.ExtendedControlOverEmbeddedObject.getCurrentState()}
            if name == selected:
                # Actual widget input, never assignment to model.Formula. Prefix
                # before the StarMath source so it cannot become a TeX comment.
                edit.executeAction("TYPE", (pv("KEYCODE", "CTRL+HOME"),))
                edit.executeAction("TYPE", (pv("TEXT", "z + "),))
                ui.executeCommand(".uno:Draw")
                entry["editedState"] = {prop.Name: prop.Value for prop in edit.getState()}
                if obj.Model.Formula != "z + " + before[name]["formula"]:
                    raise ValueError("typing in the editor did not update the formula")
                report["editedName"] = name
            report["editors"].append(entry)
            stage("leaving formula editor: " + name)
            ui.executeCommand(".uno:Escape")
            ui.getTopFocusWindow().getChild("writer_edit").executeAction("TYPE", (pv("KEYCODE", "ESC"),))
        stage("saving edited document")
        doc.storeAsURL((output / "roundtrip.odt").as_uri(), (pv("FilterName", "writer8"), pv("Overwrite", False)))
        doc.close(True)
        stage("reopening saved document")
        reopened = desktop.loadComponentFromURL((output / "roundtrip.odt").as_uri(), "_blank", 0, props)
        after = models(reopened)
        report["graphicsAfter"] = graphics(reopened)
        report["layoutIssues"] += width_issues({**after, **report["graphicsAfter"]}, available_width, "after")
        if reopened.Text.String != body:
            raise ValueError("document body changed while editing an embedded formula")
        for name, item in before.items():
            expected = ("z + " if name == report.get("editedName") else "") + item["formula"]
            if after[name]["formula"] != expected:
                raise ValueError("edited formula or an untouched formula changed after reopening")
        with zipfile.ZipFile(output / "roundtrip.odt") as archive:
            if original is not None and package["source_snapshot"](archive) != original:
                raise ValueError("original TeX provenance did not survive resaving")
            if len(package["embedded_formulas"](archive)) != len(native):
                raise ValueError("editable objects were flattened by resaving")
            pngs_after = Counter(hashlib.sha256(archive.read(name)).hexdigest() for name in archive.namelist()
                                if name.startswith("Pictures/") and name.lower().endswith(".png"))
        with zipfile.ZipFile(output / "input.odt") as archive:
            pngs_before = Counter(hashlib.sha256(archive.read(name)).hexdigest() for name in archive.namelist()
                                 if name.startswith("Pictures/") and name.lower().endswith(".png"))
        if pngs_before != pngs_after:
            raise ValueError("fallback PNG changed on resaving")
        report["after"] = after
        report["originalTexPreserved"] = original is not None
        report["pngResourcesPreserved"] = True
        stage("exporting reopened rendering to PDF")
        reopened.storeToURL((output / "after.pdf").as_uri(), (pv("FilterName", "writer_pdf_Export"),))
        reopened.close(True)
        report.update(success=not report["layoutIssues"], complete=True)
        if report["layoutIssues"]:
            report["error"] = "formula width exceeds the page text area"
        write()
        desktop.terminate()
    except Exception as error:
        report["error"] = str(error)
        write()
    finally:
        if office is not None:
            office.terminate()
    return 0 if report["success"] else 1


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path, help="new output directory")
    parser.add_argument("--libreoffice", default="libreoffice")
    parser.add_argument("--edit-name", default="mdgui-formula-02")
    parser.add_argument("--font-pt", type=int, choices=(12, 15), default=15)
    parser.add_argument("--paper", choices=("a4", "a5"), default="a4")
    parser.add_argument("--landscape", action="store_true")
    parser.add_argument("--raster-formulas", type=int, choices=range(1, 129))
    args = parser.parse_args()
    source = args.source.resolve(strict=True)
    if args.output.exists() or args.output.is_symlink():
        parser.error("output directory must not exist")
    args.output.mkdir()
    output = args.output.resolve()
    before = digest(source)
    shutil.copy2(source, output / "input.odt")
    request = {"libreoffice": args.libreoffice, "editName": args.edit_name,
               "fontPt": args.font_pt, "paper": args.paper, "landscape": args.landscape,
               "rasterFormulas": args.raster_formulas}
    (output / "request.json").write_text(json.dumps(request) + "\n")
    report = {"success": False}
    with (output / "worker.log").open("w") as log:
        child = subprocess.Popen([sys.executable, "-B", str(Path(__file__).resolve()),
            "--worker", str(output)], start_new_session=True, stdout=log, stderr=subprocess.STDOUT)
        try:
            code = child.wait(timeout=60)
            path = output / "worker-report.json"
            report = json.loads(path.read_text()) if path.exists() else {"success": False, "error": "see worker.log"}
            report["exit"] = code
            report["success"] &= code == 0
        except subprocess.TimeoutExpired:
            path = output / "worker-report.json"
            report = json.loads(path.read_text()) if path.exists() else {}
            report.update(success=False, error="LibreOffice UI timed out; see last stage")
        finally:
            try:
                os.killpg(child.pid, signal.SIGTERM)
            except ProcessLookupError:
                pass
            try:
                child.wait(timeout=5)
            except subprocess.TimeoutExpired:
                os.killpg(child.pid, signal.SIGKILL)
                child.wait()
    report["inputUnchanged"] = digest(source) == before
    report["copyUnchanged"] = digest(output / "input.odt") == before
    report["success"] &= report["inputUnchanged"] and report["copyUnchanged"]
    (output / "reader-report.json").write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n")
    print(json.dumps({key: value for key, value in report.items() if key not in ("editors", "before", "after")},
                     ensure_ascii=False))
    return 0 if report["success"] else 1


if __name__ == "__main__":
    if len(sys.argv) == 3 and sys.argv[1] == "--worker":
        sys.exit(worker(Path(sys.argv[2]).resolve()))
    sys.exit(main())
