' Gives the player its lists and key from inside the TV. It listens on 127.0.0.1 only, so nothing else on the network can ask.
function StartKeyServer(port as object) as object
    for number = 42490 to 42499
        s = { port: port, files: {}, open: {}, base: "http://127.0.0.1:" + number.toStr() }
        s.listener = CreateObject("roStreamSocket")
        a = CreateObject("roSocketAddress")
        a.setAddress("127.0.0.1:" + number.toStr())
        s.listener.setMessagePort(port)
        if s.listener.setAddress(a)
            s.listener.notifyReadable(true)
            if s.listener.listen(4) and s.listener.eOK() then return s
        end if
        s.listener.close()
    end for
    return invalid
end function
' Puts files at an address nobody can guess, in place of the last ones. Gives the address.
function Publish(s as object, files as object) as string
    folder = "/" + Fresh().toHexString() + "/"
    s.files = {}
    for each name in files
        s.files[folder + name] = files[name]
    end for
    return s.base + folder
end function
sub AnswerSocket(s as object, e as object)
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
    if words.count() > 1 and (words[0] = "GET" or words[0] = "HEAD") then file = s.files[words[1]]
    line = chr(13) + chr(10)
    if file <> invalid
        reply = Raw("HTTP/1.1 200 OK" + line + "Content-Type: " + file.kind + line + "Content-Length: " + file.data.count().toStr() + line + "Connection: close" + line + line)
        if words[0] = "GET" then reply.append(file.data)
    else
        reply = Raw("HTTP/1.1 404 Not Found" + line + "Content-Length: 0" + line + "Connection: close" + line + line)
    end if
    sent = 0
    idle = 0
    while sent < reply.count() and idle < 100
        n = c.socket.send(reply, sent, reply.count() - sent)
        if n > 0
            sent = sent + n
            idle = 0
        else if c.socket.eWouldBlock() or c.socket.eAgain()
            sleep(20)
            idle = idle + 1
        else
            exit while
        end if
    end while
    c.socket.close()
    s.open.delete(id.toStr())
end sub
