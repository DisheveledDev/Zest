' A session with a home server: the basic kind of docs/PROTOCOL-2.md.
function Algorithm() as string
    return "PSK/AES-256-CBC-HMAC-SHA-256"
end function
function DeviceFromCode(code as string) as object
    prk = Mac(Raw("zest/2 one-time code"), Raw(code))
    return { device: Expand(prk, Raw("zest/2 device"), 16), secret: Expand(prk, Raw("zest/2 secret"), 32) }
end function
function NextSecret(secret as object) as object
    return Expand(secret, Raw("zest/2 next"), 32)
end function
' Says which TV this is, to the server alone, and is different for every session
function StartTag(secret as object, nonce as object) as object
    return Expand(secret, Parts(["zest/2 device tag", nonce]), 16)
end function
function StartHash(tag as object, nonce as object) as object
    return Hash(["zest/2 start", Algorithm(), tag, nonce, ""])
end function
function StartKey(secret as object, start as object) as object
    return Expand(Mac(Raw("zest/2 start"), secret), Join([Raw("zest/2 start"), start]), 64)
end function
function SessionKeys(secret as object, start as object, mine as object, sid as object, theirs as object) as object
    th = Hash(["zest/2 session transcript", start, sid, theirs, ""])
    prk = Mac(secret, Join([mine, theirs]))
    return { th: th, client: Expand(prk, Join([Raw("zest/2 session client"), th]), 64), server: Expand(prk, Join([Raw("zest/2 session server"), th]), 64), reply: Expand(prk, Join([Raw("zest/2 session reply"), th]), 64) }
end function
' The answer as text, or why there is none: refused, many or unreachable
function Post(url as string, body as object, seconds as integer) as object
    port = CreateObject("roMessagePort")
    t = Transfer(url)
    t.setMessagePort(port)
    if not t.asyncPostFromString(FormatJson(body)) then return { problem: "unreachable" }
    msg = wait(seconds * 1000, port)
    if type(msg) <> "roUrlEvent"
        t.asyncCancel()
        return { problem: "unreachable" }
    end if
    why = Reason(msg.getResponseCode())
    if why <> "" then return { problem: why }
    return { text: msg.getString() }
end function
function Transfer(url as string) as object
    t = CreateObject("roUrlTransfer")
    t.setUrl(url)
    if left(url, 6) = "https:"
        t.setCertificatesFile("common:/certs/ca-bundle.crt")
        t.initClientCertificates()
    end if
    t.addHeader("Content-Type", "application/json")
    t.setMinimumTransferRate(1, 45)
    return t
end function
function Reason(status as integer) as string
    if status = 200 then return ""
    if status = 403 then return "refused"
    if status = 429 then return "many"
    return "unreachable"
end function
' Starts a session at one address. Gives { session, hello } or { problem }.
function StartSession(base as string, secret as object) as object
    mine = Fresh()
    tag = StartTag(secret, mine)
    start = StartHash(tag, mine)
    r = Post(base + "/v2/session", { v: 2, alg: Algorithm(), tag: tag.toBase64String(), nonce: mine.toBase64String(), payload: Seal(StartKey(secret, start), Parts(["zest/2 start", start]), Padded({})).toBase64String() }, 8)
    if r.problem <> invalid then return r
    j = ParseJson(r.text)
    if type(j) <> "roAssociativeArray" or not IsText(j.sid) or not IsText(j.nonce) or not IsText(j.payload) then return { problem: "unreachable" }
    s = { base: base, sid: From64(j.sid), seq: 0 }
    s.keys = SessionKeys(secret, start, mine, s.sid, From64(j.nonce))
    plain = Unseal(s.keys.reply, Parts(["zest/2 start reply", s.keys.th]), From64(j.payload))
    if plain = invalid then return { problem: "unreachable" }  ' something else answered
    hello = ParseJson(plain.toAsciiString())
    if type(hello) <> "roAssociativeArray" then return { problem: "unreachable" }
    s.tag = s.sid.toHexString()
    return { session: s, hello: hello }
end function
' The next request, ready to be sent
function SealRequest(s as object, method as string, params as object, media as boolean) as object
    n = U64(s.seq)
    label = "zest/2 message"
    if media then label = "zest/2 media"
    out = { seq: s.seq, body: { v: 2, sid: s.sid.toBase64String(), seq: s.seq, payload: Seal(s.keys.client, Parts([label, Algorithm(), s.sid, n]), Padded({ "method": method, "params": params })).toBase64String() } }
    s.seq = s.seq + 1
    return out
end function
' { result }, { error } or invalid if it is not the server's answer to this request
function OpenReply(s as object, seq as integer, text as string) as object
    j = ParseJson(text)
    if type(j) <> "roAssociativeArray" or j.n = invalid or not IsText(j.payload) then return invalid
    plain = Unseal(s.keys.server, Parts(["zest/2 message reply", Algorithm(), s.sid, U64(seq), U64(int(j.n))]), From64(j.payload))
    if plain = invalid then return invalid
    o = ParseJson(plain.toAsciiString())
    if type(o) <> "roAssociativeArray" then return invalid
    if o.error <> invalid then return { error: o.error.code }
    return { result: o.result }
end function
function OpenMedia(s as object, seq as integer, data as object) as object
    if data.count() < 8 then return invalid
    about = Parts(["zest/2 media reply", Algorithm(), s.sid, U64(seq), Part(data, 0, 8)])
    plain = Unseal(s.keys.server, about, Part(data, 8, data.count() - 8))
    if plain = invalid then return invalid
    return { result: plain }
end function
' A part of a picture or subtitles, without what hid its size: its length, the data, then zeros. Invalid if it is not one.
function Unpadded(b as object) as object
    if b.count() < 4 then return invalid
    n = (b[0] << 24) + (b[1] << 16) + (b[2] << 8) + b[3]
    if n < 0 or n > b.count() - 4 then return invalid
    return Part(b, 4, n)
end function
function IsText(x as dynamic) as boolean
    return x <> invalid and GetInterface(x, "ifString") <> invalid
end function
' "192.168.1.20" becomes "http://192.168.1.20:42420"
function BaseOf(address as string) as string
    text = lcase(address.trim())
    for each start in ["http://", "https://"]
        if left(text, len(start)) = start then text = mid(text, len(start) + 1)
    end for
    slash = instr(1, text, "/")
    if slash > 0 then text = left(text, slash - 1)
    if text = "" or instr(1, text, " ") > 0 then return ""
    bracket = instr(1, text, "]")
    colons = text.split(":").count() - 1
    if bracket = 0 and colons > 1 then text = "[" + text + "]"
    if (bracket > 0 and right(text, 1) = "]") or colons <> 1 and bracket = 0 then text = text + ":42420"
    return "http://" + text
end function
