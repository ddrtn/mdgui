#!/usr/bin/env python3
"""Check paginated EPUB layout and image enlargement in an isolated Calibre viewer.

Run with ordinary Python; the worker is launched with calibre-debug. Calibre is
optional test infrastructure, never an MDGUI runtime dependency. Tested with 9.19.
"""

import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys


GEOMETRY = r"""(() => {
    const rect = r => ({x:r.x, y:r.y, width:r.width, height:r.height});
    const figures = [...document.querySelectorAll('.mdgui-diagram')].map(g => {
        const i=g.querySelector('img'), c=g.querySelector('.mdgui-diagram-caption');
        const range=document.createRange(); range.selectNodeContents(c);
        const s=getComputedStyle(i), r=i.getBoundingClientRect();
        let painted=rect(r);
        if (s.objectFit==='contain' && i.naturalWidth && i.naturalHeight) {
            const k=Math.min(r.width/i.naturalWidth,r.height/i.naturalHeight);
            painted.width=k*i.naturalWidth; painted.height=k*i.naturalHeight;
            painted.x+=(r.width-painted.width)/2; painted.y+=(r.height-painted.height)/2;
        }
        return {image:rect(r), painted, imageRects:[...i.getClientRects()].map(rect),
            natural:[i.naturalWidth,i.naturalHeight], name:i.getAttribute('data-calibre-src'),
            caption:c.innerText, captionRects:[...range.getClientRects()].map(rect),
            styles:{maxHeight:s.maxHeight, objectFit:s.objectFit}};
    });
    const p=document.querySelector('.mdgui-paragraph > p'), s=p && getComputedStyle(p);
    const paragraph=s && {fontFamily:s.fontFamily, fontSize:s.fontSize,
        textIndent:s.textIndent, lineHeight:s.lineHeight};
    return {viewport:[innerWidth,innerHeight], text:document.body.innerText, paragraph,
        figures, url:location.href};
})()"""


def audit(data, pitch):
    import math
    failures = []
    height = data["viewport"][1]
    for index, figure in enumerate(data["figures"], 1):
        image = figure["image"]
        column = math.floor((image["x"] + image["width"] / 2) / pitch)
        captions = [r for r in figure["captionRects"] if r["width"] > 0 and r["height"] > 0]
        columns = {math.floor((r["x"] + r["width"] / 2) / pitch) for r in captions}
        if not captions or columns != {column}:
            failures.append({"figure": index, "reason": "caption in another column"})
        # Allow 3px of font ink overhang around an otherwise valid text line.
        if any(r["y"] < -3 or r["y"] + r["height"] > height + 3 for r in captions):
            failures.append({"figure": index, "reason": "caption outside page height"})
        painted = figure["painted"]
        if (min(painted["width"], painted["height"]) <= 0 or painted["y"] < -1
                or painted["y"] + painted["height"] > height + 1):
            failures.append({"figure": index, "reason": "image outside page height"})
    return failures


def worker(output):
    # Calibre imports must happen only after the launcher has isolated settings.
    if os.environ.get("CALIBRE_CONFIG_DIRECTORY") != str(output / "calibre-config"):
        raise RuntimeError("worker requires an isolated configuration")
    options = json.loads((output / "request.json").read_text())
    from calibre.utils.webengine import setup_fake_protocol
    setup_fake_protocol()
    from calibre.gui2 import Application
    app = Application([sys.argv[0]], override_program_name="calibre-ebook-viewer")
    from calibre.utils.webengine import setup_default_profile
    setup_default_profile()
    from calibre.gui2.viewer.convert_book import initialize_worker
    initialize_worker()
    app.load_builtin_fonts()
    from calibre.gui2.viewer.config import vprefs
    vprefs["old_prefs_migrated"] = True
    session = {"standalone_misc_settings": {"save_annotations_in_ebook": False,
               "remember_last_read": False, "singleinstance": False},
               "columns_per_screen": {"portrait": 1, "landscape": 1}, "read_mode": "paged",
               "margin_left": 10, "margin_right": 10, "margin_top": 10, "margin_bottom": 10}
    if options["userFontSize"]:
        session["user_stylesheet"] = "* { font-size: %spt !important; }" % options["userFontSize"]
    vprefs["session_data"] = session
    from calibre.constants import __version__
    from calibre.gui2.viewer.ui import EbookViewer
    from qt.core import QEvent, QKeyEvent, QTimer, Qt
    from PyQt6.QtWebEngineCore import QWebEngineScript
    view = EbookViewer(open_at="toc:" + options["section"])
    view.resize(options["width"], options["height"])
    view.show()
    view.load_ebook(str(output / "input.epub"))
    report = {"success": False, "calibre": __version__, "mode": "paged", "request": options,
              "visualReviewRequired": True}
    finished = False
    ticks = 0

    def finish(code):
        nonlocal finished
        if finished:
            return
        finished = True
        timer.stop()
        (output / "calibre-report.json").write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n")
        QTimer.singleShot(250, lambda: app.exit(code))

    def zoom_finished():
        try:
            popup = view.image_popup.dialogs[-1]
            popup.resize(800, 900)
            popup.fit_image.setChecked(False)
            popup.reset_zoom()
            popup.zoom_in()
            size = popup.label.size()
            native = popup.current_img.size()
            report["zoom"] = {"native": [native.width(), native.height()],
                              "display": [size.width(), size.height()], "factor": popup.factor,
                              "visible": popup.isVisible()}
            report["zoom"]["success"] = (popup.isVisible() and not popup.current_img.isNull()
                and size.width() > native.width() and size.height() > native.height()
                and report["zoom"]["native"] == report["zoomExpected"])
            QTimer.singleShot(250, lambda: popup.grab().save(str(output / "image-zoom.png")))
            report["success"] = not report["failures"] and report["zoom"]["success"]
            QTimer.singleShot(500, lambda: finish(0 if report["success"] else 1))
        except Exception as error:
            report["error"] = str(error)
            finish(1)

    def geometry(data):
        if finished or not data or not data.get("figures") or ticks < 3 or "geometry" in report:
            return
        if options["section"] not in data.get("text", ""):
            return
        if not all(all(n > 0 for n in f["natural"]) for f in data["figures"]):
            return
        report["geometry"] = data
        report["viewSize"] = [view.web_view.width(), view.web_view.height()]
        report["failures"] = audit(data, view.web_view.width())
        view.grab().save(str(output / "viewer.png"))
        figure = next((f for f in data["figures"] if "фрагмент" in f["caption"]), data["figures"][0])
        report["zoomImage"] = figure["name"]
        report["zoomExpected"] = figure["natural"]
        view.view_image(figure["name"])
        QTimer.singleShot(350, zoom_finished)

    def tick():
        nonlocal ticks
        if finished:
            return
        ticks += 1
        try:
            if ticks == 2:
                view.web_view.setFocus()
                receiver = view.web_view.focusProxy() or view.web_view
                for kind in (QEvent.Type.KeyPress, QEvent.Type.KeyRelease):
                    app.sendEvent(receiver, QKeyEvent(kind, Qt.Key.Key_Space,
                                                     Qt.KeyboardModifier.NoModifier, " "))
            def inspect(frame):
                frame.runJavaScript(GEOMETRY, QWebEngineScript.ScriptWorldId.ApplicationWorld, geometry)
                for child in frame.children():
                    inspect(child)
            inspect(view.web_view.page().mainFrame())
        except Exception as error:
            report["error"] = str(error)
            finish(1)

    timer = QTimer()
    timer.timeout.connect(tick)
    timer.start(1000)
    def timeout():
        if not finished:
            report["error"] = "Timed out waiting for chapter layout or image enlargement"
            finish(1)
    QTimer.singleShot(45000, timeout)
    return app.exec()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path, help="new output directory")
    parser.add_argument("--calibre-debug", default="calibre-debug")
    parser.add_argument("--width", type=int, default=640)
    parser.add_argument("--height", type=int, default=960)
    parser.add_argument("--section", default="Высокая схема")
    parser.add_argument("--user-font-size", type=int, default=0)
    args = parser.parse_args()
    if min(args.width, args.height) < 200 or not (args.user_font_size == 0 or 8 <= args.user_font_size <= 64):
        parser.error("viewport must be at least 200px; user font: 8–64pt")
    source = args.source.resolve(strict=True)
    if source.suffix.lower() != ".epub" or args.output.is_symlink() or args.output.exists():
        parser.error("an EPUB and a new output directory are required")
    args.output.mkdir()
    output = args.output.resolve()
    before = hashlib.sha256(source.read_bytes()).hexdigest()
    shutil.copy2(source, output / "input.epub")
    request = {"source": str(source), "sourceSha256": before, "width": args.width,
               "height": args.height, "section": args.section, "userFontSize": args.user_font_size}
    (output / "request.json").write_text(json.dumps(request, ensure_ascii=False, indent=2) + "\n")
    env = os.environ.copy()
    env.update(CALIBRE_CONFIG_DIRECTORY=str(output / "calibre-config"),
               CALIBRE_CACHE_DIRECTORY=str(output / "calibre-cache"), QT_QPA_PLATFORM="offscreen",
               QT_QUICK_BACKEND="software", QTWEBENGINE_CHROMIUM_FLAGS="--disable-gpu")
    try:
        with (output / "viewer.log").open("w") as log:
            child = subprocess.run([args.calibre_debug, "-e", str(Path(__file__).resolve()),
                                    "--", "--worker", str(output)], env=env, start_new_session=True,
                                   timeout=65, stdout=log, stderr=subprocess.STDOUT, check=False)
        report_path = output / "calibre-report.json"
        report = json.loads(report_path.read_text()) if report_path.exists() else {
            "success": False, "error": "viewer did not produce a report; see viewer.log"}
        report["exit"] = child.returncode
        report["inputUnchanged"] = before == hashlib.sha256(source.read_bytes()).hexdigest()
        report["copyUnchanged"] = before == hashlib.sha256((output / "input.epub").read_bytes()).hexdigest()
        report["success"] &= child.returncode == 0 and report["inputUnchanged"] and report["copyUnchanged"]
    except (OSError, subprocess.TimeoutExpired, ValueError) as error:
        report = {"success": False, "error": str(error)}
    (output / "calibre-report.json").write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n")
    print(json.dumps({k: v for k, v in report.items() if k not in ("geometry", "request")}, ensure_ascii=False))
    return 0 if report["success"] else 1


if __name__ == "__main__":
    if len(sys.argv) == 3 and sys.argv[1] == "--worker":
        sys.exit(worker(Path(sys.argv[2]).resolve()))
    sys.exit(main())
