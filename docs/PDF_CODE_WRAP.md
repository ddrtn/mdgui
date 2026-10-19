# Code wrapping in PDF/XeLaTeX

FT-JAVA-10 reproduced a command extending 3.76 pt beyond the right text margin
on portrait A4 with 25 mm margins. Ordinary paragraph settings do not affect
Pandoc's verbatim code environments.

The embedded `latex_code.lua` filter adds a trusted header only when the source
AST contains a `CodeBlock`. It requires **fvextra 1.5 or newer** (2022-11-30),
including its `breaknonspaceingroup` support. No additional dependency is needed
for a document containing only prose and inline code. The package is part of
TeX distributions, not bundled with MDGUI; a missing or older version fails the
export without replacing an existing result.

## Rendering and safety

`Highlighting` and plain `verbatim` use `breaklines`, `breakanywhere` and
`breaknonspaceingroup`. This permits breaks inside long syntax-colored tokens
at the current container width, including lists and quotes. Font family and
size, colors, source indentation and Pandoc's token macros are retained.
Spaces use the actual monospaced width; indented lines can therefore start
farther right than with fancyvrb's previous narrower control spaces.
The local `formatcom` hook sets `\spaceskip=\fontdimen2\font` without stretch or
shrink and clears `\xspaceskip`. Thus TeX cannot compress source indentation to
fit another character on a line. These assignments stay inside the verbatim
environment; ordinary prose is unchanged.
Continuation lines have a fixed 1 em indent, without repeating the source
indentation. All continuation symbols are disabled: no arrows, floor signs or
hyphens are inserted into the copied code.

The filter changes only `header-includes`, preserving existing headers and the
complete code AST. Source text is never interpolated into raw TeX. Pandoc still
handles escaping, unknown languages and literal environment-closing delimiters;
plain `verbatim` explicitly disables command characters. The configuration
follows the [fvextra documentation](https://mirrors.ctan.org/macros/latex/contrib/fvextra/fvextra.pdf).

HTML, ODT, EPUB, FB2 and Typst do not receive this filter. Diagram replacement
and the separate paragraph/table filters keep their existing responsibilities.

## Verification and limits

`mdgui_code_wrap_tests` compares complete ASTs and existing metadata, format
scoping and a negative control without the fix. Real PDFs cover A4/A5, base sizes
10/11/12 pt, DejaVu Sans Mono/Liberation Mono, Cyrillic, a combining accent,
nested blocks, unknown/unclassified languages and literal TeX commands. Tests check full code
text, page fields, unchanged glyph metrics, syntax colors and a long block
spanning multiple pages. Pandoc's existing monofont `Scale=MatchLowercase` is
unchanged; code size is compared with the same unmodified template, not assumed
equal to the base text size. An intentionally old package verifies failure
without overwriting the destination. Set `MDGUI_CODE_ARTIFACTS` to a fresh existing
directory to retain before/after PDFs.

PDF extraction may introduce whitespace at visual wraps; the Markdown remains
the authoritative source for exact whitespace and physical lines. Text checks
allow Unicode NFC canonical equivalence for combining accents; copying from a
PDF is not a byte-exact source transport. Original code points remain in the
Markdown. A tested combining accent does not establish support for every
emoji/grapheme cluster.
fvextra can split a block between source lines, but all visual fragments of a
single source line must fit on one page. Extremely long individual lines need
another rendering strategy; a multi-page block test does not cover that case.
Extreme indentation, containers narrower than one glyph and arbitrary TeX
templates require separate cases; no font-size reduction is used as a fallback.
