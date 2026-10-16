-- Fixed application filter. Only validated numbers enter the generated TeX;
-- the original paragraph inlines are escaped by Pandoc's normal writer.
assert(FORMAT == 'latex', 'MDGUI paragraphs require the LaTeX writer')
local directory = pandoc.path.directory(PANDOC_SCRIPT_FILE)
local function readLimited(name, limit)
  local file = assert(io.open(directory .. '/' .. name, 'rb'))
  local bytes, readError = file:read(limit + 1)
  file:close()
  assert(not readError, readError)
  bytes = bytes or ''
  assert(#bytes <= limit, 'MDGUI paragraph input is too large')
  return bytes
end
local settings = readLimited('paragraph-style.tsv', 256)
local styled = settings ~= 'disabled\n'
local alignment, indent, before, after, spacing = settings:match(
  '^(%a+)\t(%d+%.%d+)\t(%d+%.%d+)\t(%d+%.%d+)\t(%d+%.%d+)\n$')
local commands = {
  left = '\\raggedright', center = '\\centering', right = '\\raggedleft',
  justify = '\\leftskip=0pt\\rightskip=0pt\\parfillskip=0pt plus 1fil'
}
assert(not styled or commands[alignment], 'Invalid MDGUI paragraph alignment')
local function bounded(value, minimum, maximum)
  local number = tonumber(value)
  return number and number >= minimum and number <= maximum
end
assert(not styled or (bounded(indent, 0, 30) and bounded(before, 0, 72)
  and bounded(after, 0, 72) and bounded(spacing, 1, 3)), 'Invalid MDGUI paragraph numbers')
local expected, count = {}, 0
for line in readLimited('diagram-figures.tsv', 1024 * 1024):gmatch('[^\n]+') do
  local url, caption = line:match('^([^\t]+)\t([^\t]+)$')
  assert(url and caption and not expected[url], 'Invalid MDGUI figure manifest')
  expected[url] = caption
  count = count + 1
  assert(count <= 544, 'Too many MDGUI figures')
end

function Pandoc(document)
  local blocks, skipCaption = pandoc.List(), {}
  for index, block in ipairs(document.blocks) do
    local hasImage = false
    if block.t == 'Para' then
      block:walk { Image = function() hasImage = true end }
      local image = #block.content == 1 and block.content[1]
      if image and image.t == 'Image' and expected[image.src] then
        local caption = document.blocks[index + 1]
        assert(caption and caption.t == 'Para' and #caption.content == 1
          and caption.content[1].t == 'Emph'
          and pandoc.utils.stringify(caption) == expected[image.src],
          'MDGUI figure caption is missing or changed')
        skipCaption[index + 1] = true
      end
      if not hasImage and not skipCaption[index] then
        -- Not a minipage/vbox: long paragraphs may flow across physical pages.
        -- Explicit horizontal space also works immediately after a heading.
        -- TeX's last line-breaking pass may stretch spaces instead of letting
        -- an ordinary word escape the margin. Keep earlier passes unchanged;
        -- do not guess a document language or insert arbitrary word hyphens.
        local prefix = '\\par\\begingroup\n\\setlength{\\emergencystretch}{\\linewidth}'
        local suffix = '\\par\\endgroup'
        if styled then
          prefix = prefix .. '\n' .. commands[alignment]
            .. '\n\\setlength{\\parindent}{0pt}\\setlength{\\parskip}{0pt}\n'
            .. '\\linespread{' .. spacing .. '}\\selectfont\n'
            .. '\\vspace{' .. before .. 'pt}'
          suffix = '\\par\\vspace{' .. after .. 'pt}\\endgroup'
        end
        blocks:insert(pandoc.RawBlock('latex', prefix))
        -- An inline prefix cannot be separated from the text by the writer's
        -- blank lines between RawBlock and Para nodes.
        if styled then
          block.content:insert(1, pandoc.RawInline('latex', '\\noindent\\hspace*{' .. indent .. 'mm}'))
        end
        blocks:insert(block)
        blocks:insert(pandoc.RawBlock('latex', suffix))
      else
        blocks:insert(block)
      end
    else
      blocks:insert(block)
    end
  end
  document.blocks = blocks
  return document
end
