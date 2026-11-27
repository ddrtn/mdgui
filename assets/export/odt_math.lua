-- Fixed code, application-owned data. User TeX is parsed by Pandoc, never run.
assert(FORMAT == 'odt', 'MDGUI editable formulas require the ODT writer')
local directory = pandoc.path.directory(PANDOC_SCRIPT_FILE)
local file = assert(io.open(directory .. '/odt-math.tsv', 'rb'))
local data, readError = file:read(8 * 1024 * 1024 + 1)
file:close()
assert(not readError, readError)
data = data or ''
assert(#data <= 8 * 1024 * 1024, 'Invalid MDGUI ODT math data')
local expected, seen, count = {}, {}, 0
for line in data:gmatch('[^\n]+') do
    local url, marker, display, native, encoded = line:match('^([^\t]+)\t([%w-]+)\t([01])\t([01])\t([^\t]+)$')
    assert(url and not expected[url] and #encoded <= 49152, 'Invalid MDGUI ODT formula')
    assert(not encoded:gsub('%%%x%x', ''):find('[^%w._~-]'), 'Invalid MDGUI TeX encoding')
    local tex = encoded:gsub('%%(%x%x)', function(hex) return string.char(tonumber(hex, 16)) end)
    assert(#tex > 0 and #tex <= 16384, 'Invalid MDGUI TeX length')
    expected[url] = {marker = marker, display = display == '1', native = native == '1', tex = tex}
    count = count + 1
    assert(count <= 128, 'Too many MDGUI formulas')
end
local function image(inline)
    local item = expected[inline.src]
    if not item then return nil end
    assert(not seen[inline.src], 'Duplicate MDGUI formula')
    seen[inline.src] = true
    -- A scaled MicroTeX layout is not a safe size for a native StarMath object.
    if not item.native then return pandoc.Span({inline}, pandoc.Attr(item.marker)) end
    -- Keep both until the package validator confirms an editable object.
    return pandoc.Span({pandoc.Math(item.display and 'DisplayMath' or 'InlineMath', item.tex),
        inline}, pandoc.Attr(item.marker))
end
local function check(document)
    for url in pairs(expected) do assert(seen[url], 'An MDGUI formula was lost') end
    return document
end
return {{Image = image}, {Pandoc = check}}
