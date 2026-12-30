' Plays a video, and then the episodes after it if that is wanted.
sub OpenPlayer(i as object, from as double, sound as integer, cues as object)
    s = NewScreen()
    s.item = i
    s.from = from
    s.sound = sound
    s.want = cues
    s.cues = []
    s.place = { at: 0 }
    s.landed = from <= 0
    s.tries = 0
    s.saved = from
    back = s.node.createChild("Rectangle")
    back.setFields({ width: 1920, height: 1080, color: "0x000000ff" })
    v = s.node.createChild("Video")
    v.setFields({ width: 1920, height: 1080, enableUI: true, notificationInterval: 0.25, visible: false })
    v.observeField("state", "onState")
    v.observeField("position", "onPosition")
    s.video = v
    ' Subtitles: the same words in black around the white ones, so that they can be read over anything
    s.words = []
    size = int(46 * { small: 0.8, medium: 1.0, large: 1.3, largest: 1.7 }[Kept("size", "medium")])
    for each x in [[-3, 0], [3, 0], [0, -3], [0, 3], [2, 2], [-2, -2], [2, -2], [-2, 2], [0, 0]]
        l = s.node.createChild("Label")
        l.font = "font:LargeBoldSystemFont"
        l.font.size = size
        l.setFields({ translation: [110 + x[0], 510 + x[1]], width: 1700, height: 500, horizAlign: "center", vertAlign: "bottom", wrap: true, color: "0x000000ff" })
        s.words.push(l)
    end for
    s.words[8].color = "0xffffffff"
    s.focus = back
    s.back = function(s as object) as boolean
            ClosePlayer(s)
            return true
        end function
    s.stop = ClosePlayer
    Push(s)
    text = Txt("loading")
    if from > 0 then text = Txt("finding_place")
    Busy(text)
    if s.want = invalid and s.sound = -2  ' the episode before went on to this one, so its own subtitles have yet to be found
        Ask({ do: "item.get", params: { item: i.id } }, sub(o as object, c as object)
                s = c.screen
                if o.problem = invalid
                    n = SubtitlesFor(o.result.subtitles)
                    if n >= 0 then s.want = { index: n, format: o.result.subtitles[n].format }
                end if
                GetSubtitles(s)
            end sub)
    else
        GetSubtitles(s)
    end if
end sub
sub GetSubtitles(s as object)
    if s.want = invalid
        GetLink(s)
        return
    end if
    Ask({ do: "subtitles", item: s.item.id, index: s.want.index, format: s.want.format }, sub(o as object, c as object)
            s = c.screen
            if o.cues <> invalid then s.cues = o.cues
            s.lost = s.cues.count() = 0
            GetLink(s)
        end sub)
end sub
sub GetLink(s as object)
    language = m.profile.audio
    Ask({ do: "play", item: s.item.id, sound: s.sound, language: language }, sub(o as object, c as object)
            s = c.screen
            if o.preparing = true
                m.top.findNode("busytext").text = Txt("preparing")
                return
            end if
            if o.problem <> invalid
                NoPlay(s, o.problem)
                return
            end if
            s.seconds = o.seconds
            content = CreateObject("roSGNode", "ContentNode")
            content.url = o.url
            content.streamFormat = "hls"
            content.title = s.item.title
            if s.from > 0 then content.playStart = int(s.from)
            m.api.ask = { do: "playing", id: 0, on: true }
            s.video.content = content
            s.video.control = "play"
        end sub)
end sub
sub onState(e as object)
    s = TopScreen()
    if s.video = invalid or not e.getRoSGNode().isSameNode(s.video) then return
    state = e.getData()
    if state = "playing"
        s.video.visible = true
        s.focus = s.video
        Ready()
        if s.lost = true
            s.lost = false
            Tell(Txt("no_subtitles"))
        end if
    else if state = "error"
        ' A link ends if it is left for long enough, or if the server starts again. Another carries on from here.
        at = s.video.position
        if at > 0 and s.landed then s.from = at
        s.tries = s.tries + 1
        if s.tries < 3 and (at > 0 or s.tries = 1)
            s.landed = false
            Busy(Txt("loading"))
            GetLink(s)
        else
            NoPlay(s, "player")
        end if
    else if state = "finished"
        Save(s, s.seconds)
        n = NextOf(s.item)
        if n = invalid then ClosePlayer(s) else OfferNext(s, n)
    end if
end sub
sub onPosition(e as object)
    s = TopScreen()
    if s.video = invalid or s.next <> invalid then return
    at = e.getData()
    if not s.landed
        if at > s.from - 10
            s.landed = true
        else if s.asked <> true and at > 0
            s.asked = true  ' it began at the start after all
            s.video.seek = s.from
        else if at > 60
            s.landed = true
        end if
    end if
    if s.landed and abs(at - s.saved) >= 10
        Save(s, at)
        s.tries = 0
    end if
    if s.cues.count() > 0 then ShowWords(s, CueAt(s.cues, at, s.place))
end sub
sub ShowWords(s as object, words as string)
    if words = s.words[8].text then return
    for each l in s.words
        l.text = words
    end for
end sub
sub Save(s as object, at as double)
    s.saved = at
    if m.profile.history <> true or s.seconds = invalid or s.seconds <= 0 then return
    Ask({ do: "progress.set", params: { item: s.item.id, position: at, duration: s.seconds } })
end sub
sub ClosePlayer(s as object)
    if s.timer <> invalid then s.timer.control = "stop"
    if s.next = invalid and s.landed and s.video.position > 0 and s.video.state <> "finished" then Save(s, s.video.position)
    s.video.control = "stop"
    m.api.ask = { do: "playing", id: 0, on: false }
    m.busy.visible = false
    Pop()
    LoadLibrary(sub(o as object, _c as object)
            t = TopScreen()
            if o.problem = "choose_profile"
                OpenProfiles()
            else if o.problem = invalid and t.shown <> invalid
                f = t.shown
                f(t)
            end if
        end sub)
end sub
sub NoPlay(s as object, why as string)
    s.video.control = "stop"
    s.video.visible = false
    Ready()
    if why = "choose_profile"
        OpenProfiles()
        return
    end if
    ShowWords(s, "")
    PutText(s.node, 360, 400, 1200, 34, ProblemText(why), "", 5)
    l = PutList(s.node, 360, 600, 500, 1, [Txt("close")])
    s.pick = sub(s as object, _n as object, _i as dynamic)
            ClosePlayer(s)
        end sub
    Light(l)
end sub
' The episode to go on to, if both this TV and the profile are set to
function NextOf(i as object) as object
    if Kept("next", "on") <> "on" or m.profile.next_episode = false then return invalid
    t = m.lib.titles[i.id]
    if t = invalid or not t.series then return invalid
    all = []
    for each id in t.ids
        if m.lib.items[id] <> invalid then all.push(m.lib.items[id])
    end for
    return EpisodeAfter(all, i)
end function
sub OfferNext(s as object, n as object)
    s.next = n
    s.video.visible = false
    ShowWords(s, "")
    BigPoster(s.node, n, n.title, n.artwork <> true, 300).translation = [380, 260]
    PutText(s.node, 760, 300, 900, 30, Txt("next_episode"), m.DIM)
    PutText(s.node, 760, 346, 900, 56, n.title, "", 2)
    PutText(s.node, 760, 490, 900, 30, Txt("season_episode", { s: n.season, e: EpisodesOf(n) }), m.DIM)
    s.count = PutText(s.node, 760, 540, 900, 30, Txt("starts_in", { n: 10 }), m.DIM)
    s.left = 10
    l = PutList(s.node, 750, 610, 500, 2, [Txt("play_now"), Txt("cancel")])
    s.pick = sub(s as object, _n as object, i as dynamic)
            if i = 0 then GoOn(s) else ClosePlayer(s)
        end sub
    s.timer = s.node.createChild("Timer")
    s.timer.setFields({ duration: 1, repeat: true })
    s.timer.observeField("fire", "onSecond")
    s.timer.control = "start"
    Light(l)
end sub
sub onSecond()
    s = TopScreen()
    if s.next = invalid then return
    s.left = s.left - 1
    if s.left <= 0 then GoOn(s)
    if s.left = 1 then s.count.text = Txt("starts_in_one") else s.count.text = Txt("starts_in", { n: s.left })
end sub
sub GoOn(s as object)
    s.timer.control = "stop"
    s.video.control = "stop"
    n = s.next
    m.stack.pop()
    s.closed = true
    m.screens.removeChild(s.node)
    OpenPlayer(n, ResumeOf(n), -2, invalid)
end sub
