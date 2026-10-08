-- Classify original top-level paragraphs before diagram_figures groups figures.
-- The EPUB writer may then move these wrappers into chapter sections/files.
assert(FORMAT == 'epub' or FORMAT == 'epub3', 'MDGUI EPUB paragraphs require the EPUB writer')
local directory = pandoc.path.directory(PANDOC_SCRIPT_FILE)
local file = assert(io.open(directory .. '/diagram-figures.tsv', 'rb'))
local manifest, readError = file:read(1024 * 1024 + 1)
file:close()
assert(not readError, readError)
manifest = manifest or ''
assert(#manifest <= 1024 * 1024, 'MDGUI figure manifest is too large')
local expected, count = {}, 0
for line in manifest:gmatch('[^\n]+') do
    local url, caption, width = line:match('^([^\t]+)\t([^\t]+)\t([^\t]+)$')
    local number = tonumber(width)
    assert(url and caption and not expected[url] and number and number > 0 and number <= 640.01,
        'Invalid MDGUI screen figure manifest')
    expected[url] = caption
    count = count + 1
    assert(count <= 544, 'Too many MDGUI figures')
end

function Pandoc(document)
    local blocks, skipCaption = pandoc.List(), {}
    for index, block in ipairs(document.blocks) do
        if block.t == 'Para' then
            local hasImage = false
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
                block = pandoc.Div({block}, pandoc.Attr('', {'mdgui-paragraph'}))
            end
        end
        blocks:insert(block)
    end
    document.blocks = blocks
    return document
end
