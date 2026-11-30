-- Only MDGUI-prepared PNG formulas inside table cells. No document scripts.
assert(FORMAT == 'epub' or FORMAT == 'epub3', 'MDGUI PNG table layout requires EPUB')

function Table(block)
    local contains_math = false
    local function wrap(image)
        if not image.classes:includes('mdgui-math-image') then return nil end
        contains_math = true
        return pandoc.Span({image}, pandoc.Attr('', {'mdgui-png-math-scroll'},
            {tabindex='0', role='group', ['aria-label']='Формула, горизонтальная прокрутка'})), false
    end
    local function rows(items)
        for _, row in ipairs(items) do
            for _, cell in ipairs(row.cells) do
                cell.contents = pandoc.Div(cell.contents):walk {
                    traverse = 'topdown', Image = wrap,
                    Table = function(nested) return nested, false end,
                    Note = function(note) return note, false end
                }.content
            end
        end
    end
    rows(block.head.rows)
    for _, body in ipairs(block.bodies) do
        rows(body.head)
        rows(body.body)
    end
    rows(block.foot.rows)
    if contains_math then
        block.classes:insert('mdgui-png-math-table')
        return block
    end
end
