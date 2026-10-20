-- Trusted header only: original CodeBlock text, attributes and containers stay
-- with Pandoc's escaping/highlighting writer. Never interpolate source as TeX.
assert(FORMAT == 'latex', 'MDGUI code wrapping requires the LaTeX writer')

local options = 'breaklines,breakanywhere,breaknonspaceingroup,'
  .. 'breakautoindent=false,breakindent=1em,'
  .. 'breaksymbolleft={},breaksymbolright={},'
  .. 'breakanywheresymbolpre={},breakanywheresymbolpost={},'
  -- Code spaces are cells, not stretchable/shrinkable prose glue. In particular
  -- TeX must not compress leading spaces to squeeze one more glyph on a line.
  .. 'formatcom={\\spaceskip=\\fontdimen2\\font\\relax\\xspaceskip=0pt\\relax'
  .. '\\MDGUICodeCheckWidth\\MDGUICodeCheckGlyphs}'
local header = [=[\usepackage{fvextra}[2022/11/30]
\makeatletter
\@ifpackagelater{fvextra}{2022/11/30}{}{%
\PackageError{mdgui}{fvextra 1.5 or newer required}{Install a recent fvextra package.}%
\csname @@end\endcsname}
% XeTeX in TeX Live 2021 supports fatal missing-glyph diagnostics. Do not
% silently fall back to warnings on an older engine with a newer fvextra.
\ifnum\XeTeXversion=0
\ifnum\strcmp{\XeTeXrevision}{.999993}<0
\PackageError{mdgui}{XeTeX 0.999993 or newer required}%
{Use a recent XeTeX engine for strict missing-character diagnostics.}%
\csname @@end\endcsname
\fi\fi
% Local to each code environment, including its unwrapped measurement pass.
\newcommand{\MDGUICodeCheckGlyphs}{\tracinglostchars=3\relax}
% formatcom runs after font setup and container margins. Reserve the fixed
% continuation indent plus one actual mono cell, not a guessed character count.
\newcommand{\MDGUICodeCheckWidth}{%
\ifdim\linewidth<\dimexpr1em+\fontdimen2\font\relax
\PackageError{mdgui}{MDGUI code area too narrow}%
{Enlarge the code area or reduce nesting. The font was not reduced.}%
\csname @@end\endcsname
\fi}
% This documented hook surrounds the complete physical source line, including
% all visual wraps. Keep the original formatting and use the measured box once.
\@ifundefined{FancyVerbFormatLine}{%
\PackageError{mdgui}{MDGUI code line guard unavailable}{The formatting hook is unavailable.}%
\csname @@end\endcsname}{%
\newsavebox{\MDGUICodeLineBox}
\let\MDGUICodeFormatLine\FancyVerbFormatLine
\renewcommand{\FancyVerbFormatLine}[1]{%
\sbox{\MDGUICodeLineBox}{\MDGUICodeFormatLine{#1}}%
\ifdim\dimexpr\ht\MDGUICodeLineBox+\dp\MDGUICodeLineBox\relax>\textheight
\PackageError{mdgui}{MDGUI code line exceeds page height}%
{Split the source line or select a larger page. The font was not reduced.}%
\csname @@end\endcsname
\fi
\usebox{\MDGUICodeLineBox}}}
\makeatother
]=]
  .. '\\DefineVerbatimEnvironment{Highlighting}{Verbatim}{commandchars=\\\\\\{\\},'
  .. options .. '}\n'
  -- Plain verbatim must never enable command characters. Environment closing
  -- delimiters and highlighted tokens are still escaped by Pandoc itself.
  .. '\\RecustomVerbatimEnvironment{verbatim}{Verbatim}{commandchars=none,'
  .. options .. '}\n'

function Pandoc(document)
  local found = false
  document:walk { CodeBlock = function() found = true end }
  if not found then return document end
  local existing = document.meta['header-includes']
  local includes = not existing and pandoc.MetaList{}
    or (pandoc.utils.type(existing) == 'List' and existing or pandoc.MetaList{existing})
  includes:insert(pandoc.MetaBlocks{pandoc.RawBlock('latex', header)})
  document.meta['header-includes'] = includes
  return document
end
