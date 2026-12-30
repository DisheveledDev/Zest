' Gives the player its list and key from inside the TV. It listens on 127.0.0.1 only, so nothing else on the network can ask.
function StartKeyServer(portNumber as integer) as object
    s = { port: CreateObject("roMessagePort"), files: {}, open: {}, asked: 0 }
    s.listener = CreateObject("roStreamSocket")
    a = CreateObject("roSocketAddress")
    a.setAddress("127.0.0.1:" + portNumber.toStr())
    s.listener.setMessagePort(s.port)
    if not s.listener.setAddress(a) then return invalid
    s.listener.notifyReadable(true)
    s.listener.listen(4)
    if not s.listener.eOK() then return invalid
    return s
end function
sub Answer(s as object, e as object)
    id = e.getSocketID()
    if id = s.listener.getID()
        if not s.listener.isReadable() then return
        c = s.listener.accept()
        if c <> invalid
            c.setMessagePort(s.port)
            c.notifyReadable(true)
            s.open[c.getID().toStr()] = { socket: c, text: "" }
        end if
        return
    end if
    c = s.open[id.toStr()]
    if c = invalid then return
    text = c.socket.receiveStr(4096)
    c.text = c.text + text
    if len(text) > 0 and instr(1, c.text, chr(13) + chr(10) + chr(13) + chr(10)) = 0 and len(c.text) < 8192 then return
    words = c.text.split(" ")
    file = invalid
    if words.count() > 1 then file = s.files[words[1]]
    if file <> invalid
        s.asked = s.asked + 1
        reply = Raw("HTTP/1.1 200 OK" + chr(13) + chr(10) + "Content-Type: " + file.kind + chr(13) + chr(10) + "Content-Length: " + file.data.count().toStr() + chr(13) + chr(10) + "Connection: close" + chr(13) + chr(10) + chr(13) + chr(10))
        reply.append(file.data)
    else
        reply = Raw("HTTP/1.1 404 Not Found" + chr(13) + chr(10) + "Content-Length: 0" + chr(13) + chr(10) + "Connection: close" + chr(13) + chr(10) + chr(13) + chr(10))
    end if
    sent = 0
    while sent < reply.count()
        n = c.socket.send(reply, sent, reply.count() - sent)
        if n <= 0 then exit while
        sent = sent + n
    end while
    c.socket.close()
    s.open.delete(id.toStr())
end sub
