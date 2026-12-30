sub init()
    for each x in [["name", 25], ["detail", 22]]  ' the system's own sizes are few
        m.top.findNode(x[0]).font.size = x[1]
    end for
    for each id in ["back", "cover", "poster", "track", "done", "name", "detail"]
        m[id] = m.top.findNode(id)
    end for
    WatchPictures()
end sub
sub onSize()
    w = m.top.width - 20
    if w <= 0 then return
    h = int(w * 1.5)
    m.back.setFields({ width: w, height: h })
    m.cover.width = w - 32
    m.poster.setFields({ width: w, height: h, loadWidth: w, loadHeight: h })
    m.track.setFields({ width: w - 28, translation: [24, h - 10] })
    m.done.translation = [24, h - 10]
    m.name.setFields({ width: w, translation: [10, h + 20] })
    m.detail.setFields({ width: w, translation: [10, h + 82] })
    onContent()
end sub
sub onContent()
    c = m.top.itemContent
    if c = invalid or m.top.width = 0 then return
    m.back.color = ["0x1f4e5fff", "0x6b3a2aff", "0x3d5a45ff", "0x5b3b57ff", "0x3a4a78ff", "0x6a5227ff"][c.ink]
    m.cover.text = c.title
    m.name.text = c.title
    m.detail.text = c.detail
    m.track.visible = c.fraction > 0
    m.done.visible = c.fraction > 0
    m.done.width = (m.top.width - 48) * c.fraction
    ShowPicture()
end sub
