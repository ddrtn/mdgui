# Code wrapping in PDF/XeLaTeX

FT-JAVA-10 reproduced a command extending 3.76 pt beyond the right text margin
on portrait A4 with 25 mm margins. Ordinary paragraph settings do not affect
Pandoc's verbatim code environments.

The embedded `latex_code.lua` filter adds a trusted header only when the source
AST contains a `CodeBlock`. It requires **fvextra 1.5 or newer** (2022-11-30),
including its `breaknonspaceingroup` support, and **XeTeX 0.999993 or newer**
for strict missing-glyph errors. No additional dependency is needed
for a document containing only prose and inline code. The package is part of
TeX distributions, not bundled with MDGUI; a missing or older version fails the
export without replacing an existing result.
Non-ASCII code also requires the public LaTeX3 text-mapping API and a supported
fvextra scanner contract, checked before rendering; see the combining-mark
section below.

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

## Oversized physical lines

fvextra cannot split one physical source line between pages: all its visual
wraps form a single box. A successful unchecked conversion can therefore clip
the end of a long line, even though a block of many short lines spans pages.

The documented `\FancyVerbFormatLine` hook now measures the complete formatted
line once, including its wraps, and reuses that same box. Its height **plus
depth** must not exceed the current `\textheight`. Equality is allowed; there is
no character-count budget, paper-size guess or font-size reduction. An absent
formatting hook fails closed rather than silently disabling the check.

An oversized line fails before publishing a PDF. The GUI explains in Russian
that the user may split the physical line manually or enlarge the printable
area, and retains the original converter diagnostic. Markdown and an existing
destination are not rewritten; temporary job files are cleaned up. The filter
does not split a source line automatically or add new code syntax.

## Narrow containers

The local `formatcom` hook runs after font setup and container margins. It now
requires `\linewidth` to be at least `1em + \fontdimen2\font`: the configured
continuation indent plus one cell in the current monospaced font. Equality is
accepted. This is a conservative minimum for the entire code environment, even
if its current text would not need a continuation. It is not a character-count
limit and does not change the selected font, margins or source indentation.

Insufficient width fails before PDF publication with a Russian explanation to
enlarge the printable area or reduce list/quote nesting. An existing destination
and Markdown remain unchanged, and temporary files are removed. Page-profile
validation still requires a 20 mm body, but nested containers can be narrower.
The check uses that actual container, not the page's original body width.

`mdgui_code_width_tests` demonstrates a successful unchecked conversion whose
complete text crosses the right boundary, tests 200 leading spaces and 40 tabs,
valid page profiles with narrow quotes/lists, highlighted code and safe failure.
Trusted synthetic contexts test the exact threshold and one scaled point on
either side. Set `MDGUI_CODE_WIDTH_ARTIFACTS` to a fresh existing directory to
retain its generated Markdown and PDFs. The negative control deliberately uses
direct Pandoc with a body narrower than the application's allowed page minimum;
real service tests exercise valid 20 mm bodies reduced further by nesting.

This minimum is not a general overflow detector for arbitrary TeX templates or
glyphs wider than a monospaced cell. Complex grapheme sequences remain separate
work. Large source whitespace is subject to visual wrapping and whitespace at
breaks is not a byte-exact source transport. These tests check the visible token,
page bounds and unchanged Markdown, not reconstruction of all leading spaces
from PDF. An excessively tall physical line is still subject to the height guard.

## Verification and limits

### Missing code glyphs

XeTeX can finish successfully while omitting code characters absent from the
selected font. Missing components in an emoji/ZWJ, flag, modifier or keycap
sequence are not a successful rendering. The local `formatcom` hook now sets
`\tracinglostchars=3`, making a missing glyph an error before PDF publication.
The setting applies to both plain and highlighted code, including measurement
passes, and is restored when the environment ends. It does not change prose,
inline code, other export formats or the Markdown source.

Code exports now require **XeTeX 0.999993 or newer** (TeX Live 2021 baseline),
in addition to fvextra. Older engines fail closed instead of potentially
interpreting the strict setting as an ordinary warning. The documented behavior
is described in the [XeTeX reference](https://ctan.math.washington.edu/tex-archive/info/xetexref/xetex-reference.pdf)
and the [TeX Live release history](https://tug.org/texlive/doc/texlive-en/texlive-en.html).

The GUI explains in Russian that the chosen code font lacks a character and
retains the original converter message with its character/font details. An
existing result and source remain untouched, no bad new result is published,
and temporary files are removed. No font is silently substituted or reduced;
the user can choose a font covering the required characters.

`mdgui_code_glyph_tests` demonstrates success with missing emoji when only this
guard is disabled. It tests font-dependent failures, supported Cyrillic and a
short combining sequence, nested/plain/highlighted code, file preservation,
restoration of the local setting and the engine-version gate. Version tests
simulate the reported revision on the installed engine, not actual old engines.
Set `MDGUI_CODE_GLYPH_ARTIFACTS` to a fresh existing directory to retain PDFs and
generated Markdown.

This guard is **not grapheme-aware wrapping or emoji support**. A font can cover
each code point without shaping the cluster correctly. Breaks must also avoid
cluster interiors; see [UAX #29](https://www.unicode.org/reports/tr29/). This
separate task remains open, including visual verification with a covering font.
The short combining test does not prove safe wrapping at a cluster boundary.

### Combining-mark runs (FT-PDF-CODE-04a)

For documents with non-ASCII code, a scanner adapter collects literal runs and
uses the public LaTeX3 `\text_map_inline:nn` before inserting discretionary
breaks. A base and its combining marks stay together inside a run; commands and
groups retain fvextra/Pandoc handling. Active whitespace and quote tokens are
also delegated, never text-expanded. No source text enters the trusted header,
command characters remain disabled in plain verbatim, and Markdown/AST content
is unchanged. ASCII-only code does not load the adapter. The text-mapping API
is described in the [LaTeX3 interface manual](https://mirrors.ctan.org/macros/latex/required/l3kernel/interface3.pdf).

The adapter necessarily uses fvextra's private token-scanner entry point. Its
original definition is checked against the supported token/space contract;
an incompatible definition or absent public text-mapping API fails closed.
The GUI explains the dependency problem in Russian and preserves the old PDF.
This check is not a claim of compatibility with every TeX distribution.

`mdgui_code_cluster_tests` compares the previous scanner with the new one using
a font-covered double-accent sequence in a 20 mm text area. The independent Qt
grapheme oracle checks **each extracted visual line boundary**, not just joined
text: the old PDF retains all characters but splits clusters. Tests cover plain
and unknown-language blocks, Python highlighting, two monospaced fonts,
canonical composition, Cyrillic accents and unavailable/incompatible APIs.
Bash/plain cases with spaces, tabs, quotes and literal TeX commands additionally
guard against expanding active formatting tokens in the text mapper.
Set `MDGUI_CODE_CLUSTER_ARTIFACTS` to a fresh existing directory to retain PDFs.

This is a **bounded combining-mark fix, not complete UAX #29 support**. Escaped
characters other than the single-character controls below, and syntax-macro/group
boundaries, still delimit runs. Emoji/ZWJ,
Indic/Hangul and cross-token clusters need dedicated coverage and implementation.
Oversized mapped literal clusters are rejected as described below; this is not
general grapheme shaping. A font's italic accent positioning
can remain poor even when no line break divides the cluster; glyph shaping,
font coverage and line-break safety are separate acceptance checks.

### Oversized literal clusters (FT-PDF-CODE-04b1)

Keeping a cluster together does not guarantee that it fits. A font-covered Lao
consonant followed by 20 spacing vowel marks remains one cluster in the Qt
boundary oracle. Without this guard, it exports successfully with its complete
text, but extends beyond the right margin of a valid 20 mm code area.

The adapter now measures each mapped multi-codepoint literal cluster when the
break buffer is **typeset**, inside the actual syntax-token font, not while
scanning before italic/bold styles apply. Its advance must not exceed the
current `\linewidth`; equality is accepted. The measurement box is not emitted:
the original text is typeset normally, without adding a box around the cluster,
changing fonts, reducing size, or rewriting the AST/Markdown.

In wrapped physical lines fvextra's paragraph width already excludes the fixed
1 em continuation indent and container margins. The guard conservatively
requires the cluster to fit that width even if it could fit only the wider
first visual line. Unwrapped lines do not run the break scanner. Failure gives
a Russian explanation, preserves any previous PDF/source and cleans job files.

The cluster test suite includes an unchecked overflow, sufficient/insufficient
page widths, plain/unknown-language/italic Python code, a narrower quote,
new/existing targets and the exact width with one scaled point on either side
in regular/italic fonts. Trusted synthetic token formatting verifies deferred
font selection; a cluster fitting only the first line verifies the conservative
continuation policy. This is a check of advance width, **not ink bounds or
correct shaping**. Single code points, other escaped characters and cross-macro
clusters are outside this additional guard; the general Unicode task remains
open. Missing glyphs and oversized physical-line height keep their separate
diagnostics.

### Single-character escapes (FT-PDF-CODE-04b2)

Pandoc escapes some punctuation even inside syntax tokens. Previously, a
discretionary could separate `\{` from its following combining marks: complete
text extraction concealed a broken cluster at a visual line boundary.

The scanner recognizes only the argument-free control symbols `\{`, `\}`,
`\_`, `\#`, `\$`, `\%` and `\&`. A dummy base with the same default grapheme
class is joined to the following literal run for segmentation, then replaced
by the **unchanged original escape token** before typesetting. The mapper never
receives or expands that command. No source characters are converted into raw
TeX or substituted glyphs; Pandoc's escaping, syntax font/color and Markdown/AST
remain intact. The existing width guard measures a restored escape plus its
marks in the actual token font. Plain verbatim keeps command characters disabled.

Tests compare an unchecked escaped brace with the fix, check every extracted
line boundary using Qt, cover the seven signs, Python/Bash, two fonts and plain/
unknown-language controls. Trusted test macros detect expansion inside the
mapper; a deliberately triggered canary proves that this detector is active.

This does not imply general cross-style grapheme support. Active quotes, other macros and
characters preceding an escape still need separate handling. Correct accent
positioning remains a separate check.

### Backslash with an empty group (FT-PDF-CODE-04b3)

The same dummy-base approach handles Pandoc's `\textbackslash{}` followed by
literal combining marks **inside one syntax token**. Only this exact command
with an immediately empty group is recognized. Both the original command and
group are restored before output; neither enters the text mapper. A missing or
nonempty group is replayed unchanged through fvextra's normal scanner. Aliases
and arbitrary macros are not expanded to identify them.

Logical characters, not TeX token counts, determine whether the additional
cluster-width check is needed: a lone `\textbackslash{}` is still one character.
An escape with marks retains the existing actual-font/continuation-width guard.
Plain and unknown-language code keep command characters disabled.

Python/Bash comments keep the backslash and marks in one token for regression
tests. A Python quoted string can put the backslash in `ErrorTok` and its marks
in a different `CommentTok`; that case was not part of FT-PDF-CODE-04b3.
Tests include a negative control disabling only this adapter, two fonts,
plain/unknown languages, empty/missing/nested groups, aliases, following macros,
macro-expansion canaries and an oversized restored cluster. These checks do not
establish correct positioning of italic marks or general Unicode shaping.

### Exact ErrorTok/CommentTok pair (FT-PDF-CODE-04b4)

The initial adapter recognized exactly `\ErrorTok{\textbackslash{}}` followed by
`\CommentTok` whose argument starts with literal extending marks. It reads only
the leading literal run, segments a dummy base with that run, and takes the
first cluster's tail. Commands, groups and active tokens never enter the mapper.
If the shape does not match, the consumed tokens are replayed through fvextra
without expansion. Command aliases are not recognized by their meanings.

The matched backslash and marks are typeset together in a single box at the
two styles' **common parent**, with both original formatting commands. That
same box is checked against the actual continuation width and reused for output;
it cannot break between styles. Any remaining argument is replayed under
`CommentTok`, with its original tokens intact. This is a deliberate, narrowly
scoped exception to unboxed literal-run output. The width is the box's advance,
not its ink bounds. Oversized pairs fail with the existing cluster diagnostic
and do not replace the destination or shrink the font.

This was **not a general syntax-macro parser**. Different style pairs, arbitrary
arguments/macros, nested groups and active tokens were not joined. It does not
repair accent positioning across different fonts or establish full Unicode
shaping. Markdown, the source AST and plain verbatim remain unchanged.

### Standard style pairs (FT-PDF-CODE-04b5)

At this stage the adapter accepted the exact names of Pandoc's 31 standard highlighting
commands on either side. The complete first argument must be one printable
literal ASCII character (U+0021–U+007E), one of the seven supported escapes, or
`\textbackslash{}`. Only a flat literal extending-mark prefix of the next
argument is joined. This covers, for example, `\DecValTok{0}` followed by
`\NormalTok` in Python/C++/Java or `\ErrorTok` in JavaScript. Both original
styles and the rest of the second argument are retained. The existing common
parent box and actual-width guard are reused, without changing Markdown/AST.

The allowlist compares command names, never their expanded meanings. An alias
ending in `Tok` is still opaque. Non-ASCII bases were also excluded at that
stage. Multi-character first arguments, nested groups, active tokens and
arbitrary macros remain unjoined; the
consumed stream is passed unchanged to the original scanner. This is not a
general macro parser or a repair for font shaping.

Literal collection also compares exact tokens, not just their meanings: a
control sequence assigned to a letter is not a letter token. Only category-11
and category-12 character tokens enter the mapper. This identity check is used
for both ordinary literal runs and the second style's prefix, so falling back
does not subsequently feed a character alias to the text mapper.

### Single Unicode bases (FT-PDF-CODE-04b6)

The complete first argument may now be one literal Unicode character, except
regional indicators. The mapper receives that actual character followed by the
next style's flat literal prefix. It takes only the first cluster's tail; both
formatting commands and the remaining argument are retained. Known escapes
still use the original dummy of the same grapheme class. This covers real Julia
`OperatorTok`/`NormalTok` boundaries for `∈` and `≤`, as well as Cyrillic and Greek
fixtures. No Markdown/AST rewriting or arbitrary command expansion is used.

Regional indicators are deliberately not joined across styles. Their boundary
depends on preceding RI parity, which cannot be inferred through an opaque
earlier argument; see [UAX #29, GB12/GB13](https://www.unicode.org/reports/tr29/tr29-47.html#Grapheme_Cluster_Boundary_Rules).
Tests cover ordinary and odd-prefix RI streams without counting them as fixed.
Multi-character first arguments, context across several boundaries and general
Unicode shaping remain open.

Hidden break markers now have explicit zero separation and marker indentation.
This avoids fvextra's otherwise unused `x` measurements, without changing the
`1em` continuation indent or disabling strict missing-source-glyph checks. The
Droid Sans Fallback fixture uses explicit fontspec `Scale=1` because it lacks
Latin `x`; this is a diagnostic profile, not automatic production font fallback.

At the FT-PDF-CODE-04b6 stage the Hangul LV+T fixture checked actual-class
segmentation and line boundaries, not complete Korean export readiness.
Droid/XeTeX extracted trailing U+11A8 as compatibility U+3131. Its diagnostic
test projected only that mapping to inspect boundaries and emitted a warning;
the common exact-text oracle was unchanged. The copying limitation and temporary
projection are superseded by FT-PDF-CODE-04b7a below; shaping remains unresolved.

Verification on 2026-10-22: all 37 CTest sets passed sequentially (1117 checks,
no failures/skips). The expanded style set passed 41 checks in 798.871 s; the
existing cluster set passed 58 in 1150.837 s. Eight baseline PDFs and the complete
current Java lecture retained their text coordinates except for CreationDate.
The before/after Unicode samples, Hangul diagnostic and lecture page 4 were
inspected visually; misplaced accents and uncomposed Hangul remain limitations.
Artifacts: `../mdgui-build/code-unicode-pair-check/`.

### Unicode copying with ActualText (FT-PDF-CODE-04b7a)

The XeTeX pipeline can lose Unicode even without this filter or style boundaries:
the PDF produced with Droid Sans Fallback associates trailing Hangul U+11A8's
glyph with U+3131 in ToUnicode, and extraction without ActualText returns U+3131.
A standalone fontspec probe reproduced this for both one run and split colors.
Only this installed font covers both U+AC00 and U+11A8; no additional fonts were
installed or substituted.

Fontconfig's charset also shows that this Droid file lacks U+1161 and the
precomposed target syllable U+AC01. It covers the diagnostic LV+T input but is
not a fully covering Korean font; its split-looking output alone cannot
establish shaping behavior with a complete font.

Each code environment now locally sets `\XeTeXgenerateactualtext=1`. XeTeX records
the text it receives in the PDF's ActualText annotations rather than depending
only on glyph-to-Unicode mapping. This documented primitive is available before
our existing minimum engine version; see the
[XeTeX reference, font primitives](https://mirrors.ibiblio.org/CTAN/info/xetexref/xetex-reference.pdf).
No source text is encoded by our filter, interpolated into raw TeX, normalized or
rewritten in the AST. Plain and highlighted code use the same setting; the
surrounding document's prior value is restored by the environment's group.
Strict missing-glyph checks remain independent and fatal: annotations are not
evidence that every source glyph was drawn.

The Hangul style-pair test now requires the complete original Unicode under the
common canonical-equivalence oracle, without the former U+3131 projection.
Dedicated controls disable only ActualText to reproduce the mapping defect;
positive tests cover plain/highlighted runs and both outside parameter values.
MuPDF provides an additional extractor check when installed, alongside Poppler.
The missing-glyph negative control disables both guards explicitly to demonstrate
the original visible/text loss, while production failure checks retain both.

This does not repair shaping across differently colored runs or constitute an
interactive copy/search test in a PDF reader. Those checks remain open under
FT-PDF-CODE-04b7b. ActualText is not a byte-exact Markdown transport, nor a reason
to weaken glyph, width or atomic-publication guards.

Verification on 2026-10-22: all 37 CTest sets passed sequentially in 3911.12 s
(1122 checks, no failures/skips). The style set passed 46 checks in 730.239 s,
the existing cluster set 58 in 951.871 s. The old and corrected Hangul page
rasters matched byte for byte; the unchanged split-looking syllables were
inspected visually. The build had no compiler warnings. Artifacts and the
standalone probe's ToUnicode/charset logs are in
`../mdgui-build/hangul-actualtext-check/`. Windows resources were checked against
the previous PE only, without rebuilding or running Windows.

Only the current Java lecture was rerun (99.970 s): six native diagrams and full
preview in both themes, all five exports, unchanged source SHA-256. Its complete
extracted text retained canonical equivalence with the previous PDF; all 21
pages stayed A4 portrait and all 21 images stayed at 150 PPI. ZIP ODT/EPUB and XML
FB2/ODT passed integrity checks. Artifacts: `../mdgui-build/java-platform-actualtext-XmC22t/`.

Exact `pdftotext -bbox` equality is **not** an acceptance result for this change:
ActualText changes word grouping/extraction boxes even where the raster is
identical. MuPDF paint traces retained glyph order/count, fonts, size matrices,
colors and advances in eight old samples and the whole lecture. Small coordinate
changes were observed: up to 0.02373 pt horizontally in the samples, and
0.03192 pt horizontally / 0.00001 pt vertically in the lecture. At 100 DPI six
sample rasters matched and two differed; 13 of the 21 lecture pages matched.
Lecture page 4 and the active-character sample were inspected visually.
The exact cause (including possible PDF command-grouping/rounding effects) has
not been isolated; FT-PDF-CODE-04b7c tracks it. Existing geometry tests and their
tolerances were not weakened. This is not a claim of pixel-identical layout or
fixed mark positioning; another corpus document or actual reader was not run.

### ActualText driver-positioning diagnosis (FT-PDF-CODE-04b7c1)

The standalone `tests/fixtures/pdf-actualtext-positioning.tex` isolates the
positioning difference without Pandoc or our filter. Three modes retain the
same TeX box width/height/depth: original grouping, ActualText, and no annotations
but explicit graphics-mode breaks at the same word boundaries. The latter two
have exactly matching native glyph records, including coordinates, fonts, size
matrices, colors and advances. This isolates driver text-block grouping rather
than a Markdown, font-substitution or TeX width change.

This agrees with the [upstream dvipdfmx text device](https://github.com/TeX-Live/texlive-source/blob/trunk/texk/dvipdfm-x/pdfdev.c):
ActualText starts/ends flush text mode, whereas consecutive text is combined with
integer character-unit kern adjustments. That path also documents per-character
width rounding. The inspected upstream source explains the observed installed
driver behavior; it is not a claim that its revision equals the installed binary.

Increasing the driver's decimal serialization precision is not a fix. Converting
the same off/on XDV files at 2/3/4/5 digits gave maximum horizontal differences
of 0.02047/0.02710/0.02584/0.02591 PDF pt in the minimal probe. The matched-flush
control stayed exact. No host configuration or application export option was
changed; ActualText remains enabled to preserve Unicode. Safely eliminating
driver-level differences remains FT-PDF-CODE-04b7c2.

`mdgui_actualtext_position_tests` checks the independent fixture, exact TeX
dimensions, matched-flush records and complete text for all four precisions.
It reports the original/off-versus-on delta without requiring a driver defect
to remain present in future releases. These diagnostics do not replace or relax
the existing export/geometry tests, establish complex shaping, or inspect other
corpus documents. The trace reader intentionally supports only this fixed ASCII
fixture, not arbitrary PDF/XML. Run it sequentially with:

```sh
ctest --test-dir mdgui-build --parallel 1 --output-on-failure -R '^mdgui_actualtext_position_tests$'
```

Set `MDGUI_ACTUALTEXT_POSITION_ARTIFACTS` to a fresh existing directory to retain
the three XDV files, TeX logs and twelve PDFs.

Verification on 2026-10-22: the new set passed all 7 checks without failures or
skips in 15.857 s (CTest: 16.12 s), including an artifact path with spaces and
Cyrillic. All three TeX boxes measured 355.20996 pt wide, 7.65137 pt high and
2.35838 pt deep. The installed driver was xdvipdfmx 20260317. The full project
built sequentially without compiler warnings. There are now 38 registered sets,
but only this new diagnostic set was run in this step; the production code and
previous tests were unchanged. Artifacts: `../mdgui-build/actualtext-precision-check/`.
No corpus, interactive reader or Windows run was repeated.

### Independent TeX reference (FT-PDF-CODE-04b7c2)

The previous PDF is not a sufficient positioning oracle. The fixture now
measures the first line's six word prefixes in discarded TeX boxes and logs
their widths in scaled points (sp). No savepos/special markers are inserted in
the painted line, since they could change the very grouping under investigation.
Relative native word starts are compared with these independent widths after
conversion by `72 / (72.27 * 65536)` from TeX sp to PDF points.

Measured maximum word-start errors in this fixed ASCII probe:

| Driver digits | Original grouping, PDF pt | ActualText / matched flush, PDF pt |
| --- | ---: | ---: |
| 2 | 0.0189129 | 0.00633562 |
| 3 (installed default) | 0.026878 | 0.00074066 |
| 4 | 0.025898 | 0.0000780199 |
| 5 | 0.025898 | 0.0000259776 |

ActualText word starts are closer to TeX here; restoring the old coordinates
would restore an error. This does **not** prove ideal positioning inside words,
correct shaping, every font, or equivalence of all lecture-page pixels.

The new reference assertion uses a bound derived from decimal serialization,
float coordinates ([MuPDF 1.28.2 geometry](https://github.com/ArtifexSoftware/mupdf/blob/1.28.2/include/mupdf/fitz/geometry.h))
and one TeX sp: `10^-digits + FLT_EPSILON * (abs(x) + abs(origin)) + spToPdf`.
It does not replace or loosen the exact ActualText/matched-flush comparison or
any application geometry guard. The six measured prefix widths must also be
identical in all three modes.

The safe application-level decision is to retain Unicode-preserving ActualText,
not shift text or change fonts to imitate the previous PDF. Increasing driver
digits was ineffective; `\XeTeXinterwordspaceshaping=2` was not enabled because
the XeTeX reference states its shipout effect is page-wide, not group-local.
The driver and host configuration remain unchanged. Further driver development
is a separate scope decision, not a completed positioning fix.

Verification on 2026-10-22: all 7 checks passed without failures/skips in
13.704 s (CTest: 13.84 s), and the full project built sequentially without
compiler warnings. Twelve native-glyph-record comparisons against the original
fixture retained identical painting, including coordinates, after removing only
the random subset-font prefix. The measurement boxes did not perturb the
diagnosed output. Artifacts: `../mdgui-build/actualtext-reference-check/`, with
the three XDV files/twelve PDFs under `verified artifacts с пробелами/`.
Only this diagnostic set was rerun; the existing 38-set suite and corpus were
not repeated, since production code and previous tests were unchanged. The
current lecture's source SHA-256 remained unchanged. This completes the
application-level assessment, not a general correction to driver rounding.

### Multi-character ASCII bases (FT-PDF-CODE-04b8)

The complete first standard-style argument may also contain multiple flat
printable ASCII literals (U+0021–U+007E). This covers real Pandoc number, hex
and float tokens, such as `\DecValTok{10}\NormalTok{̒}`. Validation compares
exact character tokens without expanding commands, aliases or active tokens.
Nested groups, spaces, embedded escapes and multi-character Unicode arguments
remain opaque and are replayed unchanged.

Only when the next style begins with a continuation of the last character's
grapheme does the adapter split the first argument. Its leading characters keep
their original style and ordinary ASCII break opportunities; even a prefix wider
than the line remains wrappable. Only the last character and the following
grapheme continuation share the existing width-checked box. The two original
styles are siblings in the common parent, not nested, and the remainder retains
the second style. No join means no rewrite of the first argument. Markdown/AST,
source glyph checks, ActualText and atomic destination publication are unchanged.

This is a bounded extension, not a general macro parser, multi-boundary context
tracker or font-shaping fix. In particular, multi-character Unicode bases and
regional-indicator parity across opaque styles remain separate work.

Verification on 2026-10-22: the new positive Python fixture failed against the
previous filter with two interior grapheme breaks, without losing text. The
negative control still detects those breaks when the adapter is disabled.
After the fix, all four real Python/C++/Java/JavaScript multi-character cases,
all 31 standard styles, the long two-style prefix, opaque replay, expansion
canaries and destination-preservation cases passed. The source and AST checks
remain unchanged. All 38 CTest sets passed sequentially: 1138 checks, no
failures/skips, 4853.54 s. The style set passed 55 checks in 1141.412 s; the
existing cluster set passed 58 in 1217.418 s. The full one-job build had no
compiler warnings. Artifacts: `../mdgui-build/code-multi-style-check/`.
The existing Windows PE resources were checked, not Windows execution or a new
Windows build. Reader applications and Typst were not exercised.

Only the current Java lecture was repeated: six diagrams and full preview in
both themes, all five exports, no failures, 100.311 s, unchanged source SHA-256.
The lecture and eight baseline PDFs retained the complete `pdftotext -bbox`
output after excluding only CreationDate, compared with FT-PDF-CODE-04b7a.
All 21 pages stayed A4 portrait and 21 images retained 150 PPI. ODT/EPUB ZIP
integrity and FB2/ODT XML passed. The Python before/after samples, long styled
prefix and lecture page 4 were inspected visually; misplaced accents remain a
font-positioning limitation. Artifacts: `../mdgui-build/java-platform-multi-style-LAGIBJ/`.
The next corpus document was not run.

### Flat Unicode prefixes (FT-PDF-CODE-04b9)

Multi-character first arguments can now also contain flat Unicode literals,
provided the mapper finds exactly one code point in every grapheme of that
argument. For example, Pandoc emits Julia `\OperatorTok{∈∈}\NormalTok{̒}`;
the previous filter could split the last operator from its mark. Cyrillic and
Greek literal prefixes use the same bounded path, without changing their text.

Validation rejects commands, aliases, active tokens, groups, spaces, C0/C1
controls and regional indicators before calling the mapper. RI parity across
opaque earlier styles is still unknown; see
[UAX #29, GB12/GB13](https://www.unicode.org/reports/tr29/tr29-47.html#Grapheme_Cluster_Boundary_Rules).
An argument with any internal
multi-code-point cluster remains opaque as a whole: this extension does not
extract its last scalar and accidentally split that cluster. The existing
ASCII fast path does not need the additional segmentation pass.

The accepted prefix retains its original style and break opportunities. Only
its last character and the next style's grapheme continuation use the existing
common-parent box and actual-width guard. Both styles, the second argument's
remainder, strict missing-glyph checking, ActualText, Markdown/AST and atomic
publication are preserved. This does not establish general Unicode shaping,
Hangul readiness or context across several macro boundaries.

`mdgui_code_unicode_prefix_tests` is a separate sequential set so the original
style suite's timeout is unchanged. It covers the real Julia boundary and a
negative control, a long Cyrillic/Greek prefix with red/bold and blue/italic
styles, opaque replay and classification without expanding commands, plus
preservation of old/new destinations on a too-wide cluster. Set
`MDGUI_UNICODE_PREFIX_ARTIFACTS` to a fresh existing directory to retain its PDFs.

Verification on 2026-10-24: the positive Julia case failed against the previous
filter with two interior breaks while retaining the complete text. The negative
control still detects the defect. After the fix all 9 new checks passed in
156.576 s (CTest: 157.13 s), plus 7 selected legacy style checks and 6 AST/no-code
checks in 90.931 s and 10.141 s, without failures/skips. The 81-character prefix
counts one actual join; opaque replay checks the complete concatenated text.
The full one-job build had no warnings. There are now 39 CTest sets; the complete
39-set suite was not run in this step. Artifacts: `../mdgui-build/code-unicode-prefix-check/`.

Only the current Java lecture was repeated: six diagrams/full preview in both
themes and five exports, no failures, 92.321 s, unchanged source SHA-256. Its
complete `pdftotext -bbox` output matched FT-PDF-CODE-04b8 except for CreationDate;
the two selected ASCII baseline PDFs matched as well. All 21 pages stayed A4
portrait and 21 images retained 150 PPI; ODT/EPUB ZIP and FB2/ODT XML checks passed.
The Julia before/after PDFs, long styled prefix and lecture page 4 were inspected;
accent positioning remains unresolved. Artifacts:
`../mdgui-build/java-platform-unicode-prefix-ZNYC2i/`. The next document, reader
applications, Typst and Windows execution were not tested; Windows was not rebuilt.

### Multi-code-point literal clusters (FT-PDF-CODE-04b10)

Flat literal first arguments may now contain internal multi-code-point
graphemes. The mapper retains the complete last cluster and the preceding
literal prefix. Joining with the next standard style removes the complete
base cluster from the mapped result, not just its first code point. This
prevents both a split and duplication of marks already owned by the first style.

The prefix is segmented by graphemes before break opportunities are added.
Each multi-point prefix cluster carries the existing actual-font width check
inside its original style. Checking only the final two-style box would miss an
oversized earlier cluster. Neither the word nor the complete prefix is boxed;
the existing common-parent box covers only the last cluster and its continuation.
The ASCII fast path, original styles/remainder, strict glyph checks, ActualText,
Markdown/AST and atomic destination publication remain intact.

Tests use trusted standard-style token fixtures for an internal cluster, a
composite last cluster and a single-cluster first argument, each at five line
offsets. These are explicit adapter-contract tests, not a claim that a specific
Markdown lexer always emits that exact grouping. The real Julia cases remain
in the same set. The first lower-mark probe did not reproduce a break; the
revised extending-mark probe does, and is retained as a negative control.
A long styled prefix checks colors/font shapes and one join. A separate
prefix-width negative control disables only the prefix guard and checks PDF
coordinates for overflow, leaving the last-cluster box guard enabled.

Commands, aliases, groups, active tokens, spaces, C0/C1 controls and RI remain
opaque. Several macro boundaries, general shaping and untested complex-script
profiles remain open; preserving grapheme boundaries is not a shaping fix.

Verification on 2026-10-24: the revised positive fixture failed against the
previous filter with 10 interior breaks at the first checked offset, while
retaining the full text. The final expanded set passed all 16 checks in
304.729 s (CTest: 305.10 s), without failures/skips. Its timeout was increased
from 360 to 480 s for the seven added cases; the older style set's limit and
all text/grapheme/geometry criteria remain unchanged. The full one-job build
and subsequent test-only rebuild had no compiler warnings.

The first run passed 15 checks but exposed a test assumption: `TailSuffix`
wrapped as `Ta`/`ilSuffix` in Poppler's XML, so a per-element substring query
failed despite correct styling. Native MuPDF painting confirmed red/bold and
blue/italic output. The oracle now compares the complete red and blue text
after joining extraction fragments, rather than checking short substrings.
The production filter did not change for this correction; all 16 checks were
rerun successfully. Logs, PDFs, native trace and comparisons are under
`../mdgui-build/code-composite-prefix-check/`.

Selected legacy regressions passed another 9 style/copying checks and 6
AST/no-code checks in 128.385 s and 10.094 s, with no failures/skips: 31 focused
checks in total. The complete 39-set suite was not run in this step, and the
Windows archive was not rebuilt.

Only the current Java lecture was repeated: six diagrams/full preview in both
themes, five exports, no failures, 93.348 s, unchanged source SHA-256. Its full
`pdftotext -bbox` output and five ASCII/Unicode baseline PDFs matched
FT-PDF-CODE-04b9 after excluding only CreationDate. All 21 pages stayed A4
portrait and 21 images retained 150 PPI; ODT/EPUB ZIP and FB2/ODT XML checks passed.
The composite before/after samples, styled prefix and lecture page 4 were
inspected visually; mark positioning remains unresolved. The complete native
trace before/after the test-only oracle correction matched exactly after
excluding the document filename and random subset-font prefixes.
Artifacts: `../mdgui-build/java-platform-composite-prefix-2DQVta/` and the check
directory above. The next document, real readers and Typst were not run.

### Standard-style continuation chains (FT-PDF-CODE-04b11)

A grapheme may now continue through more than two adjacent standard style
arguments. When an argument consists entirely of a nonempty continuation,
the scanner retains its exact styled fragment and examines the next standard
style. The complete literal cluster (or the original dummy for a supported
escape) is retained for segmentation. All original style fragments are siblings
in one common-parent box, which is measured once and reused for output.
The width guard therefore checks the sum, not individually fitting pieces.

Lookahead stops at a grapheme boundary, a nonextending nonempty argument,
whitespace, a group, a nonextending literal or an unknown command. Consumed tokens
are replayed without expansion. A nonextending standard argument can start a new cluster normally.
Exact empty bridges and literal continuations are bounded extensions in b13/b14.
After an emitted cluster, the remaining argument starts at a known boundary;
reclassifying that remainder also preserves a later independent style join.
The existing resume hook counts emitted clusters, not style fragments.

`mdgui_code_style_chain_tests` covers three/five styles, a composite and an
escaped base at five offsets, all 31 standard names in triples, three distinct
colors/font shapes, both reentry paths, opaque-command canaries and an oversized
chain. A test requires the third style to occur inside the same checked box.
The width negative control disables only the final box guard and verifies PDF
overflow. Set `MDGUI_CHAIN_ARTIFACTS` to a fresh existing directory to retain PDFs.
These are trusted standard-token contract fixtures: the probed ordinary lexers
coalesced adjacent marks, so these exact three-style boundaries are not claimed
as their real output. Existing real-lexer regressions remain in the old sets.

Markdown/AST, source glyph checks, ActualText and atomic publication are
unchanged. Unknown macros, nested groups, unvalidated bridges and untested complex
script contexts are not made transparent. Line boundaries still end scanning;
preserving a grapheme's wraps does not establish correct font shaping.

Verification on 2026-10-24: before the fix the three-style positive fixture
retained text but had four interior breaks at the first checked offset. A
cluster whose individually fitting fragments exceeded the total area also
produced a successful PDF instead of failing. After the fix, the new set passed
all 14 checks without failures/skips in 254.275 s (CTest: 254.39 s). The negative
control still detects the pair-only break; disabling only the final box guard
still exposes coordinate overflow. The three-color fixture verifies the entire
text of each color and requires the third style inside the same box, with
bold/italic/regular fonts and no inherited bold-italic shape. All 31 standard
names and both reentry paths passed their emitted-cluster counters.
The full one-job build had no compiler warnings; the previous test limits
were unchanged. Artifacts: `../mdgui-build/code-style-chain-check/`.

The previous Unicode-prefix set passed all 16 checks in 310.617 s (CTest:
311.00 s), including strict width failure, destination preservation and cleanup.
Another 10 selected style/copying/boundary checks and 6 AST/no-code checks passed
in 166.777 s and 9.845 s. This totals 46 focused checks without failures/skips.
The exact width threshold and ±1 sp controls, standard bases, mapper isolation
and Hangul ActualText copying remain intact. There are now 40 CTest sets;
the complete 40-set suite was not run in this step. Windows was not rebuilt.

Only the current Java lecture was repeated: six diagrams/full preview in both
themes, five exports, no failures, 93.771 s, unchanged source SHA-256. The full
`pdftotext -bbox` output for the lecture and nine baseline PDFs matched
FT-PDF-CODE-04b10 after excluding only CreationDate. All 21 pages stayed A4
portrait and 21 images retained 150 PPI; ODT/EPUB ZIP and FB2/ODT XML checks passed.
The before/after chain, three-color cluster and lecture page 4 were inspected
visually; mark positioning remains unresolved. Artifacts:
`../mdgui-build/java-platform-style-chain-SsRmij/`. The next document, reader
applications, Typst and Windows execution were not tested.

### Exact empty style bridges (FT-PDF-CODE-04b13)

An exactly empty argument of an adjacent standard Pandoc style token may sit
between a visible base and a later grapheme continuation. The adapter now
holds those original style tokens without expanding them. Before the first
continuation they remain pending; after a join they are appended as sibling
fragments in the same checked box. Each empty style macro stays in source order.
The complete cluster is measured in its styled font and the saved box is used
for output. A long first argument still wraps by grapheme before that box.

If the next standard argument does not extend the cluster, the pending base
and empty styles are replayed through fvextra. The unread next token is scanned
again, so it can start an independent join. Unknown commands and nonempty
arguments stop the lookahead. An argument containing a space is nonempty;
an empty style before any visible base does not provide one. This is limited
to exact standard style tokens and does not implement arbitrary macro parsing
or cross-style font shaping.

The expanded `mdgui_code_style_chain_tests` uses a disabled-bridge control and
checks five positive patterns across line offsets, reentry after a failed join,
colors/fonts, opaque and whitespace boundaries, and the total-width guard.
Its color fixture compares the number of empty-style macro invocations with
the disabled adapter under the same TeX line layout, without assuming the
formatting hook invokes a macro only once.

Verification on 2026-10-26: the previous filter broke the grapheme in the
minimal control. The expanded set passed all 26 checks in 536.070 s (CTest:
536.26 s) with no failures or skips; its CTest timeout is now 720 s. The
selected escaped-prefix regression passed 6 checks, and AST/no-code passed
6 more. The full one-job Linux build had no warnings. Only the current Java
lecture was repeated (99.794 s): six diagrams and full preview in both themes,
all five exports, no failures, unchanged source SHA-256. Its complete PDF bbox
matched the previous accepted PDF after removing only CreationDate. All 21
pages remained A4 portrait, with 21 images at 150 PPI; ODT/EPUB ZIP and
FB2/ODT XML passed integrity checks. The minimal PDF before/after and lecture
page 4 were inspected. Artifacts: `../mdgui-build/code-empty-bridge-check/`
and `../mdgui-build/java-platform-empty-bridge-B5J7x4/`. There are 41 CTest
sets; the complete suite, next corpus document, real readers, Typst and
Windows execution were not rerun.

### Mixed literal/escaped bases (FT-PDF-CODE-04b12)

The first standard style argument may mix validated flat literals with the
writer's exact single-character escapes (`\{`, `\}`, `\_`, `\#`, `\$`, `\%`,
`\&`) and `\textbackslash{}`. A protected unit list retains the original TeX
tokens. A separate logical string substitutes `a` only for those escapes;
the public text mapper never receives a command. Mapped cluster lengths select
the original units for output, preserving the complete last cluster and its
continuations in later standard styles.

The prefix remains wrappable by complete graphemes in its original style.
Multi-character prefix clusters are checked using their original tokens and
actual styled font; the final shared box still checks the total cluster width.
Without a continuation, the argument is replayed unchanged. Unknown commands,
aliases, active tokens, spaces, nested groups, nonempty/missing backslash groups,
C0/C1 controls and regional indicators keep the entire argument opaque.
Exact empty style bridges are covered by b13. Literal continuations after a
style are covered by b14 below; neither makes arbitrary macros transparent.
This extends wrapping, not complex font shaping or PDF-reader compatibility.

`mdgui_code_escaped_prefix_tests` checks real Pandoc Python/JavaScript/Java
escape tokens followed by a differently styled mark, plus trusted standard-token
fixtures for all eight escapes, composite clusters, long colored prefixes,
opaque-command replay and strict width failure. Its disabled-adapter controls
retain full text but expose interior grapheme breaks or coordinate overflow.
Set `MDGUI_ESCAPED_PREFIX_ARTIFACTS` to a fresh existing directory to retain PDFs.

Verification on 2026-10-26: the previous adapter preserved text but broke a
mixed escaped grapheme at ten interior line boundaries. The corrected set
passed 17 checks in 310.322 s (CTest: 310.40 s), with no failures or skips.
The three real lexer examples, all eight escapes, composite bases, three styles,
colored long prefix, opaque replay and both strict-width controls passed. The
first full run failed only because the test read a color attribute after moving
the XML cursor; PDF colors were correct. The test now captures the attribute
before reading the element text. The independent negative control still exposes
breaks, and disabling only the prefix width guard still produces bbox overflow.

The full one-job Linux build had no warnings. The previous Unicode-prefix set
passed 16 checks, the style-chain set 14, and six AST/no-code checks passed:
53 focused checks total. There are 41 registered CTest sets; the full suite was
not rerun. Only the current Java lecture was repeated (94.253 s): six diagrams
and full preview in both themes, five exports, no failures, unchanged source
SHA-256. Its complete PDF bbox matched the previous accepted PDF after removing
only CreationDate. All 21 pages stayed A4 portrait with 21 images at 150 PPI;
ODT/EPUB ZIP and FB2/ODT XML passed integrity checks. The real Python example
before/after and lecture page 4 were inspected. Artifacts:
`../mdgui-build/code-escaped-prefix-check/` and
`../mdgui-build/java-platform-escaped-prefix-tQOrox/`. The next corpus document,
real readers, Typst and Windows execution were not tested.

### Literal continuations after a style (FT-PDF-CODE-04b14 / REV-07)

A literal character immediately after a validated standard style can extend
its last grapheme, including across exact empty style bridges. The scanner
maps only the retained logical cluster plus that character. A continuing
literal is appended unchanged beside the original styled fragments in the
same width-checked box. Its default color/font is preserved; no synthetic
style macro is introduced. Later standard styles can continue that cluster.
The first token's prefix remains independently wrappable, including composite
Unicode clusters and the existing exact escapes.

A nonextending character is replayed through fvextra. Groups, active tokens,
unknown commands and line boundaries remain opaque, without source expansion.
The bounded unwrapped-base path is extended separately in b15 below. This does
not implement contextual RI parity, arbitrary TeX parsing, or complex shaping.
Markdown, AST and atomic export publication are unchanged.

The added `mdgui_code_style_chain_tests` fixtures cover seven literal/style
patterns at five offsets, a disabled-literal negative control, exact color/font
preservation, opaque-command canaries, group/alias/space stops and total-width
failure. Disabling only the final width guard exposes coordinate overflow.
These are trusted TeX contract fixtures injected after GFM parsing, not raw TeX
accepted from application documents or boundaries claimed for ordinary lexers.
The chain suite remains serial; its existing timeouts and all content/geometry
oracles are unchanged.

Verification on 2026-12-07, office / Qt 6.8.2 / Pandoc 3.1.11.1 / XeTeX
0.999996 (TeX Live 2025/dev/Debian): the old filter retained text but produced
five interior breaks at the first offset of the minimal literal fixture.
The final complete chain CTest passed 39 checks in 120.912 s (CTest: 120.92 s).
Selected escaped-prefix, style-cluster and AST/export checks passed 7, 9 and
14 checks respectively: 69 final checks, no failures or skips. This includes
real Python/JavaScript/Java/Bash output, the exact width threshold and +/-1 sp,
existing-target preservation, unpublished new targets and temporary cleanup.
The earlier focused 13- and 14-check runs also passed and are not added to 69.

The minimal before/after PDF was inspected visually. The complete bbox of an
unaffected smoke PDF matched after excluding only CreationDate. This is not a
visual shaping acceptance or a corpus-wide comparison. Only required Linux
targets were built, one job, and all runtime checks ran on office. Test tools
were extracted into a private directory, including private TeX indexes;
system configuration was unchanged. Artifacts:
`../mdgui-build/rev07-graphemes-20261207/server/`. The full repository suite,
FOR_TESTS, readers, Windows and release packages were not run.

### Literal bases before a style (FT-PDF-CODE-04b15 / REV-07)

A validated literal run may retain its complete last grapheme when the next
standard style starts with a continuation. The existing base validator and
style-chain collector are reused, including exact empty bridges and later
literal/style continuations. An identity macro preserves the original default
font and color without introducing a group. The prefix remains wrappable in
its original form; only the last cluster enters the shared width-checked box.

If no join is found, the original literal mapper emits the saved run and
replays pending empty styles and unread tokens without expansion. It never
replays the identity wrapper as an opaque argument: that would prevent prefix
wrapping. Completed joins reset the literal-base state before normal style
reentry. Escaped initial runs keep their previous boundary. Groups, spaces,
active/unknown commands, and bases containing contextual RI remain opaque.
Markdown, AST, glyphs and atomic publication are unchanged.

Tests add seven literal-base patterns at five offsets, a disabled-entry
negative control, both directions of colors/fonts and opaque-command canaries,
width failure and its overflow control. A nonjoining long-prefix fixture
compares the complete PDF bbox with the entry disabled, excluding only
CreationDate. Existing code-point, boundary and extraction oracles are unchanged.
These are trusted TeX contract fixtures, not a claim that ordinary lexers emit
those boundaries or that application Markdown accepts raw TeX.

At the b15 checkpoint, one distinct profile was **not accepted** for copying/positioning:
`x\CommentTok{̒}̣\StringTok{̒}` with DejaVu Sans Mono. A guard verifies that
the last style is inside every shared cluster box, but Poppler's raw extraction
inserts false newlines at overlapping words on the same physical baseline.
The ordinary mixed-chain regression uses U+0312 for all three marks; this
U+0312/U+0323/U+0312 profile is retained as a separate REV-08 diagnostic,
without relaxing that regression's grapheme-boundary oracle. The exact font,
driver and extractor responsibilities remain to be established. Its bounded
extraction fix is described in b16 below; visual positioning remains open.

The trusted diagnostic filter checks the base, both styles and the literal in
each common box and counts 100 emitted clusters. It reproduces the profile
after the normal header
filter; it is never used by application exports. From the repository directory:

```sh
printf '~~~python\n# é\n~~~\n' | pandoc --from=gfm --standalone \
  --pdf-engine=xelatex --pdf-engine-opt=-halt-on-error \
  --variable='mainfont:DejaVu Serif' --variable='monofont:DejaVu Sans Mono' \
  --variable='geometry:paperwidth=70mm,paperheight=140mm,margin=25mm' \
  --lua-filter=assets/export/latex_code.lua \
  --lua-filter=tests/fixtures/pdf_code_literal_mixed_probe.lua \
  --output=../mdgui-build/literal-positioning.pdf
```

Verification on 2026-12-07, office / Qt 6.8.2, Pandoc 3.1.11.1 and XeTeX
0.999996: before b15, the minimal literal-base positive fixture retained text
but had five interior breaks at the first offset. The final chain CTest passed
52 checks in 152.853 s (CTest: 152.86 s); selected escaped-prefix, style-cluster
and AST/export sets passed 7, 9 and 14 checks. These 82 final checks had no
failures/skips. Both exact-width and +/-1 sp checks, destination preservation
and temporary cleanup passed. The complete unaffected smoke bbox and the
nonjoining literal-prefix control matched their references after removing
only CreationDate. The minimal literal-base before/after PDF was inspected.

The exploratory mixed-dot fixture failed its raw-line extraction oracle:
20 apparent interior breaks at the first offset. It is not counted as accepted
copying. The diagnostic records 100 raw lines starting with marks and 100
overlapping words on the same baseline across all five offsets. Its complete
bbox matches an equivalent `\NormalTok{x}` base with the previous b14 filter
(`f5d1963`), excluding only CreationDate; the issue is also present on that
previous styled-base path. It remains REV-08, without attributing it solely
to the font or changing the production grapheme oracle.

Only required Linux targets and tests ran, sequentially on office; existing
privately extracted tools were reused. System configuration, FOR_TESTS,
Windows and release packages were unchanged. The full repository suite and
interactive reader copying were not run. Artifacts:
`../mdgui-build/rev07-literal-base-20261207/server/`, including the trusted
probe PDFs, source/reference filters and `mixed-probe.json`.

### Mixed-cluster replacement text (FT-PDF-CODE-04b16 / REV-08)

Validated mixed clusters now carry one UTF-16 replacement string for extraction,
covering their complete logical grapheme. Only clusters containing an unwrapped
literal base/continuation and standard style fragments use this path. Encoded
bases with the mapper's dummy character remain excluded, as do arbitrary macros,
aliases and groups. No source commands enter the encoder and the Markdown/AST
remain unchanged.

Paired `MDGUICodeActualStart`/`MDGUICodeActualEnd` markers remain inside the
original width-checked common box. They use LaTeX3's `utf16/hex` conversion with
a BOM and the backend's `pdf:code` marked-content operators. Inner engine
ActualText is disabled only inside that one replacement span, then restored.
Leaving the inner spans enabled did not fix the diagnosed Poppler extraction.
The paired markers preserve the original sibling styles and introduce no
additional measurement or font selection. No new production package is needed.

The approach uses the replacement-text and marked-content rules in
[PDF Association's specification notes](https://pdf-issues.pdfa.org/32000-2-2020/clause14.html)
and the native specials documented by the
[dvipdfmx manual](https://mirror.math.princeton.edu/pub/CTAN/systems/doc/dvipdfmx/dvipdfmx.pdf).
It does not establish PDF/UA conformance or complex-script shaping.

New regressions retain the old extraction failure with only these markers
disabled and require complete text with zero interior grapheme breaks when
enabled, for raw and styled bases. UTF-16 checks include a supplementary-plane
character and the original Hangul LV+T code points without depending on font
coverage. A missing encoder fails clearly and preserves the previous target.
Scope checks verify both the code environment and the per-cluster restoration
of engine ActualText. Encoded/raw boundaries retain their former opaque replay.

Replacement text groups extraction runs independently of paint colors. The
existing exact per-color text and font assertions now audit a reference with
only the new markers disabled. Every page of the real annotated PDF must match
that reference's PNG bytes at 100 DPI; native paint is additionally compared
below. The color/font assertions, grapheme oracles and geometry limits were
not relaxed. Other style-only and plain-code paths keep engine ActualText.

Verification on 2026-12-07, office / Qt 6.8.2 / Pandoc 3.1.11.1 / XeTeX
0.999996: the full chain CTest passed 59 checks in 190.182 s (CTest: 190.19 s).
Selected escaped-prefix, style-cluster and AST/export sets passed 7, 9 and
14 checks: **89 final checks, no failures or skips**. Width guards,
the exact width threshold and +/-1 sp, destination preservation and cleanup
remain verified. The unaffected smoke bbox matched after removing CreationDate.

The fixed five-offset probe retains all characters: Poppler's 100 mark-first
lines became zero; MuPDF 1.25.1 retains the full text with zero mark-first lines
in both versions. All five probe page rasters match byte for byte at 100 DPI.
All 442 native glyph records also match exactly, including coordinates, font,
size matrices, colors, glyph IDs, Unicode and advances; only random subset-font
prefixes are removed. Four additional raw/styled copying and color-reference
pairs likewise retain exact native paint. The fixed probe's five content
streams have balanced marked-content operators and 100 complete UTF-16 spans;
that sanity check is not a general PDF conformance validator.

The driver's precision/configuration and font choice are unchanged. This fixes
extraction for the tested literal/style class; it does not correct visible mark
anchors or establish interactive selection in readers. REV-08/09 remain open.
All builds/tests ran sequentially on office, one job, reusing private TeX tools;
MuPDF was extracted privately without system installation. The full repository,
FOR_TESTS, Windows and releases were not run. Artifacts:
`../mdgui-build/rev08-actualtext-20261207/server/`, including `paint-audit.json`.

### Font-positioning diagnosis

A standalone XeLaTeX/fontspec/fvextra probe, without Pandoc or this filter,
reproduced the italic DejaVu Sans Mono problem on this host. At 10 pt,
`x` plus U+0301/U+0323 had an advance of 18.06152 pt versus 6.02051 pt for
`x` alone. Selecting `Script=Latin` or explicitly enabling `mark`, `mkmk` and
`ccmp` did not change that result. The tested Liberation Mono Italic and Hack
Italic kept their cluster advance equal to their base advance; these are
diagnostic comparisons, not an automatic font substitution policy. The PDF
probe was also inspected visually. Artifacts: `../mdgui-build/code-shaping-check/`.

An [upstream HarfBuzz discussion](https://github.com/harfbuzz/harfbuzz/discussions/2790)
also records specific DejaVu Sans Mono mark-class/anchor defects. It does not
establish the exact cause for every mark in the installed fonts. Correct
positioning remains open; preserving a grapheme boundary does not prove it.

The 2026-12-08 continuation, FT-PDF-CODE-04b17, adds a reproducible standalone
font matrix and explicit selection guidance in the existing PDF code-font picker.
See [code-font diagnostics](CODE_FONT_SHAPING.md). It measured 32 Latin/Cyrillic
profiles, including color/font boundaries, and inspected real Pandoc output.
Liberation Mono retained the base advance in the tested cases; DejaVu Sans Mono
had extra advance in several shapes/mark combinations even without this filter.
This is an explicit family choice, not a font/Unicode substitution or coordinate
patch. Matching advance alone does not establish correct mixed-style anchors.

### Regression checks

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

`mdgui_code_limit_tests` additionally demonstrates silent truncation with only
the guard disabled, tests sufficient/insufficient printable areas, font size,
orientation, plain/highlighted/nested code, destination preservation and cleanup.
Trusted synthetic boxes test height plus depth at exactly the limit and one
scaled point (1/65536 pt) on either side. A simulated package without the public
hook verifies fail-closed behavior. Set `MDGUI_CODE_LIMIT_ARTIFACTS` to a fresh
existing directory to retain its PDFs and generated Markdown examples.

`mdgui_code_style_cluster_tests` checks cross-style negative controls,
real Pandoc tokenization in Python/C++/Java/JavaScript and a same-token Bash
control. A trusted fixture exercises all 31 standard names, printable ASCII
bases and the known escapes, plus multi-character ASCII bases, and counts successful joins.
An 80-character first argument verifies wrapping without boxing the whole token;
red/bold and blue/italic styles are checked independently. Independent Qt
grapheme boundaries are checked against PDF extraction. Replay tests reject
unsupported nested groups, active quotes and command or
character aliases without losing text. Existing color/font, mapper-canary,
width-boundary and destination-preservation checks remain. Set
`MDGUI_CODE_STYLE_ARTIFACTS` to a fresh existing directory to retain its PDFs.

PDF extraction may introduce whitespace at visual wraps; the Markdown remains
the authoritative source for exact whitespace and physical lines. Text checks
allow Unicode NFC canonical equivalence for combining accents; copying from a
PDF is not a byte-exact source transport. Original code points remain in the
Markdown. A tested combining accent does not establish support for every
emoji/grapheme cluster.
fvextra can split a block between source lines, but all visual fragments of a
single source line must fit on one page. Such oversized lines are now rejected,
not rendered across pages. A multi-page block test does not cover that case.
Extreme indentation beyond the tested cases, unusually wide glyphs and arbitrary
TeX templates require separate cases; no font-size reduction is used as a fallback.
