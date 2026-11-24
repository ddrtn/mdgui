-- Fixed application filter, enabled only for PDF/XeLaTeX. GFM supplies default
-- column widths, which otherwise become unbounded l/c/r columns in LaTeX.
assert(FORMAT == 'latex', 'MDGUI tables require the LaTeX writer')

local breaks = 0
local hasWords = false
local wordHeader = [=[% MDGUI table word wrapping
\newsavebox{\MDGUITableWordBox}
\newcommand{\MDGUITableWord}[2]{%
\sbox{\MDGUITableWordBox}{#1}%
\ifdim\wd\MDGUITableWordBox>\linewidth
#2%
\else
#1%
\fi}
]=]

local function baseLetter(code)
  return code >= 48 and code <= 57 or code >= 65 and code <= 90
    or code >= 97 and code <= 122 or code >= 0x400 and code <= 0x481
    or code >= 0x48a and code <= 0x52f
end

local function wrapWord(word)
  assert(#word.text <= 16384, 'MDGUI table text exceeds the safe wrapping limit')
  -- Only adjacent Latin/digit/Cyrillic bases are split. Never cut UTF-8 bytes,
  -- combining marks, emoji/ZWJ/RI sequences or scripts with conjunct shaping.
  local parts, start, previous = pandoc.List(), 1, nil
  for index, code in utf8.codes(word.text) do
    if previous and baseLetter(previous) and baseLetter(code) then
      breaks = breaks + 1
      assert(breaks <= 16384, 'MDGUI table text exceeds the safe wrapping limit')
      parts:insert(pandoc.Str(word.text:sub(start, index - 1)))
      local lower = previous >= 97 and previous <= 122
        or previous >= 0x430 and previous <= 0x44f or previous == 0x451
      local upper = code >= 65 and code <= 90 or code >= 0x410 and code <= 0x42f or code == 0x401
      parts:insert(pandoc.RawInline('latex', lower and upper
        and '\\penalty10\\relax{}' or '\\penalty100\\relax{}'))
      start = index
    end
    previous = code
  end
  if start == 1 then return word end
  parts:insert(pandoc.Str(word.text:sub(start)))
  -- Let TeX measure in the real cell/font (including strong/emphasis). Retain
  -- the original writer output, kerning and hyphenation whenever it fits.
  -- Both branches contain Str nodes escaped by Pandoc, never source-owned TeX.
  local result = pandoc.List{pandoc.RawInline('latex', '\\MDGUITableWord{'), word,
    pandoc.RawInline('latex', '}{')}
  result:extend(parts)
  result:insert(pandoc.RawInline('latex', '}'))
  hasWords = true
  return result, false
end

local function wrapCode(code)
  assert(#code.text <= 16384, 'MDGUI table code exceeds the safe wrapping limit')
  -- Keep Unicode sequences intact. A boundary between two printable ASCII
  -- characters cannot bisect a UTF-8 character, combining sequence or emoji.
  -- Pandoc still escapes every source character as Code, never as raw TeX.
  local parts, start = pandoc.List(), 1
  for index = 1, #code.text - 1 do
    local left, right = code.text:byte(index, index + 1)
    if left >= 33 and left <= 126 and right >= 33 and right <= 126 then
      breaks = breaks + 1
      assert(breaks <= 16384, 'MDGUI table code exceeds the safe wrapping limit')
      parts:insert(pandoc.Code(code.text:sub(start, index), code.attr))
      -- Prefer a normal word boundary when the whole identifier fits; split
      -- inside code only when needed, without introducing a printed hyphen.
      parts:insert(pandoc.RawInline('latex', '\\penalty100\\relax{}'))
      start = index + 1
    end
  end
  if start == 1 then return code end
  parts:insert(pandoc.Code(code.text:sub(start), code.attr))
  return parts
end

function Table(table)
  local count = #table.colspecs
  if count == 0 then return table end
  -- Explicit widths belong to the author; do not reinterpret them. The GFM
  -- reader used by MDGUI never supplies positive widths for pipe tables.
  for _, column in ipairs(table.colspecs) do
    if column[2] and column[2] > 0 then return table end
  end
  local columns = {}
  for index, column in ipairs(table.colspecs) do
    columns[index] = {column[1], 1 / count}
  end
  table.colspecs = columns
  -- Do not walk the caption: only table-cell code needs extra break points.
  local function rows(items)
    for _, row in ipairs(items) do
      for _, cell in ipairs(row.cells) do
        cell.contents = pandoc.Div(cell.contents):walk {
          traverse = 'topdown', Str = wrapWord, Code = wrapCode,
          Image = function(image) return image, false end,
          Note = function(note) return note, false end,
          Table = function(nested) return nested, false end
        }.content
      end
    end
  end
  rows(table.head.rows)
  for _, body in ipairs(table.bodies) do
    rows(body.head)
    rows(body.body)
  end
  rows(table.foot.rows)
  return table
end

function Pandoc(document)
  if not hasWords then return document end
  local existing = document.meta['header-includes']
  local includes = not existing and pandoc.MetaList{}
    or (pandoc.utils.type(existing) == 'List' and existing or pandoc.MetaList{existing})
  includes:insert(pandoc.MetaBlocks{pandoc.RawBlock('latex', wordHeader)})
  document.meta['header-includes'] = includes
  return document
end
