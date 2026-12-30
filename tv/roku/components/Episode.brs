sub init()
    for each x in [["number", 23], ["name", 30], ["summary", 25]]  ' the system's own sizes are few
        m.top.findNode(x[0]).font.size = x[1]
    end for
    for each id in ["poster", "track", "done", "number", "name", "summary"]
        m[id] = m.top.findNode(id)
    end for
    WatchPictures()
end sub
sub onContent()
    if m.content <> invalid then m.content.unobserveFieldScoped("changed")
    m.content = m.top.itemContent
    if m.content = invalid then return
    m.content.observeFieldScoped("changed", "draw")  ' what happens in it arrives after the list is shown
    draw()
end sub
sub draw()
    c = m.top.itemContent
    m.number.text = c.detail
    m.name.text = c.title
    m.summary.text = c.summary
    m.track.visible = c.fraction > 0
    m.done.visible = c.fraction > 0
    m.done.width = 356 * c.fraction
    ShowPicture()
end sub
