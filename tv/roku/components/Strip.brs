sub init()
    m.top.focusable = true
    m.all = m.top.findNode("all")
    m.top.observeField("focusedChild", "draw")
end sub
sub onLabels()
    m.all.removeChildrenIndex(m.all.getChildCount(), 0)
    x = 0
    for each text in m.top.labels
        g = m.all.createChild("Group")
        g.translation = [x, 0]
        back = g.createChild("Poster")
        label = g.createChild("Label")
        label.font = "font:SmallBoldSystemFont"
        label.font.size = 30
        label.text = text
        w = label.boundingRect().width
        if w < 10 then w = len(text) * 17
        label.setFields({ width: w + 56, height: 64, horizAlign: "center", vertAlign: "center" })
        back.setFields({ uri: "pkg:/images/solid.9.png", width: w + 56, height: 64 })
        x = x + w + 56 + 16
    end for
    draw()
end sub
sub draw()
    here = m.top.hasFocus()
    for i = 0 to m.all.getChildCount() - 1
        g = m.all.getChild(i)
        back = g.getChild(0)
        if here and i = m.top.lit
            back.blendColor = "0xff8a1fff"
            g.getChild(1).color = "0x1b0d02ff"
        else if i = m.top.chosen
            back.blendColor = "0x272c48ff"
            g.getChild(1).color = "0xff9a2eff"
        else
            back.blendColor = "0x272c4800"
            g.getChild(1).color = "0xeef2f8ff"
        end if
    end for
    ' Moves along if there are more than fit
    g = m.all.getChild(m.top.lit)
    if g = invalid then return
    past = g.translation[0] + g.getChild(1).width - m.top.room
    if past < 0 then past = 0
    m.all.translation = [-past, 0]
end sub
function onKeyEvent(key as string, press as boolean) as boolean
    if not press then return false
    if key = "left" and m.top.lit > 0
        m.top.lit = m.top.lit - 1
        return true
    else if key = "right" and m.top.lit < m.all.getChildCount() - 1
        m.top.lit = m.top.lit + 1
        return true
    else if key = "OK"
        m.top.pressed = m.top.lit
        return true
    end if
    return key = "left" or key = "right"
end function
