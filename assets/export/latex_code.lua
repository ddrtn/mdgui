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

local clusterHeader = [=[\makeatletter
% Run the check when the buffer is typeset, inside Pandoc's actual token font,
% not during scanning (before e.g. CommentTok has selected its italic shape).
% Measure without boxing the output: retain shaping, metrics and extraction.
\newsavebox{\MDGUICodeClusterBox}
\newcommand{\MDGUICodeCheckCluster}[1]{%
\sbox{\MDGUICodeClusterBox}{#1}%
\ifdim\wd\MDGUICodeClusterBox>\linewidth
\PackageError{mdgui}{MDGUI code cluster exceeds line width}%
{Enlarge the code area or reduce nesting. The cluster was not split.}%
\csname @@end\endcsname
\fi}
% A narrowly recognized cross-style cluster must retain both original styles.
% Typeset it once at their common parent, check that same box, then reuse it.
\newsavebox{\MDGUICodeStyledClusterBox}
\newcommand{\MDGUICodeStyledCluster}[1]{%
\sbox{\MDGUICodeStyledClusterBox}{#1}%
\ifdim\wd\MDGUICodeStyledClusterBox>\linewidth
\PackageError{mdgui}{MDGUI code cluster exceeds line width}%
{Enlarge the code area or reduce nesting. The cluster was not split.}%
\csname @@end\endcsname
\fi
\usebox{\MDGUICodeStyledClusterBox}}
% fvextra inserts a discretionary between code points, which also interrupts
% combining-mark shaping. Segment literal runs before adding discretionaries.
% Only the explicit writer escapes below are adapted. Other commands/groups
% remain with fvextra: never expand source-owned tokens.
\ExplSyntaxOn
\cs_if_exist:NF \text_map_inline:nn
  { \PackageError{mdgui}{MDGUI~code~text~mapper~unavailable}
      {Install~a~recent~LaTeX3~kernel.} \csname @@end\endcsname }
\cs_if_exist:NF \text_map_break:
  { \PackageError{mdgui}{MDGUI~code~text~mapper~unavailable}
      {Install~a~recent~LaTeX3~kernel.} \csname @@end\endcsname }
\cs_if_exist:NF \FV@Break@AnyToken
  { \PackageError{mdgui}{MDGUI~code~break~scanner~unavailable}
      {The~fvextra~scanner~is~unavailable.} \csname @@end\endcsname }
% This adapter touches a private scanner entry point. Reject an incompatible
% implementation rather than guessing its token/space contract.
\def\MDGUICodeExpectedAnyToken#1{%
  \ifx\FV@FVSpaceToken#1\relax
    \expandafter\@firstoftwo
  \else
    \expandafter\@secondoftwo
  \fi
    {\let\FV@LastToken=#1\FV@BreakBuffer@Append{#1}\FV@Break@Scan}%
    {\ifx\FV@LastToken\FV@FVSpaceToken
       \expandafter\@firstoftwo
     \else
       \expandafter\@secondoftwo
     \fi
       {\let\FV@LastToken=#1\FV@BreakBuffer@Append{#1}\FV@Break@Scan}%
       {\let\FV@LastToken=#1%
        \FV@BreakBuffer@Append{\FancyVerbBreakAnywhereBreak#1}\FV@Break@Scan}}}
\cs_if_eq:NNF \FV@Break@AnyToken \MDGUICodeExpectedAnyToken
  { \PackageError{mdgui}{MDGUI~code~break~scanner~unavailable}
      {The~fvextra~scanner~contract~has~changed.} \csname @@end\endcsname }
\cs_new_eq:NN \MDGUICodeOriginalAnyToken \FV@Break@AnyToken
\tl_new:N \l_mdgui_code_run_tl
\tl_new:N \l_mdgui_code_escape_tl
\tl_new:N \l_mdgui_code_cluster_tl
% Only these writer-owned, single-character escapes have no arguments and the
% same grapheme class as the dummy base. Never text-expand an arbitrary macro.
\prg_new_conditional:Npnn \mdgui_code_if_escape:N #1 { TF }
  {
    \str_case:nnTF {#1}
      { {\{}{} {\}}{} {\_}{} {\#}{} {\$}{} {\%}{} {\&}{} }
      { \prg_return_true: } { \prg_return_false: }
  }
\cs_new_protected:Npn \mdgui_code_append_cluster:n #1
  {
    \ifx\FV@LastToken\FV@FVSpaceToken
      \FV@BreakBuffer@Append{#1}
    \else
      \FV@BreakBuffer@Append{\FancyVerbBreakAnywhereBreak#1}
    \fi
    \let\FV@LastToken\FV@Undefined
  }
\cs_new_protected:Npn \mdgui_code_cluster:n #1
  {
    \tl_if_empty:NTF \l_mdgui_code_escape_tl
      { \mdgui_code_literal_cluster:n {#1} }
      {
        % Segment a dummy base plus literal marks, then restore the original
        % escape tokens unchanged for output. The mapper never sees the macro.
        \tl_set:Nx \l_mdgui_code_cluster_tl
          { \exp_not:V \l_mdgui_code_escape_tl \tl_tail:n {#1} }
        \tl_clear:N \l_mdgui_code_escape_tl
        % Count the logical characters, not the restored command/group tokens.
        \tl_if_single_token:nTF {#1}
          { \exp_args:NV \mdgui_code_append_cluster:n \l_mdgui_code_cluster_tl }
          { \exp_args:NV \mdgui_code_literal_cluster:n \l_mdgui_code_cluster_tl }
      }
  }
\cs_new_protected:Npn \mdgui_code_literal_cluster:n #1
  {
    % A single code point does not need the additional multi-point guard.
    % In a wrapped paragraph linewidth already excludes continuation indent.
    \tl_if_single_token:nTF {#1}
      { \mdgui_code_append_cluster:n {#1} }
      { \mdgui_code_append_cluster:n {\MDGUICodeCheckCluster{#1}#1} }
  }
\cs_new_protected:Npn \mdgui_code_flush:
  {
    \exp_args:NV \text_map_inline:nn \l_mdgui_code_run_tl
      { \mdgui_code_cluster:n {##1} }
    \FV@Break@Scan
  }
\cs_new_protected:Npn \mdgui_code_collect:
  {
    \peek_N_type:TF { \mdgui_code_collect_token:N } { \mdgui_code_flush: }
  }
\cs_new_protected:Npn \mdgui_code_collect_token:N #1
  {
    \bool_lazy_or:nnTF { \token_if_cs_p:N #1 } { \token_if_active_p:N #1 }
      { \mdgui_code_flush: #1 }
      { \tl_put_right:Nn \l_mdgui_code_run_tl {#1} \mdgui_code_collect: }
  }
% Pandoc terminates this control word with an empty group. Recognize only that
% exact form; replay other groups unchanged through fvextra, without expansion.
\cs_new_protected:Npn \mdgui_code_backslash:
  {
    \peek_catcode:NTF \c_group_begin_token
      { \mdgui_code_backslash_group:n }
      { \MDGUICodeOriginalAnyToken \textbackslash }
  }
\cs_new_protected:Npn \mdgui_code_backslash_group:n #1
  {
    \tl_if_empty:nTF {#1}
      {
        \tl_set:Nn \l_mdgui_code_escape_tl {\textbackslash{}}
        \tl_set:Nn \l_mdgui_code_run_tl {a}
        \mdgui_code_collect:
      }
      { \MDGUICodeOriginalAnyToken \textbackslash {#1} }
  }
% Python strings can split a backslash and its marks into ErrorTok/CommentTok.
% Match only this exact writer-owned pair, without expanding either command.
\tl_new:N \l_mdgui_code_style_arg_tl
\tl_new:N \l_mdgui_code_style_run_tl
\tl_new:N \l_mdgui_code_style_marks_tl
\tl_new:N \l_mdgui_code_style_rest_tl
\tl_new:N \l_mdgui_code_style_output_tl
\cs_new_protected:Npn \mdgui_code_style_pair:
  {
    \peek_catcode:NTF \c_group_begin_token
      { \mdgui_code_style_error:n }
      { \MDGUICodeOriginalAnyToken \ErrorTok }
  }
\cs_new_protected:Npn \mdgui_code_style_error:n #1
  {
    \tl_if_eq:nnTF {#1} {\textbackslash{}}
      {
        \peek_N_type:TF { \mdgui_code_style_next:N }
          { \MDGUICodeOriginalAnyToken \ErrorTok {#1} }
      }
      { \MDGUICodeOriginalAnyToken \ErrorTok {#1} }
  }
\cs_new_protected:Npn \mdgui_code_style_next:N #1
  {
    \str_if_eq:nnTF {#1} {\CommentTok}
      {
        \peek_catcode:NTF \c_group_begin_token
          { \mdgui_code_style_comment:n }
          { \MDGUICodeOriginalAnyToken \ErrorTok {\textbackslash{}} #1 }
      }
      { \MDGUICodeOriginalAnyToken \ErrorTok {\textbackslash{}} #1 }
  }
\cs_new_protected:Npn \mdgui_code_style_comment:n #1
  {
    \tl_set:Nn \l_mdgui_code_style_arg_tl {#1}
    \tl_set:Nn \l_mdgui_code_style_run_tl {a}
    \mdgui_code_style_collect: #1 \q_stop
  }
\cs_new_protected:Npn \mdgui_code_style_collect:
  {
    \peek_N_type:TF { \mdgui_code_style_token:N }
      { \mdgui_code_style_finish:w }
  }
\cs_new_protected:Npn \mdgui_code_style_token:N #1
  {
    \bool_lazy_or:nnTF { \token_if_cs_p:N #1 } { \token_if_active_p:N #1 }
      { \mdgui_code_style_finish:w #1 }
      { \tl_put_right:Nn \l_mdgui_code_style_run_tl {#1} \mdgui_code_style_collect: }
  }
\cs_new_protected:Npn \mdgui_code_style_finish:w #1 \q_stop
  {
    % Only the leading literal run enters the mapper. The dummy cluster's tail
    % is nonempty precisely when it starts with extending marks, not a base.
    \exp_args:NV \text_map_inline:nn \l_mdgui_code_style_run_tl
      {
        \tl_set:Nx \l_mdgui_code_style_marks_tl { \tl_tail:n {##1} }
        \text_map_break:
      }
    \tl_if_empty:NTF \l_mdgui_code_style_marks_tl
      { \exp_args:NV \mdgui_code_style_fallback:n \l_mdgui_code_style_arg_tl }
      {
        \tl_set:Nx \l_mdgui_code_style_rest_tl
          { \tl_range:Nnn \l_mdgui_code_style_arg_tl
              { \tl_count:N \l_mdgui_code_style_marks_tl + 1 } {-1} }
        \tl_set:Nx \l_mdgui_code_style_output_tl
          {
            \exp_not:N \MDGUICodeStyledCluster
              { \exp_not:N \ErrorTok {\exp_not:N \textbackslash{}}
                \exp_not:N \CommentTok {\exp_not:V \l_mdgui_code_style_marks_tl} }
          }
        \exp_args:NV \mdgui_code_append_cluster:n \l_mdgui_code_style_output_tl
        \exp_args:NV \mdgui_code_style_resume:n \l_mdgui_code_style_rest_tl
      }
  }
\cs_new_protected:Npn \mdgui_code_style_fallback:n #1
  { \MDGUICodeOriginalAnyToken \ErrorTok {\textbackslash{}} \CommentTok {#1} }
\cs_new_protected:Npn \mdgui_code_style_resume:n #1
  {
    \tl_if_empty:nTF {#1} { \FV@Break@Scan }
      { \MDGUICodeOriginalAnyToken \CommentTok {#1} }
  }
\cs_new_protected:Npn \MDGUICodeAnyToken #1
  {
    % Fancyvrb's active spaces/quotes are formatting tokens, not literal text.
    % Passing them to text_expand would expand their numeric/font arguments.
    \bool_lazy_or:nnTF { \token_if_cs_p:N #1 } { \token_if_active_p:N #1 }
      {
        \mdgui_code_if_escape:NTF #1
          {
            \tl_set:Nn \l_mdgui_code_escape_tl {#1}
            \tl_set:Nn \l_mdgui_code_run_tl {a}
            \mdgui_code_collect:
          }
          {
            \str_if_eq:nnTF {#1} {\textbackslash}
              { \mdgui_code_backslash: }
              {
                \str_if_eq:nnTF {#1} {\ErrorTok}
                  { \mdgui_code_style_pair: }
                  { \MDGUICodeOriginalAnyToken #1 }
              }
          }
      }
      { \tl_set:Nn \l_mdgui_code_run_tl {#1} \mdgui_code_collect: }
  }
\newcommand{\MDGUICodeEnableClusters}{%
  \cs_set_eq:NN \FV@Break@AnyToken \MDGUICodeAnyToken}
\ExplSyntaxOff
\makeatother
\MDGUICodeEnableClusters
]=]

function Pandoc(document)
  local found = false
  local unicode = false
  document:walk { CodeBlock = function(block)
    found = true
    unicode = unicode or block.text:find('[\128-\255]') ~= nil
  end }
  if not found then return document end
  local existing = document.meta['header-includes']
  local includes = not existing and pandoc.MetaList{}
    or (pandoc.utils.type(existing) == 'List' and existing or pandoc.MetaList{existing})
  includes:insert(pandoc.MetaBlocks{pandoc.RawBlock('latex', header
    .. (unicode and clusterHeader or ''))})
  document.meta['header-includes'] = includes
  return document
end
