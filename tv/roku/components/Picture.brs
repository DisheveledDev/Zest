' Fills m.poster with the picture of m.top.itemContent, asking the server for it if need be. Shared by everything that shows one.
sub WatchPictures()
    m.api = m.global.api
    m.key = ""
    m.again = false
    m.api.observeFieldScoped("picture", "onPicture")
    m.poster.observeField("loadStatus", "onLoad")
end sub
sub ShowPicture()
    c = m.top.itemContent
    m.key = ""
    m.again = false
    if c.picture <> ""
        m.poster.uri = c.picture
        return
    end if
    m.poster.uri = ""
    if c.artwork then AskPicture()
end sub
sub AskPicture()
    c = m.top.itemContent
    m.key = c.item + c.version
    if c.show then m.key = m.key + "s"
    m.api.ask = { do: "picture", id: 0, key: m.key, item: c.item, show: c.show }
end sub
sub onPicture(e as object)
    o = e.getData()
    if o.key <> m.key or m.key = "" then return
    m.top.itemContent.picture = o.picture
    m.poster.uri = o.picture
end sub
' The file may have made room for newer ones.
sub onLoad()
    if m.poster.loadStatus <> "failed" or m.again or m.top.itemContent = invalid or not m.top.itemContent.artwork then return
    m.again = true
    AskPicture()
end sub
