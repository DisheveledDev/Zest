sub OpenSettings()
    s = NewScreen()
    PutText(s.node, 120, 70, 1000, 60, Txt("settings"))
    s.help = PutText(s.node, 1120, 210, 680, 30, "", m.DIM, 12)
    s.about = PutText(s.node, 120, 930, 1680, 25, Txt("about"), m.DIM, 2)
    s.list = PutList(s.node, 120, 190, 900, 10, [])
    s.list.observeField("itemFocused", "onSetting")
    s.focus = s.list
    s.pick = PickSetting
    s.shown = DrawSettings
    Push(s)
    DrawSettings(s)
end sub
sub DrawSettings(s as object)
    all = []
    p = m.profile
    if p <> invalid
        if m.profiles.count() > 1 then all.push(["switch", Txt("switch_profile"), Txt("switch_help", { name: p.name })])
        choice = p.layout
        if choice = "" then name = Txt("server_choice", { name: Txt(m.layout) }) else name = Txt(choice)
        all.push(["layout", Txt("open_first") + ": " + name, Txt("open_help")])
        name = Txt("as_it_comes")
        if p.audio <> "" then name = LanguageName(p.audio)
        all.push(["audio", Txt("sound") + ": " + name, Txt("sound_help")])
        name = Txt("off")
        now = SubtitleLanguage()
        if now <> "off" then name = LanguageName(now)
        all.push(["subtitles", Txt("subtitles") + ": " + name, Txt("subtitles_help")])
    end if
    all.push(["size", Txt("size") + ": " + Txt(Kept("size", "medium")), Txt("size_help")])
    name = Kept("next", "on")
    help = Txt("next_help")
    if p <> invalid and p.next_episode = false
        name = "off"
        help = Txt("next_off", { name: p.name })
    end if
    all.push(["next", Txt("play_next") + ": " + Txt(name), help])
    all.push(["server", Txt("server") + ": " + m.address, Txt("server_help")])
    all.push(["forget", Txt("forget"), Txt("forget_help")])
    v = CreateObject("roAppInfo").getVersion()
    all.push(["version", Txt("version") + ": " + v, ""])
    at = s.list.itemFocused
    s.all = all
    words = []
    for each x in all
        words.push(x[1])
    end for
    Fill(s.list, words)
    if at > 0 and at < all.count() then s.list.jumpToItem = at else at = 0
    s.help.text = all[at][2]
end sub
function SubtitleLanguage() as string
    if m.profile.subtitles <> "" then return m.profile.subtitles
    return Kept("subtitles", "off")
end function
sub onSetting(e as object)
    s = TopScreen()
    i = e.getData()
    if s.all <> invalid and i >= 0 and i < s.all.count() then s.help.text = s.all[i][2]
end sub
sub PickSetting(s as object, _n as object, i as dynamic)
    what = s.all[i][0]
    if what = "switch"
        Busy(Txt("connecting"))
        Ask({ do: "leave" }, sub(_o as object, _c as object)
                OpenProfiles()
            end sub)
    else if what = "layout"
        values = ["", "library", "categories"]
        PickOne(Txt("open_first"), values, [Txt("server_choice", { name: Txt(m.layout) }), Txt("library"), Txt("categories")], m.profile.layout, "layout")
    else if what = "audio"
        l = LanguageList(m.profile.audio)
        l.values.unshift("")
        l.names.unshift(Txt("as_it_comes"))
        PickOne(Txt("sound"), l.values, l.names, m.profile.audio, "audio")
    else if what = "subtitles"
        now = SubtitleLanguage()
        l = LanguageList(now)
        l.values.unshift("off")
        l.names.unshift(Txt("off"))
        PickOne(Txt("subtitles"), l.values, l.names, now, "subtitles")
    else if what = "size"
        values = ["small", "medium", "large", "largest"]
        names = []
        for each v in values
            names.push(Txt(v))
        end for
        PickOne(Txt("size"), values, names, Kept("size", "medium"), "size")
    else if what = "next"
        if m.profile <> invalid and m.profile.next_episode = false then return
        if Kept("next", "on") = "on" then Keep("next", "off") else Keep("next", "on")
        DrawSettings(s)
    else if what = "forget"
        AskForget()
    end if
end sub
function LanguageList(now as string) as object
    list = []
    for each code in Languages()
        list.push({ code: code, name: LanguageName(code) })
    end for
    if now <> "" and now <> "off" and Languages()[now] = invalid then list.push({ code: now, name: LanguageName(now) })
    list.sortBy("name")
    out = { values: [], names: [] }
    for each x in list
        out.values.push(x.code)
        out.names.push(x.name)
    end for
    return out
end function
sub PickOne(title as string, values as object, names as object, now as string, what as string)
    at = 0
    for i = 0 to values.count() - 1
        if values[i] = now then at = i
    end for
    Choose(title, names, at, sub(i as integer, c as object)
            if c.what = "size" then Keep("size", c.values[i]) else SetProfile(c.what, c.values[i])
            DrawSettings(TopScreen())
        end sub, { values: values, what: what })
end sub
sub AskForget()
    d = CreateObject("roSGNode", "StandardMessageDialog")
    d.title = Txt("forget_sure")
    d.message = [Txt("forget_help")]
    d.buttons = [Txt("cancel"), Txt("forget")]
    Open(d, sub(_d as object, b as integer)
            if b <> 1 then return
            Ask({ do: "forget" }, sub(_o as object, _c as object)
                    m.address = ""
                    m.profile = invalid
                    Setup()
                end sub)
        end sub)
end sub
