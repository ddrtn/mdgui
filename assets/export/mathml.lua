-- Application data only. Pandoc parses math; user Lua/JS/TeX is never executed.
assert(FORMAT == 'html' or FORMAT == 'html5' or FORMAT == 'epub' or FORMAT == 'epub3',
    'MDGUI MathML requires HTML/EPUB')
local file = assert(io.open(pandoc.path.directory(PANDOC_SCRIPT_FILE) .. '/mathml-math.tsv', 'rb'))
local data, err = file:read(8 * 1024 * 1024 + 1)
file:close()
assert(not err, err)
data = data or ''
assert(#data <= 8 * 1024 * 1024, 'MDGUI MathML data too large')
local expected, seen, count = {}, {}, 0
for line in data:gmatch('[^\n]+') do
    local url, marker, name, display, encoded, source64 = line:match(
        '^([^\t]+)\t([%w-]+)\t([%w-]+)\t([01])\t([^\t]+)\t([A-Za-z0-9+/=]+)$')
    assert(url and not expected[url] and #encoded <= 49152, 'Invalid MDGUI MathML record')
    assert(not encoded:gsub('%%%x%x', ''):find('[^%w._~-]'), 'Invalid TeX encoding')
    local tex = encoded:gsub('%%(%x%x)', function(h) return string.char(tonumber(h, 16)) end)
    assert(#tex <= 16384 and #tex > 0, 'Invalid TeX length')
    expected[url] = {marker=marker, name=name, display=display=='1', tex=tex, source64=source64}
    count = count + 1
    assert(count <= 128, 'Too many MDGUI formulas')
end
local function image(inline)
    local f = expected[inline.src]
    if not f then return nil end
    assert(not seen[inline.src], 'Duplicate MDGUI formula')
    seen[inline.src] = true
    local equation = pandoc.Math(f.display and 'DisplayMath' or 'InlineMath', f.tex)
    local ok, probe = pcall(function()
        return pandoc.write(pandoc.Pandoc({pandoc.Plain({equation})}), 'html5',
                            pandoc.WriterOptions({html_math_method='mathml'}))
    end)
    local native = ok and probe:find('<math[%s>]') ~= nil
    local contents = {}
    if native then
        contents[#contents+1] = pandoc.Span({equation}, pandoc.Attr('', {'mdgui-math-native'}, {tabindex='0'}))
    end
    local backup_attributes = {}
    if not native then backup_attributes.tabindex = '0' end
    if f.display and (FORMAT == 'epub' or FORMAT == 'epub3') then
        -- MuPDF measures images against the remaining block height before
        -- deciding on a page break. Reserve their full height in the PNG box.
        local height = tonumber((inline.attributes.height or ''):match('^([0-9.]+)px$'))
        assert(height and height > 0 and height <= 1024, 'Invalid MDGUI PNG height')
        backup_attributes.style = 'height:' .. (math.ceil(height) + 2) .. 'px;line-height:0'
        inline.attributes.style = 'vertical-align:top'
    end
    contents[#contents+1] = pandoc.Span({inline}, pandoc.Attr('', {'mdgui-math-png'}, backup_attributes))
    local classes = {'mdgui-math'}
    if f.display then classes[#classes+1] = 'mdgui-math-display' end
    return {pandoc.RawInline('html', '<!--'..f.marker..'-begin-->'),
        pandoc.Span(contents, pandoc.Attr('mdgui-'..f.name, classes,
            {['data-mdgui-mode']=native and 'mathml' or 'png', ['data-mdgui-source64']=f.source64})),
        pandoc.RawInline('html', '<!--'..f.marker..'-end-->')}
end
local function check(document)
    for url in pairs(expected) do assert(seen[url], 'Lost MDGUI formula') end
    return document
end
local function math_table(block)
    local contains_math = false
    block:walk({Span=function(span)
        if span.attributes['data-mdgui-source64'] and span.identifier:match('^mdgui%-formula%-%d+$') then
            contains_math = true
        end
    end})
    if contains_math then
        block.classes:insert('mdgui-math-table')
        return block
    end
end
return {{Image=image}, {Table=math_table, Pandoc=check}}
