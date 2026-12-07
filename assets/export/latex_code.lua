-- Trusted header only: original CodeBlock text, attributes and containers stay
-- with Pandoc's escaping/highlighting writer. Never interpolate source as TeX.
assert(FORMAT == 'latex', 'MDGUI code wrapping requires the LaTeX writer')

local options = 'breaklines,breakanywhere,breaknonspaceingroup,'
  .. 'breakautoindent=false,breakindent=1em,'
  .. 'breaksymbolleft={},breaksymbolright={},'
  -- Hidden markers need no character-based measurements (which require x).
  .. 'breaksymbolsepleft=0pt,breaksymbolsepright=0pt,'
  .. 'breaksymbolindentleft=0pt,breaksymbolindentright=0pt,'
  .. 'breakanywheresymbolpre={},breakanywheresymbolpost={},'
  -- Code spaces are cells, not stretchable/shrinkable prose glue. In particular
  -- TeX must not compress leading spaces to squeeze one more glyph on a line.
  .. 'formatcom={\\spaceskip=\\fontdimen2\\font\\relax\\xspaceskip=0pt\\relax'
  .. '\\MDGUICodeCheckWidth\\MDGUICodeCheckGlyphs\\MDGUICodePreserveText}'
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
% Keep original Unicode in PDF ActualText instead of relying on a glyph's
% possibly ambiguous ToUnicode mapping. This is local to code, not prose;
% the engine encodes its own input, with no source interpolation into TeX.
\newcommand{\MDGUICodePreserveText}{\XeTeXgenerateactualtext=1\relax}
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
\cs_if_exist:NF \str_set_convert:Nnnn
  { \PackageError{mdgui}{MDGUI~code~ActualText~encoder~unavailable}
      {Install~a~recent~LaTeX3~kernel.} \csname @@end\endcsname }
% A mixed literal/style cluster can have overlapping extraction boxes even
% when it is on one physical baseline. Give that one cluster its complete
% Unicode replacement, without conflicting inner engine-generated spans.
% Only validated literal data enter the encoder, never original commands.
\str_new:N \l_mdgui_code_actual_hex_str
\cs_new_protected:Npn \MDGUICodeActualStart #1
  {
    \group_begin:
    \str_set_convert:Nnnn \l_mdgui_code_actual_hex_str {#1} {} {utf16/hex}
    \XeTeXgenerateactualtext=0\relax
    \special{pdf:code~/Span~<<~/ActualText~<\l_mdgui_code_actual_hex_str>~>>~BDC}
  }
\cs_new_protected:Npn \MDGUICodeActualEnd
  { \special{pdf:code~EMC} \group_end: }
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
\tl_new:N \l_mdgui_code_literal_source_tl
\bool_new:N \l_mdgui_code_literal_base_bool
% Compare token identity, not meaning: even a command let to a character stays
% opaque. Generate a letter from the first detokenized character only; neither
% the original command nor an active token is expanded or used as a char code.
\prg_new_protected_conditional:Npnn \mdgui_code_if_letter:nN #1#2 { TF }
  {
    \tl_if_eq:enTF { \char_generate:nn {`#1} {11} } {#2}
      { \prg_return_true: } { \prg_return_false: }
  }
\prg_new_protected_conditional:Npnn \mdgui_code_if_literal:N #1 { TF }
  {
    \tl_if_eq:enTF { \token_to_str:N #1 } {#1}
      { \prg_return_true: }
      {
        \exp_args:Ne \mdgui_code_if_letter:nNTF { \str_head:n {#1?} } #1
          { \prg_return_true: } { \prg_return_false: }
      }
  }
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
    \mdgui_code_if_literal:NTF #1
      { \tl_put_right:Nn \l_mdgui_code_run_tl {#1} \mdgui_code_collect: }
      {
        \mdgui_code_if_style:NTF #1
          { \mdgui_code_literal_style:N #1 }
          { \mdgui_code_flush: #1 }
      }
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
% Only standard writer-owned style commands are transparent to this adapter.
% Do not recognize aliases or arbitrary commands by expanding their meanings.
\prg_new_conditional:Npnn \mdgui_code_if_style:N #1 { TF }
  {
    \str_case:nnTF {#1}
      {
        {\AlertTok}{} {\AnnotationTok}{} {\AttributeTok}{} {\BaseNTok}{}
        {\BuiltInTok}{} {\CharTok}{} {\CommentTok}{} {\CommentVarTok}{}
        {\ConstantTok}{} {\ControlFlowTok}{} {\DataTypeTok}{} {\DecValTok}{}
        {\DocumentationTok}{} {\ErrorTok}{} {\ExtensionTok}{} {\FloatTok}{}
        {\FunctionTok}{} {\ImportTok}{} {\InformationTok}{} {\KeywordTok}{}
        {\NormalTok}{} {\OperatorTok}{} {\OtherTok}{} {\PreprocessorTok}{}
        {\RegionMarkerTok}{} {\SpecialCharTok}{} {\SpecialStringTok}{}
        {\StringTok}{} {\VariableTok}{} {\VerbatimStringTok}{} {\WarningTok}{}
      }
      { \prg_return_true: } { \prg_return_false: }
  }
% Literal Unicode bases must retain their actual grapheme class (e.g. LV),
% not the dummy's class. Only the known escapes still use a dummy. A multiple
% character argument is transparent only for validated literals/known escapes.
\tl_new:N \l_mdgui_code_style_base_tl
\tl_new:N \l_mdgui_code_style_leading_tl
\bool_new:N \l_mdgui_code_style_flat_bool
\bool_new:N \l_mdgui_code_style_unicode_bool
% Validate exact tokens without expanding commands, aliases or active tokens.
% Groups/spaces, controls and RI (which need left parity) remain opaque.
\cs_new_protected:Npn \mdgui_code_flat_collect:
  {
    \peek_N_type:TF { \mdgui_code_flat_token:N }
      { \mdgui_code_flat_abort:w }
  }
\cs_new_protected:Npn \mdgui_code_flat_abort:w #1 \q_stop
  { \bool_set_false:N \l_mdgui_code_style_flat_bool }
\cs_new_protected:Npn \mdgui_code_flat_token:N #1
  {
    \tl_if_eq:nnTF {#1} {\q_stop} { }
      {
        \mdgui_code_if_literal:NTF #1
          {
            \bool_lazy_all:nTF
              {
                { \int_compare_p:nNn {`#1} > {32} }
                { \bool_lazy_or_p:nn
                    { \int_compare_p:nNn {`#1} < {127} }
                    { \int_compare_p:nNn {`#1} > {159} } }
                { \bool_lazy_or_p:nn
                    { \int_compare_p:nNn {`#1} < {"1F1E6} }
                    { \int_compare_p:nNn {`#1} > {"1F1FF} } }
              }
              {
                \int_compare:nNnT {`#1} > {126}
                  { \bool_set_true:N \l_mdgui_code_style_unicode_bool }
                \mdgui_code_flat_collect:
              }
              { \mdgui_code_flat_abort:w }
          }
          { \mdgui_code_flat_abort:w }
      }
  }
\prg_new_protected_conditional:Npnn \mdgui_code_if_flat_base:n #1 { TF }
  {
    \bool_set_true:N \l_mdgui_code_style_flat_bool
    \bool_set_false:N \l_mdgui_code_style_unicode_bool
    \mdgui_code_flat_collect: #1 \q_stop
    \bool_if:NTF \l_mdgui_code_style_flat_bool
      {
        \int_compare:nNnTF { \tl_count:n {#1} } > {1}
          {
            \bool_if:NTF \l_mdgui_code_style_unicode_bool
              {
                % Retain the complete last cluster, not its final scalar.
                % Only exact literals reach this mapper; commands stay opaque.
                \tl_clear:N \l_mdgui_code_style_base_tl
                \tl_clear:N \l_mdgui_code_style_leading_tl
                \text_map_inline:nn {#1}
                  {
                    \tl_put_right:Nx \l_mdgui_code_style_leading_tl
                      { \exp_not:V \l_mdgui_code_style_base_tl }
                    \tl_set:Nn \l_mdgui_code_style_base_tl {##1}
                  }
              }
              {
                \tl_set:Nx \l_mdgui_code_style_base_tl
                  { \tl_item:nn {#1} {-1} }
                \tl_set:Nx \l_mdgui_code_style_leading_tl
                  { \tl_range:nnn {#1} {1} {-2} }
              }
            \prg_return_true:
          }
          { \prg_return_false: }
      }
      { \prg_return_false: }
  }
% An encoded argument is a sequence of exact literals and known writer escapes.
% Keep one original unit per logical character. Only the logical string enters
% text_map; an escape uses a dummy with the same grapheme class. Unknown macros,
% aliases, active tokens, spaces, nested groups and context-dependent RI abort.
\bool_new:N \l_mdgui_code_style_encoded_bool
\seq_new:N \l_mdgui_code_style_units_seq
\seq_new:N \l_mdgui_code_style_encoded_leading_seq
\tl_new:N \l_mdgui_code_style_logical_tl
\tl_new:N \l_mdgui_code_style_last_encoded_tl
\tl_new:N \l_mdgui_code_style_unit_tl
\cs_new_protected:Npn \mdgui_code_encoded_collect:
  {
    \peek_N_type:TF { \mdgui_code_encoded_token:N }
      { \mdgui_code_flat_abort:w }
  }
\cs_new_protected:Npn \mdgui_code_encoded_unit:nn #1#2
  {
    \tl_put_right:Nn \l_mdgui_code_style_logical_tl {#1}
    \seq_put_right:Nn \l_mdgui_code_style_units_seq {#2}
    \mdgui_code_encoded_collect:
  }
\cs_new_protected:Npn \mdgui_code_encoded_backslash:n #1
  {
    \tl_if_empty:nTF {#1}
      { \mdgui_code_encoded_unit:nn {a} {\textbackslash{}} }
      { \mdgui_code_flat_abort:w }
  }
\cs_new_protected:Npn \mdgui_code_encoded_token:N #1
  {
    \tl_if_eq:nnTF {#1} {\q_stop} { }
      {
        \mdgui_code_if_escape:NTF #1
          {
            \bool_set_true:N \l_mdgui_code_style_encoded_bool
            \mdgui_code_encoded_unit:nn {a} {#1}
          }
          {
            \str_if_eq:nnTF {#1} {\textbackslash}
              {
                \bool_set_true:N \l_mdgui_code_style_encoded_bool
                \peek_catcode:NTF \c_group_begin_token
                  { \mdgui_code_encoded_backslash:n }
                  { \mdgui_code_flat_abort:w }
              }
              {
                \mdgui_code_if_literal:NTF #1
                  {
                    \bool_lazy_all:nTF
                      {
                        { \int_compare_p:nNn {`#1} > {32} }
                        { \bool_lazy_or_p:nn
                            { \int_compare_p:nNn {`#1} < {127} }
                            { \int_compare_p:nNn {`#1} > {159} } }
                        { \bool_lazy_or_p:nn
                            { \int_compare_p:nNn {`#1} < {"1F1E6} }
                            { \int_compare_p:nNn {`#1} > {"1F1FF} } }
                      }
                      { \mdgui_code_encoded_unit:nn {#1} {#1} }
                      { \mdgui_code_flat_abort:w }
                  }
                  { \mdgui_code_flat_abort:w }
              }
          }
      }
  }
\prg_new_protected_conditional:Npnn \mdgui_code_if_encoded_base:n #1 { TF }
  {
    \bool_set_true:N \l_mdgui_code_style_flat_bool
    \bool_set_false:N \l_mdgui_code_style_encoded_bool
    \seq_clear:N \l_mdgui_code_style_units_seq
    \tl_clear:N \l_mdgui_code_style_logical_tl
    \mdgui_code_encoded_collect: #1 \q_stop
    \bool_lazy_and:nnTF
      { \l_mdgui_code_style_flat_bool } { \l_mdgui_code_style_encoded_bool }
      {
        \seq_clear:N \l_mdgui_code_style_encoded_leading_seq
        \tl_clear:N \l_mdgui_code_style_base_tl
        \tl_clear:N \l_mdgui_code_style_last_encoded_tl
        \exp_args:NV \text_map_inline:nn \l_mdgui_code_style_logical_tl
          {
            \tl_if_empty:NF \l_mdgui_code_style_base_tl
              {
                \seq_put_right:Nx \l_mdgui_code_style_encoded_leading_seq
                  { { \exp_not:V \l_mdgui_code_style_base_tl }
                    { \exp_not:V \l_mdgui_code_style_last_encoded_tl } }
              }
            \tl_set:Nn \l_mdgui_code_style_base_tl {##1}
            \tl_clear:N \l_mdgui_code_style_last_encoded_tl
            \int_step_inline:nn { \tl_count:n {##1} }
              {
                \seq_pop_left:NN \l_mdgui_code_style_units_seq \l_mdgui_code_style_unit_tl
                \tl_put_right:Nx \l_mdgui_code_style_last_encoded_tl
                  { \exp_not:V \l_mdgui_code_style_unit_tl }
              }
          }
        \prg_return_true:
      }
      {
        \bool_set_false:N \l_mdgui_code_style_encoded_bool
        \prg_return_false:
      }
  }
\prg_new_protected_conditional:Npnn \mdgui_code_if_base_token:N #1 { TF }
  {
    \mdgui_code_if_escape:NTF #1
      { \tl_set:Nn \l_mdgui_code_style_base_tl {a} \prg_return_true: }
      {
        \mdgui_code_if_literal:NTF #1
          {
            % RI joining requires preceding parity, which is not known across
            % opaque groups. Do not infer a boundary from just these two styles.
            \bool_lazy_all:nTF
              {
                { \int_compare_p:nNn {`#1} > {32} }
                { ! \int_compare_p:nNn {`#1} = {127} }
                { \bool_lazy_or_p:nn
                    { \int_compare_p:nNn {`#1} < {"1F1E6} }
                    { \int_compare_p:nNn {`#1} > {"1F1FF} } }
              }
              { \tl_set:Nn \l_mdgui_code_style_base_tl {#1} \prg_return_true: }
              { \prg_return_false: }
          }
          { \prg_return_false: }
      }
  }
\prg_new_protected_conditional:Npnn \mdgui_code_if_base:n #1 { TF }
  {
    \tl_if_eq:nnTF {#1} {\textbackslash{}}
      { \tl_set:Nn \l_mdgui_code_style_base_tl {a} \prg_return_true: }
      {
        \tl_if_single_token:nTF {#1}
          {
            \tl_if_head_is_N_type:nTF {#1}
              { \mdgui_code_if_base_token:NTF #1
                  { \prg_return_true: } { \prg_return_false: } }
              { \prg_return_false: }
          }
          { \mdgui_code_if_flat_base:nTF {#1}
              { \prg_return_true: }
              { \mdgui_code_if_encoded_base:nTF {#1}
                  { \prg_return_true: } { \prg_return_false: } } }
      }
  }
\tl_new:N \l_mdgui_code_style_command_tl
\tl_new:N \l_mdgui_code_style_prefix_tl
\tl_new:N \l_mdgui_code_style_mark_command_tl
\tl_new:N \l_mdgui_code_style_arg_tl
\tl_new:N \l_mdgui_code_style_run_tl
\tl_new:N \l_mdgui_code_style_marks_tl
\tl_new:N \l_mdgui_code_style_rest_tl
\tl_new:N \l_mdgui_code_style_output_tl
\tl_new:N \l_mdgui_code_style_leading_output_tl
\tl_new:N \l_mdgui_code_style_cluster_tl
\tl_new:N \l_mdgui_code_style_joined_tl
\tl_new:N \l_mdgui_code_style_empty_tl
\bool_new:N \l_mdgui_code_style_actual_bool
\bool_new:N \l_mdgui_code_style_mixed_bool
% Retain a literal run before a standard style. The identity macro introduces
% neither a font change nor a group; only a successful join uses its output.
% Escaped runs retain their old opaque boundary until separately validated.
\cs_new_protected:Npn \mdgui_code_literal_style:N #1
  {
    \tl_if_empty:NTF \l_mdgui_code_escape_tl
      {
        \tl_set_eq:NN \l_mdgui_code_literal_source_tl \l_mdgui_code_run_tl
        \bool_set_true:N \l_mdgui_code_literal_base_bool
        \bool_set_true:N \l_mdgui_code_style_mixed_bool
        \tl_clear:N \l_mdgui_code_style_joined_tl
        \tl_clear:N \l_mdgui_code_style_empty_tl
        \tl_set:Nn \l_mdgui_code_style_command_tl {\use:n}
        \exp_args:NV \mdgui_code_style_base:n \l_mdgui_code_literal_source_tl #1
      }
      { \mdgui_code_flush: #1 }
  }
% A failed join must use the original literal mapper, not replay the identity
% wrapper as an opaque style argument (which would prevent prefix wrapping).
\cs_new_protected:Npn \mdgui_code_literal_replay:n #1
  {
    \bool_set_false:N \l_mdgui_code_literal_base_bool
    \tl_set:Nx \l_mdgui_code_style_output_tl
      { \exp_not:V \l_mdgui_code_style_empty_tl \exp_not:n {#1} }
    \tl_clear:N \l_mdgui_code_style_empty_tl
    \exp_args:NV \mdgui_code_literal_replay_aux:n \l_mdgui_code_style_output_tl
  }
\cs_new_protected:Npn \mdgui_code_literal_replay_aux:n #1
  {
    \exp_args:NV \text_map_inline:nn \l_mdgui_code_literal_source_tl
      { \mdgui_code_cluster:n {##1} }
    \FV@Break@Scan #1
  }
\cs_new_protected:Npn \mdgui_code_style_pair:
  { \mdgui_code_style_begin: }
\cs_new_protected:Npn \mdgui_code_style_begin:
  {
    \bool_set_false:N \l_mdgui_code_literal_base_bool
    \bool_set_false:N \l_mdgui_code_style_mixed_bool
    \tl_clear:N \l_mdgui_code_style_joined_tl
    \tl_clear:N \l_mdgui_code_style_empty_tl
    \tl_set_eq:NN \l_mdgui_code_style_prefix_tl \l_mdgui_code_style_command_tl
    \peek_catcode:NTF \c_group_begin_token
      { \mdgui_code_style_base:n }
      { \mdgui_code_style_replay:n {} }
  }
\cs_new_protected:Npn \mdgui_code_style_original:n #1
  { \MDGUICodeOriginalAnyToken #1 }
\cs_new_protected:Npn \mdgui_code_style_replay:n #1
  {
    \tl_if_empty:NTF \l_mdgui_code_style_joined_tl
      {
        \bool_if:NTF \l_mdgui_code_literal_base_bool
          { \mdgui_code_literal_replay:n {#1} }
          {
            \tl_if_empty:NTF \l_mdgui_code_style_empty_tl
              {
                \tl_set:Nx \l_mdgui_code_style_output_tl
                  { \exp_not:V \l_mdgui_code_style_prefix_tl \exp_not:n {#1} }
                \exp_args:NV \mdgui_code_style_original:n \l_mdgui_code_style_output_tl
              }
              {
                % Preserve each empty style, then let fvextra reclassify the next
                % token: it may be a new base with a later independent continuation.
                \tl_set:Nx \l_mdgui_code_style_output_tl
                  { \exp_not:V \l_mdgui_code_style_prefix_tl
                      \exp_not:V \l_mdgui_code_style_empty_tl }
                \tl_clear:N \l_mdgui_code_style_empty_tl
                \exp_args:NV \mdgui_code_style_original:n \l_mdgui_code_style_output_tl #1
              }
          }
      }
      {
        \mdgui_code_style_emit_joined:
        \mdgui_code_style_resume_replay:n {#1}
      }
  }
\cs_new_protected:Npn \mdgui_code_style_base:n #1
  {
    \tl_clear:N \l_mdgui_code_style_leading_tl
    \bool_set_false:N \l_mdgui_code_style_encoded_bool
    \tl_set:Nx \l_mdgui_code_style_prefix_tl
      { \exp_not:V \l_mdgui_code_style_command_tl { \exp_not:n {#1} } }
    \mdgui_code_if_base:nTF {#1}
      {
        % Multi-token nonencoded bases are flat literals, except the exact
        % textbackslash{} special case. Single escapes/aliases stay opaque to
        % this Unicode replacement; their mapper's dummy must never be copied.
        \bool_set_false:N \l_mdgui_code_style_actual_bool
        \bool_if:NF \l_mdgui_code_style_encoded_bool
          {
            \tl_if_single_token:nTF {#1}
              {
                \mdgui_code_if_literal:NTF #1
                  { \bool_set_true:N \l_mdgui_code_style_actual_bool } { }
              }
              { \tl_if_eq:nnF {#1} {\textbackslash{}}
                  { \bool_set_true:N \l_mdgui_code_style_actual_bool } }
          }
        \peek_N_type:TF { \mdgui_code_style_next:N }
          { \mdgui_code_style_replay:n {} }
      }
      { \mdgui_code_style_replay:n {} }
  }
\cs_new_protected:Npn \mdgui_code_style_next:N #1
  {
    \mdgui_code_if_style:NTF #1
      {
        \tl_set:Nn \l_mdgui_code_style_mark_command_tl {#1}
        \peek_catcode:NTF \c_group_begin_token
          { \mdgui_code_style_argument:n }
          { \mdgui_code_style_replay:n {#1} }
      }
      {
        \mdgui_code_if_literal:NTF #1
          { \mdgui_code_style_literal:N #1 }
          { \mdgui_code_style_replay:n {#1} }
      }
  }
% A literal after a style may continue its last grapheme. Retain the literal's
% original default style; only the common parent box changes the break boundary.
\cs_new_protected:Npn \mdgui_code_style_literal:N #1
  {
    \tl_set:Nx \l_mdgui_code_style_run_tl
      { \exp_not:V \l_mdgui_code_style_base_tl \exp_not:n {#1} }
    \exp_args:NV \text_map_inline:nn \l_mdgui_code_style_run_tl
      {
        \tl_set:Nn \l_mdgui_code_style_cluster_tl {##1}
        \text_map_break:
      }
    \int_compare:nNnTF { \tl_count:N \l_mdgui_code_style_cluster_tl }
        > { \tl_count:N \l_mdgui_code_style_base_tl }
      {
        \tl_if_empty:NT \l_mdgui_code_style_joined_tl
          {
            \mdgui_code_style_emit_leading:
            \tl_set_eq:NN \l_mdgui_code_style_joined_tl \l_mdgui_code_style_prefix_tl
            \tl_put_right:Nx \l_mdgui_code_style_joined_tl
              { \exp_not:V \l_mdgui_code_style_empty_tl }
            \tl_clear:N \l_mdgui_code_style_empty_tl
          }
        \tl_put_right:Nn \l_mdgui_code_style_joined_tl {#1}
        \bool_set_true:N \l_mdgui_code_style_mixed_bool
        \tl_set_eq:NN \l_mdgui_code_style_base_tl \l_mdgui_code_style_cluster_tl
        \mdgui_code_style_continue:
      }
      { \mdgui_code_style_replay:n {#1} }
  }
\cs_new_protected:Npn \mdgui_code_style_argument:n #1
  {
    \tl_if_empty:nTF {#1}
      { \mdgui_code_style_empty: }
      {
        \tl_set:Nn \l_mdgui_code_style_arg_tl {#1}
        \tl_set_eq:NN \l_mdgui_code_style_run_tl \l_mdgui_code_style_base_tl
        \mdgui_code_style_collect: #1 \q_stop
      }
  }
\cs_new_protected:Npn \mdgui_code_style_empty:
  {
    \tl_if_empty:NTF \l_mdgui_code_style_joined_tl
      { \tl_put_right:Nx \l_mdgui_code_style_empty_tl
          { \exp_not:V \l_mdgui_code_style_mark_command_tl {} } }
      { \tl_put_right:Nx \l_mdgui_code_style_joined_tl
          { \exp_not:V \l_mdgui_code_style_mark_command_tl {} } }
    \mdgui_code_style_continue:
  }
\cs_new_protected:Npn \mdgui_code_style_collect:
  {
    \peek_N_type:TF { \mdgui_code_style_token:N }
      { \mdgui_code_style_finish:w }
  }
\cs_new_protected:Npn \mdgui_code_style_token:N #1
  {
    \mdgui_code_if_literal:NTF #1
      { \tl_put_right:Nn \l_mdgui_code_style_run_tl {#1} \mdgui_code_style_collect: }
      { \mdgui_code_style_finish:w #1 }
  }
\cs_new_protected:Npn \mdgui_code_style_finish:w #1 \q_stop
  {
    % Only literal characters (or a dummy for a known escape) enter the mapper.
    % A nonempty first cluster's tail belongs with the original first token:
    % this includes marks and Hangul, not just ASCII plus Extend. Contextual RI
    % pairs have already been excluded by base validation.
    \exp_args:NV \text_map_inline:nn \l_mdgui_code_style_run_tl
      {
        \tl_set:Nn \l_mdgui_code_style_cluster_tl {##1}
        \tl_set:Nx \l_mdgui_code_style_marks_tl
          { \tl_range:nnn {##1} { \tl_count:N \l_mdgui_code_style_base_tl + 1 } {-1} }
        \text_map_break:
      }
    \tl_if_empty:NTF \l_mdgui_code_style_marks_tl
      { \exp_args:NV \mdgui_code_style_fallback:n \l_mdgui_code_style_arg_tl }
      {
        \tl_if_empty:NT \l_mdgui_code_style_joined_tl
          {
            \mdgui_code_style_emit_leading:
            \tl_set_eq:NN \l_mdgui_code_style_joined_tl \l_mdgui_code_style_prefix_tl
            \tl_put_right:Nx \l_mdgui_code_style_joined_tl
              { \exp_not:V \l_mdgui_code_style_empty_tl }
            \tl_clear:N \l_mdgui_code_style_empty_tl
          }
        \tl_set:Nx \l_mdgui_code_style_rest_tl
          { \tl_range:Nnn \l_mdgui_code_style_arg_tl
              { \tl_count:N \l_mdgui_code_style_marks_tl + 1 } {-1} }
        \tl_put_right:Nx \l_mdgui_code_style_joined_tl
          { \exp_not:V \l_mdgui_code_style_mark_command_tl
              { \exp_not:V \l_mdgui_code_style_marks_tl } }
        \tl_set_eq:NN \l_mdgui_code_style_base_tl \l_mdgui_code_style_cluster_tl
        \tl_if_empty:NTF \l_mdgui_code_style_rest_tl
          { \mdgui_code_style_continue: }
          {
            \mdgui_code_style_emit_joined:
            \exp_args:NV \mdgui_code_style_resume:n \l_mdgui_code_style_rest_tl
          }
      }
  }
% A consumed style containing only continuation characters may be followed by
% another standard style. Keep all fragments as siblings in one checked box.
\cs_new_protected:Npn \mdgui_code_style_continue:
  {
    \peek_N_type:TF { \mdgui_code_style_next:N }
      { \mdgui_code_style_replay:n {} }
  }
\cs_new_protected:Npn \mdgui_code_style_emit_joined:
  {
    \bool_set_false:N \l_mdgui_code_literal_base_bool
    \bool_lazy_and:nnTF
      { \l_mdgui_code_style_actual_bool } { \l_mdgui_code_style_mixed_bool }
      {
        \tl_set:Nx \l_mdgui_code_style_output_tl
          { \exp_not:N \MDGUICodeStyledCluster
              { \exp_not:N \MDGUICodeActualStart
                  { \exp_not:V \l_mdgui_code_style_base_tl }
                \exp_not:V \l_mdgui_code_style_joined_tl
                \exp_not:N \MDGUICodeActualEnd } }
      }
      {
        \tl_set:Nx \l_mdgui_code_style_output_tl
          { \exp_not:N \MDGUICodeStyledCluster
              { \exp_not:V \l_mdgui_code_style_joined_tl } }
      }
    \bool_set_false:N \l_mdgui_code_style_mixed_bool
    \exp_args:NV \mdgui_code_append_cluster:n \l_mdgui_code_style_output_tl
    \tl_clear:N \l_mdgui_code_style_joined_tl
  }
% Snapshot unread tokens before resuming the scanner. Never expand a source
% command, and let a nonextending style begin its own later cluster normally.
\cs_new_protected:Npn \mdgui_code_style_resume_replay:n #1
  { \mdgui_code_style_resume:n {} #1 }
\cs_new_protected:Npn \mdgui_code_style_emit_leading:
  {
    \bool_if:NTF \l_mdgui_code_style_encoded_bool
      {
        \tl_clear:N \l_mdgui_code_style_leading_output_tl
        \seq_map_inline:Nn \l_mdgui_code_style_encoded_leading_seq
          { \mdgui_code_style_encoded_leading:nn ##1 }
        \tl_if_empty:NF \l_mdgui_code_style_leading_output_tl
          {
            \tl_set:Nx \l_mdgui_code_style_output_tl
              { \exp_not:V \l_mdgui_code_style_command_tl
                  { \exp_not:V \l_mdgui_code_style_leading_output_tl } }
            \exp_args:NV \mdgui_code_append_cluster:n \l_mdgui_code_style_output_tl
          }
        \tl_set:Nx \l_mdgui_code_style_prefix_tl
          { \exp_not:V \l_mdgui_code_style_command_tl
              { \exp_not:V \l_mdgui_code_style_last_encoded_tl } }
      }
      { \mdgui_code_style_emit_literal_leading: }
  }
\cs_new_protected:Npn \mdgui_code_style_encoded_leading:nn #1#2
  {
    \tl_if_empty:NF \l_mdgui_code_style_leading_output_tl
      { \tl_put_right:Nn \l_mdgui_code_style_leading_output_tl
          {\FancyVerbBreakAnywhereBreak} }
    % Count logical characters, not the command and its empty group. Width is
    % measured with the original tokens inside the first style's actual font.
    \tl_if_single_token:nF {#1}
      { \tl_put_right:Nn \l_mdgui_code_style_leading_output_tl
          {\MDGUICodeCheckCluster{#2}} }
    \tl_put_right:Nn \l_mdgui_code_style_leading_output_tl {#2}
  }
\cs_new_protected:Npn \mdgui_code_style_emit_literal_leading:
  {
    \tl_if_empty:NF \l_mdgui_code_style_leading_tl
      {
        % Preserve grapheme boundaries in the original style, including
        % multi-point clusters. Never box the complete prefix or word.
        \tl_clear:N \l_mdgui_code_style_leading_output_tl
        \bool_if:NTF \l_mdgui_code_style_unicode_bool
          {
            \exp_args:NV \text_map_inline:nn \l_mdgui_code_style_leading_tl
              { \mdgui_code_style_leading_cluster:n {##1} }
          }
          {
            \tl_map_inline:Nn \l_mdgui_code_style_leading_tl
              { \mdgui_code_style_leading_cluster:n {##1} }
          }
        \tl_set:Nx \l_mdgui_code_style_output_tl
          { \exp_not:V \l_mdgui_code_style_command_tl
              { \exp_not:V \l_mdgui_code_style_leading_output_tl } }
        \exp_args:NV \mdgui_code_append_cluster:n \l_mdgui_code_style_output_tl
        % Only the last original cluster participates in the joined box.
        \tl_set:Nx \l_mdgui_code_style_prefix_tl
          { \exp_not:V \l_mdgui_code_style_command_tl
              { \exp_not:V \l_mdgui_code_style_base_tl } }
      }
  }
\cs_new_protected:Npn \mdgui_code_style_leading_cluster:n #1
  {
    \tl_if_empty:NF \l_mdgui_code_style_leading_output_tl
      { \tl_put_right:Nn \l_mdgui_code_style_leading_output_tl
          {\FancyVerbBreakAnywhereBreak} }
    % This check runs inside the first style's actual font when typeset.
    \tl_if_single_token:nF {#1}
      { \tl_put_right:Nn \l_mdgui_code_style_leading_output_tl
          {\MDGUICodeCheckCluster{#1}} }
    \tl_put_right:Nn \l_mdgui_code_style_leading_output_tl {#1}
  }
\cs_new_protected:Npn \mdgui_code_style_fallback:n #1
  {
    \tl_set:Nx \l_mdgui_code_style_rest_tl
      { \exp_not:V \l_mdgui_code_style_mark_command_tl { \exp_not:n {#1} } }
    \tl_if_empty:NTF \l_mdgui_code_style_joined_tl
      { \exp_args:NV \mdgui_code_style_replay:n \l_mdgui_code_style_rest_tl }
      {
        \mdgui_code_style_emit_joined:
        \exp_args:NV \mdgui_code_style_resume_replay:n \l_mdgui_code_style_rest_tl
      }
  }
\cs_new_protected:Npn \mdgui_code_style_resume:n #1
  {
    \tl_if_empty:nTF {#1} { \FV@Break@Scan }
      {
        % The remainder starts at a known grapheme boundary. Reclassify it so
        % its last cluster can continue into a following standard style too.
        \tl_set_eq:NN \l_mdgui_code_style_command_tl \l_mdgui_code_style_mark_command_tl
        \mdgui_code_style_base:n {#1}
      }
  }
\cs_new_protected:Npn \MDGUICodeAnyToken #1
  {
    % Fancyvrb's active spaces/quotes are formatting tokens, not literal text.
    % Passing them to text_expand would expand their numeric/font arguments.
    \mdgui_code_if_literal:NTF #1
      { \tl_set:Nn \l_mdgui_code_run_tl {#1} \mdgui_code_collect: }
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
                \mdgui_code_if_style:NTF #1
                  {
                    \tl_set:Nn \l_mdgui_code_style_command_tl {#1}
                    \str_if_eq:nnTF {#1} {\ErrorTok}
                      { \mdgui_code_style_pair: } { \mdgui_code_style_begin: }
                  }
                  { \MDGUICodeOriginalAnyToken #1 }
              }
          }
      }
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
