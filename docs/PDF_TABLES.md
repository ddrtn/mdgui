# Tables in PDF/XeLaTeX

Pandoc's GFM reader leaves pipe-table column widths unspecified. The LaTeX writer
then uses natural-width `l`/`c`/`r` columns: a successful conversion can still place
cells outside the physical page. This caused FT-JAVA-07 in the current Java
lecture, including a clipped third column on portrait A4.

The embedded `latex_tables.lua` filter runs only for PDF with XeLaTeX. For tables
with entirely default widths it assigns equal fractional widths, preserving
alignment. Pandoc's normal paragraph columns then wrap against the current
`\linewidth`, including table padding. A table with any explicit positive width
is left unchanged. See the [Pandoc Lua table API](https://pandoc.org/lua-filters.html#table).

Within these tables, cell Code nodes receive discretionary `\penalty100\relax{}` markers
between adjacent printable ASCII characters. This allows long identifiers to wrap
without visible hyphens, preferring ordinary word boundaries when possible.
Each source fragment remains a Code node escaped by
Pandoc; no user text is inserted into raw TeX. Unicode sequences remain intact.
The caption and code outside cells are not transformed; headings, cell contents,
emphasis, links, row order and alignment retain their normal writer behaviour.

## Long text and Cyrillic headers

FT-NORM-TABLE-01 exposed another case: even a fixed-width column lets a long,
unbreakable Cyrillic identifier overlap the following column. Ordinary cell
Str nodes now have an original branch and a breakable branch. A fixed TeX macro
measures the original in the actual cell width and current font, including
bold/italic. If it fits, Pandoc's original output is used, retaining normal
kerning, ligatures and hyphenation. Otherwise the alternative provides invisible
break opportunities, without printing a hyphen or changing the font/page size.
Lowercase-to-uppercase transitions in basic Latin/Russian have lower penalties
than other internal positions, favouring the parts of a compound identifier.

New boundaries are limited to adjacent Latin letters, ASCII digits and Cyrillic
bases U+0400–0481/U+048A–052F. Combining marks are excluded. UTF-8 is decoded
before splitting; combining/emoji/ZWJ/RI/conjunct sequences are kept together.
This is a conservative set of break opportunities, not a Unicode line-break engine.
Both alternatives still contain ordinary Str nodes escaped by Pandoc; source
characters are never interpolated into raw TeX. The helper header is inserted once.

The cell walk excludes image alternatives, notes and nested tables. Captions,
link destinations, math and text outside tables remain untouched. It uses
[Pandoc's top-down traversal](https://pandoc.org/lua-filters.html#topdown-traversal),
available since Pandoc 2.17. Explicit positive widths remain author-controlled.

The filter accepts at most 16 KiB per cell Code/Str node and 16,384 generated break
markers per document. Exceeding a limit fails the export without publishing over
an existing result. The source Markdown, page size and font size are not changed.
The filter is not used by Typst, HTML, ODT, EPUB or FB2.

This is a targeted fix for ordinary GFM text tables, not a general table-layout
engine. Extremely narrow pages, many columns, oversized ordinary cell images, long
unbreakable sequences outside the supported bases and more complex nested tables require
separate cases. PDF extraction/copying may include whitespace at visual line
breaks; the original Markdown remains authoritative.

## Generated formulas in cells

FT-PDF-MATH-CELL-01 exposed a separate overflow: generated formula images had
explicit physical dimensions, so Pandoc could place a 408-point formula in a
143-point cell. Both PNG and vector PDF could overlap the next column; the PNG
also extended beyond portrait A4.

The shared `math_images.lua` filter now measures each generated formula in the
actual TeX `\linewidth`. A fixed helper keeps a fitting formula at its original
size and proportionally reduces a wider one to the available width. Its baseline
correction is inside the measured box, so depth and height scale together.
The original image remains an Image node escaped by Pandoc; user TeX is never
executed. The helper is inserted once in the preamble and affects only LaTeX
output and generated formulas. Existing display centering and header includes
are preserved; ordinary cell images use their previous rules.

If fitting requires reducing the prepared formula by more than half, conversion
fails with an actionable message instead of producing a tiny formula. The old
PDF is preserved. Use a wider column, landscape paper or move the expression
outside the table. The limit is relative to the prepared image; earlier renderer
width fitting can already have reduced it. This is not a guarantee of minimum
font size or of readability for every printed expression.

`pdf-math-cells.md` covers a moderate expression, a Cyrillic subscript and a short
formula. `pdf-math-cells-wide.md` contains the long stress expression: it fits
landscape A4 within the limit and is rejected in portrait A4. Tests inspect
actual raster placement and vector glyph coordinates against their own column,
keep neighbouring text, compare short-formula dimensions inside/outside the
table and check unchanged Markdown. No full-table rasterization is used.

## Verification

`mdgui_table_tests` compares the complete pre/post-filter AST after undoing only
width assignment, Code splitting and the fixed word helper. Both word branches
must reproduce the original text. It covers quoted tables, explicit widths,
Unicode, literal TeX-like code, formatting and links. Real PDF checks cover A4 and
A5/12 pt with the paragraph profile, cell text and word coordinates within page
margins (allowing up to 4 pt for microtype's optical punctuation protrusion).
Additional cases verify format scoping and atomic failure at the limit.
Nine-column A4 regressions reconstruct every header and check each word against
its own column, with/without paragraph styling. Breaks are checked independently
with Qt's grapheme boundary finder, including combining Cyrillic/Latin, emoji,
flags, Hangul and mixed scripts. The independent fixture is `pdf-table-headers.md`.
Use `MDGUI_TABLE_ARTIFACTS` with a new existing directory to retain the test PDFs.
Minimal regressions do not establish readiness of all `FOR_TESTS` documents
or of every export format. Full-document acceptance is recorded separately below.

For a test binary built on another host, override compiled test paths with
`MDGUI_TABLE_FIXTURES`, `MDGUI_TABLE_FILTER_PATH`, `MDGUI_TABLE_INSPECTOR_PATH`
and `MDGUI_TABLE_CONVERTER`; these variables affect the test executable only.

## Verified on 2026-11-24

The focused table suite passed all 19 checks locally (Qt 6.11.2, Pandoc 3.11,
XeLaTeX). Seven format-scoping checks and seven launch checks passed on the
build host (Qt 6.8.2); nothing failed or skipped. Only the required Linux targets
were built, with one job. Previous broad-suite results belong to earlier changes.

The complete `FOR_TESTS/4/05-функциональные-зависимости-и-нормализация.md`
was exported through the current ExportService with mmdr: 23 portrait A4 pages
with defaults, 29 with paragraph styling (8 mm first-line indent, 1.5 line spacing).
Both exports succeeded without warnings. Pages 1–2/14 and 17–18 respectively
were visually inspected, including table continuations. All 18 headers across
the two versions of the problematic nine-column table were reconstructed from
PDF text and checked against their own column bounds; none overflowed.
The original file retained SHA-256
`1b4e7b6b1f5d593ee17695a0d66b3de11c8786f0f0eedc7b4d8580a5f14cbf0d`.

PDFs, bounding boxes, the column audit and screenshots are external artifacts
under `../mdgui-build/next06-tables/results/`, not versioned fixtures.
No full-corpus run, ODT/EPUB reader acceptance, Windows or AppImage rebuild was
performed for this change; the remaining NEXT-06 tasks remain open.

## Formula-cell verification on 2026-11-28

The original stress fixture failed all four PNG/vector portrait/landscape cases.
After the fix, the PDF math suite passed 28 Qt checks with no failures or skips:
six successful cell-layout variants, two expected narrow-area rejections and
the existing rendering, routing, cancellation, conflict and PDF regressions.
The moderate fixture succeeds in both orientations. The stress fixture succeeds
in landscape and preserves the old target on rejection in portrait.

`MathTests::realExports` also passed for PDF, HTML, ODT, EPUB and FB2 with
`math-contexts.md`: 19 formulas in headings, quotes, lists, emphasis and ordinary
paragraphs. This checks the shared filter outside tables and compares decoded
PNG pixels with the renderer. Four additional MathML/legacy HTML/EPUB variants
passed. The source Markdown was preserved.

Four targeted CTest suites passed on Qt 6.8.2; real conversions without Pandoc
were skipped there and performed locally with Qt 6.11.2, Pandoc 3.11, XeLaTeX,
MuPDF 1.28.2 and Poppler. No full-repository pass is claimed. Before/after
screenshots were reviewed. Builds and tests used one job; no releases or
FOR_TESTS documents were processed.

Artifacts are under `../mdgui-build/next06-pdf-cells/`: `before/` and `before.log`
show the original 15-term stress expression. `fixed/` is the intermediate result
before the half-size limit; it is not the final acceptance. Final PDFs, vector
glyph coordinates and image placement are in `after/`, with results in
`full.log`, `contexts.log`, `mathml.log` and `server/ctest.log`.
For a focused repeat, run `mdgui_pdf_math_tests realCells tooNarrow`.
Set `MDGUI_PDF_MATH_ARTIFACTS` to retain its output. The context regression uses
`MDGUI_MATH_SAMPLE=.../math-contexts.md` with `mdgui_math_tests realExports:pdf`
(or the other format data rows). Reader compatibility and minimum print-size
acceptance remain separate tasks.
