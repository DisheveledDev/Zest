function Algorithm() as string
    return "PSK/AES-256-CBC-HMAC-SHA-256"
end function
function DeviceFromCode(code as string) as object
    text = ucase(code).replace("-", "").replace(" ", "")
    prk = Mac(Raw("zest/2 one-time code"), Raw(text))
    return { device: Expand(prk, Raw("zest/2 device"), 16), secret: Expand(prk, Raw("zest/2 secret"), 32) }
end function
function StartHash(device as object, nonce as object) as object
    return Hash(["zest/2 start", Algorithm(), device, nonce, ""])
end function
function StartKey(secret as object, start as object) as object
    return Expand(Mac(Raw("zest/2 start"), secret), Join([Raw("zest/2 start"), start]), 64)
end function
function SessionKeys(secret as object, start as object, mine as object, sid as object, theirs as object) as object
    th = Hash(["zest/2 session transcript", start, sid, theirs, ""])
    prk = Mac(secret, Join([mine, theirs]))
    return { th: th, client: Expand(prk, Join([Raw("zest/2 session client"), th]), 64), server: Expand(prk, Join([Raw("zest/2 session server"), th]), 64), reply: Expand(prk, Join([Raw("zest/2 session reply"), th]), 64) }
end function
function Post(url as string, body as object) as object
    port = CreateObject("roMessagePort")
    t = CreateObject("roUrlTransfer")
    t.setMessagePort(port)
    t.setUrl(url)
    t.addHeader("Content-Type", "application/json")
    t.retainBodyOnError(true)
    if not t.asyncPostFromString(FormatJson(body)) then return invalid
    msg = wait(10000, port)
    if type(msg) <> "roUrlEvent" or msg.getResponseCode() <> 200 then return invalid
    return ParseJson(msg.getString())
end function
function StartSession(base as string, device as object, secret as object) as object
    mine = Fresh()
    start = StartHash(device, mine)
    r = Post(base + "/v2/session", { v: 2, alg: Algorithm(), device: device.toBase64String(), nonce: mine.toBase64String(), payload: Seal(StartKey(secret, start), Parts(["zest/2 start", start]), Padded({})).toBase64String() })
    if r = invalid then return invalid
    s = { base: base, sid: From64(r.sid), seq: 0 }
    s.keys = SessionKeys(secret, start, mine, s.sid, From64(r.nonce))
    if Unseal(s.keys.reply, Parts(["zest/2 start reply", s.keys.th]), From64(r.payload)) = invalid then return invalid
    return s
end function
function Ask(s as object, method as string, params as object) as object
    n = U64(s.seq)
    r = Post(s.base + "/v2/message", { v: 2, sid: s.sid.toBase64String(), seq: s.seq, payload: Seal(s.keys.client, Parts(["zest/2 message", Algorithm(), s.sid, n]), Padded({ "method": method, "params": params })).toBase64String() })
    s.seq = s.seq + 1
    if r = invalid then return invalid
    plain = Unseal(s.keys.server, Parts(["zest/2 message reply", Algorithm(), s.sid, n, U64(r.n)]), From64(r.payload))
    if plain = invalid then return invalid
    return ParseJson(plain.toAsciiString())
end function
