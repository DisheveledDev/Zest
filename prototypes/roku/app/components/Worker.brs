sub init()
    m.top.functionName = "work"
end sub
sub say(name as string, value as string)
    m.results[name] = value
    m.list.push(name + ": " + value)
    m.top.lines = m.list.join(chr(10))
    print name; ": "; value
end sub
function yes(good as boolean) as string
    if good then return "works"
    return "FAILED"
end function
sub work()
    m.results = {}
    m.list = []
    m.port = CreateObject("roMessagePort")
    m.top.observeField("played", m.port)
    d = CreateObject("roDeviceInfo")
    v = d.getOSVersion()
    say("Roku", d.getModel() + ", OS " + v.major + "." + v.minor)

    ' The published examples, so that a fault shows up here and not as a refusal
    e = ParseJson(ReadAsciiFile("pkg:/source/example.json"))
    who = DeviceFromCode(e.one_time_code)
    say("keys from the code", yes(who.device.toBase64String() = e.first_device and who.secret.toBase64String() = e.first_secret))
    nonce = From64(e.start.nonce)
    start = StartHash(who.device, nonce)
    say("start message", yes(Seal(StartKey(who.secret, start), Parts(["zest/2 start", start]), Padded({})).toBase64String() = e.start.payload))
    k = SessionKeys(who.secret, start, nonce, From64(e.start_reply.sid), From64(e.start_reply.nonce))
    about = Parts(["zest/2 message reply", Algorithm(), From64(e.start_reply.sid), U64(0), U64(0)])
    sealed = From64(e.reply.payload)
    say("opens a reply", yes(Unseal(k.server, about, sealed) <> invalid))
    sealed[5] = (sealed[5] + 1) and 255
    say("refuses a changed one", yes(Unseal(k.server, about, sealed) = invalid))
    t = CreateObject("roTimespan")
    for i = 1 to 20
        x = Seal(k.client, about, Padded({}))
    end for
    say("time for a message", (t.totalMilliseconds() / 20).toStr() + " ms")

    base = findServer()
    s = StartSession(base, who.device, who.secret)
    say("session with " + base, yes(s <> invalid))
    if s = invalid then return
    ' Where the list and key come from, and the kind of piece
    server = StartKeyServer(42490)
    say("server inside the TV", yes(server <> invalid))
    for each place in ["tmp", "inside"]
        for each kind in ["ts", "mp4"]
            if place = "tmp" or server <> invalid then say(kind + " pieces, key from " + place, tryPlaying(s, server, kind, place))
        end for
    end for
    r = Ask(s, "report", { "from": "roku", "results": m.results })
    say("sent to the server", yes(r <> invalid))
end sub
' Built in for a trial of one's own, or typed and remembered
function findServer() as string
    base = ReadAsciiFile("pkg:/source/server.txt").trim()
    if base <> "" then return base
    kept = CreateObject("roRegistrySection", "trial")
    asked = CreateObject("roMessagePort")
    m.top.observeField("address", asked)
    m.top.ask = kept.read("server")
    text = wait(0, asked).getData()
    kept.write("server", text)
    kept.flush()
    if left(lcase(text), 4) <> "http" then text = "http://" + text
    if text.split(":").count() < 3 then text = text + ":42425"
    return text
end function
function tryPlaying(s as object, server as object, kind as string, place as string) as string
    r = Ask(s, "stream.link", { "item": "hd", "kind": kind })
    if r = invalid or r.result = invalid then return "no link"
    link = r.result
    name = "k" + CreateObject("roTimespan").totalMilliseconds().toStr() + kind + place
    here = "tmp:/"
    if place = "inside" then here = "http://127.0.0.1:42490/" + Fresh().toHexString() + "/"
    text = ["#EXTM3U", "#EXT-X-VERSION:7", "#EXT-X-TARGETDURATION:5", "#EXT-X-PLAYLIST-TYPE:VOD", "#EXT-X-MEDIA-SEQUENCE:0"]
    key = "#EXT-X-KEY:METHOD=AES-128,URI=" + chr(34) + here + name + ".key" + chr(34) + ",IV=0x"
    if link.header
        text.push(key + iv(0))
        text.push("#EXT-X-MAP:URI=" + chr(34) + s.base + link.path + "-1.mp4" + chr(34))
    end if
    for i = 0 to link.pieces.count() - 1
        text.push(key + iv(i + 1))
        text.push("#EXTINF:" + link.pieces[i].toStr() + ",")
        text.push(s.base + link.path + i.toStr() + "." + kind)
    end for
    text.push("#EXT-X-ENDLIST")
    list = Raw(text.join(chr(10)) + chr(10))
    if place = "tmp"
        From64(link.key).writeFile(here + name + ".key")
        list.writeFile(here + name + ".m3u8")
    else
        folder = mid(here, len("http://127.0.0.1:42490") + 1)
        server.files[folder + name + ".key"] = { kind: "application/octet-stream", data: From64(link.key) }
        server.files[folder + name + ".m3u8"] = { kind: "application/vnd.apple.mpegurl", data: list }
        server.asked = 0
    end if
    print "playing "; here; name; ".m3u8"
    m.top.play = { url: here + name + ".m3u8" }
    while true
        if place = "inside"
            e = wait(50, server.port)
            if type(e) = "roSocketEvent" then Answer(server, e)
        end if
        e = wait(50, m.port)
        if type(e) = "roSGNodeEvent" then exit while
    end while
    if place = "tmp"
        DeleteFile(here + name + ".key")
        DeleteFile(here + name + ".m3u8")
    else
        server.files = {}
        return e.getData() + ", asked the TV " + server.asked.toStr() + " times"
    end if
    return e.getData()
end function
function iv(n as integer) as string
    return string(24, "0") + U32(n).toHexString()
end function
