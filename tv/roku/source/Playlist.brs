' HLS lists for the pieces a server offers. The picture and each soundtrack are separate files of short MP4 pieces, encrypted with AES-128.
' Each soundtrack that sounds alike to the player is offered, and the chosen one is the one it starts with.
function Playlists(base as string, link as object, sound as integer) as object
    video = invalid
    chosen = invalid
    for each t in link.tracks
        if t.kind = "video" and video = invalid then video = t
        if t.kind = "audio" and t.id = sound then chosen = t
    end for
    if video = invalid then return invalid
    files = { "key": { kind: "application/octet-stream", data: From64(link.key) }, "v.m3u8": TrackList(base, link.path, video) }
    list = ["#EXTM3U", "#EXT-X-VERSION:7", "#EXT-X-INDEPENDENT-SEGMENTS"]
    q = chr(34)
    codecs = video.codec
    rate = RateOf(video)
    group = ""
    if chosen <> invalid
        codecs = codecs + "," + chosen.codec
        rate = rate + RateOf(chosen)
        group = ",AUDIO=" + q + "a" + q
        names = {}
        for each t in link.tracks
            if t.kind = "audio" and left(t.codec, 4) = left(chosen.codec, 4)
                name = LanguageName(t.language)
                if names[name] <> invalid
                    names[name] = names[name] + 1
                    name = name + " " + names[name].toStr()
                else
                    names[name] = 1
                end if
                start = "NO"
                if t.id = chosen.id then start = "YES"
                file = "a" + t.id.toStr() + ".m3u8"
                files[file] = TrackList(base, link.path, t)
                list.push("#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=" + q + "a" + q + ",NAME=" + q + name + q + ",LANGUAGE=" + q + t.language + q + ",DEFAULT=" + start + ",AUTOSELECT=" + start + ",URI=" + q + file + q)
            end if
        end for
    end if
    list.push("#EXT-X-STREAM-INF:BANDWIDTH=" + rate.toStr() + ",CODECS=" + q + codecs + q + group)
    list.push("v.m3u8")
    files["main.m3u8"] = { kind: "application/vnd.apple.mpegurl", data: Raw(list.join(chr(10)) + chr(10)) }
    return files
end function
function TrackList(base as string, path as string, t as object) as object
    q = chr(34)
    longest = 1
    for each p in t.pieces
        if p[0] > longest then longest = p[0]
    end for
    seconds = int(longest)
    if longest > seconds then seconds = seconds + 1
    key = "#EXT-X-KEY:METHOD=AES-128,URI=" + q + "key" + q + ",IV=0x" + string(24, "0")
    here = base + path + "/" + t.id.toStr() + "/"
    text = ["#EXTM3U", "#EXT-X-VERSION:7", "#EXT-X-TARGETDURATION:" + seconds.toStr(), "#EXT-X-PLAYLIST-TYPE:VOD", "#EXT-X-MEDIA-SEQUENCE:0", key + "00000000", "#EXT-X-MAP:URI=" + q + here + "header.mp4" + q]
    for i = 0 to t.pieces.count() - 1
        text.push(key + U32(i + 1).toHexString())
        text.push("#EXTINF:" + Decimal(t.pieces[i][0]) + ",")
        text.push(here + i.toStr() + ".mp4")
    end for
    text.push("#EXT-X-ENDLIST")
    return { kind: "application/vnd.apple.mpegurl", data: Raw(text.join(chr(10)) + chr(10)) }
end function
' With five decimals. Written out here because very small numbers would otherwise come out as 1e-05.
function Decimal(x as dynamic) as string
    n& = x * 100000 + 0.5
    whole& = n& \ 100000
    part& = n& - whole& * 100000
    text = part&.toStr()
    return whole&.toStr() + "." + string(5 - len(text), "0") + text
end function
' The most bits a second any piece needs
function RateOf(t as object) as integer
    most = 64000.0
    for each p in t.pieces
        if p[0] >= 0.5 and p[1] * 8 / p[0] > most then most = p[1] * 8 / p[0]
    end for
    if most > 1000000000 then most = 1000000000
    return int(most)
end function
' Which soundtrack to begin with: one in the language asked for, else the first, of those this TV can play
function SoundFor(tracks as object, language as string, id as integer) as integer
    first = -1
    wanted = -1
    for each t in tracks
        if t.kind = "audio" and CanHear(t.codec)
            if t.id = id then return t.id
            if first < 0 then first = t.id
            if wanted < 0 and language <> "" and t.language = language then wanted = t.id
        end if
    end for
    if wanted >= 0 then return wanted
    return first
end function
function CanHear(codec as string) as boolean
    kind = left(codec, 4)
    if kind = "mp4a" then return true
    names = { "ac-3": "ac3", "ec-3": "eac3" }
    if names[kind] = invalid then return false
    r = CreateObject("roDeviceInfo").canDecodeAudio({ codec: names[kind] })
    return r <> invalid and r.result = true
end function
function CanSee(codec as string) as boolean
    names = { avc1: "mpeg4 avc", avc3: "mpeg4 avc", hvc1: "hevc", hev1: "hevc", vp09: "vp9", av01: "av1" }
    name = names[left(codec, 4)]
    if name = invalid then return false
    if name = "mpeg4 avc" then return true
    r = CreateObject("roDeviceInfo").canDecodeVideo({ codec: name })
    return r <> invalid and r.result = true
end function
