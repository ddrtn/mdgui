-- Keep paragraph styles intact; apply a character style before paragraph/figure filters.
assert(FORMAT == 'odt', 'MDGUI ODT text requires the ODT writer')
local directory = pandoc.path.directory(PANDOC_SCRIPT_FILE)
local file = assert(io.open(directory .. '/diagram-figures.tsv', 'rb'))
local manifest, readError = file:read(1024 * 1024 + 1)
file:close()
assert(not readError, readError)
manifest = manifest or ''
assert(#manifest <= 1024 * 1024, 'MDGUI figure manifest is too large')
local expected, count = {}, 0
for line in manifest:gmatch('[^\n]+') do
    local url, caption = line:match('^([^\t]+)\t([^\t]+)$')
    assert(url and caption and not expected[url], 'Invalid MDGUI figure manifest')
    expected[url] = caption
    count = count + 1
    assert(count <= 544, 'Too many MDGUI figures')
end

function Pandoc(document)
    local skipCaption, spans = {}, 0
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
                block.content = {pandoc.Span(block.content,
                    pandoc.Attr('', {}, {['custom-style'] = 'MDGUIBodyText'}))}
                spans = spans + 1
                assert(spans <= 100000, 'Too many MDGUI text spans')
                document.blocks[index] = block
            end
        end
    end
    -- Fail closed if an older writer silently drops custom character styles.
    local output = assert(io.open(directory .. '/odt-text-count.txt', 'wb'))
    assert(output:write(tostring(spans)))
    assert(output:close())
    return document
end
