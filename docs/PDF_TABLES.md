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

The filter accepts at most 16 KiB per cell Code node and 16,384 generated break
markers per document. Exceeding a limit fails the export without publishing over
an existing result. The source Markdown, page size and font size are not changed.
The filter is not used by Typst, HTML, ODT, EPUB or FB2.

This is a targeted fix for ordinary GFM text tables, not a general table-layout
engine. Extremely narrow pages, many columns, oversized cell images, long
unbreakable non-ASCII strings and more complex nested tables still require
separate cases. PDF extraction/copying may include whitespace at visual line
breaks; the original Markdown remains authoritative.

## Verification

`mdgui_table_tests` compares the complete pre/post-filter AST after undoing only
width assignment and Code splitting. It covers quoted tables, explicit widths,
Unicode, literal TeX-like code, formatting and links. Real PDF checks cover A4 and
A5/12 pt with the paragraph profile, cell text and word coordinates within page
margins (allowing up to 4 pt for microtype's optical punctuation protrusion).
Additional cases verify format scoping and atomic failure at the limit.
Use `MDGUI_TABLE_ARTIFACTS` with a new existing directory to retain the test PDFs.
The full current lecture must also be exported and its four tables inspected;
these minimal regressions do not establish readiness of all `FOR_TESTS` documents.
