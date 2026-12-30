#!/usr/bin/env python3
"""Runs a throwaway server and tests the web admin. Usage: admin_test.py ZESTD"""
import http.client, json, os, pathlib, re, socket, ssl, stat, subprocess, sys, tempfile, time
from ports import picker
zestd = sys.argv[1]; tmp = tempfile.TemporaryDirectory(); root = pathlib.Path(tmp.name).resolve(); data = root / "data"; media = root / "films"
media.mkdir(); (media / "A Film (2001).mp4").write_bytes(b"x" * 100); (media / "<img src=x onerror=alert(1)>.mp4").write_bytes(b"x")
free = picker(26000, 28000); port, admin = free(), free()
tls = ssl._create_unverified_context(); checks = 0
def ok(x, why):
    global checks; checks += 1
    assert x, why
def start():
    log = open(root / "log", "w+")
    p = subprocess.Popen([zestd, "--data-dir", str(data), "run", "--port", str(port), "--admin-port", str(admin), "--local-only", "--no-discovery"], stdout=log, stderr=subprocess.STDOUT)
    for _ in range(100):
        try: socket.create_connection(("127.0.0.1", admin), 1).close(); time.sleep(.2); break
        except OSError: time.sleep(.1)
    return p, (root / "log").read_text
def call(method, path, body=None, cookie=None, headers={}, raw=None):
    c = http.client.HTTPSConnection("127.0.0.1", admin, context=tls, timeout=20)
    h = {"Content-Type": "application/json", "X-Zest": "1"} if method == "POST" else {}
    if cookie: h["Cookie"] = cookie
    h.update(headers); h = {k: v for k, v in h.items() if v is not None}
    c.request(method, path, raw if raw is not None else json.dumps(body) if body is not None else None, h)
    r = c.getresponse(); d = r.read()
    return r.status, (json.loads(d) if r.getheader("Content-Type") == "application/json" else d), r
p, log = start()
try:
    code = re.search(r"setup code: (\d{4} \d{4})", log()).group(1); S = {"setup_code": code}
    s, d, r = call("GET", "/")
    ok(s == 200 and b"<title>Zest" in d, "page"); ok("default-src 'none'" in r.getheader("Content-Security-Policy"), "csp"); ok(b"http" not in d, "page loads nothing external")
    for f in ("/app.js", "/strings.js", "/style.css", "/logo.png", "/font.ttf"): ok(call("GET", f)[0] == 200, f)
    for f in ("/../server.json", "/server.json", "/admin.pem", "/common.txt"): ok(call("GET", f)[0] == 404, f)
    ok(call("GET", "/api/state")[1]["phase"] == "setup", "phase")
    for path in ("/api/libraries", "/api/devices", "/api/activity", "/api/log", "/api/profiles", "/api/items?1", "/api/art?x"): ok(call("GET", path)[0] == 401, path)
    for path in ("/api/libraries", "/api/scan", "/api/devices/approve", "/api/logout"): ok(call("POST", path, {})[0] == 401, path)
    # other websites
    ok(call("GET", "/", headers={"Host": "evil.example"})[0] == 421, "dns rebinding")
    ok(call("GET", "/", headers={"Host": "evil.example.local.attacker.com"})[0] == 421, "dns rebinding suffix")
    ok(call("POST", "/api/login", {}, headers={"X-Zest": None})[0] == 403, "csrf header"); ok(call("POST", "/api/login", {}, headers={"Content-Type": "text/plain"})[0] == 403, "csrf type")
    ok(call("POST", "/api/login", {}, headers={"Origin": "https://evil.example"})[0] == 403, "csrf origin")
    # setup
    ok(call("POST", "/api/generate", {"setup_code": "0000 0000", "style": "words"})[0] == 403, "wrong setup code")
    gen = call("POST", "/api/generate", {**S, "style": "words"})[1]["code"]; ok(len(gen.split()) == 5, "generated")
    ok(call("POST", "/api/strength", {**S, "kind": "code", "text": gen})[1]["ok"], "generated code accepted")
    w = call("POST", "/api/strength", {**S, "kind": "code", "text": "letmein1234"})[1]; ok(not w["ok"] and w["years"] < 1e-6 and "common" in w["reasons"], "weak code explained")
    good = {**S, "password": "purple kettle orbit", "email": "me@example.com", "code": gen}
    ok(call("POST", "/api/setup", {**good, "code": "letmein1234"})[1]["error"] == "weak_code", "weak code blocked"); ok(call("POST", "/api/setup", {**good, "password": "password1"})[1]["error"] == "weak_password", "weak password blocked")
    ok(call("POST", "/api/setup", {**good, "code": "abc", "weak": True})[1]["error"] == "short_code" and call("POST", "/api/setup", {**good, "code": "abc"})[1]["error"] == "weak_code", "four characters at least"); ok(call("POST", "/api/setup", {**good, "email": "nope"})[1]["error"] == "bad_email", "email"); ok(not (data / "server.json").exists(), "nothing saved yet")
    s, _, r = call("POST", "/api/setup", good); ok(s == 200, "setup"); sc = r.getheader("Set-Cookie"); ok(all(x in sc for x in ("Secure", "HttpOnly", "SameSite=Strict")), "cookie flags"); C = sc.split(";")[0]
    ok(call("POST", "/api/setup", good)[1]["error"] == "already_setup", "setup only once")
    for f in data.iterdir(): ok(stat.S_IMODE(f.stat().st_mode) & 0o077 == 0, f"{f.name} is private")
    everything = b"".join(f.read_bytes() for f in data.iterdir()) + log().encode(); ok(not any(x.encode() in everything for x in ("me@example.com", gen, "purple kettle orbit")), "no secrets on disk or in the log")
    # libraries
    ok(call("GET", "/api/state", cookie=C)[1]["phase"] == "ready", "ready"); ok(call("GET", "/api/state", cookie="zest=" + "0" * 64)[1]["phase"] == "login", "forged cookie")
    ok(call("POST", "/api/libraries", {"name": "F", "type": "films", "folders": ["/nope"]}, C)[1]["error"] == "library_folder", "bad folder")
    ok(call("POST", "/api/libraries", {"name": "F", "type": "films", "folders": [str(media)]}, C)[0] == 200, "add")
    for _ in range(50):
        l = call("GET", "/api/libraries", cookie=C)[1]
        if l["libraries"][0]["count"] == 2: break
        time.sleep(.1)
    lib = l["libraries"][0]; ok(lib["count"] == 2, "scanned"); ok({i["title"] for i in call("GET", f"/api/items?{lib['id']}", cookie=C)[1]["items"]} == {"A Film", "<img src=x onerror=alert(1)>"}, "items")
    # converting deletes originals, so it is off until someone asks
    ok(not lib["convert"] and lib["unreadable"] == 0 and call("POST", "/api/libraries/edit", {"id": lib["id"], "convert": True})[0] == 401 and call("GET", "/api/conversions")[0] == 401, "converting is off, and needs a password"); ok(call("POST", "/api/libraries/edit", {"id": 999, "convert": True}, C)[0] == 404 and call("POST", "/api/libraries/edit", {"id": lib["id"], "convert": "yes"}, C)[0] == 400 and call("POST", "/api/conversions/retry", {"id": ""}, C)[0] == 404, "bad requests")
    for on in (True, False): ok(call("POST", "/api/libraries/edit", {"id": lib["id"], "convert": on}, C)[0] == 200 and call("GET", "/api/libraries", cookie=C)[1]["libraries"][0]["convert"] is on, "switched")
    ok(call("GET", "/api/conversions", cookie=C)[1] == {"running": False, "trouble": "", "waiting": {}, "working": [], "failed": [], "unreadable": []}, "nothing is converting")
    # activity and log
    a = call("GET", "/api/activity", cookie=C)[1]; ok(a == {"devices": [], "scanning": False, "lookups": 0}, f"activity {a}")
    def events(): return call("GET", "/api/log", cookie=C)[1]["events"]
    for _ in range(50):
        if any(x["kind"] == "started" for x in events()): break
        time.sleep(.1)
    e = events(); ok({"setup_done", "library_added", "videos_added", "started"} <= {x["kind"] for x in e}, f"log {e}"); ok(next(x for x in e if x["kind"] == "videos_added")["values"] == {"library": "F", "n": 2}, "count")
    ok(call("POST", "/api/login", {"password": "wrong password"})[0] == 403, "wrong password"); e = events(); ok(e[0]["kind"] == "signin_failed" and e[0]["problem"] and e[0]["values"] == {"address": "127.0.0.1"}, "newest first")
    media.rename(root / "gone"); call("POST", "/api/scan", {}, C)
    for _ in range(80):
        if any(x["kind"] == "folder_missing" for x in events()): break
        time.sleep(.1)
    (root / "gone").rename(media); call("POST", "/api/scan", {}, C)
    for _ in range(80):
        if any(x["kind"] == "folder_back" for x in events()): break
        time.sleep(.1)
    e = events(); ok({"folder_missing", "folder_back"} <= {x["kind"] for x in e}, "drives"); ok(sum(x["kind"] == "videos_added" for x in e) == 1, "a returning drive is not new videos")
    ok(not any(x in json.dumps(e) for x in ("A Film", "onerror", "me@example.com", "purple", "wrong password", gen)), "no titles or secrets in the log")
    texts = (pathlib.Path(__file__).parent.parent / "server/web/strings.js").read_text(); src = "".join(f.read_text() for f in (pathlib.Path(__file__).parent.parent / "server/src").glob("*.cpp"))
    kinds = set(re.findall(r'record\("(\w+)"[,)]', src)) | {f"remote_{k}" for k in ("closed", "shared", "offline", "taken")} | {"profile_added", "profile_changed", "online_on", "online_off", "let_in_on", "let_in_off", "device_let_in", "device_rejected", "device_removed"}; ok(len(kinds) > 20 and all(f"log_{k}:" in texts for k in kinds), "every event has a sentence")
    # folders of a library
    import tempfile; more = pathlib.Path(tempfile.mkdtemp()).resolve(); f = lambda *folders, **k: call("POST", "/api/libraries/edit", {"id": lib["id"], "folders": [str(x) for x in folders], **k}, C); now = lambda: call("GET", "/api/libraries", cookie=C)[1]["libraries"][0]
    ok(call("POST", "/api/libraries/edit", {"id": lib["id"], "folders": [str(more)]})[0] == 401, "editing needs a password"); ok(f(media, "/nope")[1]["error"] == "library_folder" and f(media, media / "..")[1]["error"] == "library_overlap" and f()[1]["error"] == "library_last_folder", "bad folders")
    ok(f(media, more)[0] == 200 and len(now()["folders"]) == 2, "add a folder"); ok(f(f"{media}/", more)[0] == 200 and len(now()["folders"]) == 2 and now()["count"] == 2, "the same folder written another way")
    before = now(); ok(f(more, name="Lost")[0] == 200 and more.exists() and media.exists() and now()["count"] == 0 and now()["name"] == "Lost", "remove a folder"); ok(f(media, name="", type="tv")[1]["error"] == "library_name" and f(media, "/nope", name="Half")[0] == 400 and now()["name"] == "Lost" and len(now()["folders"]) == 1, "all or nothing")
    # name, type and settings
    ok(f(media, name="Family", type="home")[0] == 200 and now()["name"] == "Family" and now()["type"] == "home", "renamed"); more.rmdir()
    for _ in range(80):
        if now()["count"] == 2: break
        time.sleep(.1)
    ok(now()["count"] == 2, "found again"); g = lambda **k: call("POST", "/api/libraries/edit", {"id": lib["id"], **k}, C)
    ok(g(online=True)[1]["error"] == "no_lookups" and g(suggest=True)[1]["error"] == "library_what" and g(type="music")[1]["error"] == "library_type" and g(name="x" * 101)[1]["error"] == "library_name" and g(name=5)[0] == 400, "refused")
    ok(g(type="films", contribute=False)[0] == 200 and now()["type"] == "films" and now()["contribute"] is False and now()["suggest"] is True and now()["name"] == "Family", "only what is sent changes"); ok(g(name="F")[0] == 200, "back"); lib = now()
    for _ in range(80):
        titles = {i["title"] for i in call("GET", f"/api/items?{lib['id']}", cookie=C)[1]["items"]}
        if "A Film" in titles: break
        time.sleep(.1)
    ok("A Film" in titles, titles); e = events(); ok({"library_renamed", "library_type", "folder_added", "folder_removed", "contribute_off"} <= {x["kind"] for x in e}, "logged")
    # settings
    pw_ = "purple kettle orbit"; st = lambda: call("GET", "/api/settings", cookie=C)[1]; one = st(); ok(call("GET", "/api/settings")[0] == call("POST", "/api/settings", {"let_in": True, "current": pw_})[0] == 401, "settings need a password")
    ok(one["let_in"] is False and one["easy_code"] is False and one["started"]["admin_port"] == admin and one["started"]["service"] == "" and one["started"]["converter"] is False, f"settings {one}")
    ok(call("POST", "/api/settings", {"let_in": True}, C)[0] == 400 and not st()["let_in"], "being signed in is not enough")
    ok(call("POST", "/api/devices/code", {"name": "TV"})[0] == 401 and call("POST", "/api/devices/code", {"name": " "}, C)[1]["error"] == "code_name", "one-time codes need a sign-in and a name")
    r = call("POST", "/api/devices/code", {"name": "Bedroom TV"}, C); d = call("GET", "/api/devices", cookie=C)[1]["devices"]; ok(r[0] == 200 and re.fullmatch(r"([A-Z2-9]{4}-){4}[A-Z2-9]{4}", r[1]["code"]) and len(d) == 1 and d[0]["status"] == "code" and d[0]["tv"] and r[1]["code"] not in (data / "devices.json").read_text(), "a one-time code")
    ok(call("POST", "/api/devices/revoke", {"id": d[0]["id"]}, C)[0] == 200 and not call("GET", "/api/devices", cookie=C)[1]["devices"], "a code can be taken back")
    ok(call("POST", "/api/settings", {"let_in": True, "current": pw_}, C)[0] == 200 and st()["let_in"] and call("GET", "/api/devices", cookie=C)[1]["let_in"] is True, "on"); ok(call("POST", "/api/settings", {"let_in": False}, C)[0] == 200 and not st()["let_in"], "off needs no password"); ok({"let_in_on", "let_in_off"} <= {x["kind"] for x in events()}, "logged")
    ok(call("GET", "/api/remote", cookie=C)[1]["available"] is False and call("POST", "/api/remote", {"on": True, "current": "purple kettle orbit"}, C)[1]["error"] == "no_remote", "no remote access without the service")
    # profiles
    kid = {"name": "Kid", "age": 12, "restricted": True, "libraries": [lib["id"]], "history": True, "pin": "4321"}
    ok(call("POST", "/api/profiles", kid)[0] == 401, "profiles need a password"); ok(call("POST", "/api/profiles", kid, C)[0] == 200, "add profile")
    d = call("GET", "/api/profiles", cookie=C)[1]; k = d["profiles"][1]; ok(len(d["profiles"]) == 2 and k == {"id": k["id"], "name": "Kid", "pin": True, "age": 12, "restricted": True, "libraries": [lib["id"]], "history": True, "next_episode": True, "audio": "", "subtitles": "", "layout": ""}, f"profile {k}")
    for bad, why in (({**kid}, "same_name"), ({**kid, "name": "X", "pin": "12"}, "pin"), ({**kid, "name": ""}, "name"), ({**kid, "name": "X", "age": 99}, "age")): ok(call("POST", "/api/profiles", bad, C)[1]["error"] == "profile_" + why, why)
    edit = {**kid, "id": k["id"], "name": "Kids"}; del edit["pin"]; ok(call("POST", "/api/profiles", edit, C)[0] == 200 and call("GET", "/api/profiles", cookie=C)[1]["profiles"][1]["pin"], "PIN kept when not sent")
    now = lambda: call("GET", "/api/profiles", cookie=C)[1]["profiles"][1]["next_episode"]
    call("POST", "/api/profiles", {**edit, "next_episode": False}, C); ok(now() is False, "next episode off"); call("POST", "/api/profiles", edit, C); ok(now() is False, "kept when not sent")
    look = {"audio": "fr", "subtitles": "off", "layout": "categories"}; got = lambda: {x: call("GET", "/api/profiles", cookie=C)[1]["profiles"][1][x] for x in look}
    call("POST", "/api/profiles", {**edit, **look}, C); ok(got() == look, "languages and layout"); call("POST", "/api/profiles", edit, C); ok(got() == look, "kept when not sent")
    for bad in ({"audio": "x y"}, {"subtitles": "a"}, {"layout": "grid"}): ok(call("POST", "/api/profiles", {**edit, **bad}, C)[0] == 400 and got() == look, f"refused {bad}")
    ok(st()["layout"] == "library" and call("POST", "/api/settings", {"layout": "categories"}, C)[0] == 200 and st()["layout"] == "categories" and st()["let_in"] is False, "layout for everyone"); ok(call("POST", "/api/settings", {"layout": "x"}, C)[0] == 400, "unknown layout")
    ok(call("POST", "/api/profiles", {"name": "X"}, C)[0] == 400, "incomplete"); ok(call("POST", "/api/profiles/remove", {"id": k["id"]}, C)[0] == 200, "remove"); ok(call("POST", "/api/profiles/remove", {"id": 1}, C)[1]["error"] == "profile_last", "the last one stays")
    # malformed requests
    for body in ("", "[]", "{", "null", '{"id":"x"}', "[" * 60000): ok(call("POST", "/api/libraries/remove", cookie=C, raw=body)[0] == 400, "malformed body")
    ok(call("POST", "/api/scan", cookie=C, raw="x" * 70000)[0] == 413, "too large"); ok(call("GET", "/api/items?1%20OR%201", cookie=C)[0] == 400, "bad id"); ok(call("DELETE", "/api/libraries", cookie=C)[0] == 405, "method")
    for junk in (b"\r\n\r\n", b"GET\r\n\r\n", b"GET / HTTP/1.1\r\nHost: a\r\nHost: b\r\n\r\n", b"GET / HTTP/1.1\r\n:x\r\n\r\n", b"POST / HTTP/1.1\r\nHost: 127.0.0.1\r\nTransfer-Encoding: chunked\r\n\r\n", b"A" * 40000, os.urandom(500) + b"\r\n\r\n"):
        with tls.wrap_socket(socket.create_connection(("127.0.0.1", admin), 10)) as k:
            k.sendall(junk)
            try: ok(not k.recv(100).startswith(b"HTTP/1.1 200"), "junk refused")
            except OSError: pass
    # changing the private code and the password
    old = json.loads((data / "server.json").read_text()); pw = "purple kettle orbit"; new = call("POST", "/api/generate", {"style": "words"}, C)[1]["code"]; change = {"current": pw, "email": "New@example.com", "code": new}
    ok(call("POST", "/api/generate", {"style": "words"})[0] == 409 and call("POST", "/api/code", change)[0] == 401 and call("POST", "/api/password", {"current": pw, "password": "x"})[0] == 401, "only when signed in")
    ok(call("POST", "/api/code", {**change, "current": "nope"}, C)[1]["error"] == "wrong_password" and call("POST", "/api/password", {"current": "nope", "password": "copper lantern voyage 58"}, C)[1]["error"] == "wrong_password", "the current password is needed")
    ok(call("POST", "/api/code", {"email": "a@b.c", "code": new}, C)[0] == 400 and call("POST", "/api/code", {**change, "code": "letmein1234"}, C)[1]["error"] == "weak_code" and call("POST", "/api/code", {**change, "email": "x"}, C)[1]["error"] == "bad_email", "bad changes")
    before = (data / "server.json").read_bytes(); ok(call("POST", "/api/code", {**change, "code": "1212", "weak": True}, C)[0] == 200 and (data / "server.json").read_bytes() != before, "an easy code, on purpose"); old = json.loads((data / "server.json").read_text()); new = change["code"] = call("POST", "/api/generate", {"style": "words"}, C)[1]["code"]
    ok(call("POST", "/api/password", {"current": pw, "password": "password1"}, C)[1]["error"] == "weak_password" and json.loads((data / "server.json").read_text()) == old, "nothing changed yet")
    ok(call("POST", "/api/strength", {"kind": "code", "text": new}, C)[1]["ok"] and call("POST", "/api/code", change, C)[0] == 200, "new private code"); now = json.loads((data / "server.json").read_text())
    ok(all(old[x] != now[x] for x in ("pairing_key", "lookup_id", "record_key")) and all(old[x] == now[x] for x in ("ed_seed", "device_key")), "paired devices keep working")
    other = call("POST", "/api/login", {"password": pw})[2].getheader("Set-Cookie").split(";")[0]; s, _, r = call("POST", "/api/password", {"current": pw, "password": "copper lantern voyage 58"}, C); ok(s == 200, "new password"); C = r.getheader("Set-Cookie").split(";")[0]
    ok(call("GET", "/api/libraries", cookie=C)[0] == 200 and call("GET", "/api/libraries", cookie=other)[0] == 401, "other browsers are signed out"); ok({"code_changed", "password_changed"} <= {x["kind"] for x in events()}, "logged")
    everything = b"".join(f.read_bytes() for f in data.iterdir()) + log().encode() + json.dumps(events()).encode(); ok(not any(x.encode() in everything for x in ("ew@example.com", new, "copper lantern")), "still no secrets on disk or in the log")
    # sessions
    ok(call("POST", "/api/libraries/remove", {"id": lib["id"]}, C)[0] == 200 and len(list(media.iterdir())) == 2, "remove leaves files alone")
    r = subprocess.run([zestd, "--data-dir", str(data), "set-password"], input="velvet harpoon cinnamon\n", text=True, capture_output=True); ok(r.returncode == 0, "reset password")
    ok(call("GET", "/api/libraries", cookie=C)[0] == 401, "reset signs everyone out")
    s, _, r = call("POST", "/api/login", {"password": "velvet harpoon cinnamon"}); ok(s == 200, "login"); C = r.getheader("Set-Cookie").split(";")[0]
    call("POST", "/api/logout", {}, C); ok(call("GET", "/api/libraries", cookie=C)[0] == 401, "logout")
    got = [call("POST", "/api/login", {"password": "wrong"})[0] for _ in range(5)]; ok(got[0] == 403 and got[-1] == 429, f"limited {got}")
    ok(call("POST", "/api/login", {"password": "velvet harpoon cinnamon"})[0] == 429, "limit holds even for the right password")
    before = json.loads((data / "server.json").read_text()); r = subprocess.run([zestd, "--data-dir", str(data), "new-code"], input="me@example.com\n", text=True, capture_output=True); after = json.loads((data / "server.json").read_text())
    ok(r.returncode == 0 and before["pairing_key"] != after["pairing_key"] and before["device_key"] == after["device_key"] and before["ed_seed"] == after["ed_seed"], "new code keeps devices")
    ok(p.poll() is None, "still running")
    print(f"{checks} checks passed")
finally:
    p.terminate(); p.wait(); tmp.cleanup()
