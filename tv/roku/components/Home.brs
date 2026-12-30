' The Library and Categories tabs, and the way to search and settings
sub OpenHome()
    s = NewScreen()
    s.home = true
    logo = s.node.createChild("Poster")
    logo.setFields({ uri: "pkg:/images/logo.png", width: 64, height: 64, translation: [90, 44] })
    s.tabs = s.node.createChild("Strip")
    s.tabs.translation = [190, 44]
    s.tabs.labels = [Txt("library"), Txt("categories"), Txt("search"), Txt("settings")]
    s.tabs.observeField("pressed", "onTab")
    s.tabs.observeField("lit", "onTabLit")
    r = Ring(s.node.createChild("RowList"))
    r.setFields({ itemComponentName: "Card", translation: [80, 150], itemSize: [1760, 550], numRows: 2, itemSpacing: [0, 40], rowItemSize: [[260, 480]], rowItemSpacing: [[14, 0]], showRowLabel: [true], rowTitleComponentName: "RowTitle", rowLabelOffset: [[10, 16]], rowFocusAnimationStyle: "floatingFocus", drawFocusFeedback: true })
    r.observeField("rowItemSelected", "onPick")
    s.rows = r
    g = Ring(s.node.createChild("MarkupGrid"))
    g.setFields({ itemComponentName: "Tile", translation: [80, 160], itemSize: [420, 200], itemSpacing: [20, 20], numColumns: 4, numRows: 4, visible: false })
    g.observeField("itemSelected", "onPick")
    s.grid = g
    s.empty = PutText(s.node, 90, 300, 1100, 44, "", "", 2)
    s.empty2 = PutText(s.node, 90, 380, 1100, 30, "", m.DIM, 4)
    s.focus = s.tabs
    s.keys = function(s as object, key as string) as boolean
            if key = "down" and s.tabs.hasFocus()
                GoDown(s)
                return true
            else if key = "up" and not s.tabs.hasFocus()
                s.tabs.lit = s.tabs.chosen
                Light(s.tabs)
                return true
            end if
            return false
        end function
    s.back = function(s as object) as boolean
            if s.tabs.hasFocus() then
                return false
            end if
            s.tabs.lit = s.tabs.chosen
            Light(s.tabs)
            return true
        end function
    s.pick = sub(s as object, n as object, i as dynamic)
            if n.isSameNode(s.grid)
                OpenTile(s.tiles[i])
                return
            end if
            s.at = i
            c = n.content.getChild(i[0]).getChild(i[1])
            if n.content.getChild(i[0]).title = Txt("continue_watching") and m.lib.going then
                if i[0] = 0
                    OpenDetails(m.lib.items[c.item])
                    return
                end if
            end if
            OpenTitle(m.lib.titles[c.item])
        end sub
    s.shown = sub(s as object)
            if s.fresh <> invalid then ShowRows(s, s.fresh)
        end sub
    first = m.profile.layout
    if first = "" then first = m.layout
    s.tab = 0
    if first = "categories" then s.tab = 1
    s.tabs.chosen = s.tab
    s.tabs.lit = s.tab
    m.home = s
    Only(s)
    Busy(Txt("opening"))
    LoadLibrary(sub(o as object, _c as object)
            if o.problem = invalid
                Ready()
                GoDown(m.home)
            else if o.problem = "choose_profile"
                OpenProfiles()
            else
                Ready()
                m.home.empty.text = Txt("try_again")
                Tell(ProblemText(o.problem))
            end if
        end sub)
end sub
sub GoDown(s as object)
    if m.lib = invalid
        OpenHome()
        return
    end if
    n = s.rows
    if s.tab = 1 then n = s.grid
    if n.content <> invalid and n.content.getChildCount() > 0 then Light(n)
end sub
sub onTabLit()
    s = m.home
    if s.closed = true or not s.tabs.hasFocus() or s.tabs.lit > 1 or s.tabs.lit = s.tab then return
    s.tab = s.tabs.lit
    s.tabs.chosen = s.tab
    ShowTab(s)
end sub
sub onTab(e as object)
    i = e.getData()
    if i = 2
        OpenSearch()
    else if i = 3
        OpenSettings()
    else
        GoDown(m.home)
    end if
end sub
sub ShowTab(s as object)
    some = m.lib <> invalid and m.lib.shelves.count() > 0
    s.rows.visible = s.tab = 0 and some
    s.grid.visible = s.tab = 1 and some
    s.empty.text = ""
    s.empty2.text = ""
    if m.lib <> invalid and not some
        s.empty.text = Txt("empty_title")
        s.empty2.text = Txt("empty")
    end if
end sub
' Reads the whole library again, as after a video has been watched
sub LoadLibrary(after as function)
    m.afterLibrary = after
    Ask({ do: "library" }, sub(o as object, c as object)
            if o.problem = invalid
                titles = {}
                for each s in o.shelves
                    for each t in s.titles
                        for each id in t.ids
                            titles[id] = t
                        end for
                    end for
                end for
                m.lib = { items: o.items, shelves: o.shelves, titles: titles, going: o.rows.getChildCount() > o.shelves.count() }
                if m.home.node.visible then ShowRows(m.home, o.rows) else m.home.fresh = o.rows
                Ask({ do: "category.list", params: {} }, GotGroups)
            end if
            f = m.afterLibrary
            f(o, c)
        end sub)
end sub
sub ShowRows(s as object, rows as object)
    at = s.at  ' what was opened last
    was = invalid
    if at <> invalid and s.rows.content <> invalid then was = s.rows.content.getChild(at[0])
    s.fresh = invalid
    s.rows.content = rows
    if was <> invalid
        for i = 0 to rows.getChildCount() - 1  ' "Continue watching" comes and goes, so go by name
            if rows.getChild(i).title = was.title then at = [i, at[1]]
        end for
        if at[0] >= rows.getChildCount() then at = [0, 0]
        if at[1] >= rows.getChild(at[0]).getChildCount() then at[1] = 0
        s.rows.jumpToRowItem = at
    end if
    if s.tiles = invalid then ShowTiles(s, invalid)
    ShowTab(s)
end sub
sub GotGroups(o as object, _c as object)
    if o.problem = invalid and m.lib <> invalid then ShowTiles(m.home, o.result)
end sub
sub ShowTiles(s as object, groups as object)
    tiles = []
    all = CreateObject("roSGNode", "ContentNode")
    for each x in m.lib.shelves
        first = m.lib.items[x.titles[0].ids[0]]
        tiles.push({ shelf: x })
        all.appendChild(CardNode(first, x.name, x.titles[0].series, CountText("titles", x.titles.count()), 0))
    end for
    if groups <> invalid
        for each k in ["genre", "actor", "age"]
            if groups[k] <> invalid and groups[k].count() > 0
                tiles.push({ kind: k, list: groups[k] })
                all.appendChild(TileNode(groups[k][0].item, Txt(k), ""))
            end if
        end for
        if groups.best <> invalid and groups.best > 0
            tiles.push({ kind: "best", name: "" })
            all.appendChild(TileNode("", Txt("best"), CountText("titles", groups.best)))
        end if
    end if
    at = s.grid.itemFocused
    s.tiles = tiles
    s.grid.content = all
    if at > 0 and at < tiles.count() then s.grid.jumpToItem = at
end sub
function TileNode(id as string, name as string, detail as string) as object
    i = m.lib.items[id]
    if i = invalid then i = { id: "", artwork: false }
    return CardNode(i, name, i.show <> invalid and i.show <> "", detail, 0)
end function
sub OpenTile(t as object)
    if t.shelf <> invalid
        OpenGrid(t.shelf.name, t.shelf.titles)
    else if t.list <> invalid
        s = NewScreen()
        PutText(s.node, 90, 60, 1600, 56, Txt(t.kind))
        g = Ring(s.node.createChild("MarkupGrid"))
        g.setFields({ itemComponentName: "Tile", translation: [80, 160], itemSize: [420, 200], itemSpacing: [20, 20], numColumns: 4, numRows: 4 })
        all = CreateObject("roSGNode", "ContentNode")
        for each x in t.list
            all.appendChild(TileNode(x.item, x.name, CountText("titles", x.count)))
        end for
        g.content = all
        g.observeField("itemSelected", "onPick")
        s.focus = g
        s.tile = t
        s.pick = sub(s as object, _n as object, i as dynamic)
                OpenGroup(s.tile.kind, s.tile.list[i].name)
            end sub
        Push(s)
    else
        OpenGroup(t.kind, "")
    end if
end sub
sub OpenGroup(kind as string, name as string)
    Busy(Txt("loading"))
    Ask({ do: "category.get", params: { kind: kind, name: name } }, sub(o as object, c as object)
            if o.problem <> invalid
                Trouble(o)
                return
            end if
            Ready()
            titles = []
            for each id in o.result.items
                if m.lib.titles[id] <> invalid then titles.push(m.lib.titles[id])
            end for
            OpenGrid(c.name, titles)
        end sub, { name: PickText(name, Txt(kind)) })
end sub
function PickText(a as string, b as string) as string
    if a <> "" then return a
    return b
end function
sub OpenSearch()
    Keyboard(Txt("search"), Txt("search_for"), "", sub(d as object, b as integer)
            words = d.text.trim()
            if b <> 0 or words = "" or m.lib = invalid then return
            found = Find(words)
            if found.count() = 0 then Tell(Txt("nothing_found", { text: words })) else OpenGrid(Txt("found", { text: words }), found)
        end sub)
end sub
' Titles with every word in them, and episodes whose own name has. A word may be unfinished.
function Find(text as string) as object
    words = lcase(text).tokenize(" ")
    best = []
    rest = []
    episodes = []
    for each s in m.lib.shelves
        for each t in s.titles
            if Has(t.name, words)
                if left(lcase(t.name), len(words[0])) = words[0] then best.push(t) else rest.push(t)
            else if t.series
                for each id in t.ids
                    i = m.lib.items[id]
                    if episodes.count() < 50 and Has(i.show + " " + i.title, words) then episodes.push({ name: i.title, series: false, ids: [id] })
                end for
            end if
        end for
    end for
    best.append(rest)
    best.append(episodes)
    return best
end function
function Has(name as string, words as object) as boolean
    name = " " + lcase(name)
    for each w in words
        if instr(1, name, w) = 0 then return false
    end for
    return true
end function
