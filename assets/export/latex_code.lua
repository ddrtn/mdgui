-- Trusted header only: original CodeBlock text, attributes and containers stay
-- with Pandoc's escaping/highlighting writer. Never interpolate source as TeX.
assert(FORMAT == 'latex', 'MDGUI code wrapping requires the LaTeX writer')

local options = 'breaklines,breakanywhere,breaknonspaceingroup,'
  .. 'breakautoindent=false,breakindent=1em,'
  .. 'breaksymbolleft={},breaksymbolright={},'
  .. 'breakanywheresymbolpre={},breakanywheresymbolpost={},'
  -- Code spaces are cells, not stretchable/shrinkable prose glue. In particular
  -- TeX must not compress leading spaces to squeeze one more glyph on a line.
  .. 'formatcom={\\spaceskip=\\fontdimen2\\font\\relax\\xspaceskip=0pt\\relax}'
local header = [=[\usepackage{fvextra}[2022/11/30]
\makeatletter
\@ifpackagelater{fvextra}{2022/11/30}{}{%
\PackageError{mdgui}{fvextra 1.5 or newer required}{Install a recent fvextra package.}%
\csname @@end\endcsname}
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
