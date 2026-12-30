' A page of posters, a series with its episodes, and one video
sub OpenGrid(name as string, titles as object)
    s = NewScreen()
    PutText(s.node, 90, 56, 1700, 56, name)
    if titles.count() = 0 then PutText(s.node, 90, 200, 1700, 34, Txt("nothing_here"), m.DIM)
    g = Ring(s.node.createChild("MarkupGrid"))
    g.setFields({ itemComponentName: "Card", translation: [80, 150], itemSize: [260, 480], itemSpacing: [40, 16], numColumns: 6, numRows: 2 })
    all = CreateObject("roSGNode", "ContentNode")
    for each t in titles
        all.appendChild(TitleCard(t, m.lib.items[t.ids[0]]))
    end for
    g.content = all
    g.observeField("itemSelected", "onPick")
    s.titles = titles
    s.focus = g
    s.pick = sub(s as object, _n as object, i as dynamic)
            OpenTitle(s.titles[i])
        end sub
    Push(s)
end sub
sub OpenTitle(t as object)
    if t = invalid then return
    if t.series then OpenSeries(t, invalid) else OpenDetails(m.lib.items[t.ids[0]])
end sub
' Seasons in order, with anything not numbered last
function SeasonsOf(t as object) as object
    by = {}
    all = []
    for each id in t.ids
        i = m.lib.items[id]
        if i <> invalid
            k = i.season.toStr()
            if by[k] = invalid
                by[k] = { number: i.season, order: i.season, ids: [], named: false }
                if i.season = 0 then by[k].order = 1000000
                all.push(by[k])
            end if
            by[k].ids.push(id)
            if i.episode > 0 then by[k].named = true
        end if
    end for
    all.sortBy("order")
    return all
end function
sub OpenSeries(t as object, current as object)
    s = NewScreen()
    first = m.lib.items[t.ids[0]]
    s.first = first
    BigPoster(s.node, first, t.name, true, 340)
    s.facts = PutText(s.node, 90, 640, 400, 27, "", m.DIM, 5)
    s.credit = PutText(s.node, 90, 830, 400, 21, "", m.DIM, 7)
    PutText(s.node, 560, 70, 1270, 60, t.name)
    s.summary = PutText(s.node, 560, 156, 1250, 28, "", m.DIM, 3)
    s.seasons = SeasonsOf(t)
    at = 0
    for i = s.seasons.count() - 1 to 0 step -1
        for each id in s.seasons[i].ids
            if current = invalid and m.lib.items[id].watched <> true then at = i
            if current <> invalid and id = current.id then at = i
        end for
    end for
    s.strip = s.node.createChild("Strip")
    s.strip.translation = [560, 286]
    s.strip.room = 1260
    names = []
    for each x in s.seasons
        name = Txt("season", { n: x.number })
        if x.number = 0 then name = Txt("not_numbered")
        if x.number = 0 and x.named then name = Txt("specials")
        names.push(name)
    end for
    s.strip.labels = names
    s.strip.visible = names.count() > 1
    s.strip.observeField("pressed", "onSeason")
    l = Ring(s.node.createChild("MarkupList"))
    top = 370
    if names.count() < 2 then top = 290
    l.setFields({ itemComponentName: "Episode", translation: [550, top], itemSize: [1230, 236], itemSpacing: [0, 8], numRows: 3 })
    l.observeField("itemSelected", "onPick")
    s.list = l
    s.focus = l
    s.keys = function(s as object, key as string) as boolean
            if key = "up" and s.list.isInFocusChain() and s.strip.visible
                s.strip.lit = s.strip.chosen
                Light(s.strip)
                return true
            else if key = "down" and s.strip.hasFocus()
                Light(s.list)
                return true
            end if
            return false
        end function
    s.pick = sub(s as object, _n as object, i as dynamic)
            OpenDetails(m.lib.items[s.season.ids[i]], true)
        end sub
    s.shown = sub(s as object)
            at = s.list.itemFocused
            ShowSeason(s, s.strip.chosen, "")
            if at > 0 then s.list.jumpToItem = at
        end sub
    Push(s)
    want = ""
    if current <> invalid then want = current.id
    ShowSeason(s, at, want)
    Ask({ do: "item.get", params: { item: first.id } }, sub(o as object, c as object)
            if o.problem <> invalid then return
            c.screen.summary.text = o.result.show_summary
            c.screen.facts.text = FactsOf(c.screen.first, o.result, false)
            c.screen.credit.text = CreditOf(o.result)
        end sub)
end sub
sub onSeason(e as object)
    s = TopScreen()
    ShowSeason(s, e.getData(), "")
    Light(s.list)
end sub
sub ShowSeason(s as object, number as integer, want as string)
    s.season = s.seasons[number]
    s.strip.chosen = number
    all = CreateObject("roSGNode", "ContentNode")
    at = 0
    for each id in s.season.ids
        i = m.lib.items[id]
        if i <> invalid
            if id = want then at = all.getChildCount()
            n = CardNode(i, i.title, false, "", FractionOf(i))
            n.artwork = false  ' until the server says which picture it has
            n.addFields({ summary: "", changed: 0 })
            n.detail = EpisodeWords(i, 0)
            all.appendChild(n)
        end if
    end for
    s.list.content = all
    if at > 0 then s.list.jumpToItem = at
    Ask({ do: "season.get", params: { item: s.season.ids[0] } }, sub(o as object, c as object)
            if o.problem <> invalid then return
            facts = {}
            for each f in o.result.episodes
                facts[f.id] = f
            end for
            for each n in c.list.getChildren(-1, 0)
                f = facts[n.item]
                if f <> invalid
                    n.detail = EpisodeWords(m.lib.items[n.item], f.seconds)
                    n.summary = f.summary
                    n.version = f.picture
                    n.artwork = f.picture <> ""
                    n.changed = n.changed + 1
                end if
            end for
        end sub, { list: all })
end sub
' "Episode 3, 12 min left of 42 min, Watched"
function EpisodeWords(i as object, seconds as double) as string
    words = []
    if i.episode > 0
        key = "episode_n"
        if i.last <> invalid and i.last > i.episode then key = "episodes_n"
        words.push(Txt(key, { n: EpisodesOf(i) }))
    end if
    if seconds < 1 and i.duration <> invalid then seconds = i.duration
    whole = LengthText(seconds)
    left = MinutesLeft(i)
    if left > 0 and whole <> ""
        words.push(Txt("min_left_of", { n: left, length: whole }))
    else if left > 0
        words.push(Txt("min_left", { n: left }))
    else if whole <> ""
        words.push(whole)
    end if
    if i.watched = true then words.push(Txt("watched"))
    return words.join(", ")
end function
function BigPoster(parent as object, i as object, name as string, show as boolean, w as integer) as object
    c = parent.createChild("Card")
    c.translation = [80, 80]
    c.width = w + 20
    n = CardNode(i, name, show, "", 0)
    c.itemContent = n
    c.findNode("name").visible = false
    c.findNode("detail").visible = false
    return c
end function
function FactsOf(i as object, d as object, all as boolean) as string
    line = []
    if i.year > 0 then line.push(i.year.toStr())
    if d.certificate <> "" then line.push(d.certificate)
    if all and d.runtime <> invalid and d.runtime > 0 and d.runtime < 10000 then line.push(LengthText(d.runtime * 60))
    lines = []
    if line.count() > 0 then lines.push(line.join(", "))
    if all and d.rating > 0 then lines.push(Txt("rated", { n: OneDecimal(d.rating) }))
    if d.genres.count() > 0 then lines.push(d.genres.join(", "))
    return lines.join(chr(10))
end function
function OneDecimal(x as dynamic) as string
    n = int(x * 10 + 0.5)
    return int(n / 10).toStr() + "." + (n mod 10).toStr()
end function
' The licences ask for this wherever the details are shown.
function CreditOf(d as object) as string
    if d.credit <> true then return ""
    known = { OMDb: "OMDb (CC BY-NC 4.0)", TVmaze: "TVmaze (CC BY-SA 4.0)", Wikipedia: "Wikipedia (CC BY-SA 4.0)", Wikidata: "Wikidata" }
    names = []
    ai = false
    sources = d.sources
    if sources = invalid then sources = ["OMDb"]
    for each x in sources
        if known[x] <> invalid then names.push(known[x])
        if x = "AI" then ai = true
    end for
    text = ""
    if names.count() > 0 then text = Txt("credit", { names: names.join(", ") })
    if ai then text = (text + chr(10) + Txt("credit_ai")).trim()
    return text
end function

sub OpenDetails(i as object, listed = false as boolean)
    if i = invalid then return
    s = NewScreen()
    s.item = i.id
    s.listed = listed
    s.sub = -1
    s.sound = -1
    s.subs = []
    s.sounds = []
    s.poster = BigPoster(s.node, i, i.title, i.show <> "" and i.artwork <> true, 420)
    s.people = PutText(s.node, 90, 750, 420, 23, "", m.DIM, 5)
    s.credit = PutText(s.node, 90, 900, 420, 21, "", m.DIM, 5)
    y = 80
    if i.show <> ""
        PutText(s.node, 620, y, 1200, 30, i.show, m.DIM)
        y = y + 44
    end if
    title = PutText(s.node, 620, y, 1200, 60, i.title, "", 2)
    y = y + title.boundingRect().height + 16
    if i.episode > 0
        key = "season_episode"
        if i.last <> invalid and i.last > 0 then key = "season_episodes"
        PutText(s.node, 620, y, 1200, 28, Txt(key, { s: i.season, e: EpisodesOf(i) }), m.DIM)
        y = y + 44
    end if
    s.facts = PutText(s.node, 620, y, 1200, 28, "", m.DIM, 3)
    s.y = y
    s.summary = PutText(s.node, 620, y, 1200, 28, "", "", 4)
    s.list = PutList(s.node, 610, y, 760, 7, [])
    s.focus = s.list
    s.pick = PickDetail
    s.shown = DrawDetails
    Push(s)
    DrawDetails(s)
    Ask({ do: "item.get", params: { item: i.id } }, sub(o as object, c as object)
            s = c.screen
            if o.problem <> invalid
                Trouble(o)
                return
            end if
            d = o.result
            s.details = d
            s.subs = d.subtitles
            s.sub = SubtitlesFor(s.subs)
            i = m.lib.items[s.item]
            s.facts.text = FactsOf(i, d, true)
            s.summary.text = d.summary
            lines = []
            if d.director <> invalid and d.director <> "" then lines.push(Txt("director", { name: d.director }))
            if d.cast.count() > 0
                some = []
                for each x in d.cast
                    if some.count() < 6 then some.push(x)
                end for
                lines.push(Txt("cast", { names: some.join(", ") }))
            end if
            s.people.text = lines.join(chr(10))
            s.credit.text = CreditOf(d)
            DrawDetails(s)
        end sub)
    ' Which soundtracks there are. This also gets a large file ready before Play is pressed.
    Ask({ do: "tracks", item: i.id }, sub(o as object, c as object)
            if o.problem <> invalid then return
            c.screen.sounds = o.sounds
            c.screen.sound = SoundOf(o.sounds)
            DrawDetails(c.screen)
        end sub)
end sub
function SubtitlesFor(subs as object) as integer
    want = m.profile.subtitles
    if want = "" then want = Kept("subtitles", "off")
    if want = "off" then return -1
    for i = 0 to subs.count() - 1
        if subs[i].language = want then return i
    end for
    return -1
end function
function SoundOf(sounds as object) as integer
    for i = 0 to sounds.count() - 1
        if m.profile.audio <> "" and sounds[i].language = m.profile.audio then return i
    end for
    return 0
end function
' "English", or "English 2" when there are several
function TrackName(list as object, i as integer) as string
    x = list[i]
    n = 1
    for k = 0 to i - 1
        if list[k].language = x.language and list[k].kind = x.kind then n = n + 1
    end for
    name = LanguageName(x.language)
    if x.kind = "forced" or x.kind = "sdh" then name = Txt(x.kind, { name: name })
    if n > 1 then name = name + " " + n.toStr()
    return name
end function
sub DrawDetails(s as object)
    i = m.lib.items[s.item]
    if i = invalid then return
    s.does = []
    words = []
    at = ResumeOf(i)
    if at > 0
        s.does.push("resume")
        words.push(Txt("resume", { time: ClockText(at) }))
        s.does.push("start")
        words.push(Txt("from_start"))
    else
        s.does.push("start")
        words.push(Txt("play"))
    end if
    t = m.lib.titles[s.item]
    if t <> invalid and t.series and not s.listed
        s.does.push("series")
        words.push(Txt("all_episodes"))
    end if
    if s.sounds.count() > 1
        s.does.push("sound")
        words.push(Txt("sound") + ": " + TrackName(s.sounds, s.sound))
    end if
    if s.subs.count() > 0
        name = Txt("off")
        if s.sub >= 0 then name = TrackName(s.subs, s.sub)
        s.does.push("subtitles")
        words.push(Txt("subtitles") + ": " + name)
    end if
    if m.profile.history = true
        s.does.push("mark")
        if i.watched = true or at > 0 then words.push(Txt("mark_new")) else words.push(Txt("mark_watched"))
    end if
    y = s.y
    for each l in [s.facts, s.summary]
        l.translation = [620, y]
        if l.text <> "" then y = y + l.boundingRect().height + 22
    end for
    s.list.translation = [610, y + 6]
    now = s.list.itemFocused
    was = ""
    if s.was <> invalid and now >= 0 and now < s.was.count() then was = s.was[now]
    Fill(s.list, words)
    s.list.numRows = words.count()
    for k = 0 to s.does.count() - 1
        if s.does[k] = was and was <> "start" then s.list.jumpToItem = k
    end for
    s.was = s.does
end sub
sub PickDetail(s as object, _n as object, k as dynamic)
    what = s.does[k]
    i = m.lib.items[s.item]
    if what = "resume"
        PlayFrom(s, ResumeOf(i))
    else if what = "start"
        PlayFrom(s, 0)
    else if what = "series"
        OpenSeries(m.lib.titles[s.item], i)
    else if what = "sound"
        words = []
        for x = 0 to s.sounds.count() - 1
            words.push(TrackName(s.sounds, x))
        end for
        Choose(Txt("sound"), words, s.sound, sub(x as integer, c as object)
                c.page.sound = x
                SetProfile("audio", c.page.sounds[x].language)
                DrawDetails(c.page)
            end sub, { page: s })
    else if what = "subtitles"
        words = [Txt("off")]
        for x = 0 to s.subs.count() - 1
            words.push(TrackName(s.subs, x))
        end for
        Choose(Txt("subtitles"), words, s.sub + 1, sub(x as integer, c as object)
                c.page.sub = x - 1
                language = "off"
                if x > 0 then language = c.page.subs[x - 1].language
                SetProfile("subtitles", language)
                DrawDetails(c.page)
            end sub, { page: s })
    else if what = "mark"
        Busy(Txt("loading"))
        Ask({ do: "progress.set", params: { item: s.item, watched: not (i.watched = true or ResumeOf(i) > 0) } }, sub(o as object, _c as object)
                if o.problem <> invalid
                    Trouble(o)
                    return
                end if
                LoadLibrary(sub(o as object, _c as object)
                        Ready()
                        if o.problem <> invalid then Trouble(o) else DrawDetails(TopScreen())
                    end sub)
            end sub)
    end if
end sub
sub PlayFrom(s as object, from as double)
    sound = -1
    if s.sounds.count() > 0 then sound = s.sounds[s.sound].id
    cues = invalid
    if s.sub >= 0 then cues = { index: s.sub, format: s.subs[s.sub].format }
    OpenPlayer(m.lib.items[s.item], from, sound, cues)
end sub
' A choice that goes with the profile, on every device
sub SetProfile(what as string, value as string)
    if m.profile[what] = value then return
    m.profile[what] = value
    if what = "subtitles" then Keep("subtitles", value)
    p = {}
    p[what] = value
    Ask({ do: "profile.set", params: p })
end sub
