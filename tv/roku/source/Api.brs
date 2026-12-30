' Everything that talks to the server. It runs on a thread of its own, in one loop, and never touches what is on the screen.
' A command comes in as { id, do, ... } and is answered through `say` with { id, ... }, where `problem` says what went wrong.
sub ApiStart(port as object, say as function)
    m.z = { port: port, say: say, saved: LoadServer(), session: invalid, who: invalid, queue: [], later: [], busy: {}, free: [], pictures: {}, order: [], missing: {}, wanted: {}, made: 0, playing: false, last: CreateObject("roTimespan"), server: invalid }
end sub
sub ApiEvent(e as object)
    if type(e) = "roUrlEvent"
        Finished(e)
    else if type(e) = "roSocketEvent"
        AnswerSocket(m.z.server, e)
    end if
    ' While a film is paused nothing else would tell the server that this TV is still here.
    if m.z.playing and m.z.last.totalSeconds() > 240 then Send("profile.list", {}, invalid, {})
    Pump()
end sub
sub ApiDo(c as object)
    z = m.z
    what = c.do
    if what = "saved"
        z.say({ id: c.id, saved: z.saved <> invalid, base: AddressOf(z.saved) })
    else if what = "pair"
        why = PairWith(c.address, c.code)
        if why = "" then z.say({ id: c.id }) else z.say({ id: c.id, problem: why })
    else if what = "forget"
        ForgetServer()
        z.say({ id: c.id })
    else if what = "leave"  ' whoever was watching
        z.who = invalid
        z.session = invalid
        DropPictures()
        z.say({ id: c.id })
    else if what = "use"
        z.trying = { profile: c.profile, pin: c.pin }
        Send("profile.use", z.trying, Used, c)
    else if what = "library"
        z.missing = {}
        Send("library.list", { offset: 0 }, GotPage, { id: c.id, libraries: [], items: [], going: [] })
    else if what = "picture"
        WantPicture(c)
    else if what = "tracks"
        Send("stream.open", { item: c.item }, GotTracks, { id: c.id, item: c.item, tries: 0 })
    else if what = "play"
        Send("stream.link", { item: c.item }, GotLink, { id: c.id, item: c.item, sound: c.sound, language: c.language, tries: 0 })
    else if what = "subtitles"
        Send("subtitle.read", { item: c.item, index: c.index, offset: 0 }, GotSubtitles, { id: c.id, item: c.item, index: c.index, format: c.format, data: CreateObject("roByteArray") }, true)
    else if what = "playing"
        z.playing = c.on
        if not c.on and z.server <> invalid then z.server.files = {}
    else
        Send(what, c.params, Passed, c)
    end if
    Pump()
end sub
sub Passed(o as object, c as object)
    if o.problem <> invalid then m.z.say({ id: c.id, problem: o.problem }) else m.z.say({ id: c.id, result: o.result })
end sub
sub Used(o as object, c as object)
    if o.problem = invalid then m.z.who = m.z.trying
    Passed(o, c)
end sub

' The registry is this TV's own storage. The server's email and private code were never entered here.
function LoadServer() as object
    s = CreateObject("roRegistrySection", "zest")
    if not s.exists("server") then return invalid
    j = ParseJson(s.read("server"))
    if type(j) <> "roAssociativeArray" or not IsText(j.device) or not IsText(j.secret) then return invalid
    return j
end function
sub SaveServer()
    s = CreateObject("roRegistrySection", "zest")
    s.write("server", FormatJson(m.z.saved))
    s.flush()
end sub
sub ForgetServer()
    s = CreateObject("roRegistrySection", "zest")
    s.delete("server")
    s.flush()
    m.z.saved = invalid
    m.z.session = invalid
    m.z.who = invalid
    m.z.queue = []
    m.z.later = []
    DropPictures()
end sub
function AddressOf(saved as object) as string
    if saved = invalid then return ""
    return saved.base.replace("http://", "")
end function
function PairWith(address as string, code as string) as string
    base = BaseOf(address)
    if base = "" then return "unreachable"
    who = DeviceFromCode(code)
    before = m.z.saved
    m.z.saved = { base: base, places: [], device: who.device.toBase64String(), secret: who.secret.toBase64String() }
    m.z.session = invalid
    m.z.who = invalid
    why = Connect()
    if why <> "" then m.z.saved = before
    return why
end function
' Starts a session at the first address that works. Empty if it did, or else why not.
function Connect() as string
    z = m.z
    if z.saved = invalid then return "refused"
    bases = [z.saved.base]
    AddPlaces(bases, z.saved.places)
    why = "unreachable"
    asked = false
    n = 0
    while true
        if n = bases.count() and not asked  ' none of those, so ask where it is registered
            asked = true
            AddPlaces(bases, Registered(z.saved))
        end if
        if n = bases.count() then exit while
        base = bases[n]
        n = n + 1
        secret = From64(z.saved.secret)
        r = StartSession(base, secret)
        if r.problem = invalid
            ' The next secret is saved before anything else is sent. Until then the server accepts either.
            h = r.hello
            if IsText(h.secret) and IsText(h.device)
                z.saved.device = h.device
                z.saved.secret = h.secret
            else
                z.saved.secret = NextSecret(secret).toBase64String()
            end if
            if IsText(h.lookup) then z.saved.lookup = h.lookup
            if IsText(h.record) then z.saved.record = h.record
            if type(h.places) = "roArray" and h.places.count() > 0 then z.saved.places = h.places
            z.saved.base = base
            SaveServer()
            z.session = r.session
            if z.who <> invalid
                o = AskNow("profile.use", z.who)
                if o.problem <> invalid then z.who = invalid  ' it has a new PIN, or is gone. The next request says so.
            else
                AskNow("profile.list", {})  ' the first message is what makes the session count
            end if
            return ""
        end if
        if r.problem <> "unreachable" then why = r.problem
    end while
    return why
end function
sub AddPlaces(bases as object, places as dynamic)
    if type(places) <> "roArray" then return
    for each p in places
        if type(p) = "roAssociativeArray" and IsText(p.host) and p.port <> invalid
            host = p.host
            if instr(1, host, ":") > 0 then host = "[" + host + "]"
            base = "http://" + host + ":" + p.port.toStr()
            known = false
            for each b in bases
                if b = base then known = true
            end for
            if not known and bases.count() < 12 then bases.push(base)
        end if
    end for
end sub
' Where the server says it is, from the registration service. It has the address under a random number made for this TV, and cannot read it.
function Registered(saved as object) as dynamic
    if not IsText(saved.lookup) or not IsText(saved.record) then return invalid
    service = "https://registration.zestdeck.com"
    if m.z.service <> invalid then service = m.z.service  ' only check-roku.mjs sets it
    r = Post(service + "/v2/locate", { v: 2, lookup_id: saved.lookup }, 10)
    if r.problem <> invalid then return invalid
    j = ParseJson(r.text)
    if type(j) <> "roAssociativeArray" or not IsText(j.record) then return invalid
    return OpenRecord(From64(saved.record), From64(j.record))
end function
function OpenRecord(key as object, record as object) as dynamic
    if record.count() <> 1072 then return invalid
    plain = Unseal(Expand(key, Join([Raw("zest/2 address"), Part(record, 0, 32)]), 64), Parts(["zest/2 address"]), Part(record, 32, 1040))
    if plain = invalid then return invalid
    return ParseJson(plain.toAsciiString())
end function
function AskNow(method as string, params as object) as object
    s = m.z.session
    q = SealRequest(s, method, params, false)
    r = Post(s.base + "/v2/message", q.body, 15)
    if r.problem <> invalid then return r
    o = OpenReply(s, q.seq, r.text)
    if o = invalid then return { problem: "unreachable" }
    if o.error <> invalid then return { problem: o.error }
    return o
end function

' Asks for something without waiting. `after` is called with { result } or { problem }, and `ctx`.
sub Send(method as string, params as object, after as dynamic, ctx as object, media = false as boolean)
    r = { method: method, params: params, after: after, ctx: ctx, media: media, tries: 0 }
    if method = "artwork.read" then m.z.later.push(r) else m.z.queue.push(r)
end sub
sub Pump()
    z = m.z
    while z.busy.count() < 4 and (z.queue.count() > 0 or z.later.count() > 0)
        if z.session = invalid
            why = Connect()
            if why <> ""
                all = z.queue
                all.append(z.later)
                z.queue = []
                z.later = []
                for each r in all
                    Give(r, { problem: why })
                end for
                return
            end if
        end if
        if z.queue.count() > 0 then r = z.queue.shift() else r = z.later.pop()  ' the poster asked for last is the one on the screen
        Dispatch(r)
    end while
end sub
sub Dispatch(r as object)
    z = m.z
    s = z.session
    q = SealRequest(s, r.method, r.params, r.media)
    path = "/v2/message"
    if r.media then path = "/v2/media"
    if z.free.count() > 0
        t = z.free.pop()
        t.setUrl(s.base + path)
    else
        t = Transfer(s.base + path)
    end if
    t.setMessagePort(z.port)
    r.session = s
    r.seq = q.seq
    r.transfer = t
    z.last.mark()
    if r.media
        r.file = "tmp:/m" + t.getIdentity().toStr()
        WriteAsciiFile(r.file + "q", FormatJson(q.body))
        good = t.asyncPostFromFileToFile(r.file + "q", r.file)
    else
        good = t.asyncPostFromString(FormatJson(q.body))
    end if
    if good then z.busy[t.getIdentity().toStr()] = r else Again(r, "unreachable")
end sub
sub Finished(e as object)
    z = m.z
    id = e.getSourceIdentity().toStr()
    r = z.busy[id]
    if r = invalid or e.getInt() <> 1 then return
    z.busy.delete(id)
    if z.free.count() < 4 then z.free.push(r.transfer)
    r.transfer = invalid
    why = Reason(e.getResponseCode())
    if why <> "" then
        Again(r, why)
        return
    end if
    if r.media
        data = CreateObject("roByteArray")
        data.readFile(r.file)
        DeleteFile(r.file)
        DeleteFile(r.file + "q")
        kind = e.getResponseHeaders()["content-type"]
        if kind <> invalid and left(kind, 16) = "application/json" then o = OpenReply(r.session, r.seq, data.toAsciiString()) else o = OpenMedia(r.session, r.seq, data)
    else
        o = OpenReply(r.session, r.seq, e.getString())
    end if
    if o = invalid then
        Again(r, "unreachable")
        return
    end if
    if o.error <> invalid then Give(r, { problem: o.error }) else Give(r, o)
end sub
' Once more with a new session, in case the server started again or this TV moved to another network
sub Again(r as object, why as string)
    z = m.z
    if z.session <> invalid and r.session <> invalid and z.session.tag = r.session.tag and why <> "many" then z.session = invalid
    r.tries = r.tries + 1
    if r.tries > 1 or why = "many" then
        Give(r, { problem: why })
        return
    end if
    z.queue.unshift(r)
end sub
sub Give(r as object, o as object)
    if r.after <> invalid
        f = r.after
        f(o, r.ctx)
    end if
end sub

' ---- The library
sub GotPage(o as object, c as object)
    if o.problem <> invalid then
        m.z.say({ id: c.id, problem: o.problem })
        return
    end if
    p = o.result
    c.items.append(p.items)
    if c.libraries.count() = 0
        c.libraries = p.libraries
        if p.continue <> invalid then c.going = p.continue
    end if
    if p.next <> invalid then
        Send("library.list", { offset: p.next }, GotPage, c)
        return
    end if
    items = {}
    by = {}
    for each i in c.items
        items[i.id] = i
        k = i.library.toStr()
        if by[k] = invalid then by[k] = []
        by[k].push(i)
    end for
    rows = CreateObject("roSGNode", "ContentNode")
    if c.going.count() > 0
        row = rows.createChild("ContentNode")
        row.title = Txt("continue_watching")
        for each id in c.going
            i = items[id]
            if i <> invalid then row.appendChild(VideoCard(i))
        end for
    end if
    shelves = []
    for each l in c.libraries
        mine = by[l.id.toStr()]
        if mine <> invalid
            titles = []
            known = {}
            for each i in mine  ' already sorted by the server
                if i.show <> ""
                    k = lcase(i.show)
                    if known[k] = invalid
                        known[k] = { name: i.show, series: true, ids: [] }
                        titles.push(known[k])
                    end if
                    known[k].ids.push(i.id)
                else
                    titles.push({ name: i.title, series: false, ids: [i.id] })
                end if
            end for
            shelves.push({ id: l.id, name: l.name, type: l.type, titles: titles })
            row = rows.createChild("ContentNode")
            row.title = l.name
            for each x in titles
                row.appendChild(TitleCard(x, items[x.ids[0]]))
            end for
        end if
    end for
    m.z.say({ id: c.id, items: items, shelves: shelves, rows: rows })
end sub

' ---- Pictures. Decrypted into the TV's temporary memory, which is emptied when Zest closes.
sub WantPicture(c as object)
    z = m.z
    key = c.key
    if z.pictures[key] <> invalid then
        z.say({ id: c.id, key: key, picture: z.pictures[key] })
        return
    end if
    if z.missing[key] <> invalid then
        z.say({ id: c.id, key: key, picture: "" })
        return
    end if
    if z.wanted[key] <> invalid then return
    z.wanted[key] = true
    params = { item: c.item, offset: 0 }
    if c.show then params.show = true
    Send("artwork.read", params, GotPicture, { key: key, id: c.id, params: params, data: CreateObject("roByteArray") }, true)
    if z.later.count() > 40  ' scrolled past long ago
        r = z.later.shift()
        z.wanted.delete(r.ctx.key)
        z.say({ id: r.ctx.id, key: r.ctx.key, picture: "", dropped: true })
    end if
end sub
sub GotPicture(o as object, c as object)
    z = m.z
    if o.problem = invalid
        piece = Unpadded(o.result)
        if piece = invalid then o = { problem: "unreachable" }
    end if
    if o.problem = invalid
        c.data.append(piece)
        if piece.count() = 1048572 and c.data.count() < 12000000
            c.params.offset = c.data.count()
            Send("artwork.read", c.params, GotPicture, c, true)
            return
        end if
    end if
    z.wanted.delete(c.key)
    if o.problem <> invalid or c.data.count() < 16
        if o.problem = "not_found" then z.missing[c.key] = true
        z.say({ id: c.id, key: c.key, picture: "" })
        return
    end if
    kind = ".jpg"
    if c.data[0] = 137 then kind = ".png"
    z.made = z.made + 1
    path = "tmp:/p" + z.made.toStr() + kind
    c.data.writeFile(path)
    z.pictures[c.key] = path
    z.order.push(c.key)
    while z.order.count() > 150
        old = z.order.shift()
        DeleteFile(z.pictures[old])
        z.pictures.delete(old)
    end while
    z.say({ id: c.id, key: c.key, picture: path })
end sub
sub DropPictures()
    for each k in m.z.pictures
        DeleteFile(m.z.pictures[k])
    end for
    m.z.pictures = {}
    m.z.order = []
    m.z.missing = {}
end sub

' ---- Playing
sub GotTracks(o as object, c as object)
    if o.problem = "preparing" and c.tries < 30
        c.tries = c.tries + 1
        Send("stream.open", { item: c.item }, GotTracks, c)
        return
    end if
    if o.problem <> invalid then
        m.z.say({ id: c.id, problem: o.problem })
        return
    end if
    sounds = []
    for each t in o.result.tracks
        if t.kind = "audio" and CanHear(t.codec) then sounds.push({ id: t.id, language: t.language })
    end for
    m.z.say({ id: c.id, sounds: sounds })
end sub
sub GotLink(o as object, c as object)
    z = m.z
    if o.problem = "preparing"
        z.say({ id: c.id, more: true, preparing: true })
        Send("stream.link", { item: c.item }, GotLink, c)
        return
    end if
    if o.problem <> invalid then
        z.say({ id: c.id, problem: o.problem })
        return
    end if
    link = o.result
    if link.tracks.count() = 0 or link.tracks[0].kind <> "video" or not CanSee(link.tracks[0].codec) then
        z.say({ id: c.id, problem: "unplayable" })
        return
    end if
    if z.server = invalid then z.server = StartKeyServer(z.port)
    if z.server = invalid then
        z.say({ id: c.id, problem: "player" })
        return
    end if
    sound = SoundFor(link.tracks, c.language, c.sound)
    seconds = 0#
    for each p in link.tracks[0].pieces
        seconds = seconds + p[0]
    end for
    url = Publish(z.server, Playlists(z.session.base, link, sound)) + "main.m3u8"
    z.say({ id: c.id, url: url, sound: sound, seconds: seconds })
end sub
sub GotSubtitles(o as object, c as object)
    if o.problem <> invalid then
        m.z.say({ id: c.id, problem: o.problem })
        return
    end if
    piece = Unpadded(o.result)
    if piece = invalid then
        m.z.say({ id: c.id, problem: "unreachable" })
        return
    end if
    c.data.append(piece)
    if piece.count() = 1048572 and c.data.count() < 4000000 then
        Send("subtitle.read", { item: c.item, index: c.index, offset: c.data.count() }, GotSubtitles, c, true)
        return
    end if
    m.z.say({ id: c.id, cues: ReadCues(c.data.toAsciiString(), c.format) })
end sub
