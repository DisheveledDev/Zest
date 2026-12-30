#!/usr/bin/env python3
"""Tests remote access with a stand-in router and a throwaway registration service. This machine plays the part of somewhere outside.
Usage: remote_test.py ZEST-REGISTRATION ZESTD ZEST_REGISTER_TEST [COMMAND...]
With a command, it is run while a server is set up and registered; ZEST_AWAY says how to find it. The app's tests use that."""
import http.client, http.server, json, os, pathlib, re, socket, ssl, struct, subprocess, sys, tempfile, threading, time
from ports import picker
cachebin, zestd, regtest = map(os.path.abspath, sys.argv[1:4]); upnp_only = sys.argv[4:] == ["--upnp"]; command = [] if upnp_only else sys.argv[4:]; tmp = tempfile.TemporaryDirectory(); root = pathlib.Path(tmp.name).resolve(); checks = 0
free = picker(28000, 31000); cport, plain, port, admin, outside, rport, port2, admin2 = (free() for _ in range(8)); procs = []; tls = ssl._create_unverified_context()
def ok(x, why):
    global checks; checks += 1
    assert x, why
subprocess.run(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-keyout", root / "k.pem", "-out", root / "c.pem", "-days", "2", "-subj", "/CN=test", "-addext", "subjectAltName=IP:127.0.0.1"], check=True, capture_output=True)
router = {"mode": "open", "address": "127.0.0.1", "asked": []}; forward = {"to": port}
def nat():  # a router that speaks NAT-PMP
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.bind(("127.0.0.1", rport))
    while True:
        d, a = s.recvfrom(100)
        if d.startswith(b"M-SEARCH"):
            if upnp["mode"] != "off": s.sendto(f"HTTP/1.1 200 OK\r\nST: urn:schemas-upnp-org:device:InternetGatewayDevice:1\r\nLOCATION: http://127.0.0.1:{upnp['port']}/root.xml\r\n\r\n".encode(), a)
            continue
        if router["mode"] == "silent": continue
        if d == b"\0\0": s.sendto(struct.pack("!BBHI", 0, 128, 0, 1) + socket.inet_aton(router["address"]), a)
        elif len(d) == 12 and d[:2] == b"\0\2":
            inside, want, life = struct.unpack("!HHI", d[4:]); router["asked"].append((inside, want, life)); bad = router["mode"] == "refuse"
            s.sendto(struct.pack("!BBHIHHI", 0, 130, 2 if bad else 0, 1, inside, 0 if bad or not life else outside, life), a)
upnp = {"mode": "off", "maps": {}, "asked": [], "lease": 0}
class Upnp(http.server.BaseHTTPRequestHandler):  # the same router, speaking UPnP
    def log_message(self, *a): pass
    def answer(self, status, text): b = text.encode(); self.send_response(status); self.send_header("Content-Length", str(len(b))); self.end_headers(); self.wfile.write(b)
    def do_GET(self):
        s = lambda kind, url: f"<service><serviceType>urn:schemas-upnp-org:service:{kind}:1</serviceType><controlURL>{url}</controlURL></service>"
        self.answer(200, "<?xml version='1.0'?><root><device><serviceList>" + s("Layer3Forwarding", "/no") + s("WANIPConnection", "http://10.9.8.7/elsewhere" if upnp["mode"] == "elsewhere" else "/ctl") + "</serviceList></device></root>")
    def do_POST(self):
        x = self.rfile.read(int(self.headers["Content-Length"])).decode(); what = self.headers["SOAPAction"].strip('"').split("#")[1]; v = lambda k: (re.search(f"<{k}>(.*?)</{k}>", x) or [0, ""])[1]
        fault = lambda n: self.answer(500, f"<s:Envelope><s:Body><s:Fault><detail><UPnPError><errorCode>{n}</errorCode></UPnPError></detail></s:Fault></s:Body></s:Envelope>")
        said = lambda **k: self.answer(200, "<s:Envelope><s:Body><u:R>" + "".join(f"<{a}>{b}</{a}>" for a, b in k.items()) + "</u:R></s:Body></s:Envelope>")
        o = v("NewExternalPort"); maps = upnp["maps"]
        if what == "GetExternalIPAddress": return said(NewExternalIPAddress=router["address"])
        if what == "GetSpecificPortMappingEntry": return said(NewInternalClient=maps[o][0], NewInternalPort=maps[o][1]) if o in maps else fault(714)
        upnp["asked"].append((what, int(o), v("NewLeaseDuration")))
        if what == "DeletePortMapping": maps.pop(o, None); return said()
        if upnp["mode"] == "refuse": return fault(606)
        if upnp["mode"] == "forever" and v("NewLeaseDuration") != "0": return fault(725)
        maps[o] = (v("NewInternalClient"), v("NewInternalPort")); said()
def ssdp():  # shares the port NAT-PMP is asked on: searches start with M-SEARCH
    web = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Upnp); threading.Thread(target=web.serve_forever, daemon=True).start(); return web.server_port
def pump(a, b):
    try:
        while d := a.recv(65536): b.sendall(d)
    except OSError: pass
    for s in (a, b):
        try: s.shutdown(socket.SHUT_RDWR)
        except OSError: pass
def door():  # the port on the outside of the router, there only while something is behind it
    s = None
    while True:
        if not forward["to"]:
            if s: s.close(); s = None
            time.sleep(.02); continue
        if not s: s = socket.create_server(("127.0.0.1", outside)); s.settimeout(.05)
        try: a, _ = s.accept()
        except TimeoutError: continue
        a.settimeout(None)
        try: b = socket.create_connection(("127.0.0.1", forward["to"]), 2); b.settimeout(None)
        except OSError: a.close(); continue
        for x, y in ((a, b), (b, a)): threading.Thread(target=pump, args=(x, y), daemon=True).start()
def forwarded(to): forward["to"] = to; time.sleep(.15)
upnp["port"] = ssdp(); threading.Thread(target=nat, daemon=True).start(); threading.Thread(target=door, daemon=True).start()
def wait(p):
    for _ in range(100):
        try: socket.create_connection(("127.0.0.1", p), 1).close(); return
        except OSError: time.sleep(.05)
    raise SystemExit("did not start")
def call(p, method, path, body=None, cookie=None):
    c = http.client.HTTPSConnection("127.0.0.1", p, context=tls, timeout=20); h = {"Content-Type": "application/json", "X-Zest": "1"} if body is not None else {}
    if cookie: h["Cookie"] = cookie
    c.request(method, path, json.dumps(body) if body is not None else None, h); r = c.getresponse(); d = json.loads(r.read()); return r.status, d, (r.getheader("Set-Cookie") or "").split(";")[0]
def service(what, body):
    s, b = subprocess.run([regtest, f"https://127.0.0.1:{cport}", root / "c.pem", what, json.dumps(body)], capture_output=True, text=True, timeout=20).stdout.splitlines(); return int(s), json.loads(b)
def where(email, code): r = subprocess.run([regtest, f"https://127.0.0.1:{cport}", root / "c.pem", "where", email, code], capture_output=True, text=True, timeout=30).stdout.strip(); return None if r == "none" else json.loads(r)
def refused():  # whether a visitor from outside is turned away at once
    with socket.create_connection(("127.0.0.1", outside), 3) as s:
        s.settimeout(1.5)
        try: return s.recv(1) == b""
        except ConnectionError: return True
        except TimeoutError: return False
PW = "correct zebra staple 91"
def begin(name, p, a, email, code, weak=False, extra=()):
    log = open(root / f"{name}.log", "w+"); media = root / name; media.mkdir(exist_ok=True)
    x = subprocess.Popen([zestd, "--data-dir", root / f"{name}-data", "run", "--port", str(p), "--admin-port", str(a), "--local-only", "--test-outside", "--no-discovery", "--metadata-url", f"https://127.0.0.1:{cport}", "--metadata-ca", root / "c.pem", *extra], stdout=log, stderr=subprocess.STDOUT)
    procs.append(x); wait(a); time.sleep(.2); text = lambda: (root / f"{name}.log").read_text()
    if not (m := re.search(r"setup code: (\d{4} \d{4})", text())): return x, None, text
    s, d, cookie = call(a, "POST", "/api/setup", {"setup_code": m.group(1), "password": PW, "email": email, "code": code, "weak": weak}); ok(s == 200, d); wait(p)
    return x, cookie, text
def state(a, cookie, *want):
    for _ in range(150):
        r = call(a, "GET", "/api/remote", cookie=cookie)[1]
        if r["state"] in want: return r
        time.sleep(.1)
    raise AssertionError(f"wanted {want}, got {r}")
def log(a, cookie): return [e["kind"] for e in call(a, "GET", "/api/log", cookie=cookie)[1]["events"]]
try:
    env = {**{k: v for k, v in os.environ.items() if not k.startswith("PG")}, "OMDB_API_KEY": "", "DS_API_KEY": ""}
    for p, more in ((cport, ["--cert", root / "c.pem", "--key", root / "k.pem"]), (plain, [])):
        procs.append(subprocess.Popen([cachebin, "--data", root / "central.db", "--port", str(p), "--reach-local", "1", "--per-minute", "10000", *more], stdout=subprocess.DEVNULL, env=env)); wait(p)
    email, code = "someone@example.com", "8246 1957 3068 4719 5283"
    if command:
        (root / "one").mkdir(); (root / "one" / "Film (1999).mp4").write_bytes(b"\0\0\0\x18ftypisom" + bytes(12) + b"\0\0\0\x08mdat")
        _, c, text = begin("one", port, admin, email, code, extra=("--router", f"127.0.0.1:{rport}"))
        ok(call(admin, "POST", "/api/libraries", {"name": "Films", "type": "films", "folders": [str(root / "one")]}, c)[0] == 200, "library")
        ok(call(admin, "POST", "/api/remote", {"on": True, "current": PW}, c)[0] == 200, "on"); state(admin, c, "ready")
        about = {"service": f"http://127.0.0.1:{plain}", "email": email, "code": code, "zestd": str(zestd), "data": str(root / "one-data"), "outside": outside, "admin": admin, "cookie": c}
        raise SystemExit(subprocess.run(command, env={**os.environ, "ZEST_AWAY": json.dumps(about)}).returncode)

    if upnp_only:
        x, c, text = begin("one", port, admin, email, code, extra=("--router", f"127.0.0.1:{rport}")); ok(call(admin, "POST", "/api/remote", {"on": True, "current": PW}, c)[0] == 200, "on"); state(admin, c, "ready")
        # A router that speaks only UPnP. What it opens is the port itself, so the way in from outside is forwarded by hand here
        router["mode"] = "silent"
        def upnp_as(mode, **maps): upnp.update(mode=mode, maps=maps, asked=[]); call(admin, "POST", "/api/remote/check", {}, c); return state(admin, c, "ready", "closed")
        r = upnp_as("open"); ok(r["router"] == "open" and r["outside"] == port and upnp["maps"] == {str(port): ("127.0.0.1", str(port))} and upnp["asked"] == [("AddPortMapping", port, "7200")], (r, upnp))
        r = upnp_as("forever"); ok(r["router"] == "open" and [a[2] for a in upnp["asked"]] == ["7200", "0"], upnp)
        taken = {str(port): ("192.168.7.9", str(port))}; r = upnp_as("open", **taken); ok(upnp["maps"][str(port)] == taken[str(port)] and upnp["maps"][str(port + 1000)] == ("127.0.0.1", str(port)), "another device's port is left alone")
        r = upnp_as("refuse"); ok(r["router"] == "refused" and not upnp["maps"], r); r = upnp_as("elsewhere"); ok(r["router"] == "silent" and not upnp["asked"], "it cannot send us to another address")
        upnp_as("open", **{"7": ("192.168.7.9", "7")}); call(admin, "POST", "/api/remote", {"on": False}, c)
        for _ in range(80):
            if str(port) not in upnp["maps"]: break
            time.sleep(.1)
        ok(list(upnp["maps"]) == ["7"], "closed again, and nothing else")
        print(f"{checks}/{checks} checks passed"); raise SystemExit

    # The service tries the caller's own address and nothing else
    ok(service("reach", {"port": outside}) == (200, {"address": "127.0.0.1", "open": True}), "an open port is reported"); ok(service("reach", {"port": free()})[1]["open"] is False, "a closed port too")
    for bad in ({"port": 80}, {"port": 70000}, {"port": "x"}, {}, {"port": outside, "address": "10.0.0.1"}, {"port": outside, "host": "example.com"}): ok(service("reach", bad)[0] == 400, f"refused: {bad}")

    # Off by default
    x, c, text = begin("one", port, admin, email, code, extra=("--router", f"127.0.0.1:{rport}"))
    r = state(admin, c, "off"); ok(r["available"] and not r["on"] and not r["wanted"] and not r["easy_code"], "off at first"); ok(refused(), "strangers are turned away"); ok("outside_refused" in log(admin, c), "and it is logged")
    ok(where(email, code) is None and router["asked"] == [], "nothing is registered and the router is not asked")
    for path, body in (("/api/remote", {"on": True, "current": PW}), ("/api/remote/check", {})): ok(call(admin, "POST", path, body)[0] == 401, "signed in only")
    ok(call(admin, "GET", "/api/remote")[0] == 401, "status too"); ok(call(admin, "POST", "/api/remote", {"on": True, "current": "wrong"}, c)[1]["error"] == "wrong_password", "the password is needed"); ok(refused(), "still off")

    # On: the router opens the port, the address is registered, and a test from outside gets through
    ok(call(admin, "POST", "/api/remote", {"on": True, "current": PW}, c)[0] == 200, "turned on"); r = state(admin, c, "ready")
    ok(r["on"] and r["address"] == "127.0.0.1" and r["outside"] == outside and r["port"] == port and r["router"] == "open", r); ok(router["asked"][-1] == (port, port, 7200), router["asked"])
    w = where(email, code); ok(w[0] == {"host": "127.0.0.1", "port": outside} and all(p["port"] == port and p["host"] != "127.0.0.1" for p in w[1:]) and len(w) <= 6, w)
    ok(where(email, "8246 1957 3068 4719 5284") is None and where("other@example.com", code) is None, "only with the right email and code"); ok(not refused(), "visitors are heard"); ok("remote_on" in log(admin, c) and "remote_ready" in log(admin, c), "logged")
    db = (root / "central.db").read_bytes() + b"".join(f.read_bytes() for f in root.glob("central.db-*")); ok(email.encode() not in db and str(outside).encode() not in db, "the service cannot read it")
    change = lambda new, **k: call(admin, "POST", "/api/code", {"current": PW, "email": email, "code": new, **k}, c); ok(change("1234")[1]["error"] == "weak_code" and change("1234", weak=True)[0] == 200, "an easy code while it is on, on purpose"); ok(state(admin, c, "ready")["easy_code"] and where(email, "1234")[0]["port"] == outside, "stays on")

    # A TV with a one-time code cannot use the email and code, so it has an address record of its own
    tool = lambda *a: subprocess.run([regtest, f"https://127.0.0.1:{cport}", root / "c.pem", *map(str, a)], capture_output=True, text=True, timeout=20).stdout.split("\n")[0]
    made = call(admin, "POST", "/api/devices/code", {"name": "Holiday TV"}, c)[1]; tv = tool("tv", outside, made["code"]).split(); ok(len(tv) == 2, tv); ok(tool("tv-where", *tv) == "none", "not before it is registered")
    def tv_where(want):
        for _ in range(60):
            if (got := tool("tv-where", *tv)) == want or (want is None and got != "none"): return got
            time.sleep(.1)
    call(admin, "POST", "/api/remote/check", {}, c); ok(json.loads(tv_where(None) or "[]")[:1] == [{"host": "127.0.0.1", "port": outside}], "the TV finds the server from outside"); ok(tool("tv-where", tv[1], tv[1]) == "none", "an unknown ID looks the same")
    d = [x for x in call(admin, "GET", "/api/devices", None, c)[1]["devices"] if x["name"] == "Holiday TV"]; ok(call(admin, "POST", "/api/devices/revoke", {"id": d[0]["id"]}, c)[0] == 200 and not [x for x in call(admin, "GET", "/api/devices", None, c)[1]["devices"] if x["name"] in ("Holiday TV", "")], "removed")
    call(admin, "POST", "/api/remote/check", {}, c); ok(tv_where("[]") == "[]", "its record is emptied once it is removed"); state(admin, c, "ready")

    # One stranger gets a few places and keeps none of them, so a paired device still gets in
    def alive(s):
        try: s.setblocking(False); return s.recv(1, socket.MSG_PEEK) != b""
        except BlockingIOError: return True
        except OSError: return False
        finally: s.setblocking(True); s.settimeout(3)
    few = [socket.create_connection(("127.0.0.1", outside), 3) for _ in range(24)]; time.sleep(.5); left = [s for s in few if alive(s)]; ok(len(left) == 8, f"{len(left)} places for one address")
    for s in left: s.sendall(b"OPTIONS / HTTP/1.1\r\n\r\n")
    time.sleep(.3); ok(all(s.recv(999).startswith(b"HTTP/1.1 204") and s.recv(9) == b"" for s in left), "answered once, then closed")
    for s in few: s.close()
    time.sleep(.3); made = call(admin, "POST", "/api/devices/code", {"name": "Second TV"}, c)[1]; ok(len(tool("tv", outside, made["code"]).split()) == 2, "the household still gets in"); call(admin, "POST", "/api/devices/revoke", {"id": [x for x in call(admin, "GET", "/api/devices", None, c)[1]["devices"] if x["name"] == "Second TV"][0]["id"]}, c)

    # Strangers cannot use up the places meant for the household, and are cut off soon
    crowd = [socket.create_connection(("127.0.0.1", outside), 3) for _ in range(40)]; time.sleep(.5); began = time.time()
    with socket.create_connection(("127.0.0.1", outside), 3) as s: s.settimeout(3); ok(s.recv(1) == b"", "too many at once"); ok(time.time() - began < 2, "refused at once")
    for s in crowd: s.close()

    # The address changes, the code changes, the router changes its mind
    router["address"] = "100.64.3.4"; call(admin, "POST", "/api/remote/check", {}, c); r = state(admin, c, "ready"); ok(r["address"] == "127.0.0.1", "what works, works")
    forwarded(None); call(admin, "POST", "/api/remote/check", {}, c); ok(state(admin, c, "shared")["address"] == "127.0.0.1", "a shared address is explained"); router["address"] = "127.0.0.1"
    call(admin, "POST", "/api/remote/check", {}, c); r = state(admin, c, "closed"); ok(r["router"] == "open" and "remote_closed" in log(admin, c), r); forwarded(port)
    router["mode"] = "refuse"; call(admin, "POST", "/api/remote/check", {}, c); r = state(admin, c, "ready"); ok(r["router"] == "refused" and r["outside"] == port, "a port forwarded by hand is enough")
    router["mode"] = "open"; call(admin, "POST", "/api/remote/check", {}, c); state(admin, c, "ready")
    code2 = "5190 2836 4471 9025 6638"; ok(call(admin, "POST", "/api/code", {"current": PW, "email": email, "code": code2}, c)[0] == 200, "new code"); state(admin, c, "ready"); ok(where(email, code2)[0]["port"] == outside, "found with the new code")

    # Another server with the same email and code
    forwarded(None); _, c2, _ = begin("two", port2, admin2, email, code2, extra=("--router", f"127.0.0.1:{rport}")); call(admin2, "POST", "/api/remote", {"on": True, "current": PW}, c2); state(admin2, c2, "taken"); ok(where(email, code2)[0]["port"] == outside, "the first one stays"); forwarded(port)

    # Off again: visitors are turned away at once, the port is closed, and the address is taken back
    router["asked"].clear(); ok(call(admin, "POST", "/api/remote", {"on": False}, c)[0] == 200, "turned off"); ok(refused(), "strangers are turned away again")
    for _ in range(80):
        if where(email, code2) == []: break
        time.sleep(.1)
    ok(where(email, code2) == [] and (port, 0, 0) in router["asked"], "nothing is left behind"); x.terminate(); x.wait()

    # Any code will do. One chosen before Zest noted how strong it was needs nothing extra, and it is still on after a restart
    f = root / "one-data" / "server.json"; j = json.loads(f.read_text()); del j["strong"]; f.write_text(json.dumps(j))
    x, _, _ = begin("one", port, admin, email, code2, extra=("--router", f"127.0.0.1:{rport}")); c = call(admin, "POST", "/api/login", {"password": PW})[2]
    ok(state(admin, c, "off")["easy_code"] is False and call(admin, "POST", "/api/remote", {"on": True, "current": PW}, c)[0] == 200, "turned on"); state(admin, c, "ready"); x.terminate(); x.wait()
    x, _, _ = begin("one", port, admin, email, code2, extra=("--router", f"127.0.0.1:{rport}")); c = call(admin, "POST", "/api/login", {"password": PW})[2]; state(admin, c, "ready"); ok(True, "still on after a restart"); x.terminate(); x.wait()
    x, c, _ = begin("easy", port, admin, email, "wxyz", True, ("--router", f"127.0.0.1:{rport}")); ok(state(admin, c, "off")["easy_code"] is True, "an easy code is noted, for the warning")
    ok(call(admin, "POST", "/api/remote", {"on": True, "current": PW}, c)[0] == 200 and state(admin, c, "ready")["on"], "but is allowed"); ok(where(email, "wxyz")[0]["port"] == outside and not refused(), "and devices outside get through")
    x.terminate(); x.wait()
    print(f"{checks}/{checks} checks passed")
finally:
    for p in procs: p.terminate()
