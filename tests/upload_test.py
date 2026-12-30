#!/usr/bin/env python3
"""Adds videos through the web admin, then gives it every reason to refuse. Usage: upload_test.py ZESTD"""
import http.client, json, os, pathlib, socket, sqlite3, ssl, stat, subprocess, sys, tempfile, time
from ports import picker
zestd = os.path.abspath(sys.argv[1]); tmp = tempfile.TemporaryDirectory(); root = pathlib.Path(tmp.name).resolve(); data = root / "data"; checks = 0; apart = sys.platform != "darwin"
films, tv, home, spare = (root / n for n in ("films", "tv", "home", "spare")); [d.mkdir() for d in (films, tv, home, spare)]
free = picker(32000, 34000); port, admin = free(), free(); tls = ssl._create_unverified_context(); pw = "purple kettle orbit"
def ok(x, why):
    global checks; checks += 1
    assert x, why
def call(method, path, body=None, cookie=None, headers={}, raw=None):
    c = http.client.HTTPSConnection("127.0.0.1", admin, context=tls, timeout=30); h = {"Content-Type": "application/json", "X-Zest": "1"} if method == "POST" else {}
    if cookie: h["Cookie"] = cookie
    h.update(headers); c.request(method, path, raw if raw is not None else json.dumps(body) if body is not None else None, {k: v for k, v in h.items() if v is not None}); r = c.getresponse(); d = r.read()
    return r.status, json.loads(d), r
def until(f, what):
    end = time.time() + 30
    while time.time() < end:
        if x := f(): return x
        time.sleep(.05)
    raise SystemExit(f"FAIL: {what} took too long: {A('uploads')}")
def db(sql, *v):
    d = sqlite3.connect(data / "library.db", timeout=20)
    try:
        with d: return d.execute(sql, v).fetchall()
    finally: d.close()
subprocess.run([zestd, "--data-dir", data, "setup", "--media", films, "--type", "films"], input="me@example.com\n", text=True, check=True, capture_output=True)
subprocess.run([zestd, "--data-dir", data, "set-password"], input=pw + "\n", text=True, check=True, capture_output=True)
log = open(root / "log", "w"); run = lambda *a: subprocess.Popen([zestd, "--data-dir", data, *a], stdout=log, stderr=log)
server = run("run", "--port", str(port), "--admin-port", str(admin), "--local-only", "--no-discovery", "--convert-pause", "50"); filer = None
try:
    for _ in range(100):
        try: socket.create_connection(("127.0.0.1", admin), 1).close(); break
        except OSError: time.sleep(.1)
    C = call("POST", "/api/login", {"password": pw})[2].getheader("Set-Cookie").split(";")[0]
    def A(path, body=None): return call("POST" if body is not None else "GET", "/api/" + path, body, C)[1]
    for n, t, f in (("TV", "tv", [tv, spare]), ("Home", "home", [home])): A("libraries", {"name": n, "type": t, "folders": [str(x) for x in f]})
    L = {l["type"]: l["id"] for l in A("libraries")["libraries"]}
    F = lambda *names, size=10: [{"name": n, "size": size} for n in names]
    plan = lambda kind, files, **k: A("uploads/plan", {"library": L[kind], "files": files, **k})
    goals = lambda p: [f["goal"] for f in p["files"]]
    piece = lambda id, n, at, b, c=C, **h: call("POST", f"/api/uploads/part?{id}.{n}.{at}", None, c, {"Content-Type": "application/octet-stream", **h}, b)
    # what the names mean
    p = plan("films", F("The.Italian.Job.1969.1080p.BluRay.mp4", "cover.jpg", "The.Italian.Job.1969.en.srt", "2_French.srt", "3_English.srt", "pt-BR.srt", "English.forced.srt", "German.srt", "Klingon.srt", "es.sdh.vtt", "x.exe"))
    T = "The Italian Job (1969)"; ok((p["title"], p["year"], p["folder"]) == ("The Italian Job", 1969, T), "film"); ok(p["root"] == str(films) and not p["taken"] and not p["have"] and p["space"], "free")
    ok(goals(p) == [T + x for x in (".mp4", ".jpg", ".en.srt", ".fr.srt", ".en.2.srt", ".pt-BR.srt", ".en.forced.srt", ".de.srt", ".srt", ".es.sdh.vtt")] + [""], f"companions {goals(p)}")
    p = plan("tv", F("Some.Show.S02E03.The.Name.720p.mkv", "Some.Show.S02E03.nfo", "a.png", "a-poster.jpg", "b.jpg")); N = "Some Show - S02E03 - The Name"
    ok(p["folder"] == "Some Show/Season 02/Episode 03", p["folder"]); ok(goals(p)[:2] == [N + ".mkv", N + ".nfo"] and goals(p)[3] == N + ".jpg" and len(set(goals(p))) == 5, goals(p))
    ok(plan("tv", F("Firefly/Season 1/02 - The Train Job.mkv"))["folder"] == "Firefly/Season 01/Episode 02", "a dropped folder says more"); ok(plan("tv", F("S00E01.mkv"))["missing"] == ["title"], "which series?")
    p = plan("tv", F("x.mkv"), title="Show", season=0, episode=4, last=5, name="A/B: C?"); ok(p["folder"] == "Show/Specials/Episode 04-05" and goals(p) == ["Show - S00E04-E05 - A-B - C.mkv"], "specials and safe names")
    ok(plan("home", F("Beach 2019.mov"))["folder"] == "Beach 2019", "home"); ok(goals(plan("films", F("a.mp4") + [{"name": "b.srt", "size": 5, "language": "cy"}]))[1] == "a.cy.srt", "language chosen by hand")
    for title in ("../../etc", "/etc/passwd", "..", ". .", "a\\b", "x" * 199, "é" * 90, "tab\there"):
        g = plan("films", F("v.mp4"), title=title); ok(g["missing"] or (len(g["folder"].encode()) < 200 and "/" not in g["folder"] and not g["folder"].startswith(".") and "\t" not in g["folder"]), title)
    e = lambda kind, files, **k: plan(kind, files, **k).get("error")
    ok(e("films", F("a.srt")) == "upload_no_video" and e("films", F("a.mp4", "b.mkv")) == "upload_two_videos" and e("films", F("a.mp4", size=0)) == "upload_empty" and e("films", F("a.mp4", size=1 << 41)) == "upload_large", "refused")
    ok(e("films", F("a.mp4"), folder="/etc") == "upload_folder" and A("uploads/plan", {"library": 99, "files": F("a.mp4")})["error"] == "upload_library" and e("films", F("a.mp4"), title="A", year=3) == "upload_fields" and e("films", []) == "upload_files", "refused too")
    ok(A("uploads", {"library": L["tv"], "files": F("mystery.mkv")})["error"] == "upload_fields", "an episode needs its number"); ok(A("uploads", {"library": L["films"], "files": F("a.mp4", size=1 << 40)})["error"] == "upload_space", "no room"); ok(not (data / "uploads").exists(), "nothing made yet")
    ok(A("uploads/look", {"library": L["films"], "title": "Alien"}) == {"matches": [], "best": -1, "name": "", "asked": False}, "never looked up when that is off")
    # who may send
    for path in ("uploads/plan", "uploads", "uploads/look", "uploads/remove", "uploads/retry"): ok(call("POST", "/api/" + path, {})[0] == 401, path)
    ok(call("GET", "/api/uploads")[0] == 401 and piece("0" * 32, 0, 0, b"x", None)[0] == 401, "signed in only")
    ok(piece("0" * 32, 0, 0, b"x", **{"X-Zest": None})[0] == 403 and piece("0" * 32, 0, 0, b"x", **{"Content-Type": "text/plain"})[0] == 403 and piece("0" * 32, 0, 0, b"x", Origin="https://evil.example")[0] == 403, "other websites")
    def big(path, n, cookie):  # refused from its headers, before any of it is sent
        with tls.wrap_socket(socket.create_connection(("127.0.0.1", admin), 10)) as k:
            k.sendall(f"POST {path} HTTP/1.1\r\nHost: localhost\r\nX-Zest: 1\r\nContent-Type: {'application/octet-stream' if 'part' in path else 'application/json'}\r\nCookie: {cookie}\r\nContent-Length: {n}\r\n\r\n".encode()); return k.recv(100)
    for a in (("/api/uploads/part?x", 100000, "x"), ("/api/uploads", 100000, C), ("/api/uploads/part?x", (8 << 20) + 1, C)): ok(b" 413 " in big(*a), f"too big {a[:2]}")
    # sending
    video, words, art = os.urandom((9 << 20) + 123), b"1\n00:00:01,000 --> 00:00:02,000\nHello\n", b"\xff\xd8\xff" + os.urandom(500)
    def begin(kind, files, **k): return A("uploads", {"library": L[kind], "files": [{"name": n, "size": len(b)} for n, b in files], **k})
    def whole(id, files):
        for n, (_, b) in enumerate(files):
            for at in range(0, len(b), 8 << 20): s, d, _ = piece(id, n, at, b[at:at + (8 << 20)]); ok(s == 200, d)
    state = lambda i: next((u["state"] for u in A("uploads")["uploads"] if u["id"] == i), None)
    one = [("Metropolis.1927.mp4", video), ("poster.jpg", art), ("English.srt", words), ("notes.txt", b"no")]; id = begin("films", one)["id"]
    ok(piece(id, 0, 0, video[:1000])[1]["size"] == 1000 and piece(id, 0, 0, video[:1000])[1]["size"] == 1000 and piece(id, 0, 500, b"zz")[1]["size"] == 1000 and piece(id, 0, 5000, b"zz")[1]["size"] == 1000, "a piece sent twice, or out of place, changes nothing")
    ok(piece(id, 0, 1000, b"")[1]["size"] == 1000, "how far it got"); ok(piece(id, 1, 0, art + b"more")[1]["error"] == "upload_files" and piece(id, 3, 0, b"no")[1]["error"] == "upload_gone" and piece(id, 9, 0, b"x")[1]["error"] == "upload_gone" and piece("../../x", 0, 0, b"x")[0] == 400, "only what was agreed")
    ok(all(stat.S_IMODE(f.stat().st_mode) & 0o077 == 0 for f in (data / "uploads").rglob("*")), "private while it waits")
    at = 1000
    while at < len(video): at = piece(id, 0, at, video[at:at + (8 << 20)])[1]["size"]
    piece(id, 1, 0, art); ok(state(id) == "sending", "not all here"); piece(id, 2, 0, words)
    if apart: ok(state(id) == "ready" and not A("uploads")["running"] and not list(films.iterdir()), "nobody to file it yet"); filer = run("convert", "--convert-pause", "50")  # on Linux only this may write there
    until(lambda: state(id) == "done", "filing"); d = films / "Metropolis (1927)"
    ok({f.name: f.read_bytes() for f in d.iterdir()} == {"Metropolis (1927).mp4": video, "Metropolis (1927).jpg": art, "Metropolis (1927).en.srt": words}, "all there, and the same"); ok(not list((data / "uploads").iterdir()), "nothing left behind")
    ok(stat.S_IMODE(d.stat().st_mode) == stat.S_IMODE(films.stat().st_mode) and stat.S_IMODE((d / "Metropolis (1927).mp4").stat().st_mode) == stat.S_IMODE(films.stat().st_mode) & 0o666, "readable by the same people")
    i = A(f"items?{L['films']}")["items"][0]; ok((i["title"], i["year"], bool(i["artwork"]), i["subtitles"]) == ("Metropolis", 1927, True, ["en"]), f"in the library with its picture and subtitles {i}")
    ok(plan("films", F("Metropolis.1927.mp4"))["taken"] and begin("films", one)["error"] == "upload_taken" and plan("films", F("Metropolis.1927.mkv"))["have"], "never over what is there")
    # a series goes where its other episodes are
    (spare / "some show" / "S2").mkdir(parents=True); (spare / "some show" / "S2" / "some.show.s02e01.mkv").write_bytes(b"x"); A("scan", {}); until(lambda: A(f"items?{L['tv']}")["items"], "scan")
    p = plan("tv", F("Some.Show.S02E03.The.Name.mkv")); ok(p["root"] == str(spare) and p["folder"] == "some show/S2/Episode 03" and p["known"] and not p["have"], p["folder"]); ok(plan("tv", F("Some.Show.S02E01.mkv"))["have"], "had already"); ok(plan("tv", F("Some.Show.S03E01.mkv"))["folder"] == "some show/Season 03/Episode 01", "a new season")
    ok(plan("tv", F("Some.Show.S02E03.mkv"), folder=str(tv))["root"] == str(tv), "or where it was asked to go")
    two = [("Some.Show.S02E03.The.Name.mkv", b"v" * 5000), ("a.vtt", b"WEBVTT\n")]; id = begin("tv", two)["id"]; whole(id, two); until(lambda: state(id) == "done", "episode"); new = next(i for i in A(f"items?{L['tv']}")["items"] if i["episode"] == 3)
    ok((new["season"], new["title"], new["subtitles"]) == (2, "The Name", ["und"]) and len({i["show"] for i in A(f"items?{L['tv']}")["items"]}) == 1, f"one series {new}")
    # an ID that was chosen is kept, for a film and for a series that is new
    a = [("Film.2001.mkv", b"f")]; id = begin("films", a, imdb="tt0000001")["id"]; whole(id, a); b = [("Other.S01E01.mkv", b"g")]; j = begin("tv", b, imdb="tt0000002")["id"]; whole(j, b); until(lambda: state(id) == state(j) == "done", "both")
    until(lambda: ("tt0000001",) in db("SELECT imdb FROM match") and ("other", "tt0000002") in db("SELECT show, imdb FROM show_match"), "matches")
    # trouble while it is being put in place
    def stuck(files, before):
        id = begin("films", files)["id"]; before(id); whole(id, files); until(lambda: state(id) in ("failed", "done"), "trouble"); u = next(u for u in A("uploads")["uploads"] if u["id"] == id); return id, u["state"], u["why"]
    late = [("Late.1999.mkv", b"new"), ("Late.1999.srt", words)]; there = films / "Late (1999)" / "Late (1999).mkv"
    def squat(id): there.parent.mkdir(); there.write_bytes(b"old")
    id, s, w = stuck(late, squat); ok((s, w) == ("failed", "taken") and list(there.parent.iterdir()) == [there] and there.read_bytes() == b"old", "someone else got there first")
    there.unlink(); A("uploads/retry", {"id": id}); until(lambda: state(id) == "done", "again"); ok(there.read_bytes() == b"new", "tried again")
    outside = root / "outside"; outside.mkdir(); (films / "Linked (2000)").symlink_to(outside); id, s, w = stuck([("Linked.2000.mkv", b"x")], lambda i: 0); ok(s == "failed" and not list(outside.iterdir()), "never through a link"); ok(A("uploads/remove", {"id": id}) == {} and not (data / "uploads" / id).exists(), "cancelled")
    def tamper(**k):
        def f(id): d = json.loads(db("SELECT data FROM upload WHERE id = ?", id)[0][0]); d["folder"] = k.get("folder", d["folder"]); d["files"][0]["goal"] = k.get("goal", d["files"][0]["goal"]); db("UPDATE upload SET data = ?, root = ? WHERE id = ?", json.dumps(d), k.get("root", str(films)), id)
        return f
    for n, k in enumerate(({"folder": "../outside"}, {"folder": "/a"}, {"folder": ".hidden"}, {"goal": "../x.mkv"}, {"goal": "run.sh"}, {"goal": ".x.mkv"}, {"root": str(outside)})): id, s, _ = stuck([(f"Bad{n}.2000.mkv", b"x")], tamper(**k)); ok(s == "failed", f"the writing side checks for itself {k}"); A("uploads/remove", {"id": id})
    secret = root / "secret"; secret.write_bytes(b"k"); id = begin("films", [("Sly.2000.mkv", b"x"), ("a.jpg", b"k")])["id"]; f = data / "uploads" / id / "1"; f.unlink(); f.symlink_to(secret)
    ok(piece(id, 1, 0, b"k")[0] == 400, "a link is not written through"); piece(id, 0, 0, b"x"); db("UPDATE upload SET state = 'ready' WHERE id = ?", id); until(lambda: state(id) == "failed", "sly"); ok(secret.read_bytes() == b"k" and not list(films.rglob("Sly*.*")), "nor read through")
    ok(not list(outside.iterdir()) and not list(films.rglob(".zest*")) and not list(root.rglob("*.sh")), "nothing out of place")
    # stopped half way: what is already in place stays, and the rest follows
    if apart: filer.kill(); filer.wait()
    else: server.kill(); server.wait(); server = run("run", "--port", str(port), "--admin-port", str(admin), "--local-only", "--no-discovery", "--convert-pause", "50"); time.sleep(1); C = call("POST", "/api/login", {"password": pw})[2].getheader("Set-Cookie").split(";")[0]
    half = [("Half.2002.mkv", b"video"), ("Half.2002.srt", words)]; id = begin("films", half)["id"]; piece(id, 0, 0, b"video", C); (films / "Half (2002)").mkdir(); (films / "Half (2002)" / "Half (2002).srt").write_bytes(words); (data / "uploads" / id / "1").unlink(); db("UPDATE upload SET state = 'ready' WHERE id = ?", id)
    if apart: filer = run("convert", "--convert-pause", "50")
    until(lambda: state(id) == "done", "the rest"); ok(len(list((films / "Half (2002)").iterdir())) == 2, "taken up again")
    id = begin("films", [("Never.2003.mkv", b"xyz")])["id"]; ok(A("uploads/remove", {"id": id}) == {} and state(id) is None and A("uploads/remove", {"id": id})["error"] == "upload_busy" and piece(id, 0, 0, b"x", C)[1]["error"] == "upload_gone", "cancelled part way")
    ok(server.poll() is None, "still running"); text = (root / "log").read_text(); ok("Metropolis" not in text and "Late" not in text, "no titles in the log"); id = begin("films", [("Last.2004.mkv", b"x")])["id"]; ok(any(x["kind"] == "upload" for x in A("log")["events"]), "noted in the web admin")
    print(f"{checks} checks passed")
finally:
    for p in filter(None, (server, filer)): p.terminate(); p.wait()
    log.close(); tmp.cleanup()
