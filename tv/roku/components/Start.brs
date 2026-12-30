' Pairing, and who is watching
sub Begin()
    Ask({ do: "saved" }, sub(o as object, _c as object)
            m.address = o.base
            if o.saved then OpenProfiles() else Setup()
        end sub)
end sub
sub Setup()
    s = NewScreen()
    logo = s.node.createChild("Poster")
    logo.setFields({ uri: "pkg:/images/logo.png", width: 96, height: 96, translation: [120, 110] })
    PutText(s.node, 236, 128, 600, 52, "Zest")
    PutText(s.node, 120, 260, 800, 60, Txt("pair_title"), "", 2)
    PutText(s.node, 120, 420, 760, 30, Txt("pair_help"), m.DIM, 6)
    PutText(s.node, 120, 640, 760, 30, Txt("pair_help2"), m.DIM, 4)
    s.address = m.address
    s.code = ""
    s.list = PutList(s.node, 1000, 380, 800, 3, [])
    s.focus = s.list
    s.pick = sub(s as object, _n as object, i as dynamic)
            if i = 0
                Keyboard(Txt("address"), Txt("address_help"), s.address, sub(d as object, b as integer)
                        if b = 0 then TopScreen().address = d.text.trim()
                        DrawSetup(TopScreen())
                    end sub)
            else if i = 1
                Keyboard(Txt("code"), Txt("code_help"), s.code, sub(d as object, b as integer)
                        if b = 0 then TopScreen().code = d.text.trim()
                        DrawSetup(TopScreen())
                    end sub)
            else
                Pair(s)
            end if
        end sub
    Only(s)
    DrawSetup(s)
end sub
sub DrawSetup(s as object)
    code = CleanCode(s.code)
    if code <> "" then s.code = mid(code, 1, 4) + "-" + mid(code, 5, 4) + "-" + mid(code, 9, 4) + "-" + mid(code, 13, 4) + "-" + mid(code, 17, 4)
    a = s.address
    c = s.code
    if a = "" then a = Txt("not_entered")
    if c = "" then c = Txt("not_entered")
    Fill(s.list, [Txt("address") + ": " + a, Txt("code") + ": " + c, Txt("pair")])
    at = 2
    if s.code = "" then at = 1
    if s.address = "" then at = 0
    s.list.jumpToItem = at
end sub
sub Pair(s as object)
    if s.address = ""
        Tell(Txt("problem_pair_unreachable"))
        return
    end if
    code = CleanCode(s.code)
    if code = ""
        Tell(Txt("bad_code"))
        return
    end if
    Busy(Txt("connecting"))
    Ask({ do: "pair", address: s.address, code: code }, sub(o as object, _c as object)
            if o.problem = invalid
                m.address = TopScreen().address
                OpenProfiles()
                return
            end if
            Ready()
            why = o.problem
            if why = "refused" then why = "code"
            if why = "unreachable" then why = "pair_unreachable"
            Tell(ProblemText(why))
        end sub)
end sub

sub OpenProfiles()
    m.profile = invalid
    m.lib = invalid
    s = NewScreen()
    s.profiles = []
    Only(s)
    Busy(Txt("connecting"))
    Ask({ do: "profile.list", params: {} }, GotProfiles)
end sub
sub GotProfiles(o as object, c as object)
    s = c.screen
    if o.problem <> invalid
        PutText(s.node, 120, 340, 1400, 34, ProblemText(o.problem), "", 6)
        n = PutList(s.node, 120, 560, 700, 3, [Txt("try_again"), Txt("forget")])
        s.pick = sub(_s as object, _n as object, i as dynamic)
                if i = 0 then OpenProfiles() else AskForget()
            end sub
        s.focus = n
        Ready()
        return
    end if
    m.layout = o.result.layout
    s.profiles = o.result.profiles
    m.profiles = s.profiles
    if s.profiles.count() = 1 and not s.profiles[0].pin
        Use(s.profiles[0], "")
        return
    end if
    PutText(s.node, 0, 190, 1920, 64, Txt("whos_watching")).horizAlign = "center"
    many = s.profiles.count()
    if many > 6 then many = 6
    g = Ring(s.node.createChild("MarkupGrid"))
    g.setFields({ itemComponentName: "Face", itemSize: [260, 350], itemSpacing: [20, 20], numColumns: many, numRows: 1, translation: [(1920 - many * 280 + 20) / 2, 360] })
    all = CreateObject("roSGNode", "ContentNode")
    for each p in s.profiles
        x = all.createChild("ContentNode")
        x.addFields({ detail: "" })
        x.title = p.name
        if p.pin then x.detail = "PIN"
    end for
    g.content = all
    g.observeField("itemSelected", "onPick")
    s.grid = g
    s.list = PutList(s.node, 810, 820, 300, 1, [Txt("settings")])
    s.focus = g
    s.keys = function(s as object, key as string) as boolean
            if key = "down" and s.grid.isInFocusChain()
                Light(s.list)
                return true
            else if key = "up" and s.list.isInFocusChain()
                Light(s.grid)
                return true
            end if
            return false
        end function
    s.pick = sub(s as object, n as object, i as dynamic)
            if n.isSameNode(s.list)
                OpenSettings()
                return
            end if
            p = s.profiles[i]
            if not p.pin
                Use(p, "")
                return
            end if
            s.chosen = p
            d = CreateObject("roSGNode", "StandardPinPadDialog")
            d.title = Txt("pin_for", { name: p.name })
            d.buttons = [Txt("ok"), Txt("cancel")]
            Open(d, sub(d as object, b as integer)
                    if b = 0 then Use(TopScreen().chosen, d.pin)
                end sub)
        end sub
    Ready()
end sub
sub Use(p as object, pin as string)
    Busy(Txt("opening"))
    Ask({ do: "use", profile: p.id, pin: pin }, sub(o as object, c as object)
            if o.problem <> invalid
                Ready()
                Tell(ProblemText(o.problem))
                return
            end if
            m.profile = c.profile
            OpenHome()
        end sub, { profile: p })
end sub
