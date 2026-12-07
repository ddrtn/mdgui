-- Trusted diagnostic only; never load this filter for application exports.
-- Run after latex_code.lua on a GFM input containing a Unicode code block.
-- A common-box guard distinguishes physical wrapping from PDF extraction's
-- false newline when overlapping marks move backwards on the same baseline.
-- Since b16, literal mixed clusters carry one replacement span. Disable its
-- ActualStart/ActualEnd pair (or use the b15 filter) for the old copy control.
assert(FORMAT == 'latex', 'The literal positioning probe requires LaTeX')

function Pandoc(document)
  local lines = {}
  for shift = 0, 4 do
    lines[#lines + 1] = 'Raw' .. shift .. '_' .. string.rep('A', shift)
      .. string.rep('x\\CommentTok{̒}̣\\StringTok{̒}', 20)
  end
  local hook = [=[\newcount\MDGUIProbeJoins
\ExplSyntaxOn
\cs_new_eq:NN \MDGUIProbeResume \mdgui_code_style_resume:n
\cs_set_protected:Npn \mdgui_code_style_resume:n #1
  {\global\advance\MDGUIProbeJoins by1\relax\MDGUIProbeResume {#1}}
\cs_new_eq:NN \MDGUIProbeBox \MDGUICodeStyledCluster
\cs_set_protected:Npn \MDGUICodeStyledCluster #1
  {
    \tl_if_in:nnF {#1}{\use:n}
      {\tl_if_in:nnF {#1}{\NormalTok}
        {\PackageError{mdgui-test}{Base missing from common box}{}}}
    \tl_if_in:nnF {#1}{\CommentTok}
      {\PackageError{mdgui-test}{First style missing from common box}{}}
    \tl_if_in:nnF {#1}{̣}
      {\PackageError{mdgui-test}{Literal missing from common box}{}}
    \tl_if_in:nnF {#1}{\StringTok}
      {\PackageError{mdgui-test}{Last style missing from common box}{}}
    \MDGUIProbeBox {#1}
  }
\ExplSyntaxOff
]=]
  document.blocks:insert(1, pandoc.RawBlock('latex', hook
    .. '\\begin{Highlighting}[]\n' .. table.concat(lines, '\n')
    .. '\n\\end{Highlighting}\n'
    .. '\\ifnum\\MDGUIProbeJoins=100\\relax\\else'
    .. '\\PackageError{mdgui-test}{Expected 100 complete cluster boxes}{}\\fi\n'))
  return document
end
