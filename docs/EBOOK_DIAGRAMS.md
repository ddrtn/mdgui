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
