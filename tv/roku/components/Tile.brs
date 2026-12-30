sub init()
    for each x in [["detail", 23]]  ' the system's own sizes are few
        m.top.findNode(x[0]).font.size = x[1]
    end for
    m.name = m.top.findNode("name")
    m.detail = m.top.findNode("detail")
    m.poster = m.top.findNode("poster")
    WatchPictures()
end sub
sub onContent()
    c = m.top.itemContent
    if c = invalid then return
    m.name.text = c.title
    m.detail.text = c.detail
    ShowPicture()
end sub
