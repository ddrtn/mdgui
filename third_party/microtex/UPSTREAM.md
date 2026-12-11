# MicroTeX snapshot

- Upstream: https://github.com/NanoMichael/MicroTeX
- Revision: `0e3707f6dafebb121d98b53c64364d16fefe481d`
- Imported: 2026-11-07, `src/` (without sample applications) and `res/`.
- Code license: MIT (`LICENSE`). Font/resource licenses are retained under
  `res/fonts/licences/`, `res/cyrillic/LICENSE`, and `res/greek/LICENSE`.

MDGUI builds only the Qt backend, using the adjacent CMake wrapper. No upstream
demo, GTK/GDI backend, network fetch, or system-wide installation is required.
The snapshot and tinyxml2 are checked in so builds work offline.

Local integration patches:

- `utils/render_limits.cpp`: define the per-thread budgets/cancellation state in
  one translation unit to avoid duplicate TLS initialization thunks on MinGW 14.
- `microtex.qrc`, `res/parser/resource_xml.h`, XML parser call sites, and
  `latex.cpp`: load fonts and metadata from a fixed Qt resource prefix, without
  searching the current directory or environment-defined resource locations.
- `platform/qt/graphic_qt.cpp`: use fractional em coordinates independently of
  device DPI, and report missing fonts instead of silently substituting a font.
- `utils/render_limits.h`, `utils/utils.h`, `core/parser.cpp`: cooperative
  cancellation, allocation/work/expanded-input budgets, recursive-call limits,
  and rejection of missing mandatory arguments/repeated scripts. Rendering uses
  strict parsing in nested formulas too, so errors cannot populate partial caches.
- `render.h`: expose floating-point extents for validation before conversion to
  integers. `render.cpp`: release the layout environment if layout throws.
- `atom/atom_basic.cpp`: reserve the normal trailing script space for a lone
  subscript, matching superscripts and paired scripts.
- `atom/atom_char.cpp`: copy registered symbol prototypes for each use so group
  parsing and script limits cannot change the layout of subsequent formulas.
- `res/parser/font_parser.{h,cpp}`: parse XML real numbers with the classic C++
  locale and full-input validation instead of locale-sensitive tinyxml2/sscanf.
  Decimal-comma locales must not truncate glyph advances and kerning to zero.

MDGUI serializes all engine access and rejects document commands that redefine
global state or load external resources. The source remains TeX math, not a
general LaTeX document or an executable script.
