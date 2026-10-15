-- Application-owned data and fixed layout code only; no source TeX is evaluated.
local directory = pandoc.path.directory(PANDOC_SCRIPT_FILE)
local file = assert(io.open(directory .. '/math-images.tsv', 'rb'))
local manifest, readError = file:read(1024 * 1024 + 1)
file:close()
assert(not readError, readError)
manifest = manifest or ''
assert(#manifest <= 1024 * 1024, 'MDGUI math manifest is too large')
local expected, seen, count = {}, {}, 0
for line in manifest:gmatch('[^\n]+') do
    local url, width, height, descent, display = line:match('^([^\t]+)\t([^\t]+)\t([^\t]+)\t([^\t]+)\t([01])$')
    width, height, descent = tonumber(width), tonumber(height), tonumber(descent)
    assert(url and not expected[url] and width and height and descent
        and width > 0 and width <= 16384 and height > 0 and height <= 1024
        and descent >= 0 and descent <= height, 'Invalid MDGUI math manifest')
    expected[url] = {width = width, height = height, descent = descent, display = display == '1'}
    count = count + 1
    assert(count <= 128, 'Too many MDGUI math images')
end

local html = FORMAT == 'html' or FORMAT == 'html5' or FORMAT == 'epub' or FORMAT == 'epub3'
local function image(inline)
    local settings = expected[inline.src]
    if not settings then return nil end
    assert(not seen[inline.src], 'Duplicate MDGUI math image')
    seen[inline.src] = true
    inline.attributes.width = string.format('%.3fpx', settings.width)
    inline.attributes.height = string.format('%.3fpx', settings.height)
    if html then inline.attributes.style = 'vertical-align:middle' end
    if FORMAT == 'latex' and not settings.display then
        return {pandoc.RawInline('latex', string.format('\\raisebox{-%.3fpt}{', settings.descent * 0.75)),
            inline, pandoc.RawInline('latex', '}')}
    end
    return inline
end

local function paragraph(block)
    local inline = #block.content == 1 and block.content[1]
    local settings = inline and inline.t == 'Image' and expected[inline.src]
    if settings and settings.display then
        if html then return pandoc.Div({block}, pandoc.Attr('', {'mdgui-math-display'},
            {style = 'text-align:center'})) end
        if FORMAT == 'latex' then return {pandoc.RawBlock('latex', '\\begin{center}'),
            block, pandoc.RawBlock('latex', '\\end{center}')} end
    end
end

local function check(document)
    for url in pairs(expected) do assert(seen[url], 'An MDGUI math image was lost during parsing') end
    return document
end
return {{Image = image, Para = paragraph}, {Pandoc = check}}
