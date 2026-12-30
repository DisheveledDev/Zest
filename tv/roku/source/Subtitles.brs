' Timed text from an SRT, WebVTT or ASS file, as { from, till, text } in order. Styling is dropped, and lines it cannot read are skipped.
function ReadCues(text as string, format as string) as object
    lf = chr(10)
    if asc(left(text, 1)) = 65279 then text = mid(text, 2)
    lines = text.replace(chr(13) + lf, lf).replace(chr(13), lf).split(lf)
    out = []
    tags = CreateObject("roRegex", "\{\\[^{}]*\}|</?[a-zA-Z][^<>]*>|<[0-9:.]+>", "g")
    if format = "ass" or format = "ssa"
        events = false
        for each l in lines
            if left(l, 1) = "["
                events = lcase(left(l, 8)) = "[events]"
            else if events and left(l, 9) = "Dialogue:"
                v = l.split(",")  ' layer, start, end, style, name, three margins, effect, then the text, which may have commas too
                if v.count() > 9 and instr(1, l, "\p1") = 0
                    words = v[9]
                    for i = 10 to v.count() - 1
                        words = words + "," + v[i]
                    end for
                    AddCue(out, TimeIn(v[1]), TimeIn(v[2]), words.replace("\N", lf).replace("\n", lf).replace("\h", " "), tags)
                end if
            end if
        end for
    else
        i = 0
        while i < lines.count()
            arrow = instr(1, lines[i], "-->")
            if arrow > 0
                a = TimeIn(left(lines[i], arrow - 1))
                b = TimeIn(mid(lines[i], arrow + 3).trim().split(" ")[0])
                words = []
                while i + 1 < lines.count() and lines[i + 1].trim() <> ""
                    i = i + 1
                    words.push(lines[i])
                end while
                AddCue(out, a, b, words.join(lf), tags)
            end if
            i = i + 1
        end while
    end if
    out.sortBy("from")
    return out
end function
sub AddCue(out as object, a as double, b as double, text as string, tags as object)
    if a < 0 or b <= a or out.count() >= 20000 then return
    text = tags.replaceAll(left(text, 1000), "")
    for each x in [["&lt;", "<"], ["&gt;", ">"], ["&nbsp;", " "], ["&lrm;", ""], ["&rlm;", ""], ["&amp;", "&"]]
        text = text.replace(x[0], x[1])
    end for
    text = text.trim()
    if text <> "" then out.push({ from: a, till: b, text: text })
end sub
' 1:02:03,456 or 02:03.456, or -1
function TimeIn(text as string) as double
    p = text.trim().replace(",", ".").split(":")
    if p.count() < 2 or p.count() > 3 then return -1
    s# = 0
    for each x in p
        if x = "" or instr(1, "0123456789", left(x, 1)) = 0 then return -1
        s# = s# * 60 + val(x)
    end for
    return s#
end function
' What to show at a moment. Lines that overlap are shown together. `from` is where to start looking, and is moved along.
function CueAt(cues as object, now as double, place as object) as string
    i = place.at
    if i > 0 and i < cues.count() and cues[i].from > now then i = 0  ' went back
    while i < cues.count() and cues[i].till <= now
        i = i + 1
    end while
    place.at = i
    text = ""
    while i < cues.count() and cues[i].from <= now
        if cues[i].till > now
            if text <> "" then text = text + chr(10)
            text = text + cues[i].text
        end if
        i = i + 1
    end while
    return text
end function
