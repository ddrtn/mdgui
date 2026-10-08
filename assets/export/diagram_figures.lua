-- Fixed, application-owned filter. No user Lua/TeX is evaluated. Only exact
-- URLs and captions in this job's manifest can become non-floating figures.
if FORMAT ~= 'latex' and FORMAT ~= 'odt' then
    error('MDGUI diagram figures require the LaTeX or ODT writer')
end

local directory = pandoc.path.directory(PANDOC_SCRIPT_FILE)
local file = assert(io.open(directory .. '/diagram-figures.tsv', 'rb'))
local manifest, readError = file:read(1024 * 1024 + 1)
file:close()
assert(not readError, readError)
manifest = manifest or '' -- An empty job manifest is valid for documents without diagrams.
assert(#manifest <= 1024 * 1024, 'MDGUI figure manifest is too large')
local expected, seen, count = {}, {}, 0
for line in manifest:gmatch('[^\n]+') do
    local url, caption = line:match('^([^\t]+)\t([^\t]+)$')
    assert(url and caption and not expected[url], 'Invalid MDGUI figure manifest')
    expected[url] = caption
    count = count + 1
    assert(count <= 544, 'Too many MDGUI figures') -- 32 * (overview + 16 parts).
end

local function paragraph(block)
    return block and (block.t == 'Para' or block.t == 'Plain')
end

local function keepFigures(blocks)
    local result = pandoc.List()
    local index = 1
    while index <= #blocks do
        local image, caption = blocks[index], blocks[index + 1]
        local inline = paragraph(image) and #image.content == 1 and image.content[1]
        local url = inline and inline.t == 'Image' and inline.src
        if url and expected[url] then
            assert(not seen[url], 'Duplicate MDGUI figure')
            assert(paragraph(caption) and #caption.content == 1
                and caption.content[1].t == 'Emph'
                and pandoc.utils.stringify(caption) == expected[url],
                'MDGUI figure caption is missing or changed')
            seen[url] = true
            if FORMAT == 'odt' then
                result:insert(pandoc.Div({image}, pandoc.Attr('', {},
                    {['custom-style'] = 'MDGUIDiagramImage'})))
                result:insert(pandoc.Div({caption}, pandoc.Attr('', {},
                    {['custom-style'] = 'MDGUIDiagramCaption'})))
                index = index + 2
                goto continue
            end
            -- TeX boxes cannot split across pages. Keep AST image/caption nodes:
            -- the normal writer still escapes paths and text, and scales images.
            result:insert(pandoc.RawBlock('latex',
                '\\par\\begingroup\\setbox0=\\vbox{\\begin{minipage}{\\linewidth}\\centering'))
            result:insert(image)
            result:insert(pandoc.RawBlock('latex', '\\par\\smallskip\\footnotesize'))
            result:insert(caption)
            result:insert(pandoc.RawBlock('latex',
                '\\par\\end{minipage}}\n'
                .. '\\ifdim\\dimexpr\\ht0+\\dp0\\relax>\\textheight\n'
                .. '\\PackageError{mdgui}{Diagram with caption exceeds the page text area}'
                .. '{Choose a larger text area or a smaller diagram height.}\n'
                .. '\\csname @@end\\endcsname\n\\fi\n'
                .. '\\box0\\endgroup\\par\\medskip'))
            index = index + 2
        else
            result:insert(blocks[index])
            index = index + 1
        end
        ::continue::
    end
    return result
end

local function checkFigures(document)
    for url in pairs(expected) do
        assert(seen[url], 'An MDGUI figure was not found in the parsed document')
    end
    return document
end

return {{Blocks = keepFigures}, {Pandoc = checkFigures}}
