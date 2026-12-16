# MDGUI

**English** | [Русский](README.ru.md)

A desktop Markdown editor built with C++20 and Qt 6 Widgets, without an embedded
web engine. Linux is the primary platform; a Windows x64 build is also available.

The current release is **0.3.0**. Find the version in **Help → About**
or run `mdgui --version`. See [CHANGELOG.md](CHANGELOG.md) for the change history
and the [release guide](docs/RELEASING.md) for release preparation.

[Download MDGUI 0.3.0](https://gitflic.ru/project/egbobryshev/mdgui/release/7e323a08-3808-43df-944f-19cfdb0070ee).
The AppImage and Windows installer are distributed in ZIP archives; extract them before running.

## Features

- Markdown syntax highlighting and a formatting toolbar.
- Three document modes: editor, preview, and editor alongside preview.
- In split mode, swap the panes using View → Preview on the Left,
  the arrow button, or `Ctrl+Alt+4`. The selected order is saved.
- Workspace directories with a Markdown file tree and manual ordering of files
  and folders. The order is automatically saved in `.mdgui/layout.json`.
- Preview with table borders, code highlighting, Mermaid diagrams, and
  TeX math rendered by the native MicroTeX engine.
- Export to PDF, ODT, HTML, EPUB, and FB2, with font, page, and paragraph
  settings. The default page format is A4 portrait.
- Search, undo/redo, recent documents, document statistics, and interface themes.
- Document text replacement with a single undo step, and background project
  search with cancellation and navigation to matches.
- Project-wide text replacement with a change preview, file version checks,
  and a recovery journal.
- Tabs with independent undo/redo, selection, scrolling, and drafts;
  expensive preview updates run only for the active document.
- Preservation of UTF-8, BOM, and line endings; external change detection
  and unsaved document warnings.
- Unsaved document drafts with recovery offered after a crash.
- H1–H6 outline with navigation in both panes and optional linked scrolling.
- Create, rename, and move documents/folders through the project tree,
  preserving manual order and warning about affected links.
- Missing attachment and local link checks with navigation to the source;
  open preview images in a separate window for enlargement.

## Reading ODT, EPUB, and FB2

Tall ODT diagrams no longer leave their captions on the next page:
images and captions share an indivisible paragraph, and preparation accounts
for the footer. Two profiles were checked in LibreOffice on A4, producing 3 and
5 pages; all seven images in each variant kept their captions, fonts, and emphasis.

EPUB fits tall diagrams into the viewport while reserving space for captions.
Nine variants were checked in Calibre 9.19.0: two viewport sizes, both profiles,
wide/tall diagrams, and a custom font. Enlargement of the original PNGs was
checked in the reader; small labels require zooming on small screens.
Readers without the required CSS features retain the previous fallback; MuPDF
limitations remain open. See [results, limitations, and commands](docs/READER_ACCEPTANCE.md).

FB2 was checked directly in MuPDF in four modes, including a small viewport and
a custom font. Original PNGs and text were preserved, but tall diagrams split
across pages. The diagnostic audit now detects oversized raster height even
when captions survive. MuPDF, Foliate, and device limitations remain open;
the normal export path was unchanged.

## Vector math in PDF

For PDF/XeLaTeX, File → Export… → General provides a
“Vector math (XeLaTeX)” switch. Formulas use embedded MicroTeX fonts and stay
sharp when zoomed. The choice is saved in settings and named profiles.
PNG is the default; other PDF engines also use PNG, with a warning if a profile
requests vector mode. HTML/EPUB default to PNG and offer a separate MathML mode;
FB2 uses PNG. ODT has a separate option for editable objects.
Vector PDFs contain visual formulas rather than MathML or editable math objects.
See [details](docs/VECTOR_MATH.md).
In PDF/XeLaTeX, PNG/PDF formulas fit within table cells while preserving their
aspect ratio. If a prepared formula needs to shrink by more than half, export
stops with an explanation and preserves the previous output file.
Choose landscape pages or move the formula out of the narrow column.
See [limitations and checks](docs/PDF_TABLES.md#generated-formulas-in-cells).
On Linux, 28 PDF checks, five sample exports, and HTML/EPUB regressions passed;
column boundaries, vector glyphs, and PNG preservation were checked.

A separate MicroTeX/QPainter → PDF verification target is retained. Seven
formulas were checked for Cyrillic subscripts, fractions, matrices, embedded
fonts, and placement on A4 without rasterization or baseline shifts.
The normal PNG outputs remained byte-for-byte identical.
See [build instructions and results](docs/VECTOR_MATH.md).

## Printing

File → Print… (`Ctrl+P`) and Print Preview… print the current document with
tables, code highlighting, formulas, and Mermaid diagrams.
Fonts, pages, paragraphs, and diagrams are configurable; A4 portrait is the default.
Copies, page ranges, and duplex options depend on the printer.
Preparation can be cancelled; the source Markdown is neither saved nor modified.
Printing uses Qt PrintSupport without a web engine; Mermaid requires `mmdr`.
See [details and limitations](docs/PRINTING.md).
Linux checks covered print-to-PDF, a 120-row table, a real `mmdr`, cancellation,
and preview at 100%/150% scaling. Physical printers and Windows still need
verification. Two earlier server GUI failures in the general export suite were
fixed in REV-02 on 2026-12-07; results are documented in the tabs guide.

## MathML for HTML and EPUB

In File → Export… → General, enable “MathML in HTML/EPUB (with PNG fallback)”.
Exports include the DejaVu Math TeX Gyre math font and a PNG for each formula.
MathML-capable readers display mathematical markup; others use PNG.
Expressions unsupported by the converter fall back to PNG with a warning.
The choice is saved in settings and named profiles. It is disabled by default;
preview continues to use MicroTeX.
Long formulas scroll, within the cell when used in tables; Cyrillic subscripts
retain their natural width. HTML printing uses embedded PNGs without scrolling,
fitted proportionally into cells. Tall tables repeat headers when printed;
their page breaks in Calibre EPUB were also fixed. In PNG mode, formulas in EPUB
table cells retain their prepared size and scroll when the reader supports the
required CSS. Original PNGs can be enlarged in Calibre's image viewer.
Limited readers retain the previous fitting behavior; a minimum font size
cannot be guaranteed for every document.
EPUB block PNGs reserve height so MuPDF moves the whole formula together.
Inline PNG scaling in MuPDF still needs work. A strict
`MDGUI_MATHML_REQUIRE_INLINE_SIZE=1` mode was added to the `realBlockReader`
test to record formula dimensions and neighboring text positions for acceptance.
See [implementation and checks](docs/MATHML_EXPORT.md)
and the [earlier prototype](docs/MATHML.md).
Verification on 2026-11-30: 53 MathML checks with no failures or skips,
eight final HTML/EPUB audits, and four actual browser-generated PDFs.
All 100 rows survived in the sample tall tables; original PNGs were checked
pixel by pixel. Other browsers and readers require separate acceptance testing.
PNG cells were additionally checked for size preservation and scrolling:
54 Qt checks, eight EPUB audits, and a repeat of the final page;
acceptance in other readers remains open.

## Editable ODT formulas

In File → Export… → General, enable “Editable ODT formulas”.
Formulas are exported as LibreOffice Math objects; expressions unsupported by
Pandoc retain the PNG fallback with a warning. The option is disabled by default.
Wide expressions scaled down to the requested width during preparation also
use PNG, with an explanation. All six formulas remained editable in the sample
A4 landscape document. The choice is saved in settings and named profiles;
older profiles remain readable.
The original TeX is stored in metadata as an export snapshot and is not updated
automatically after an external formula edit. Export itself requires neither
Python nor LibreOffice: Pandoc is sufficient. See [details](docs/EDITABLE_ODT_MATH.md).
The tested AbiWord 3.0.8 loses Math objects; use normal export with editable
formulas disabled for that reader. PNGs passed verification.

In a separate prototype, all seven formulas in the sample document opened in
the LibreOffice Math editor; edits through its command panel survived reopening
the ODT. An unsupported command received a PNG fallback, and source TeX was
preserved as an export snapshot. Font size settings and formula placement after
editing were fixed. A4 and raster variants were checked; the prototype remains
available for comparison. See [commands and results](docs/EDITABLE_ODT_MATH.md).

## Named export profiles

Select a profile in the export dialog and click Apply.
The Profiles… menu saves current settings under a new name, updates the selected
profile, renames it, or deletes it. A profile stores format, fonts, page,
paragraph, and diagram settings, including settings on inactive tabs.
Title, author, and paths are excluded.

Saving is explicit and takes effect immediately: cancelling export does not
delete a saved profile. Updating and deleting require confirmation.
Profiles are shared across the user's projects; converter availability is
checked at export time. Up to 64 profiles are supported, with names of up to
80 characters and case-insensitive uniqueness.
See [profile management and storage](docs/EXPORT_PROFILES.md).

Verified on 2026-11-24: 31 profile checks on Qt 6.8.2 and Qt 6.11.2;
the GUI was also checked at 150% scaling. Existing dialogs and actual
PDF/ODT/HTML/EPUB export were checked, preserving format-specific settings.
AppImage and Windows were not rebuilt for this change.

## Code wrapping in PDF

XeLaTeX export wraps long code at grapheme boundaries while retaining
highlighting. Combining marks can span plain code text and standard style
fragments, including strictly empty highlighting transitions. Colors and styles
are preserved; an indivisible cluster that is too wide produces an error while
preserving the previous file. Arbitrary TeX macros are not parsed.
Full Unicode support and correct shaping across all fonts still need work.
See [PDF code wrapping](docs/PDF_CODE_WRAP.md) for details and support boundaries.

Verified on office / Qt 6.8.2 with real Pandoc and XeLaTeX on 2026-12-07:
59 checks in the complete highlighting-chain suite and 30 selected export checks,
with no failures or skips. The full repository suite and FOR_TESTS were not run.
Spurious lines in Poppler text extraction of the tested mixed combining marks
were fixed; MuPDF also retains their full text. Pixels on five pages and all
442 glyph records in the sample matched. Visual shaping and interactive
selection/copying in readers still require acceptance testing.

For the tested Latin/Cyrillic combinations with combining marks, explicitly select
**Liberation Mono** in the PDF code font field if it is installed.
The selection hint and [font style checks](docs/CODE_FONT_SHAPING.md) help compare
options; equal widths alone do not prove correct mark anchors.

## Wide PDF tables

In XeLaTeX export, long words and Cyrillic headings wrap within their columns.
Page size, the selected font, and formatting are preserved. In-word breaks are
added when a whole word exceeds cell width; no visible hyphen is inserted.
Tables with explicit column widths are unchanged. Extremely narrow columns,
images, and unsupported writing systems require separate checks.
See [PDF tables](docs/PDF_TABLES.md).

Verified on 2026-11-24: 19 table checks, seven format selection checks,
and seven launch checks, with no failures or skips. The full normalization
lecture was exported to A4 with standard and extended paragraph formatting:
23/29 pages without warnings. Header boundaries and continued tables were checked.
AppImage and Windows were not rebuilt for this change.

## Document tabs

Files from the tree, menus, and links open in tabs; opening an existing path
selects its tab without overwriting the buffer. `Ctrl+N` creates a tab,
`Ctrl+Tab` / `Ctrl+Shift+Tab` switches tabs, and `Ctrl+W` closes the selected tab.
Source text, undo/redo, cursor, selection, and scrolling are kept independently.
Display mode and pane order are shared across the window.

Each tab has its own draft and external change monitor. Exiting checks all
documents, while closing a workspace keeps unrelated tabs open.
Save As cannot use another open tab's path. Search and attachment checks account
for all open buffers; bulk edits require affected tabs to be closed.
The tab list is not automatically reopened after a normal exit; crash drafts
are recovered individually.
When opening a workspace without a saved selection, an already active file
inside it becomes the remembered selection. A saved selection retains priority;
an external document remains in its own tab.
See [tabs and sessions](docs/DOCUMENT_TABS.md).

Verified on Debian 13 / Qt 6.8.2: 27 selected CTest suites,
429 passed, 0 failed, 0 skipped; separately, 54 preview/Mermaid and image insertion
checks. On local Qt 6.11.2, 80 tab, search, and project editing checks passed.
The tab bar was checked offscreen at 100%/150% scaling.
AppImage and Windows were not rebuilt for this change.

REV-02 addendum, 2026-12-07: on office, 18 tab checks, four HiDPI checks,
and 82 export checks passed; 31 conversions were skipped without external tools.

## Crash recovery

Modified text is written to a separate per-user store five seconds after changes
begin, even during continuous typing. The original Markdown is not overwritten.
After a crash, startup offers to restore the document, delete the draft, or keep
it for later. Reopen the list through **File → Recover Draft…**.

Untitled documents are supported; recovery restores text, cursor position,
original path, BOM, and line endings. Save a recovered document manually.
If another program modified the source, saving detects the conflict.
Drafts belonging to running instances are excluded from the recovery list.
The last five seconds of typing may be lost in a crash; undo history is not
restored. See [design and limitations](docs/DOCUMENT_RECOVERY.md).

Verified on Debian 13 / Qt 6.8.2: 33 recovery checks and the dialog at 150% scaling;
with editor regressions, nine CTest suites, 165 passed, 0 failed, 0 skipped.
Six additional GUI checks of the same build passed on local Qt 6.11.2.
Interface checks ran offscreen; AppImage and Windows were not rebuilt for this change.

## Formulas

The supported math command set is limited. All 44 formulas in the sample lecture
on relational algebra were checked in preview and all five export formats.
Preview math size matches the visible height of text characters; subscripts
are separated from subsequent symbols in export as well.
Text subscript checks measure string width growth and verify separation from
the following parenthesis using actual image pixels. Font metric parsing is
independent of the numeric locale, including `ru_RU`.
See [math documentation](docs/MATH.md) for supported syntax and limitations.

## Inserting images

Insert → Image from File… (`Ctrl+Shift+I`) copies the selected image into
`images/` under the open workspace. If only a file is open, `images/` is created
next to it. Save a new document before inserting images.

Insert → Image from Clipboard (`Ctrl+Alt+V`) saves the image as PNG;
a single image file copied from a file manager is also supported.
Selected text becomes the image's alt text. Links are relative to the document:
for example, in `notes/doc.md`, `![Diagram](<../images/schema.png>)`.
Spaces, Cyrillic characters, and special path characters are encoded automatically.

Source files are copied without re-encoding. Duplicate names receive `-2`, `-3`,
and subsequent suffixes; an attachment already selected from `images/` is reused.
Insertion is undone in a single step; the saved image remains in its directory.
Insertion commands are unavailable in preview-only mode.
Escaped characters and formatting in alt text do not produce extra preview
copies; deliberately repeated images remain intact.

Copying, clipboard insertion, undo, relative preview links, and preservation of
imported image pixels in all five export formats were verified
(`mdgui_image_insert_tests`).

## Saving and external changes

When using Save As in another directory, choose to recalculate relative links
to existing resources or copy attachments beside the new document.
Images go into `images/`, other attachments into `attachments/`; occupied names
receive suffixes. Linked Markdown and HTML are not copied recursively.
An error or cancellation leaves editor text unchanged; link changes preserve
undo history.

External changes or deletion appear in a banner above the document.
Compare the two versions, reload from disk, or save your own version.
Before reloading, unsaved text is retained in drafts; a deleted file is not
recreated automatically. See [document saving](docs/DOCUMENT_SAVING.md)
for details and limitations.

Verified on Debian 13 / Qt 6.8.2: 13 selected CTest suites,
245 passed, 0 failed, 0 skipped, plus 15 formula parsing checks.
On local Qt 6.11.2, 72 saving and external change checks passed;
dialogs were checked offscreen, including 150% scaling.
AppImage and Windows were not rebuilt for this change.

## Outline and scrolling

View → Outline opens a heading panel beside the document tree.
It supports `#`–`######`, Setext headings, and duplicate section titles.
Selecting an item moves both editor and preview to that heading; the current
section is marked as the cursor moves or the document scrolls.

View → Linked Scrolling (`Ctrl+Alt+S`) enables synchronization in both directions
with either pane order. It is off by default; the setting is saved.
Positions within sections are approximate, especially with large tables and
diagrams. Scrolling preserves the cursor, selection, and undo history without
triggering another render. See [document navigation](docs/DOCUMENT_NAVIGATION.md).

Verified on Debian 13 / Qt 6.8.2: 15 selected CTest suites,
287 passed, 0 failed, 0 skipped, including navigation at 150% scaling;
separately, 13 background preview and icon checks. On local Qt 6.11.2,
35 navigation checks passed. GUI checks ran offscreen;
AppImage and Windows were not rebuilt for this change.

## Project management

The Project menu and tree context menu create Markdown files and directories,
rename them (`F2`), and move them within the open project.
Manually reordering siblings only changes their displayed order; the move
command changes their disk path. Newly created empty directories remain in the layout.

Before a move, affected relative links are shown; cancellation is the default.
The separate Fix Project Links… command previews replacements based on the
specified old/new path and applies them to closed documents, with version
checks and a recovery journal. Unsaved open buffers and undo history survive
path changes. See [project operations](docs/PROJECT_OPERATIONS.md).

Verified on Debian 13 / Qt 6.8.2: 17 selected CTest suites,
312 passed, 0 failed, 0 skipped, plus 13 background preview/icon checks.
On local Qt 6.11.2, 22 operation checks passed. The GUI was checked offscreen,
including 150% scaling; AppImage and Windows were not rebuilt for this change.

## Checking attachments and enlarging images

The Project menu offers checks for the current document and the entire project.
Results list missing/inaccessible resources, their document, and line number;
select a result to navigate to the link. Unsaved text is included.
Checks run in the background with cancellation. Exceeding a limit or encountering
a read error explicitly marks the report as incomplete.

Double-click an image to open a window with zoom, fit, and scrolling controls.
For a linked image, use Enlarge Image… in the context menu.
Checks and viewing do not automatically repair or delete anything.
See [attachments and images](docs/ATTACHMENTS.md).

Verified on Debian 13 / Qt 6.8.2: 19 selected CTest suites,
334 passed, 0 failed, 0 skipped; separately, 54 preview/Mermaid and image insertion
checks. On local Qt 6.11.2, 16 new checks passed.
The GUI was checked offscreen, including 150% scaling;
AppImage and Windows were not rebuilt for this change.

## Bulk link repair

Project → Fix Project Links… prepares replacements from an old and new path,
shows each change, and applies them to closed documents after confirmation.
Before writing, all read Markdown file versions are checked; a failure triggers
rollback. Original versions are stored in the user's journal; after a crash,
Recover Project Edit… is available. Unsaved buffers are not saved automatically.
See [background link checks and repair](docs/LINK_REWRITE.md).

Verified on Debian 13 / Qt 6.8.2: 21 selected CTest suites,
350 passed, 0 failed, 0 skipped; separately, 54 preview/Mermaid and image insertion
checks. On local Qt 6.11.2, 29 project task and attachment checks passed.
The GUI was checked offscreen, including 150% scaling.
AppImage and Windows were not rebuilt for this change.

## Search and replace

`Ctrl+H` opens replacement in the Markdown source: one match or all matches,
with case-sensitive and whole-word options. Replace All is undone in one step;
there is no automatic save. Search is literal, without regular expressions.
`Ctrl+F` continues to search in the current document pane.

`Ctrl+Shift+F` searches Markdown in the open project in a separate window.
It runs in the background, supports cancellation, and includes unsaved buffers
of open files. Results show the file, line, and snippet; navigation checks the
source version before selecting the match. See [search and replace](docs/SEARCH.md)
for details and limitations.

Verified on Debian 13 / Qt 6.8.2: 23 selected CTest suites,
381 passed, 0 failed, 0 skipped; separately, 54 preview/Mermaid and image insertion
checks. On local Qt 6.11.2, 27 search and replace checks passed.
The GUI was checked offscreen at 100% and 150% scaling.
AppImage and Windows were not rebuilt for this change.

## Project-wide text replacement

Project → Replace Text in Project… prepares a before/after list in the background
from source Markdown files. After confirmation, the set of documents and all
versions are checked again; writes are atomic for each file, with rollback on
error or cancellation. Close any affected open document and repeat the preview;
its buffer is not saved automatically. An empty replacement removes matches.

Recover Project Edit… handles unfinished text replacements and link edits
through a shared, compatible journal. See [project-wide replacement](docs/PROJECT_REPLACE.md)
for details, limits, and preservation rules.

Verified on Debian 13 / Qt 6.8.2: 25 selected CTest suites,
410 passed, 0 failed, 0 skipped; separately, 54 preview/Mermaid and image insertion
checks. On local Qt 6.11.2, 38 project replacement and existing link journal checks
passed. Replacement window snapshots were checked offscreen at 100% and 150%
scaling. AppImage and Windows were not rebuilt.

## Dependencies

### Build requirements

| Component | Requirement |
| --- | --- |
| Compiler | C++20 support |
| CMake | 3.22 or newer |
| Qt | 6.4 or newer: Core, Gui, Widgets, Svg, Xml, PrintSupport |
| Qt Test | Building and running tests |
| libzip | 1.6 or newer |
| pkg-config | Finding libzip on Linux |

On Debian/Ubuntu, install the dependencies with:

```sh
sudo apt install build-essential cmake pkg-config libzip-dev \
    qt6-base-dev qt6-svg-dev
```

Availability of the required Qt version depends on the distribution release.
MicroTeX and tinyxml2 are included in the sources at pinned revisions;
no additional system packages are needed for them. Math fonts are embedded
in the application resources. See [MicroTeX integration](docs/MICROTEX.md).
Wayland may require `qt6-wayland`; standard dialog translations are provided
by `qt6-translations-l10n`.

### Optional features

| Tool | Purpose |
| --- | --- |
| `mmdr` / mermaid-rs-renderer | Mermaid preview and export |
| Pandoc | Export to all supported formats |
| XeLaTeX or Typst | PDF generation through Pandoc |
| Installed fonts | Text display and export |

Editing and ordinary preview do not require Pandoc or TeX.
XeLaTeX provides more complete support for advanced PDF layout settings.

Pandoc and the PDF engine must be in `PATH`. The Mermaid renderer is searched
for beside the application, in the installation directory, and in `PATH`;
set `MDGUI_MERMAID_RENDERER` to provide an explicit path.
Verified external tool versions are Pandoc 3.11 and `mmdr` 0.3.1.

## Building on Linux

Run all commands below from the repository root, the `mdgui/` directory.
Build outputs are stored beside the source directory.

On the current Intel Atom host, always build and run tests with exactly one job.

```sh
cmake -S . -B ../mdgui-build \
    -DCMAKE_BUILD_TYPE=Release \
    -DBUILD_TESTING=ON

cmake --build ../mdgui-build --parallel 1
ctest --test-dir ../mdgui-build --parallel 1 --output-on-failure
../mdgui-build/mdgui
```

Debug presets are available, already limited to one job:

```sh
cmake --preset atom-debug
cmake --build --preset atom-debug
ctest --preset atom-debug
```

GUI tests use the offscreen platform. Normal application use requires
a graphical session. Pass a file or workspace directory at startup:

```sh
../mdgui-build/mdgui /path/to/document.md
../mdgui-build/mdgui /path/to/notes
```

### Installing into a separate directory

```sh
cmake --install ../mdgui-build --prefix "$PWD/../mdgui-install"
../mdgui-install/bin/mdgui
```

To include `mmdr` in the installation and package, set this additional CMake
option before building:

```sh
cmake -S . -B ../mdgui-build \
    -DMDGUI_MERMAID_EXECUTABLE=/absolute/path/to/mmdr
```

### Debian package

The `dpkg-dev` package is also required.

```sh
cmake --build ../mdgui-build --target package --parallel 1
```

The `.deb` file appears in `../mdgui-build/`. It uses system Qt and libzip
libraries; compatibility depends on the build system.
Install Pandoc and the PDF engine separately.

### AppImage x86_64

After configuring a Release build, run:

```sh
tools/build-appimage.sh
```

The script builds the application with one job, includes `mmdr`, bundles Qt
dependencies, and creates the image in `../mdgui-appimage/`.
Missing packaging tools are downloaded automatically with SHA-256 verification.

Additional requirements are `curl`, Python 3, `sha256sum`, and `qmake6`.
Use a new output directory for another build:

```sh
MDGUI_APPIMAGE_OUTPUT_DIR="$PWD/../mdgui-appimage-new" \
    tools/build-appimage.sh
```

Pandoc and the PDF engine are not bundled. Compatibility with older
distributions must be checked on the target system.
The verified build from 2026-11-08 used Debian 12 with Qt 6.4.2:
maximum required symbol versions were `GLIBC_2.35` and `GLIBCXX_3.4.30`.
Launch checks passed on Debian 12 and a newer host with glibc 2.43.
See [AppImage build instructions](docs/APPIMAGE_BUILD.md).

## Building for Windows x64

The current Qt 6.9.3 bundle targets **Windows 10 version 1809
(build 17763) or newer, or Windows 11**. Windows 10 build 10240 is not supported.
The project remains on Qt 6.

The prepared workflow cross-compiles from Linux using:

- Windows Qt 6.9.3 MinGW in `/opt/qt/6.9.3/mingw_64`.
- The `x86_64-w64-mingw32-g++-posix` cross-compiler and `windres`.
- Linux Qt tools of the same version in `../mdgui-build-win64/host-qt/`.
- Windows zlib and libzip libraries in `../mdgui-build-win64/deps/`.

Prepare dependencies as described in the [Windows guide](docs/WINDOWS_BUILD.md),
then run:

```sh
cmake -S . -B ../mdgui-build-win64/app \
    -DCMAKE_TOOLCHAIN_FILE="$PWD/cmake/toolchains/mingw64.cmake" \
    -DMDGUI_WINDOWS_QT_ROOT=/opt/qt/6.9.3/mingw_64 \
    -DMDGUI_WINDOWS_DEPS_ROOT="$PWD/../mdgui-build-win64/deps" \
    -DCMAKE_PREFIX_PATH="/opt/qt/6.9.3/mingw_64;$PWD/../mdgui-build-win64/deps" \
    -DQT_HOST_PATH="$PWD/../mdgui-build-win64/host-qt" \
    -DZLIB_LIBRARY="$PWD/../mdgui-build-win64/deps/lib/libzs.a" \
    -DZLIB_INCLUDE_DIR="$PWD/../mdgui-build-win64/deps/include" \
    -DCMAKE_BUILD_TYPE=Release \
    -DBUILD_TESTING=OFF

env LD_LIBRARY_PATH="$PWD/../mdgui-build-win64/host-qt/lib" \
    cmake --build ../mdgui-build-win64/app --parallel 1
```

### Portable bundle and installer

Prepare a portable directory with Qt DLLs, plugins, and `mmdr.exe`:

```sh
cmake -DBINARY="$PWD/../mdgui-build-win64/app/mdgui.exe" \
    -DQT_ROOT=/opt/qt/6.9.3/mingw_64 \
    -DOUTPUT_DIR="$PWD/../mdgui-build-win64/portable-new" \
    -DLICENSE_DIR="$PWD/../mdgui-build-win64/licenses" \
    -DMMDR_BINARY="$PWD/../mdgui-build-win64/mmdr.exe" \
    -P cmake/BundleWindows.cmake
```

The EXE installer requires Python 3.9+ and NSIS 3 with `makensis` available:

```sh
python3 tools/build-windows-installer.py \
    --bundle ../mdgui-build-win64/portable-new \
    --output ../mdgui-build-win64/MDGUI-Setup.exe
```

Use new output paths: the scripts preserve existing results.
The installer works for the current user, creates shortcuts, and supports
uninstalling the application.

The bundled `mmdr.exe` requires Microsoft Visual C++ Redistributable x64.
The installer offers the official download if the runtime is missing.
Install Pandoc and the PDF engine separately.

The Windows distribution has been checked for successful building, DLL imports,
and archive contents. Running the application on target Windows systems still
requires separate verification.

## Diagnosing interrupted checks

Linux has a separate [build and test observer](docs/RUN_DIAGNOSTICS.md):
process/signal information, optional strace, and executable inspection.
On office, 13 tool checks and three CTest cases passed in both modes.
The cause of historical SIGTERM events remains open; no unexpected signal was
reproduced in the new run. This tool is not an application dependency.

## Documentation

- [Development plan](DEVELOPMENT_PLAN.md)
- [Contributor guidelines](AGENTS.md)
- [Configuring pushes to GitFlic and GitHub](docs/GIT_MIRROR.md)
- [Windows build](docs/WINDOWS_BUILD.md)
- [AppImage build](docs/APPIMAGE_BUILD.md)
- [Math formulas and syntax limitations](docs/MATH.md)
- [MicroTeX integration and resources](docs/MICROTEX.md)
- [Preview pipeline](docs/PREVIEW_PIPELINE.md)
- [Document search and replace](docs/SEARCH.md)
- [Project-wide text replacement](docs/PROJECT_REPLACE.md)
- [Document tabs and sessions](docs/DOCUMENT_TABS.md)
- [Pre-release checks](docs/RELEASE_CHECKLIST.md)
- [Versioning and release preparation](docs/RELEASING.md)

The source identifier is available through `mdgui --build-id` (including without
a graphical session), in About, and in the installed `BUILD-ID.txt`.
See [build identification and packaging rules](docs/RELEASING.md#идентификатор-исходников-сборки).

Help → Dependency Diagnostics… shows the paths selected by the application
for Pandoc, the PDF engine, and Mermaid, alternative XeLaTeX/Typst executables,
and their `--version` responses. Checks run in the background; the report can be
copied. Finding an executable and getting a successful version response does not
yet prove that export works or that templates are compatible.
Choose Programs… lets you select Pandoc, xelatex/typst, and mmdr.
An empty field restores automatic detection. Saved paths are used for export,
Mermaid preview, and printing; an explicit Mermaid path takes priority over
the environment variable. Changes are rejected during export or printing.
For PDF, select an executable named xelatex or typst (with .exe on Windows).
Additional Pandoc diagnostics query input/output formats and help, then prepare
LaTeX from a built-in sample with an image. They report possible template
conflicts with `\pandocbounded` without compiling PDF.
The full template is not copied into the report: it contains the check result
and SHA-256 of the prepared LaTeX. Nonstandard macro definitions need manual
review; absence of a conflict does not establish compatibility of the entire document.

Mermaid is additionally checked using a built-in diagram with Cyrillic text:
the SVG and its nonempty Qt rendering are validated. The full SVG is not copied
into the report; its SHA-256 is included. This does not confirm that all labels
are complete, all diagram types are correct, or external readers display them properly.

The selected PDF engine also compiles a short built-in A4 document with text
and a simple formula, using XeLaTeX with `fontspec` or Typst.
This probe has up to 15 seconds; its source and PDF are created in a separate
temporary directory, deleted after the check. User Markdown and layout settings
are not used. Checks cover the exit code, a regular output file of up to 2 MiB,
the PDF header, and the final EOF marker. The report includes the result,
engine log, file size, and SHA-256. This is a basic PDF creation check rather
than full format parsing or confirmation of Pandoc/template/font compatibility.
Closing the dialog or choosing programs again stops the current probe.

A separate “Pandoc → PDF” probe runs the application's normal export path with
the selected programs. The built-in Markdown includes Cyrillic text, a table,
code, a formula, and a PNG; it uses the standard A4 profile with DejaVu Serif /
DejaVu Sans Mono. The check accounts for Pandoc's inherited environment,
including the user's `XDG_DATA_HOME` and any standard template found there.
Custom export options and saved user profiles are not applied to this probe.
The limit is 15 seconds plus converter shutdown; timeout/closing uses the normal
export process-tree termination. The PDF is limited to 2 MiB, and the exporter
message in the report to 128 KiB with a truncation marker. Errors include
converter diagnostics; success shows the file size and SHA-256.
Success with the built-in sample does not confirm readability of every document
element or compatibility with other templates, fonts, and profiles.

Typst export runs in a private temporary directory beside the output;
source images are read through `--resource-path`. To work around resource path
issues in Pandoc 3.11, the executable name `typst` is passed, and the directory
of the selected executable is prepended to PATH only for the converter process.
This preserves the program selection and allows export from a read-only source directory.
