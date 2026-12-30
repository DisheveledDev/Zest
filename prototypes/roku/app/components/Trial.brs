' Shows the results, and plays what the worker asks for. A Video node can only be used from here.
sub init()
    m.worker = m.top.findNode("worker")
    m.video = m.top.findNode("video")
    m.tick = m.top.findNode("tick")
    m.worker.observeField("lines", "onLines")
    m.worker.observeField("play", "onPlay")
    m.tick.observeField("fire", "onTick")
    m.worker.control = "run"
end sub
sub onLines()
    m.top.findNode("lines").text = m.worker.lines
end sub
sub onPlay()
    m.video.control = "stop"
    c = CreateObject("roSGNode", "ContentNode")
    c.url = m.worker.play.url
    c.streamFormat = "hls"
    m.video.content = c
    m.started = CreateObject("roTimespan")
    m.first = -1
    m.jumped = false
    m.video.control = "play"
    m.tick.control = "start"
end sub
' Plays for 8 seconds, jumps to 0:40, plays 4 more, then says how it went.
sub onTick()
    ms = m.started.totalMilliseconds()
    if m.first < 0 and m.video.state = "playing" and m.video.position > 0 then m.first = ms
    if m.video.state = "error"
        finish("failed: " + m.video.errorCode.toStr() + " " + m.video.errorMsg)
    else if not m.jumped and m.first >= 0 and ms > m.first + 8000
        m.jumped = true
        m.jumpAt = ms
        m.video.seek = 40
    else if m.jumped and ms > m.jumpAt + 8000
        if m.video.position > 41 then finish("plays, first picture after " + m.first.toStr() + " ms, jumps") else finish("plays, but the jump stopped at " + m.video.position.toStr())
    else if ms > 40000
        finish("did not start: " + m.video.state)
    end if
end sub
sub finish(result as string)
    m.tick.control = "stop"
    m.video.control = "stop"
    m.worker.played = result
end sub
