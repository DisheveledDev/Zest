sub init()
    m.top.functionName = "work"
end sub
sub work()
    port = CreateObject("roMessagePort")
    m.top.observeField("ask", port)
    ApiStart(port, sub(o as object)
            if o.picture <> invalid then m.top.picture = o else m.top.said = o  ' m is what it was called on
        end sub)
    m.z.top = m.top
    m.top.listening = true
    while true
        e = wait(1000, port)
        if type(e) = "roSGNodeEvent" then ApiDo(e.getData()) else ApiEvent(e)
    end while
end sub
