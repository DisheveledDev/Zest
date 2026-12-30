' The basic kind of docs/PROTOCOL-2.md: SHA-256, HMAC and AES-256-CBC, all built into Roku.
function Raw(text as string) as object
    b = CreateObject("roByteArray")
    b.fromAsciiString(text)
    return b
end function
function From64(text as string) as object
    b = CreateObject("roByteArray")
    b.fromBase64String(text)
    return b
end function
function Join(list as object) as object
    out = CreateObject("roByteArray")
    for each p in list
        out.append(p)
    end for
    return out
end function
function Part(b as object, start as integer, length as integer) as object
    out = CreateObject("roByteArray")
    if length > 0 then out.fromHexString(mid(b.toHexString(), start * 2 + 1, length * 2))
    return out
end function
function U32(n as integer) as object
    b = CreateObject("roByteArray")
    b.push((n >> 24) and 255)
    b.push((n >> 16) and 255)
    b.push((n >> 8) and 255)
    b.push(n and 255)
    return b
end function
function U64(n as integer) as object
    return Join([U32(0), U32(n)])
end function
' Each part with its length in front
function Parts(list as object) as object
    out = CreateObject("roByteArray")
    for each p in list
        if type(p) = "roByteArray" then b = p else b = Raw(p)
        out.append(U32(b.count()))
        out.append(b)
    end for
    return out
end function
function Hash(list as object) as object
    d = CreateObject("roEVPDigest")
    d.setup("sha256")
    out = CreateObject("roByteArray")
    out.fromHexString(d.process(Parts(list)))
    return out
end function
function Mac(key as object, data as object) as object
    h = CreateObject("roHMAC")
    if h.setup("sha256", key) <> 0 then return CreateObject("roByteArray")
    return h.process(data)
end function
function Expand(prk as object, info as object, length as integer) as object
    out = CreateObject("roByteArray")
    last = CreateObject("roByteArray")
    i = 1
    while out.count() < length
        count = CreateObject("roByteArray")
        count.push(i)
        last = Mac(prk, Join([last, info, count]))
        if last.count() = 0 then return last
        out.append(last)
        i = i + 1
    end while
    return Part(out, 0, length)
end function
function Aes(encrypt as boolean, key as object, first as object, data as object) as object
    c = CreateObject("roEVPCipher")
    if c.setup(encrypt, "aes-256-cbc", key.toHexString(), first.toHexString(), 1) <> 0 then return invalid
    return c.process(data)
end function
function Seal(key as object, about as object, plain as object) as object
    k = Part(key, 32, 32)
    body = Aes(true, Part(key, 0, 32), Part(Mac(k, Join([Parts(["zest/2 iv"]), about])), 0, 16), plain)
    return Join([body, Mac(k, Join([about, body]))])
end function
' Nothing is decrypted unless the check at the end is right.
function Unseal(key as object, about as object, sealed as object) as object
    if sealed.count() < 48 then return invalid
    k = Part(key, 32, 32)
    body = Part(sealed, 0, sealed.count() - 32)
    want = Mac(k, Join([about, body]))
    wrong = 0
    if want.count() <> 32 then return invalid
    for i = 0 to 31
        a = want[i]
        b = sealed[sealed.count() - 32 + i]
        wrong = wrong or ((a or b) - (a and b))
    end for
    if wrong <> 0 then return invalid
    return Aes(false, Part(key, 0, 32), Part(Mac(k, Join([Parts(["zest/2 iv"]), about])), 0, 16), body)
end function
function Padded(data as object) as object
    s = FormatJson(data)
    n = 256
    while n < len(s)
        n = n * 2
    end while
    return Raw(s + string(n - len(s), " "))
end function
' Not secret, only never the same twice: the session's keys also depend on the device's secret and the server's number.
function Fresh() as object
    d = CreateObject("roDeviceInfo")
    return Hash([d.getRandomUUID(), d.getRandomUUID(), CreateObject("roDateTime").asSeconds().toStr()])
end function
