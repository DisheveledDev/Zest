' What both the screens and the part that talks to the server need to know about videos
function CardNode(i as object, name as string, show as boolean, detail as string, fraction as float) as object
    n = CreateObject("roSGNode", "ContentNode")
    n.title = name
    n.addFields({ item: i.id, show: show, artwork: i.artwork = true or show, version: "", detail: detail, fraction: fraction, picture: "", ink: InkOf(name) })
    return n
end function
function TitleCard(x as object, first as object) as object
    if x.series then return CardNode(first, x.name, true, CountText("episodes", x.ids.count()), 0)
    detail = ""
    if first.year > 0 then detail = first.year.toStr()
    return CardNode(first, x.name, false, detail, FractionOf(first))
end function
function VideoCard(i as object) as object
    words = []
    if i.episode > 0 then words.push(Txt("short_episode", { s: i.season, e: EpisodesOf(i) }))
    left = MinutesLeft(i)
    if left > 0 then words.push(Txt("min_left", { n: left }))
    name = i.title
    if i.show <> "" then name = i.show
    return CardNode(i, name, i.show <> "", words.join(", "), FractionOf(i))
end function
' Always the same colour for a title
function InkOf(name as string) as integer
    sum = 0
    for i = 1 to len(name)
        sum = (sum * 31 + asc(mid(name, i, 1))) and 65535
    end for
    return sum mod 6
end function
' "3", or "3–4" for a file that holds both
function EpisodesOf(i as object) as string
    if i.last <> invalid and i.last > i.episode then return i.episode.toStr() + "–" + i.last.toStr()
    return i.episode.toStr()
end function
' Where to resume, or 0
function ResumeOf(i as object) as double
    if i.position = invalid or i.position <= 0 or i.position >= 604800 then return 0
    return i.position
end function
function FractionOf(i as object) as float
    at = ResumeOf(i)
    if at = 0 or i.duration = invalid or i.duration <= 0 then return 0
    if at >= i.duration then return 1
    return at / i.duration
end function
function MinutesLeft(i as object) as integer
    at = ResumeOf(i)
    if at = 0 or i.duration = invalid or i.duration <= at or i.duration >= 604800 then return 0
    n = int((i.duration - at) / 60 + 0.5)
    if n < 1 then return 1
    return n
end function
' The episode after this one, into the next season if need be. Another copy of this one is passed over, and so are specials unless this is one.
function EpisodeAfter(list as object, i as object) as object
    if i.episode <= 0 then return invalid
    from = i.episode
    if i.last <> invalid and i.last > from then from = i.last
    best = invalid
    for each e in list
        later = e.season > i.season or (e.season = i.season and e.episode > from)
        if e.episode > 0 and later and (e.season = i.season or i.season > 0)
            if best = invalid or e.season < best.season or (e.season = best.season and e.episode < best.episode) then best = e
        end if
    end for
    return best
end function
' Without spaces and hyphens, or empty if it cannot be a code
function CleanCode(text as string) as string
    out = ""
    for each c in ucase(text).split("")
        if instr(1, "ABCDEFGHJKLMNPQRSTUVWXYZ23456789", c) > 0 and c <> ""
            out = out + c
        else if c <> " " and c <> "-" and c <> ""
            return ""
        end if
    end for
    if len(out) <> 20 then return ""
    return out
end function
