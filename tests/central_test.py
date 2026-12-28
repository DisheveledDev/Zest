#!/usr/bin/env python3
"""Tests the registration service and the server's lookups against a stand-in OMDb. Usage: central_test.py ZEST-REGISTRATION ZESTD ZEST_REGISTER_TEST"""
import http.client, http.server, json, os, pathlib, random, re, socket, ssl, subprocess, sys, tempfile, threading, time, urllib.parse
cachebin, zestd, regtest = sys.argv[1:4]; tmp = tempfile.TemporaryDirectory(); root = pathlib.Path(tmp.name).resolve(); checks = 0
up, cport, rport, port, admin = random.sample(range(48000, 49100), 5); KEY = "abcd1234"
def ok(x, why):
    global checks; checks += 1
    assert x, why
subprocess.run(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-keyout", root / "k.pem", "-out", root / "c.pem", "-days", "2", "-subj", "/CN=test", "-addext", "subjectAltName=IP:127.0.0.1"], check=True, capture_output=True)
FILMS = {"the matrix": {"Title": "The Matrix", "Year": "1999", "Rated": "R", "Runtime": "136 min", "Genre": "Action, Sci-Fi", "Director": "X", "Actors": "Keanu Reeves, Carrie-Anne Moss", "Plot": "A hacker.", "imdbRating": "8.7", "imdbID": "tt0133093", "Poster": "https://example.com/p.jpg", "Response": "True"}}
FILMS["tt0133093"] = FILMS["the matrix"]; asked = []; mode = {"fail": False}
class Omdb(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a): pass
    def do_GET(self):
        q = {k: v[0] for k, v in urllib.parse.parse_qs(self.path.split("?")[1]).items()}; asked.append(q)
        if mode["fail"]: j = {"Response": "False", "Error": "Request limit reached!"}
        elif "Season" in q and q["t"] == "Firefly": j = {"Title": "Firefly", "Season": "1", "Episodes": [{"Title": "Bushwhacked", "Episode": "3", "imdbRating": "8.8", "imdbID": "tt0579528"}], "Response": "True"}
        elif q.get("t") == "Firefly": j = {"Title": "Firefly", "Year": "2002–2003", "Rated": "TV-14", "Genre": "Adventure", "Actors": "N/A", "Plot": "Space.", "imdbRating": "9.0", "imdbID": "tt0303461", "Response": "True"}
        else: j = FILMS.get(q.get("i") or q["t"].lower(), {"Response": "False", "Error": "Movie not found!"})
        b = json.dumps(j).encode(); self.protocol_version = "HTTP/1.1"; self.send_response(200); self.send_header("Transfer-Encoding", "chunked"); self.end_headers()
        self.wfile.write(b"%x\r\n%s\r\n0\r\n\r\n" % (len(b), b)); self.close_connection = True
relayed = []
class Relay(http.server.BaseHTTPRequestHandler):  # sits between the server and the cache to see exactly what is sent
    def log_message(self, *a): pass
    def do_POST(self):
        b = self.rfile.read(int(self.headers["Content-Length"])); relayed.append((self.requestline, dict(self.headers), json.loads(b)))
        s, d = call(cport, "POST", "/v1/metadata", raw=b); d = json.dumps(d).encode(); self.send_response(s); self.send_header("Content-Length", str(len(d))); self.end_headers(); self.wfile.write(d)
def serve(p, h):
    s = http.server.ThreadingHTTPServer(("127.0.0.1", p), h); c = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); c.load_cert_chain(root / "c.pem", root / "k.pem"); s.socket = c.wrap_socket(s.socket, server_side=True); threading.Thread(target=s.serve_forever, daemon=True).start()
tls = ssl._create_unverified_context()
def call(p, method, path, body=None, raw=None, headers={}):
    c = http.client.HTTPSConnection("127.0.0.1", p, context=tls, timeout=20); c.request(method, path, raw if raw is not None else json.dumps(body), {"Content-Type": "application/json", "X-Zest": "1", **headers}); r = c.getresponse(); d = r.read(); call.last = r
    return r.status, json.loads(d)
def wait(p):
    for _ in range(100):
        try: socket.create_connection(("127.0.0.1", p), 1).close(); return
        except OSError: time.sleep(.05)
def cache(limit=6):
    p = subprocess.Popen([cachebin, "--data", root / "cache.db", "--cert", root / "c.pem", "--key", root / "k.pem", "--port", str(cport), "--daily-limit", str(limit), "--upstream", f"https://127.0.0.1:{up}/", "--upstream-ca", root / "c.pem"],
        env={**os.environ, "OMDB_API_KEY": KEY}, stdout=open(root / "cache.log", "a"), stderr=subprocess.STDOUT); wait(cport); return p
L = lambda **b: call(cport, "POST", "/v1/metadata", b)
serve(up, Omdb); serve(rport, Relay); procs = [cache()]
try:
    s, d = L(type="film", title="The Matrix", year=1999); ok(s == 200 and d["found"], "found"); m = d["data"]
    ok(m["genres"] == ["Action", "Sci-Fi"] and m["rating"] == 8.7 and m["year"] == 1999 and m["cast"][0] == "Keanu Reeves" and "OMDb" in m["source"], "details"); ok(not any("poster" in k.lower() for k in m), "no poster links")
    L(type="film", title="THE MATRIX", year=1999); ok(len(asked) == 1, "answered from the cache")
    ok(L(type="film", title="Nope")[1] == {"found": False} and L(type="film", title="Nope")[1] == {"found": False} and len(asked) == 2, "misses are remembered")
    ts = [threading.Thread(target=L, kwargs=dict(type="series", title="Firefly")) for _ in range(8)]; [t.start() for t in ts]; [t.join() for t in ts]; ok(len(asked) == 3, "simultaneous requests share one lookup")
    ok(L(type="film", title="A&apikey=evil#", year=2000)[0] == 200 and asked[-1]["t"] == "A&apikey=evil#" and asked[-1]["apikey"] == KEY, "titles cannot alter the upstream request")
    for bad in (dict(type="film"), dict(type="x", title="a"), dict(type="film", title="a" * 201), dict(type="film", title="a\nb"), dict(type="film", title="a", year=5), dict(type="film", title="a", lookup_id="x"), dict(type="film", title="a", file="/x"), dict(type="season", title="a", season=0), dict(type="id", imdb="tt1&x=1"), dict(type=1, title="a")): ok(L(**bad)[0] == 400, f"refused {bad}")
    for raw in ("", "[]", "null", "{"): ok(call(cport, "POST", "/v1/metadata", raw=raw)[0] == 400, "malformed")
    ok(call(cport, "GET", "/v1/metadata?title=x")[0] == 404 and len(asked) == 4, "titles are never accepted in the address")
    mode["fail"] = True; ok(L(type="film", title="Later")[0] == 503, "upstream trouble is not a miss"); mode["fail"] = False
    ok(L(type="film", title="Later")[1] == {"found": False}, "tried again afterwards"); n = len(asked); ok(n == 6 and L(type="film", title="Over limit")[0] == 503 and len(asked) == n, "daily limit"); ok(L(type="film", title="The Matrix", year=1999)[1]["found"], "cached titles still work at the limit")
    procs[0].terminate(); procs[0].wait(); procs[0] = cache(); ok(L(type="film", title="Over limit")[0] == 503, "limit survives a restart"); procs[0].terminate(); procs[0].wait(); procs[0] = cache(1000)
    old = ssl.create_default_context(cafile=root / "c.pem"); old.maximum_version = ssl.TLSVersion.TLSv1_2
    try: old.wrap_socket(socket.create_connection(("127.0.0.1", cport)), server_hostname="127.0.0.1"); ok(False, "old TLS refused")
    except (ssl.SSLError, OSError): ok(True, "")
    r = subprocess.run([regtest, f"https://127.0.0.1:{cport}", root / "c.pem"], capture_output=True, text=True); ok(r.returncode == 0, r.stdout + r.stderr); print(r.stdout.strip())
    # the home server
    for d_, f in (("films", "The Matrix (1999)/secret-file-name The Matrix (1999).mp4"), ("films", "The Matrix (1999).mp4"), ("tv", "Firefly/S01E03.mp4"), ("home", "Private Party.mp4"), ("off", "Quiet Film (2001).mp4")): (root / d_ / f).parent.mkdir(parents=True, exist_ok=True); (root / d_ / f).write_bytes(b"x")
    log = open(root / "z.log", "w"); procs.append(subprocess.Popen([zestd, "--data-dir", root / "data", "run", "--port", str(port), "--admin-port", str(admin), "--local-only", "--no-discovery", "--metadata-url", f"https://127.0.0.1:{rport}", "--metadata-ca", root / "c.pem", "--metadata-pause", "20"], stdout=log, stderr=subprocess.STDOUT)); wait(admin); time.sleep(.3)
    code = re.search(r"setup code: (.*)", (root / "z.log").read_text()).group(1); gen = call(admin, "POST", "/api/generate", {"setup_code": code, "style": "words"})[1]["code"]
    ok(call(admin, "POST", "/api/setup", {"setup_code": code, "password": "velvet harpoon cinnamon", "email": "me@example.com", "code": gen})[0] == 200, "setup"); C = {"Cookie": call.last.getheader("Set-Cookie").split(";")[0]}
    A = lambda p, b=None: call(admin, "POST" if b is not None else "GET", "/api/" + p, b, headers=C)
    for n_, t in (("films", "films"), ("tv", "tv"), ("home", "home"), ("off", "films")): ok(A("libraries", {"name": n_, "type": t, "folders": [str(root / n_)]})[0] == 200, n_)
    time.sleep(1); ok(not relayed, "nothing is sent until a library opts in"); libs = {l["name"]: l["id"] for l in A("libraries")[1]["libraries"]}
    ok(A("libraries/online", {"id": libs["home"], "online": True})[0] == 400, "home videos can never be looked up"); [A("libraries/online", {"id": libs[k], "online": True}) for k in ("films", "tv")]
    def until(f):
        for _ in range(100):
            if (r := f()): return r
            time.sleep(.1)
        raise AssertionError("timed out")
    get = lambda k: A(f"items?{libs[k]}")[1]["items"]
    film = until(lambda: next((i for i in get("films") if i["title"] == "The Matrix" and i["genres"]), None)); ok(film["summary"] == "A hacker." and film["certificate"] == "R", "film details")
    ep = until(lambda: next((i for i in get("tv") if i["title"] == "Bushwhacked" and i.get("show_summary")), None)); ok(ep["show_summary"] == "Space." and ep["rating"] == 8.8 and ep["genres"] == ["Adventure"], "episode details")
    other = next(i for i in get("films") if i["title"] != "The Matrix"); ok(A("items/match", {"id": other["id"], "imdb": "nope"})[0] == 400, "bad id"); ok(A("items/match", {"id": other["id"], "imdb": "tt0133093"})[0] == 200, "fix match")
    until(lambda: next(i for i in get("films") if i["id"] == other["id"])["title"] == "The Matrix"); n = len(relayed); time.sleep(.8); ok(len(relayed) == n, "nothing is asked twice")
    for line, h, b in relayed:
        ok(line == "POST /v1/metadata HTTP/1.1" and set(b) <= {"type", "title", "year", "season", "imdb"} and {k.lower() for k in h} == {"host", "accept", "connection", "content-type", "content-length"}, f"only the agreed fields are sent: {b} {h}")
    sent = json.dumps([r[2] for r in relayed]); ok(not any(x in sent for x in ("Private Party", "Quiet Film", ".mp4", str(root))), "nothing private is sent")
    stored = b"".join(f.read_bytes() for f in root.glob("cache.db*")) + (root / "cache.log").read_bytes(); ok(b"127.0.0.1" not in stored and KEY.encode() not in stored, "the cache keeps no addresses or keys")
    ok(all(p.poll() is None for p in procs), "still running"); print(f"{checks} checks passed")
finally:
    for p in procs: p.terminate(); p.wait()
    if sys.exc_info()[0]: print((root / "cache.log").read_text()[-3000:], (root / "z.log").read_text()[-3000:] if (root / "z.log").exists() else "")
