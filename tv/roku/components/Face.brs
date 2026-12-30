sub init()
    for each x in [["name", 30], ["pin", 23]]  ' the system's own sizes are few
        m.top.findNode(x[0]).font.size = x[1]
    end for
end sub
sub onContent()
    c = m.top.itemContent
    if c = invalid then return
    m.top.findNode("letter").text = ucase(left(c.title, 1))
    m.top.findNode("name").text = c.title
    m.top.findNode("pin").text = c.detail
end sub
