# Mermaid in reflowable books

EPUB and FB2 are not paginated against `PageOptions`. They use a virtual reading
area of 640×960 CSS pixels: at most 640×880 pixels for an image and an 80-pixel
caption reserve. This is a crop-planning reference, not an actual reader viewport
or physical page size. Explicit diagram millimetre caps are rejected for books.

Automatic export keeps the complete overview and adds overlapping fragments if
its smallest explicit label would be below 16 CSS pixels. The shared measured
SVG planner targets 16.4 pixels (12.3 points at 96 CSS pixels/inch). Every label
must be whole in at least one fragment. Coordinates, connections and LR/TB are
unchanged. Unsupported text profiles, more than 16 fragments, pixel limits and
cancellation retain the existing atomic failure behaviour. PNG quality is still
150 or 300 DPI; increasing DPI changes sampling, not the reference label size.

The job manifest includes exact image URLs, captions and reference pixel widths.
The fixed Lua filter validates it, including for figures inside lists/quotes.
It rejects missing/duplicate images, changed captions and invalid screen widths.
No user Lua or raw TeX is enabled.

For EPUB, generated figures receive a scoped `mdgui-diagram` group and reference
image width. Embedded header CSS preserves aspect ratio, limits width to the
available space and requests keeping image/caption together. Pandoc's default
ebook stylesheet remains unchanged: adding `--css` instead would replace it.
Ordinary images, code, tables and document fonts are not restyled by this feature.
See [Pandoc options](https://pandoc.org/MANUAL.html#options-affecting-specific-writers)
and [Lua filters](https://pandoc.org/lua-filters.html).

FB2 receives embedded PNGs and ordinary emphasis paragraphs for captions. It does
not receive CSS, fixed image widths or a keep-with-caption guarantee. Export
warnings in both formats explain reader-dependent scaling and recommend opening
images with magnification when necessary. A smaller viewport or reader settings
can reduce labels below the planning target; a successful conversion does not
prove readability in every reader. EPUB reading systems may override styling:
see [W3C reading-system requirements](https://www.w3.org/TR/epub-rs-33/).

Portable tests inspect EPUB XHTML/resources/default CSS and FB2 XML/base64,
compare embedded PNGs to preparation outputs, and cover both DPI profiles,
fragment disabling, invalid paper settings, unsupported crops and cancellation.
Real reader/device interoperability remains a separate manual acceptance check.

## Ordinary EPUB paragraphs

The optional paragraph profile uses a separate, fixed Lua filter before figure
grouping. It wraps only original top-level paragraphs in `mdgui-paragraph` divs.
Lists, quotes, tables, code and paragraphs containing images (including linked
images) are excluded. Exact generated image/caption pairs are recognised using
the three-column screen manifest; unrelated emphasis text is not a caption.

An additional header style targets `div.mdgui-paragraph > p`, including wrappers
moved into chapter sections/files by the EPUB writer. It contains only validated
alignment and numeric indent/margins/line-height. It augments the existing figure
CSS without replacing Pandoc's ebook stylesheet or modifying resource bytes.
Millimetres and points are CSS lengths, not physical device measurements.
No paper profile, `@page`, `!important`, fixed layout or user code is added.
Disabled profiles retain the original styling; FB2 does not accept this profile.

The GUI preserves settings when switching formats, disables paper controls for
EPUB and does not check indentation against the stored print page. Exports with
an enabled profile explicitly warn that readers may override paragraph styling.
CSS/content checks do not establish visual interoperability with actual readers.

## Reader acceptance on 2026-11-24

Actual EPUB rendering was checked with MuPDF 1.28.2 at 480×720 and 270×480
points, including reader style overrides. Paragraph size/indent/emphasis applied,
but the reader substituted Charis SIL for the unembedded DejaVu family. Tall
images and their captions still split across pages; the smaller viewport exposed
additional failures. Acceptance remains open. See the commands, exact findings
and scope in [reader acceptance](READER_ACCEPTANCE.md). This was renderer testing,
not an interactive GUI/device check; FB2 was not checked in a reader.

## Viewport fitting in capable EPUB readers

Generated figures use a feature-queried stylesheet: `object-fit: contain` and
`max-height: max(4em, calc(100vh - 12em))` leave room for wrapped captions while
preserving the painted image's proportions. Compact paragraph/caption margins
are confined to the same `@supports` block. Readers without these features retain
the former stylesheet and its scaling warning. The lower bound prevents a zero
image height with unusually large reader fonts. Resource bytes, reference widths,
reading order, ordinary blocks and Pandoc's stylesheet remain unchanged.

Calibre 9.19.0 was checked in paged mode at 640×960 and 360×640, including a
20pt reader override: nine GUI audits and native image enlargement passed.
Small previews may still require magnification; this does not guarantee 16px
labels on every viewport. MuPDF retains its known limitation and unchanged word
geometry. Commands and exact scope: [reader acceptance](READER_ACCEPTANCE.md).

## Native FB2 reader check on 2026-11-25

The optional generator accepts `--fb2-only`; the reader audit accepts FB2 XML
directly. MuPDF's own FB2 handler was checked at two page sizes, with document
styles disabled and with a 20pt reader override. All 14 text markers and 11 PNGs
survived; the PNGs are byte-identical to the control EPUB. Three tall images split
across pages in every case. At the smaller size captions also split, and the
large-font override clipped two words. All affected reports remain failures.

The audit now rejects raster placements taller than the page, accounting for
rounded PPI. A caption beside the last image fragment cannot conceal that error.
Repeated PDF image objects are reported separately: legitimate image reuse alone
is not rejected. A repeat of the EPUB audit also detected two split tall PNGs;
its production output was not changed. MuPDF 1.28.2 does not implement the keep
rules needed here; the versioned source references and exact measurements are
in the acceptance notes. Other FB2 readers, image zoom and devices remain open.
