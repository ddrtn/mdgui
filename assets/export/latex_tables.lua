-- Fixed application filter, enabled only for PDF/XeLaTeX. GFM supplies default
-- column widths, which otherwise become unbounded l/c/r columns in LaTeX.
assert(FORMAT == 'latex', 'MDGUI tables require the LaTeX writer')

local breaks = 0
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
        cell.contents = pandoc.Div(cell.contents):walk {Code = wrapCode}.content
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
