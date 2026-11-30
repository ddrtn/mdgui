#!/usr/bin/env python3
"""Inspect MathML/PNG geometry in isolated Qt WebEngine HTML and Calibre EPUB.

Calibre is optional test infrastructure, never an MDGUI runtime dependency.
Tested with its private 9.19/Qt 6.10 installation; no X session is needed.
"""

import argparse
import hashlib
import json
import os
import re
from pathlib import Path
import shutil
import subprocess
import sys
import xml.etree.ElementTree as ET
import zipfile


GEOMETRY = r"""(() => {
    const rect = e => { const r=e.getBoundingClientRect();
        return {x:r.x,y:r.y,width:r.width,height:r.height}; };
    let elements=[...document.querySelectorAll('.mdgui-math')];
    if (!elements.length) {
        elements=[...document.querySelectorAll('img.mdgui-math-image')];
        elements.forEach((e,i)=>{e.id='mdgui-formula-'+String(i+1).padStart(2,'0');});
    }
    const selected=document.getElementById(FORMULA_ID);
    if (selected && location.protocol==='file:') selected.scrollIntoView({block:'center'});
    const allowScroll=ALLOW_SCROLL, captureEnd=CAPTURE_END;
    const tables=[...document.querySelectorAll('table')].filter(t=>t.querySelector('.mdgui-math,.mdgui-png-math-scroll'))
        .map(t=>({rects:[...t.getClientRects()].map(r=>({x:r.x,y:r.y,width:r.width,height:r.height}))}));
    const rows=[...document.querySelectorAll('tr')].filter(r=>r.cells.length && /^[TO]\d{3}$/.test(r.cells[0].textContent.trim()))
        .map(r=>({label:r.cells[0].textContent.trim(),rects:[...r.getClientRects()]
            .map(b=>({x:b.x,y:b.y,width:b.width,height:b.height}))}));
    const formulas=elements.map(e => {
        const visible = n => n && n.getBoundingClientRect().width > 0
            && n.getBoundingClientRect().height > 0;
        const allMath=e.querySelector('math'), allJax=e.querySelector('mjx-container');
        const m=visible(allMath)?allMath:null, j=visible(allJax)?allJax:null;
        const jBox=j && (j.querySelector('mjx-math')||j);
        const img=e.matches('img')?e:e.querySelector('img'), i=visible(img)?img:null;
        const n=e.querySelector('.mdgui-math-native'), backup=e.querySelector('.mdgui-math-png');
        const legacy=e.closest('.mdgui-png-math-scroll');
        const c=visible(n)?n:visible(backup)?backup:visible(legacy)?legacy:null;
        let horizontal=null;
        if (allowScroll && c && (m||jBox||i) && c.scrollWidth>c.clientWidth+1) {
            c.scrollLeft=0;
            const bounds = element => {
                const r=rect(element);
                for (const child of element.querySelectorAll('*')) {
                    const b=rect(child);
                    if (b.width>0 && b.height>0) {
                        const right=Math.max(r.x+r.width,b.x+b.width);
                        r.x=Math.min(r.x,b.x); r.width=right-r.x;
                    }
                }
                return r;
            };
            const first=bounds(m||jBox||i), box=rect(c);
            c.scrollLeft=c.scrollWidth-c.clientWidth;
            const last=bounds(m||jBox||i);
            horizontal={first,last,moved:c.scrollLeft>1,
                edgesReachable:first.x>=box.x-1 && first.x<=box.x+box.width
                    && last.x+last.width<=box.x+box.width+1 && last.x+last.width>=box.x};
            if (!captureEnd) c.scrollLeft=0;
        }
        const p=e.closest('p')||e.parentElement, s=getComputedStyle(p);
        return {id:e.id,mode:e.getAttribute('data-mdgui-mode')||'png',rect:rect(m||jBox||i||e),
            availableWidth:p.clientWidth-parseFloat(s.paddingLeft)-parseFloat(s.paddingRight),
            mathJaxCount:e.querySelectorAll('mjx-container').length,
            rendering:m?'native-mathml':j?'reader-mathjax':i?
                (e.getAttribute('data-mdgui-mode')==='mathml'?'png-fallback':'png'):'unknown',
            mathCount:e.querySelectorAll('math').length,svgCount:e.querySelectorAll('svg').length,
            display:m && getComputedStyle(m).display,
            annotations:[...e.querySelectorAll('annotation')].map(a=>a.textContent),
            inTable:!!e.closest('td,th'),
            image:i && {native:[i.naturalWidth,i.naturalHeight],rect:rect(i),name:i.getAttribute('data-calibre-src')},
            horizontal,
            scrollContainer:c && {rect:rect(c),tabIndex:c.tabIndex,overflowX:getComputedStyle(c).overflowX,clientHeight:c.clientHeight,clientWidth:c.clientWidth,
                scrollHeight:c.scrollHeight,scrollWidth:c.scrollWidth,overflowY:getComputedStyle(c).overflowY},
            nativeContainer:m||j?{rect:rect(n),clientHeight:n.clientHeight,overflowY:getComputedStyle(n).overflowY}:null,
            fractions:[...e.querySelectorAll('mfrac,mjx-mfrac')].filter(visible).map(f=>({rect:rect(f),
                children:[...(f.localName==='mfrac'?f.children:
                    [...f.querySelectorAll('mjx-num,mjx-den')].filter(n=>n.closest('mjx-mfrac')===f))].map(rect)})),
            roots:[...e.querySelectorAll('mroot,msqrt')].filter(visible).map(r=>({rect:rect(r),
                base:r.firstElementChild && rect(r.firstElementChild)})),
            tables:[...e.querySelectorAll('mtable,mjx-mtable')].filter(visible).map(t=>({rect:rect(t),
                rows:[...t.querySelectorAll('mtr,mjx-mtr')].map(rect)})),
            texts:[...e.querySelectorAll('mtext,mjx-mtext')].filter(visible).map(t=>({text:t.textContent,
                rect:rect(t),font:getComputedStyle(t).fontFamily,
                fontSize:parseFloat(getComputedStyle(t).fontSize)})),
            scripts:[...e.querySelectorAll('msub,msubsup')].filter(visible).map(t=>({rect:rect(t),
                children:[...t.children].map(rect)}))};
    });
    return {viewport:[innerWidth,innerHeight],clientWidth:document.documentElement.clientWidth,
        tables,rows,allowScroll,allowPngFit:ALLOW_PNG_FIT,requirePngTableScroll:REQUIRE_PNG_TABLE_SCROLL,expectedRows:EXPECTED_ROWS,documentWidth:document.documentElement.scrollWidth,
        formulas,fontsReady:document.fonts.status==='loaded',
        embeddedMathFonts:[...document.fonts].filter(f=>f.family.replace(/['\"]/g,'')==='MDGUI Math')
            .map(f=>({family:f.family,status:f.status})),
        url:location.href,mathDisplay:CSS.supports('display','math')};
})()"""


def audit(data, paged, pitch):
    failures = []
    native = any(f.get("rendering", "native-mathml") == "native-mathml" and f["mathCount"]
                 for f in data["formulas"])
    embedded = data.get("embeddedMathFonts", [])
    if native and embedded and not any(f["status"] == "loaded" for f in embedded):
        failures.append({"reason": "embedded mathematical font has not loaded"})
    if native and not embedded and data.get("availableMathFonts") == []:
        failures.append({"reason": "no mathematical font from the export stack is available"})
    if data.get("allowScroll"):
        if not paged and data.get("documentWidth", pitch) > data.get("clientWidth", pitch) + 1:
            failures.append({"reason": "document overflows the viewport"})
        for table in data.get("tables", []):
            if any(r["width"] > pitch + 1 for r in table["rects"]):
                failures.append({"reason": "math table overflows the page"})
    if data.get("expectedRows"):
        rows = data.get("rows", [])
        if len(rows) != data["expectedRows"] or len({r["label"] for r in rows}) != len(rows):
            failures.append({"reason": "table rows missing or duplicated"})
        for row in rows:
            if not row["rects"] or any(r["width"] <= 0 or r["height"] <= 0 or r["width"] > pitch + 1
                or (paged and (r["y"] < -2 or r["y"] + r["height"] > data["viewport"][1] + 2)) for r in row["rects"]):
                failures.append({"row": row["label"], "reason": "table row outside page bounds"})
    for formula in data["formulas"]:
        reasons = []
        r = formula["rect"]
        container = formula.get("scrollContainer") or formula.get("nativeContainer")
        if data.get("requirePngTableScroll") and formula["mode"] == "png" and formula.get("inTable"):
            if not container or container.get("tabIndex", -1) < 0 or container.get("overflowX") not in ("auto", "scroll"):
                reasons.append("PNG table formula has no focusable scroll container")
        horizontal = formula.get("horizontal")
        scrolling = (data.get("allowScroll") and container and horizontal
                     and horizontal.get("moved") and horizontal.get("edgesReachable")
                     and container.get("overflowX") in ("auto", "scroll"))
        visible = container["rect"] if scrolling else r
        if horizontal and not scrolling:
            reasons.append("horizontal formula cannot be read to both ends")
        if (min(r["width"], r["height"]) <= 0
                or visible["width"] > min(pitch, formula.get("availableWidth", pitch)) + 1):
            reasons.append("empty or overwide formula")
        if not paged and (visible["x"] < -1 or visible["x"] + visible["width"] > data.get("clientWidth", pitch) + 1):
            reasons.append("formula outside visible width")
        if paged and (r["y"] < -2 or r["y"] + r["height"] > data["viewport"][1] + 2):
            reasons.append("formula split outside page height")
        if formula.get("rendering") == "png-fallback":
            if not formula["image"] or min(formula["image"]["native"]) <= 0:
                reasons.append("PNG fallback not loaded")
        elif formula["mode"] == "mathml":
            if formula.get("image"):
                reasons.append("native formula and PNG are both visible")
            container = formula.get("nativeContainer")
            if container and container["rect"]["width"] > 0:
                # MathML scrollHeight can include unused font/line leading.
                # Compare the actual math bounds with the clipping box instead.
                box = container["rect"]
                if r["y"] < box["y"] - 1 or r["y"] + r["height"] > box["y"] + min(box["height"], container.get("clientHeight", box["height"])) + 1:
                    reasons.append("native formula is clipped vertically")
                if container["overflowY"] not in ("hidden", "clip"):
                    reasons.append("native formula may show a vertical scrollbar")
            native = formula["mathCount"] == 1 and len(formula["annotations"]) == 1
            transformed = formula.get("mathJaxCount") == 1 and formula.get("sourceAnnotation") is not None
            if not (native or transformed):
                reasons.append("native MathML or source annotation missing in reader DOM")
            for fraction in formula["fractions"]:
                children = fraction["children"]
                if len(children) != 2 or children[1]["y"] <= children[0]["y"] + 1:
                    reasons.append("fraction is not stacked")
            for root in formula.get("roots", []):
                base = root["base"]
                if (not base or root["rect"]["height"] < base["height"] + 1
                        or root["rect"]["width"] < base["width"] + 1):
                    reasons.append("radical missing or not laid out above its base")
            for table in formula["tables"]:
                rows = table["rows"]
                if any(b["y"] <= a["y"] + 1 for a, b in zip(rows, rows[1:])):
                    reasons.append("matrix/aligned rows overlap")
            for text in formula["texts"]:
                if (any("А" <= char <= "я" or char in "Ёё" for char in text["text"])
                        and text["rect"]["width"] < len(text["text"]) * text["fontSize"] * 0.25):
                    reasons.append("Cyrillic text collapsed")
        elif formula["mode"] == "png":
            if data.get("allowScroll") and formula["image"]:
                # Normal export PNGs use 300 DPI for a 96-DPI logical size.
                expected_width = formula["image"]["native"][0] * 96 / 300
                if data.get("allowPngFit") and not container:
                    expected_height = formula["image"]["native"][1] * 96 / 300
                    if (r["width"] > expected_width + 2
                            or abs(r["height"] - expected_height * r["width"] / expected_width) > 2):
                        reasons.append("PNG fit enlarged or distorted the formula")
                elif abs(r["width"] - expected_width) > 2:
                    reasons.append("PNG formula was rescaled")
            if scrolling:
                box = container["rect"]
                if r["y"] < box["y"] - 1 or r["y"] + r["height"] > box["y"] + min(box["height"], container.get("clientHeight", box["height"])) + 1:
                    reasons.append("PNG formula is clipped vertically")
            if not formula["image"] or min(formula["image"]["native"]) <= 0:
                reasons.append("PNG not loaded")
        else:
            reasons.append("unknown rendering mode")
        failures += [{"formula": formula["id"], "reason": reason} for reason in reasons]
    return failures


def audit_zoom(native, display, expected, visible):
    return (visible and native == expected and len(native) == 2 and len(display) == 2
            and min(native) > 0 and all(d > n for d, n in zip(display, native)))


def worker(output):
    if os.environ.get("CALIBRE_CONFIG_DIRECTORY") != str(output / "calibre-config"):
        raise RuntimeError("worker requires an isolated configuration")
    options = json.loads((output / "request.json").read_text())
    from calibre.utils.webengine import setup_fake_protocol, setup_default_profile
    setup_fake_protocol()
    from calibre.gui2 import Application
    app = Application([sys.argv[0]], override_program_name="mdgui-mathml-check")
    setup_default_profile()
    app.load_builtin_fonts()
    from qt.core import QEvent, QFontDatabase, QKeyEvent, QTimer, QUrl, Qt, qVersion
    from PyQt6.QtWebEngineCore import QWebEngineScript
    from calibre.constants import __version__
    paged = options["suffix"] == ".epub"
    if paged:
        from calibre.gui2.viewer.config import vprefs
        vprefs["old_prefs_migrated"] = True
        session = {"standalone_misc_settings": {"save_annotations_in_ebook": False,
            "remember_last_read": False, "singleinstance": False},
            "columns_per_screen": {"portrait": 1, "landscape": 1}, "read_mode": "paged",
            "margin_left": 10, "margin_right": 10, "margin_top": 10, "margin_bottom": 10}
        if options.get("userFontSize"):
            session["user_stylesheet"] = "* { font-size: %spt !important; }" % options["userFontSize"]
        vprefs["session_data"] = session
        from calibre.gui2.viewer.ui import EbookViewer
        view = EbookViewer(open_at="toc:" + options["section"])
        web = view.web_view
        view.resize(options["width"], options["height"])
        view.show()
        view.load_ebook(str(output / "input.epub"))
    else:
        from PyQt6.QtWebEngineWidgets import QWebEngineView
        view = web = QWebEngineView()
        view.resize(options["width"], options["height"])
        view.show()
        web.load(QUrl.fromLocalFile(str(output / "input.html")))
    report = {"success": False, "calibre": __version__, "qt": qVersion(),
              "reader": "Calibre EPUB" if paged else "Qt WebEngine HTML",
              "availableMathFonts": [font for font in ("DejaVu Math TeX Gyre", "Cambria Math", "STIX Two Math")
                                     if font in QFontDatabase.families()],
              "request": options, "visualReviewRequired": True}
    finished = False
    ticks = 0
    settled_box = None

    def finish(code):
        nonlocal finished
        if finished:
            return
        finished = True
        timer.stop()
        (output / "reader-report.json").write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n")
        QTimer.singleShot(100, lambda: app.exit(code))

    def zoom_finished():
        try:
            selected = next(f for f in report["geometry"]["formulas"] if f["id"] == options["formulaId"])
            popup = view.image_popup.dialogs[-1]
            popup.resize(800, 900)
            popup.fit_image.setChecked(False)
            popup.reset_zoom()
            popup.zoom_in()
            native, display = popup.current_img.size(), popup.label.size()
            result = {"native": [native.width(), native.height()],
                      "display": [display.width(), display.height()], "visible": popup.isVisible()}
            result["success"] = audit_zoom(result["native"], result["display"], selected["image"]["native"], result["visible"])
            report["zoom"] = result
            report["success"] &= result["success"]
            if not result["success"]:
                report["failures"].append({"reason": "original formula PNG could not be enlarged"})
            QTimer.singleShot(250, lambda: popup.grab().save(str(output / "image-zoom.png")))
            QTimer.singleShot(500, lambda: finish(0 if report["success"] else 1))
        except Exception as error:
            report["success"] = False
            report["error"] = str(error)
            finish(1)

    def geometry(data):
        nonlocal settled_box
        if finished or not data or not data.get("formulas") or ticks < 3 or "geometry" in report:
            return
        if not data.get("fontsReady") or not any(f["id"] == options["formulaId"] for f in data["formulas"]):
            return
        if any(f["mode"] == "png" and (not f["image"] or min(f["image"]["native"]) <= 0)
               for f in data["formulas"]):
            return
        if paged and (options.get("locateFormula") or options.get("locateRow")):
            if options.get("locateRow"):
                selected = next((r for r in data.get("rows", []) if r["label"] == options["locateRow"]), None)
                if not selected or not selected["rects"]:
                    return
                box = selected["rects"][-1]
            else:
                selected = next(f for f in data["formulas"] if f["id"] == options["formulaId"])
                box = (selected.get("scrollContainer") or {}).get("rect", selected["rect"])
            if box["x"] < -2 or box["x"] + box["width"] > data["viewport"][0] + 2:
                settled_box = None
                receiver = web.focusProxy() or web
                modifiers = Qt.KeyboardModifier.ShiftModifier if box["x"] < -2 else Qt.KeyboardModifier.NoModifier
                for kind in (QEvent.Type.KeyPress, QEvent.Type.KeyRelease):
                    app.sendEvent(receiver, QKeyEvent(kind, Qt.Key.Key_Space, modifiers, " "))
                return
            # Wait for a second matching sample after Calibre's page animation.
            signature = tuple(round(box[k], 1) for k in ("x", "y", "width", "height"))
            if settled_box != signature:
                settled_box = signature
                return
        report["geometry"] = data
        data["availableMathFonts"] = report["availableMathFonts"]
        for formula in data["formulas"]:
            if formula["id"] in options.get("sourceAnnotations", {}):
                formula["sourceAnnotation"] = options["sourceAnnotations"][formula["id"]]
        report["failures"] = audit(data, paged, web.width())
        report["success"] = not report["failures"]
        def capture():
            view.grab().save(str(output / "viewer.png"))
            if options.get("zoomImage") and report["success"]:
                selected = next(f for f in data["formulas"] if f["id"] == options["formulaId"])
                image = selected.get("image")
                if not image or not image.get("name"):
                    report["success"] = False
                    report["error"] = "selected formula has no original Calibre image resource"
                    finish(1)
                    return
                view.view_image(image["name"])
                QTimer.singleShot(350, zoom_finished)
            else:
                finish(0 if report["success"] else 1)
        QTimer.singleShot(1000, capture)

    def tick():
        nonlocal ticks
        if finished:
            return
        ticks += 1
        try:
            if paged and ticks == 2 and not (options.get("locateFormula") or options.get("locateRow")):
                web.setFocus()
                receiver = web.focusProxy() or web
                for kind in (QEvent.Type.KeyPress, QEvent.Type.KeyRelease):
                    app.sendEvent(receiver, QKeyEvent(kind, Qt.Key.Key_Space,
                                                     Qt.KeyboardModifier.NoModifier, " "))
            script = GEOMETRY.replace("FORMULA_ID", json.dumps(options["formulaId"]))
            script = script.replace("ALLOW_SCROLL", json.dumps(options.get("allowScroll", False)))
            script = script.replace("REQUIRE_PNG_TABLE_SCROLL", json.dumps(options.get("requirePngTableScroll", False)))
            script = script.replace("ALLOW_PNG_FIT", json.dumps(options.get("allowPngFit", False)))
            script = script.replace("CAPTURE_END", json.dumps(options.get("captureEnd", False)))
            script = script.replace("EXPECTED_ROWS", json.dumps(options.get("tableRows", 0)))
            def inspect(frame):
                frame.runJavaScript(script, QWebEngineScript.ScriptWorldId.ApplicationWorld, geometry)
                for child in frame.children():
                    inspect(child)
            inspect(web.page().mainFrame())
        except Exception as error:
            report["error"] = str(error)
            finish(1)

    timer = QTimer()
    timer.timeout.connect(tick)
    timer.start(1000)
    def timeout():
        if not finished:
            report["error"] = "Timed out waiting for the requested formula"
            finish(1)
    QTimer.singleShot(30000, timeout)
    return app.exec()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path, help="new output directory")
    parser.add_argument("--calibre-debug", default="calibre-debug")
    parser.add_argument("--width", type=int, default=640)
    parser.add_argument("--height", type=int, default=960)
    parser.add_argument("--section", default="Кириллица")
    parser.add_argument("--formula-id", default="mdgui-formula-02")
    parser.add_argument("--user-font-size", type=int, default=0, help="EPUB reader override, in points")
    parser.add_argument("--table-rows", type=int, default=0, help="verify marked T/O table row fragments")
    parser.add_argument("--locate-row", default="", help="navigate EPUB to a marked table row, e.g. O040")
    parser.add_argument("--locate-formula", action="store_true", help="navigate EPUB to the requested formula")
    parser.add_argument("--require-png-table-scroll", action="store_true", help="require focusable containers for PNG table formulas")
    parser.add_argument("--zoom-image", action="store_true", help="verify enlargement of the original selected EPUB PNG")
    parser.add_argument("--allow-png-fit", action="store_true", help="allow proportional fitting of legacy PNG table formulas")
    parser.add_argument("--allow-scroll", action="store_true", help="verify both ends of scrolling formulas")
    parser.add_argument("--scroll-to-end", action="store_true", help="capture the right end, with --allow-scroll")
    args = parser.parse_args()
    if not 0 <= args.table_rows <= 999:
        parser.error("--table-rows must be between 0 and 999")
    if args.locate_row and (not re.fullmatch(r"[TO]\d{3}", args.locate_row) or not args.table_rows or args.source.suffix != ".epub"):
        parser.error("--locate-row requires a T/O marker, --table-rows and EPUB")
    if args.scroll_to_end and not args.allow_scroll:
        parser.error("--scroll-to-end requires --allow-scroll")
    if args.require_png_table_scroll and not args.allow_scroll:
        parser.error("--require-png-table-scroll requires --allow-scroll")
    if args.zoom_image and args.source.suffix != ".epub":
        parser.error("--zoom-image requires EPUB")
    source = args.source.resolve(strict=True)
    if (source.suffix not in (".html", ".epub") or min(args.width, args.height) < 200
            or not (args.user_font_size == 0 or 8 <= args.user_font_size <= 64)):
        parser.error("HTML/EPUB and a viewport of at least 200px are required")
    if args.output.exists() or args.output.is_symlink():
        parser.error("output directory must not exist")
    args.output.mkdir()
    output = args.output.resolve()
    before = hashlib.sha256(source.read_bytes()).hexdigest()
    target = output / ("input" + source.suffix)
    shutil.copy2(source, target)
    request = {"suffix": source.suffix, "sourceSha256": before, "width": args.width,
               "height": args.height, "section": args.section, "formulaId": args.formula_id,
               "userFontSize": args.user_font_size,"allowScroll":args.allow_scroll,"captureEnd":args.scroll_to_end,
               "tableRows":args.table_rows,"locateFormula":args.locate_formula,"allowPngFit":args.allow_png_fit,"locateRow":args.locate_row,"zoomImage":args.zoom_image,"requirePngTableScroll":args.require_png_table_scroll}
    if source.suffix == ".epub":
        annotations = {}
        with zipfile.ZipFile(source) as archive:
            for name in archive.namelist():
                if name.endswith(".xhtml"):
                    for span in ET.fromstring(archive.read(name)).iter():
                        if span.get("data-mdgui-mode") == "mathml":
                            nodes = span.findall(".//{http://www.w3.org/1998/Math/MathML}annotation")
                            if len(nodes) != 1:
                                parser.error("source EPUB lost its TeX annotation")
                            annotations[span.get("id")] = "".join(nodes[0].itertext())
        request["sourceAnnotations"] = annotations
    (output / "request.json").write_text(json.dumps(request, ensure_ascii=False) + "\n")
    env = os.environ.copy()
    env.update(CALIBRE_CONFIG_DIRECTORY=str(output / "calibre-config"),
               CALIBRE_CACHE_DIRECTORY=str(output / "calibre-cache"), QT_QPA_PLATFORM="offscreen",
               QT_QUICK_BACKEND="software", QTWEBENGINE_CHROMIUM_FLAGS="--disable-gpu")
    try:
        with (output / "viewer.log").open("w") as log:
            child = subprocess.run([args.calibre_debug, "-e", str(Path(__file__).resolve()),
                "--", "--worker", str(output)], env=env, start_new_session=True, timeout=40,
                stdout=log, stderr=subprocess.STDOUT, check=False)
        path = output / "reader-report.json"
        report = json.loads(path.read_text()) if path.exists() else {
            "success": False, "error": "reader produced no report; see viewer.log"}
        report["exit"] = child.returncode
        report["inputUnchanged"] = hashlib.sha256(source.read_bytes()).hexdigest() == before
        report["copyUnchanged"] = hashlib.sha256(target.read_bytes()).hexdigest() == before
        report["success"] &= child.returncode == 0 and report["inputUnchanged"] and report["copyUnchanged"]
    except (OSError, ValueError, subprocess.TimeoutExpired) as error:
        report = {"success": False, "error": str(error)}
    (output / "reader-report.json").write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n")
    print(json.dumps({key: value for key, value in report.items() if key not in ("geometry", "request")},
                     ensure_ascii=False))
    return 0 if report["success"] else 1


if __name__ == "__main__":
    if len(sys.argv) == 3 and sys.argv[1] == "--worker":
        sys.exit(worker(Path(sys.argv[2]).resolve()))
    sys.exit(main())
