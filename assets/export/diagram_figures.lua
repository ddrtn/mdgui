-- Fixed, application-owned filter. No user Lua/TeX is evaluated. Only exact
-- URLs and captions in this job's manifest can become non-floating figures.
local ebook = FORMAT == 'epub' or FORMAT == 'epub3' or FORMAT == 'fb2'
if FORMAT ~= 'latex' and FORMAT ~= 'odt' and not ebook then
    error('MDGUI diagram figures require the LaTeX, ODT, EPUB or FB2 writer')
end

local directory = pandoc.path.directory(PANDOC_SCRIPT_FILE)
local file = assert(io.open(directory .. '/diagram-figures.tsv', 'rb'))
local manifest, readError = file:read(1024 * 1024 + 1)
file:close()
assert(not readError, readError)
manifest = manifest or '' -- An empty job manifest is valid for documents without diagrams.
assert(#manifest <= 1024 * 1024, 'MDGUI figure manifest is too large')
local expected, widths, seen, count = {}, {}, {}, 0
for line in manifest:gmatch('[^\n]+') do
    local url, caption, width = line:match('^([^\t]+)\t([^\t]+)\t([^\t]+)$')
    if not url then url, caption = line:match('^([^\t]+)\t([^\t]+)$') end
    assert(url and caption and not expected[url], 'Invalid MDGUI figure manifest')
    if ebook then
        width = tonumber(width)
        assert(width and width > 0 and width <= 640.01, 'Invalid MDGUI screen width')
        widths[url] = width
    else
        assert(not width, 'Unexpected MDGUI screen width')
    end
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
            if ebook then
                if FORMAT == 'fb2' then
                    -- FB2 has no portable CSS sizing or keep-with-caption style.
                    result:insert(image)
                    result:insert(caption)
                else
                    inline.attributes.width = tostring(widths[url]) .. 'px'
                    result:insert(pandoc.Div({image,
                        pandoc.Div({caption}, pandoc.Attr('', {'mdgui-diagram-caption'}))},
                        pandoc.Attr('', {'mdgui-diagram'})))
                end
                index = index + 2
                goto continue
            end
            if FORMAT == 'odt' then
                -- A keep-with-next chain can be broken by Writer when a heading
                -- precedes a tall figure. One unsplittable paragraph keeps the
                -- image and its caption together even in that case.
                local content = pandoc.List{inline, pandoc.LineBreak(),
                    pandoc.Span(caption.content, pandoc.Attr('', {},
                        {['custom-style'] = 'MDGUIDiagramCaptionText'}))}
                result:insert(pandoc.Div({pandoc.Para(content)}, pandoc.Attr('', {},
                    {['custom-style'] = 'MDGUIDiagramImage'})))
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
