sub init()
    for each x in [["busytext", 34]]  ' the system's own sizes are few
        m.top.findNode(x[0]).font.size = x[1]
    end for
    m.INK = "0xeef2f8ff"
    m.DIM = "0xa6b3c8ff"
    m.screens = m.top.findNode("screens")
    m.busy = m.top.findNode("busy")
    m.stack = []
    m.waiting = {}
    m.asked = 0
    m.top.backgroundColor = "0x0b1020ff"
    m.top.backgroundUri = ""
    p = CreateObject("roSGNode", "RSGPalette")
    p.colors = { DialogBackgroundColor: "0x121731ff", DialogItemColor: "0xff9a2eff", DialogTextColor: m.INK, DialogFocusColor: "0xff8a1fff", DialogFocusItemColor: "0x1b0d02ff", DialogSecondaryTextColor: m.DIM, DialogSecondaryItemColor: "0x272c48ff", DialogInputFieldColor: "0x272c48ff", DialogKeyboardColor: "0x272c48ff", DialogFootprintColor: "0x272c48ff" }
    m.top.palette = p
    m.api = CreateObject("roSGNode", "Api")
    m.global.addField("api", "node", false)
    m.global.api = m.api
    m.api.observeField("said", "onSaid")
    m.api.observeField("listening", "Begin")  ' anything asked sooner would be lost
    m.api.control = "run"
end sub

' ---- Asking the server. `after` gets the answer and `ctx`, unless the screen that asked has been closed.
sub Ask(c as object, after = invalid as dynamic, ctx = {} as object)
    m.asked = m.asked + 1
    c.id = m.asked
    ctx.screen = TopScreen()
    if after <> invalid then m.waiting[c.id.toStr()] = { after: after, ctx: ctx }
    m.api.ask = c
end sub
sub onSaid(e as object)
    o = e.getData()
    w = m.waiting[o.id.toStr()]
    if w = invalid then return
    if o.more <> true then m.waiting.delete(o.id.toStr())
    if w.ctx.screen <> invalid and w.ctx.screen.closed = true then return
    f = w.after
    f(o, w.ctx)
end sub

' ---- Screens: { node, focus, back, keys, pick, shown }
function NewScreen() as object
    n = m.screens.createChild("Group")
    n.visible = false
    return { node: n, focus: n }
end function
function TopScreen() as object
    if m.stack.count() = 0 then return invalid
    return m.stack[m.stack.count() - 1]
end function
sub Push(s as object)
    old = TopScreen()
    if old <> invalid then old.node.visible = false
    m.stack.push(s)
    s.node.visible = true
    Light(s.focus)
end sub
sub Pop()
    s = m.stack.pop()
    s.closed = true
    m.screens.removeChild(s.node)
    t = TopScreen()
    t.node.visible = true
    Light(t.focus)
    if t.shown <> invalid
        f = t.shown
        f(t)
    end if
end sub
' Nothing of what came before is left.
sub Only(s as object)
    for each x in m.stack
        x.closed = true
        m.screens.removeChild(x.node)
    end for
    m.stack = []
    Push(s)
end sub
' Puts the remote on something
sub Light(n as object)
    s = TopScreen()
    s.focus = n
    if not m.busy.visible and m.top.dialog = invalid then n.setFocus(true)
end sub
sub Busy(text as string)
    m.top.findNode("busytext").text = text
    m.top.findNode("spinner").control = "start"
    m.busy.visible = true
    m.busy.setFocus(true)
end sub
sub Ready()
    if not m.busy.visible then return
    m.busy.visible = false
    m.top.findNode("spinner").control = "stop"
    s = TopScreen()
    if s <> invalid then Light(s.focus)
end sub
function onKeyEvent(key as string, press as boolean) as boolean
    if not press then return false
    s = TopScreen()
    if s = invalid then return false
    if m.busy.visible
        if key <> "back" then return true
        if s.stop = invalid then return m.stack.count() > 1 or s.home = true  ' connecting: Back closes Zest only when there is nothing to go back to
        f = s.stop
        f(s)
        return true
    end if
    if key = "back"
        if s.back <> invalid
            f = s.back
            if f(s) then return true
        end if
        if m.stack.count() < 2 then return false  ' closes Zest
        Pop()
        return true
    end if
    if s.keys = invalid then return false
    f = s.keys
    return f(s, key)
end function
sub onPick(e as object)
    s = TopScreen()
    if s.pick = invalid then return
    f = s.pick
    f(s, e.getRoSGNode(), e.getData())
end sub

' ---- Parts of a screen
function PutText(parent as object, x as float, y as float, w as float, size as integer, words as string, color = "" as string, lines = 1 as integer) as object
    l = parent.createChild("Label")
    if size >= 40 then l.font = Heading(size) else l.font = "font:SmallSystemFont"
    l.font.size = size
    if color = "" then color = m.INK
    l.setFields({ translation: [x, y], width: w, color: color, text: words, wrap: lines <> 1, maxLines: lines, lineSpacing: 4 })
    return l
end function
function Heading(size as integer) as object
    f = CreateObject("roSGNode", "Font")
    f.uri = "pkg:/fonts/SpaceGrotesk.ttf"
    f.size = size
    return f
end function
' Things to choose from, one below another
function PutList(parent as object, x as float, y as float, w as float, rows as integer, words as object) as object
    n = parent.createChild("LabelList")
    n.font = "font:SmallBoldSystemFont"
    n.font.size = 30
    n.focusedFont = "font:SmallBoldSystemFont"
    n.focusedFont.size = 30
    n.setFields({ translation: [x, y], itemSize: [w, 66], itemSpacing: [0, 6], numRows: rows, color: m.INK, focusedColor: "0x1b0d02ff", focusBitmapUri: "pkg:/images/solid.9.png", focusBitmapBlendColor: "0xff8a1fff", focusFootprintBitmapUri: "pkg:/images/solid.9.png", focusFootprintBlendColor: "0x272c48ff", vertFocusAnimationStyle: "floatingFocus" })
    Fill(n, words)
    n.observeField("itemSelected", "onPick")
    return n
end function
sub Fill(n as object, words as object)
    c = CreateObject("roSGNode", "ContentNode")
    for each x in words
        c.createChild("ContentNode").title = "  " + x
    end for
    n.content = c
end sub
function Ring(n as object) as object
    n.focusBitmapUri = "pkg:/images/ring.9.png"
    n.focusBitmapBlendColor = "0xff9a2eff"
    n.focusFootprintBitmapUri = "pkg:/images/ring.9.png"
    n.focusFootprintBlendColor = "0x00000000"
    n.drawFocusFeedbackOnTop = true
    return n
end function

' ---- Dialogs
sub Tell(words as string, after = invalid as dynamic)
    d = CreateObject("roSGNode", "StandardMessageDialog")
    d.title = "Zest"
    d.message = [words]
    d.buttons = [Txt("ok")]
    Open(d, after)
end sub
sub Open(d as object, after as dynamic)
    m.after = after
    d.observeField("buttonSelected", "onButton")
    d.observeField("wasClosed", "onClosed")
    m.top.dialog = d
end sub
sub onButton(e as object)
    d = e.getRoSGNode()
    f = m.after
    m.after = invalid
    d.close = true
    if f <> invalid then f(d, e.getData())
end sub
sub onClosed(e as object)
    if m.top.dialog <> invalid and not m.top.dialog.isSameNode(e.getRoSGNode()) then return  ' another has taken its place
    m.top.dialog = invalid
    s = TopScreen()
    if m.busy.visible then m.busy.setFocus(true) else Light(s.focus)
end sub
sub Keyboard(title as string, help as string, words as string, after as function)
    d = CreateObject("roSGNode", "StandardKeyboardDialog")
    d.title = title
    d.message = [help]
    d.text = words
    d.buttons = [Txt("ok"), Txt("cancel")]
    Open(d, after)
end sub
' A question with a list of answers, on a screen of its own. `after` gets the number chosen.
sub Choose(title as string, words as object, now as integer, after as function, ctx = {} as object)
    s = NewScreen()
    PutText(s.node, 120, 90, 1600, 56, title)
    n = PutList(s.node, 120, 210, 900, 11, words)
    s.focus = n
    s.after = after
    s.ctx = ctx
    s.pick = sub(s as object, _n as object, i as dynamic)
            Pop()
            f = s.after
            f(i, s.ctx)
        end sub
    Push(s)
    if now > 0 then n.jumpToItem = now
end sub
' Something went wrong. Being asked who is watching is not a fault.
sub Trouble(o as object)
    Ready()
    if o.problem = "choose_profile" then OpenProfiles() else Tell(ProblemText(o.problem))
end sub

' ---- What this TV remembers
function Kept(name as string, usual as string) as string
    s = CreateObject("roRegistrySection", "choices")
    if s.exists(name) then return s.read(name)
    return usual
end function
sub Keep(name as string, value as string)
    s = CreateObject("roRegistrySection", "choices")
    s.write(name, value)
    s.flush()
end sub
