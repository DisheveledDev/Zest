#!/usr/bin/env python3
"""Tests the registration service and the server's lookups against a stand-in OMDb. Usage: central_test.py ZEST-REGISTRATION ZESTD ZEST_REGISTER_TEST"""
import base64, http.client, http.server, json, os, pathlib, re, socket, ssl, subprocess, sys, tempfile, threading, time, urllib.parse
from ports import picker
cachebin, zestd, regtest = sys.argv[1:4]; tmp = tempfile.TemporaryDirectory(); root = pathlib.Path(tmp.name).resolve(); checks = 0
if ssl.OPENSSL_VERSION_INFO < (3, 5): print("skipped: this Python's encryption is too old for the service, which accepts only post-quantum connections"); sys.exit(77)
free = picker(23000, 26000) if os.environ.get("PGHOST") else picker(20000, 23000); up, cport, rport, port, admin, wport, dport = (free() for _ in range(7)); DSKEY = "sk-test0123456789"; KEY = "abcd1234"
def ok(x, why):
    global checks; checks += 1
    assert x, why
subprocess.run(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-keyout", root / "k.pem", "-out", root / "c.pem", "-days", "2", "-subj", "/CN=test", "-addext", "subjectAltName=IP:127.0.0.1,DNS:localhost"], check=True, capture_output=True)
FILMS = {"the matrix": {"Title": "The Matrix", "Year": "1999", "Rated": "R", "Runtime": "136 min", "Genre": "Action, Sci-Fi", "Director": "X", "Actors": "Keanu Reeves, Carrie-Anne Moss", "Plot": "A hacker.", "imdbRating": "8.7", "imdbID": "tt0133093", "Poster": "https://example.com/p.jpg", "Response": "True"}}
BARE = {"Rated": "N/A", "Runtime": "N/A", "Genre": "N/A", "Director": "N/A", "Actors": "N/A", "Plot": "N/A", "imdbRating": "N/A", "Response": "True", "Type": "movie"}
FILMS["metropolis!"] = {**BARE, "Title": "138 - Metropolis (1927)", "Year": "1927", "imdbID": "tt2407884"}; FILMS["lost reel"] = {**BARE, "Title": "99 - Lost Reel, with Friends of the Show", "Year": "2001", "imdbID": "tt2174972"}
FILMS["big heist"] = {**FILMS["the matrix"], "Title": "The Big Heist: A Tale of Several Very Careful Thieves", "Year": "2001", "imdbID": "tt0111111"}; FILMS["plain name"] = {**BARE, "Title": "Plain Name", "Year": "2001", "imdbID": "tt0222222"}
FILMS["slow heist"] = {**FILMS["the matrix"], "Title": "Slow Heist", "Year": "2002", "imdbID": "tt0333333"}
FILMS["tt0133093"] = FILMS["the matrix"]; asked = []; mode = {"fail": False}
class Omdb(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a): pass
    def do_GET(self):
        q = {k: v[0] for k, v in urllib.parse.parse_qs(self.path.split("?")[1]).items()}; asked.append(q)
        if mode["fail"]: j = {"Response": "False", "Error": "Request limit reached!"}
        elif q.get("i") == "tt7654321": j = {"Title": "Right Show", "Season": q["Season"], "Episodes": [{"Title": "Right Episode", "Episode": "1", "imdbRating": "7.7", "imdbID": "tt0000011"}], "Response": "True"} if "Season" in q else {"Title": "Right Show", "Type": "series", "Year": "2010–", "Plot": "The right one.", "Genre": "Drama", "imdbID": "tt7654321", "Response": "True"}
        elif "s" in q: j = {"Search": [{"Title": "Heat", "Year": "1995", "imdbID": "tt0113277", "Type": "movie", "Poster": "https://example.com/h.jpg"}, {"Title": "Bad", "Year": "2000", "imdbID": "<x>"}], "totalResults": "2", "Response": "True"} if q["s"] == "heat" else {"Response": "False", "Error": "Too many results."}
        elif "Season" in q and "Firefly" in (q.get("t"), {"tt0303461": "Firefly"}.get(q.get("i"))): j = {"Title": "Firefly", "Season": "1", "Episodes": [{"Title": "Bushwhacked", "Episode": "3", "imdbRating": "8.8", "imdbID": "tt0579528"}], "Response": "True"}
        elif q.get("t") == "Firefly" or q.get("i") == "tt0303461": j = {"Title": "Firefly", "Year": "2002–2003", "Rated": "TV-14", "Genre": "Adventure", "Actors": "N/A", "Plot": "Space.", "imdbRating": "9.0", "imdbID": "tt0303461", "Response": "True"}
        else: j = FILMS.get(q.get("i") or q.get("t", "").lower(), {"Response": "False", "Error": "Movie not found!"})
        b = json.dumps(j).encode(); self.protocol_version = "HTTP/1.1"; self.send_response(200); self.send_header("Transfer-Encoding", "chunked"); self.end_headers()
        self.wfile.write(b"%x\r\n%s\r\n0\r\n\r\n" % (len(b), b)); self.close_connection = True
PNG = b"\x89PNG\r\n\x1a\n\0\0\0\rIHDR" + (500).to_bytes(4, "big") + (750).to_bytes(4, "big") + bytes(range(256)) * 4; web = []; PD = {"LicenseShortName": {"value": "Public domain"}}; down = {"web": False}
def tv(n, name, year, imdb, image=True): return {"id": n, "name": name, "premiered": f"{year}-09-20", "summary": f"<p>About <b>{name}</b> &amp; more.</p>", "genres": ["Western"], "rating": {"average": 9.1}, "externals": {"imdb": imdb}, "image": {"original": f"https://localhost:{wport}/original_untouched/{n}.png"} if image else None}
class Web(http.server.BaseHTTPRequestHandler):  # TVmaze, Wikipedia, Wikidata and Commons
    def log_message(self, *a): pass
    def do_GET(self):
        web.append((self.path, dict(self.headers))); u = urllib.parse.urlparse(self.path); q = {k: v[0] for k, v in urllib.parse.parse_qs(u.query).items()}; s, j, to = 200, None, None; p = u.path; img = f"https://localhost:{wport}"
        firefly, andor = tv(180, "Firefly", 2002, "tt0303461"), tv(7, "Andor", 2022, "tt9253284")
        if down["web"]: s, j = 503, {}
        elif p == "/search/shows": j = [{"show": x} for x in (firefly, andor) if x["name"].lower() in q["q"].lower()]
        elif p == "/lookup/shows": s, to = (301, img + "/shows/180") if q["imdb"] == "tt0303461" else (404, None)
        elif p == "/shows/180": j = firefly
        elif p.endswith("/episodes"): j = [{"season": 1, "number": 3, "name": "Bushwhacked", "summary": "<p>A derelict.</p>", "rating": {"average": 8.1}}, {"season": 1, "number": 6, "name": "Shindig", "summary": "<p>A ball.</p>", "rating": {"average": None}}]
        elif p.endswith("/cast"): j = [{"person": {"name": "Nathan Fillion"}}, {"person": {"name": "Nathan Fillion"}}]
        elif p.endswith("/images"): j = [{"type": "poster", "resolutions": {"original": {"url": f"{img}/original_untouched/{n}.png"}}} for n in (180, 181)] + [{"type": "poster", "resolutions": {"original": {"url": "https://intranet.example/secret.png"}}}, {"type": "banner", "resolutions": {"original": {"url": img + "/b.png"}}}]
        elif p == "/w/api.php" and q.get("gsrnamespace") == "6": j = {"query": {"pages": [{"index": 1, "title": "File:Metropolis poster.png", "imageinfo": [{"mime": "image/png", "width": 700, "height": 1000, "thumburl": img + "/m.png?utm=1", "extmetadata": PD}]}, {"index": 4, "title": "File:Metropolis poster redrawn.png", "imageinfo": [{"mime": "image/png", "width": 700, "height": 1000, "thumburl": img + "/r.png", "extmetadata": {"LicenseShortName": {"value": "CC BY-SA 4.0"}}}]}, {"index": 2, "title": "File:Metropolis.pdf", "imageinfo": [{"mime": "application/pdf", "width": 700, "height": 1000, "thumburl": img + "/m.pdf"}]}, {"index": 3, "title": "File:Metropolis wide.png", "imageinfo": [{"mime": "image/png", "width": 1000, "height": 700, "thumburl": img + "/w.png"}]}]}} if "Metropolis" in q["gsrsearch"] else {}
        elif p == "/w/api.php" and q["action"] == "query" and "generator" in q: j = {"query": {"pages": [{"index": 2, "title": "Metropolis (comics)", "description": "Fictional city", "extract": "x"}, {"index": 3, "title": "Metropolis (1927 film)", "description": "German silent science-fiction film", "extract": "Metropolis is a silent film.", "pageimage": "Metropolis_poster.jpg", "pageprops": {"wikibase_item": "Q1"}}]}} if "Metropolis" in q["gsrsearch"] else {"batchcomplete": True}
        elif p == "/w/api.php" and "File:" in q.get("titles", ""): j = {"query": {"pages": [{"imageinfo": [{"mime": "image/png", "width": 720, "height": 1000, "thumburl": img + "/wiki.png?utm=2", "extmetadata": PD}]}]}}
        elif p == "/w/api.php" and q["action"] == "wbgetentities": ids = q["ids"].split("|"); j = {"entities": {i: {**FACTS[i], "aliases": {"de": [{"value": "Die Stadt der Zukunft"}]}} if i in FACTS else {"labels": {"en": {"value": LABELS[i]}}} for i in ids}}
        elif p == "/w/api.php" and q.get("list") == "search" and ("tadt der" in q["srsearch"] or "tt0017136" in q["srsearch"] or q["srsearch"].startswith("Metropolis ")): j = {"query": {"search": [{"title": "Q1", "titlesnippet": '<span class="searchmatch">Metropolis</span>', "snippet": "1927 film by Fritz Lang"}]}}
        elif p == "/w/api.php" and q.get("exsectionformat"): j = {"query": {"pages": [{"extract": "Intro.\n\n== Plot ==\n" + "In a vast city the workers toil below ground. " * 40 + "\n\n== Cast ==\nNames"}]}}
        elif p == "/w/api.php" and q.get("titles") == "Metropolis (1927 film)": j = {"query": {"pages": [{"title": "Metropolis (1927 film)", "description": "1927 film", "extract": "Metropolis is a silent film."}]}}
        elif p == "/w/api.php": j = {"query": {"search": []}}
        elif p.endswith("/180.png"): j = {"too": "x"}  # not a picture, so the smaller copy is used
        elif p.endswith(".png"): j = PNG
        else: s, j = 404, {}
        b = j if isinstance(j, bytes) else json.dumps(j).encode()
        if p.startswith("/medium_portrait/"): b = PNG
        self.send_response(s); self.send_header("Content-Length", str(len(b)))
        if to: self.send_header("Location", to)
        self.end_headers(); self.wfile.write(b)
FACTS = {"Q1": {"labels": {"en": {"value": "Metropolis"}}, "descriptions": {"en": {"value": "1927 film"}}, "sitelinks": {"enwiki": {"title": "Metropolis (1927 film)"}}, "claims": {
    "P345": [{"rank": "normal", "mainsnak": {"datavalue": {"value": "tt0017136"}}}], "P577": [{"rank": "normal", "mainsnak": {"datavalue": {"value": {"time": f"+{y}-01-10T00:00:00Z"}}}} for y in (1928, 1927)], "P2047": [{"rank": "normal", "mainsnak": {"datavalue": {"value": {"amount": "+153", "unit": "http://www.wikidata.org/entity/Q7727"}}}}],
    **{p: [{"rank": r, "mainsnak": {"datavalue": {"value": {"id": i}}}} for r, i in v] for p, v in {"P136": [("normal", "Q10"), ("deprecated", "Q11")], "P161": [("normal", "Q12")], "P57": [("normal", "Q13")], "P2629": [("normal", "Q14")]}.items()}, "P3383": [{"rank": "normal", "mainsnak": {"datavalue": {"value": "Metropolis poster.jpg"}}}]}}}
LABELS = {"Q10": "science fiction drama film", "Q11": "western film", "Q12": "Brigitte Helm", "Q13": "Fritz Lang", "Q14": "PG certificate"}; read = []; aimode = {"status": 200}
class Ai(http.server.BaseHTTPRequestHandler):  # DeepSeek
    def log_message(self, *a): pass
    def do_POST(self):
        q = json.loads(self.rfile.read(int(self.headers["Content-Length"]))); read.append((self.path, dict(self.headers), q)); text = q["messages"][1]["content"]
        if text.startswith(("film: ", "tv: ")): a = {"film: the matirx (1999)": {"t": "The Matrix", "y": 1999, "k": "film"}, "film: hacker takes red pill": {"t": "The Matrix", "y": 1998, "k": "film"}, "tv: fierfly": {"t": "Firefly", "y": 2002, "k": "tv"}, "film: made up": {"t": "Nothing Real", "y": 2001, "k": "film"}, "film: rude": {"t": "http://x.example/<b>", "k": "film"}}.get(text, {"t": ""})
        else: a = {"g": ["Sci-Fi", "Invented"], "s": "A worker and a machine-woman upend a divided city."}
        b = b"\n\n" + json.dumps({"choices": [{"message": {"content": json.dumps(a)}}], "usage": {"total_tokens": 100}}).encode() if aimode["status"] == 200 else b"{}"  # it sends blank lines while it is thinking
        self.send_response(aimode["status"]); self.send_header("Content-Length", str(len(b))); self.end_headers(); self.wfile.write(b)
relayed = []
class Relay(http.server.BaseHTTPRequestHandler):  # stands where nginx does, and records what it can see
    def log_message(self, *a): pass
    def pass_on(self, method, b):
        relayed.append((self.requestline, dict(self.headers), b)); s, d = call(cport, method, self.path, raw=b); d = json.dumps(d).encode(); relayed.append(("reply", {}, d))
        self.send_response(s); self.send_header("Content-Length", str(len(d))); self.end_headers(); self.wfile.write(d)
    def do_GET(self): self.pass_on("GET", b"")
    def do_POST(self): self.pass_on("POST", self.rfile.read(int(self.headers["Content-Length"])))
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
def cache(limit=6, ai=False, **extra):
    p = subprocess.Popen([cachebin, "--data", root / "cache.db", "--cert", root / "c.pem", "--key", root / "k.pem", "--port", str(cport), "--daily-limit", str(limit), "--upstream", f"https://127.0.0.1:{up}/", "--upstream-ca", root / "c.pem", "--web-pause", "0", "--per-minute", "1000", "--votes-per-file", "9", "--ai-url", f"https://localhost:{dport}", *[x for k, v in extra.items() for x in ("--" + k.replace("_", "-"), str(v))], *[x for k in ("tvmaze", "wikipedia", "wikidata", "commons") for x in ("--" + k, f"https://localhost:{wport}")]],
        env={**os.environ, "OMDB_API_KEY": KEY, "DS_API_KEY": DSKEY if ai else ""}, stdout=open(root / "cache.log", "a"), stderr=subprocess.STDOUT); wait(cport); return p
def L(**b):
    r = subprocess.run([regtest, f"https://127.0.0.1:{cport}", root / "c.pem", "metadata", json.dumps(b)], capture_output=True, text=True); assert r.returncode == 0, r.stderr
    s, d = r.stdout.splitlines(); return int(s), json.loads(d)
serve(up, Omdb); serve(wport, Web); serve(dport, Ai); serve(rport, Relay); procs = [cache()]
try:
    s, d = L(type="film", title="The Matrix", year=1999); ok(s == 200 and d["found"], "found"); m = d["data"]
    ok(m["genres"] == ["Action", "Sci-Fi"] and m["rating"] == 8.7 and m["year"] == 1999 and m["cast"][0] == "Keanu Reeves" and "OMDb" in m["source"], "details"); ok(not any("poster" in k.lower() for k in m), "no poster links")
    L(type="film", title="THE MATRIX", year=1999); ok(len(asked) == 1, "answered from the cache")
    ok(L(type="film", title="Nope")[1] == {"found": False} and L(type="film", title="Nope")[1] == {"found": False} and len(asked) == 2, "misses are remembered")
    ts = [threading.Thread(target=L, kwargs=dict(type="series", title="Firefly")) for _ in range(8)]; [t.start() for t in ts]; [t.join() for t in ts]; ok(len(asked) == 3, "simultaneous requests share one lookup")
    ok(L(type="film", title="A&apikey=evil#", year=2000)[0] == 200 and asked[-1]["t"] == "A&apikey=evil#" and asked[-1]["apikey"] == KEY, "titles cannot alter the upstream request")
    for bad in (dict(type="film"), dict(type="x", title="a"), dict(type="film", title="a" * 201), dict(type="film", title="a\nb"), dict(type="film", title="a", year=5), dict(type="film", title="a", lookup_id="x"), dict(type="film", title="a", file="/x"), dict(type="season", title="a", season=0), dict(type="id", imdb="tt1&x=1"), dict(type="season", imdb="tt1&x=1", season=1), dict(type="season", imdb="tt7654321", title="a", season=1), dict(type="season", imdb="tt7654321"), dict(type=1, title="a")): ok(L(**bad)[0] == 400, f"refused {bad}")
    for raw in ("", "[]", "null", "{", '{"key":' + "[" * 60000, '{"key":' * 8000): ok(call(cport, "POST", "/v1/message", raw=raw)[0] == 400, "malformed")
    ok(call(cport, "GET", "/v1/message?title=x")[0] == 404 and call(cport, "POST", "/v1/metadata", {"type": "film", "title": "Nope"})[0] == 404 and len(asked) == 4, "titles are never accepted in the address")
    mode["fail"] = True; ok(L(type="film", title="Later")[0] == 503, "upstream trouble is not a miss"); mode["fail"] = False
    ok(L(type="film", title="Later")[1] == {"found": False}, "tried again afterwards"); n = len(asked); ok(n == 6 and L(type="film", title="Over limit")[0] == 503 and len(asked) == n, "daily limit"); ok(L(type="film", title="The Matrix", year=1999)[1]["found"], "cached titles still work at the limit")
    procs[0].terminate(); procs[0].wait(); procs[0] = cache(); ok(L(type="film", title="Over limit")[0] == 503, "limit survives a restart"); procs[0].terminate(); procs[0].wait(); procs[0] = cache(1000)
    n = len(asked); s, d = L(type="search", kind="film", title="heat"); ok(s == 200 and d["data"]["results"] == [{"title": "Heat", "year": 1995, "imdb": "tt0113277"}] and asked[-1]["type"] == "movie", f"search {d}")
    L(type="search", kind="film", title="HEAT"); ok(len(asked) == n + 1, "searches are cached"); ok(L(type="search", kind="series", title="a")[1] == {"found": False}, "too short a search")
    # The free sources, joined with OMDb
    s, d = L(type="series", title="Firefly"); d = d["data"]; ok(d["certificate"] == "TV-14" and d["rating"] == 9.0 and d["summary"] == "Space." and len(d["image"]) == 32 and d["sources"] == ["OMDb", "TVmaze"] and "http" not in json.dumps(d), f"joined {d}")
    s, d = L(type="series", title="Star Wars Andor"); d = d["data"]; ok(d["title"] == "Andor" and d["summary"] == "About Andor & more." and d["imdb"] == "tt9253284" and d["sources"] == ["TVmaze"], f"a series OMDb lacks {d}")
    s, d = L(type="film", title="Metropolis", year=1927); d = d["data"]; ok(d["year"] == 1927 and d["imdb"] == "tt0017136" and d["sources"] == ["Wikipedia", "Wikidata"] and d["genres"] == ["Drama", "Sci-Fi"] or d["genres"] == ["Sci-Fi", "Drama"], f"a film OMDb lacks {d}")
    ok(d["certificate"] == "PG" and d["runtime"] == 153 and d["cast"] == ["Brigitte Helm"] and d["director"] == "Fritz Lang" and len(d["image"]) == 32 and not {"article", "from", "poster", "file"} & set(d), f"facts from Wikidata {d}")
    d = L(type="film", title="Die Stadt der Zukunft")[1]["data"]; ok(d["title"] == "Metropolis" and d["imdb"] == "tt0017136" and d["summary"] == "Metropolis is a silent film.", f"found in another language {d}")
    d = L(type="search", kind="film", title="stadt der zukunft")[1]["data"]["results"]; ok(d == [{"title": "Metropolis", "year": 1927, "imdb": ""}], f"film search without OMDb {d}")
    d = L(type="film", title="Metropolis!", year=1927)[1]["data"]; ok(d["title"] == "Metropolis" and d["imdb"] == "tt0017136" and d["genres"] and "OMDb" not in d["sources"], f"a podcast about a film is not the film {d}")
    ok(L(type="film", title="Lost Reel", year=2001)[1] == {"found": False}, "nor is an empty entry with another name"); ok(L(type="film", title="Big Heist", year=2001)[1]["data"]["imdb"] == "tt0111111" and L(type="film", title="Plain Name", year=2001)[1]["data"]["title"] == "Plain Name", "a longer title or an empty entry can still be right")
    down["web"] = True; d = L(type="film", title="Big Heist")[1]; ok(L(type="film", title="Lost Reel")[0] == 503 and d["found"] and d["partial"], f"when the other source is busy, a likely answer is used for now and an empty one waits {d}"); down["web"] = False
    s, d = L(type="season", title="Firefly", season=1); e = d["data"]["episodes"]; ok([x["episode"] for x in e] == [3, 6] and e[0]["rating"] == 8.8 and e[0]["summary"] == "A derelict." and e[1]["title"] == "Shindig", f"season {d}")
    s, d = L(type="episodes", imdb="tt0303461"); ok(len(d["data"]["episodes"]) == 2 and d["data"]["episodes"][1]["season"] == 1, "every episode")
    s, d = L(type="pictures", kind="series", title="Firefly", imdb="tt0303461"); pics = d["data"]["pictures"]; ok(len(pics) == 3 and all(len(x["image"]) == 32 and x["from"] == "TVmaze" for x in pics), f"posters only {d}")
    import base64; s, d = L(type="image", image=pics[0]["image"]); ok(base64.b64decode(d["data"]["picture"]) == PNG, "a picture, from the smaller copy"); n = len(web); L(type="image", image=pics[0]["image"]); ok(len(web) == n, "pictures are kept")
    ok(L(type="image", image=pics[2]["image"])[1] == {"found": False} and len(web) == n, "pictures only come from the sources"); ok(L(type="image", image="0" * 32)[1] == {"found": False} and L(type="image", image="https://x")[0] == 400, "only offered pictures")
    s, d = L(type="pictures", kind="film", title="Metropolis", year=1927); ok([x["from"] for x in d["data"]["pictures"]] == ["Wikimedia Commons"] * 2, f"film posters {d}")
    for bad in (dict(type="pictures", title="a"), dict(type="pictures", kind="home", title="a"), dict(type="pictures", kind="film", title="a", imdb="x")): ok(L(**bad)[0] == 400, "refused")
    down["web"] = True; s, d = L(type="id", imdb="tt7654321"); ok(d["found"] and d["partial"] and d["data"]["summary"] == "The right one.", f"what there is, marked for another try {d}"); ok(L(type="pictures", kind="series", title="Unasked")[0] == 503, "trouble is not a miss"); down["web"] = False; ok("partial" not in L(type="id", imdb="tt7654321")[1], "whole again")
    ok(all(h.get("User-Agent") == "metadata-cache/1.0" and set(k.lower() for k in h) <= {"host", "accept", "connection", "user-agent"} for _, h in web), "nothing extra goes to the free sources")
    # DeepSeek, for what no database explains
    ok(not read and L(type="film", title="the matirx", year=1999, ai=True)[1] == {"found": False}, "not used without a key"); procs[0].terminate(); procs[0].wait(); procs[0] = cache(1000, True, ai_daily_tokens=750)
    ok(L(type="film", title="the matirx", year=1999)[1] == {"found": False} and not read, "not used unless asked for")
    s, d = L(type="film", title="the matirx", year=1999, ai=True); d = d["data"]; ok(d["title"] == "The Matrix" and d["read"] and d["imdb"] == "tt0133093" and d["sources"][-1] == "AI", f"a slip of the finger {d}")
    q = read[0]; ok(q[0] == "/chat/completions" and q[1]["Authorization"] == "Bearer " + DSKEY and q[2]["thinking"] == {"type": "disabled"} and q[2]["max_tokens"] <= 60 and q[2]["model"] == "deepseek-flash" and q[2]["messages"][1]["content"] == "film: the matirx (1999)" and not {"user", "user_id", "metadata"} & set(q[2]) and len(q[2]["messages"][0]["content"]) < 200, f"short, and nothing but the title {q}")
    L(type="film", title="THE MATIRX", year=1999, ai=True); ok(len(read) == 1, "paid for once")
    ok(L(type="film", title="hacker takes red pill", ai=True)[1] == {"found": False} and len(read) == 2, "a bold guess is not used by itself"); d = L(type="search", kind="film", title="hacker takes red pill", ai=True)[1]["data"]["results"]; ok(d[0] == {"title": "The Matrix", "year": 1999, "imdb": "tt0133093", "read": True} and len(read) == 2, f"but it is suggested {d}")
    ok(L(type="film", title="made up", ai=True)[1] == {"found": False} and L(type="film", title="rude", ai=True)[1] == {"found": False}, "only titles a database confirms")
    ok(L(type="series", title="fierfly", ai=True)[1]["data"]["title"] == "Firefly" and len(read) == 5, "series too")
    d = L(type="film", title="Metropolis", year=1927)[1]["data"]; ok(d["summary"] == "A worker and a machine-woman upend a divided city." and d["genres"] == ["Sci-Fi", "Drama"] and d["sources"] == ["Wikipedia", "Wikidata", "AI"] and len(read) == 6 and read[-1][2]["messages"][1]["content"].startswith("In a vast city") and len(read[-1][2]["messages"][1]["content"]) <= 1500, f"a description from the plot {d}")
    aimode["status"] = 402; later = {"found": False, "partial": True}; ok(L(type="film", title="empty purse", ai=True)[1] == later == L(type="film", title="empty purse two", ai=True)[1] and len(read) == 7, "left alone after a refusal"); ok(L(type="film", title="The Matrix", year=1999)[1]["found"], "and everything else still works"); aimode["status"] = 200
    procs[0].terminate(); procs[0].wait(); procs[0] = cache(1000, True, ai_daily_tokens=750); ok(L(type="film", title="empty purse", ai=True)[1] == {"found": False} and L(type="film", title="two more", ai=True)[1] == {"found": False} and L(type="film", title="three more", ai=True)[1] == later and len(read) == 9, f"a daily limit that survives a restart {len(read)}")
    for bad in (dict(type="film", title="a", ai="yes"), dict(type="season", title="a", season=1, ai=True)): ok(L(**bad)[0] == 400, f"refused {bad}")
    procs[0].terminate(); procs[0].wait(); procs[0] = cache(1000, True)
    # Shared corrections
    def S(what, **b): r = subprocess.run([regtest, f"https://127.0.0.1:{cport}", root / "c.pem", what, json.dumps(b)], capture_output=True, text=True); s, d = r.stdout.splitlines(); return int(s), json.loads(d)
    hsh = "ab12c" + "0" * 59; give = lambda v, imdb="tt0303461", **k: S("share", **{**dict(hash=hsh, vote=v * 64, kind="tv", imdb=imdb, season=1, episode=6, last=0), **k})
    ok(give("a")[0] == give("a")[0] == give("b")[0] == give("c", "tt9253284")[0] == 200, "shared"); f = S("shared", prefix="ab12c")[1]["files"]; ok([(x["imdb"], x["servers"]) for x in f] == [("tt0303461", 2), ("tt9253284", 1)] and "vote" not in f[0], f"agreement counted once each {f}")
    give("c", ""); ok(len(S("shared", prefix="ab12c")[1]["files"]) == 1 and S("shared", prefix="fffff")[1] == {"files": [], "length": 0} and len(S("shared", prefix="")[1]["files"]) == 1, "taken back")
    img = L(type="pictures", kind="series", title="Firefly", imdb="tt0303461")[1]["data"]["pictures"][0]["image"]
    ok(give("a", certificate="TV-14", genres=["Drama", "Sci-Fi"], image=img)[0] == give("b", image="0" * 32)[0] == 200, "with details"); f = S("shared", prefix="ab12c")[1]["files"][0]; ok(f["certificate"] == "TV-14" and f["genres"] == ["Drama", "Sci-Fi"] and f["image"] == img and f["servers"] == 2, f"details come back {f}")
    for bad in (dict(certificate="Call me"), dict(genres=["My words"]), dict(image="https://x"), dict(kind="home"), dict(title="My file"), dict(imdb="nm1"), dict(season=-1), dict(hash="x")): ok(give("d", **bad)[0] == 400, f"refused {bad}")
    ok(S("shared", prefix=hsh)[0] == 400, "a whole hash is refused")
    # One row for each title, with its details and the hashes of its files
    def T(sql, file="cache.db"):
        if os.environ.get("PGHOST"): return [r.split("\x1f") for r in subprocess.run([os.environ["PSQL"], "-AtF", "\x1f", "-c", sql], capture_output=True, text=True, check=True).stdout.splitlines()]
        c = __import__("sqlite3").connect(root / file); r = [[str(x) for x in r] for r in c.execute(sql)]; c.close(); return r
    row = lambda imdb, s=0, e=0, file="cache.db": next(({"kind": r[0], "title": r[1], "year": int(r[2]), "files": sorted(filter(None, r[3].split("|"))), "data": json.loads(r[4] or "null")} for r in T(f"SELECT kind, title, year, file_hashes, data FROM metadata WHERE imdb = '{imdb}' AND season = {s} AND episode = {e}", file)), None)
    p = T("SELECT type, picture, address FROM posters WHERE ref = '%s'" % pics[0]["image"]); ok(p[0][0] == "image/png" and base64.b64decode(p[0][1]) == PNG and p[0][2].startswith("http") and not T("SELECT 1 FROM entry WHERE key LIKE 'web|image|%' AND data <> ''"), "in a table of their own")
    ok(L(type="film", title="Aunt Veras Seventieth", year=2019)[1] == {"found": False} and L(type="film", title="aunt veras seventieth", year=2019)[1] == {"found": False}, "a title nobody knows"); kept = T("SELECT key, data FROM entry"); ok(len(kept) > 10 and all(re.fullmatch(r'(offer|web\|image)\|[0-9a-f]{32}|\w+\|~[0-9a-f]{40}', k) and (d == "" or d.startswith("z1:")) for k, d in kept), f"what was asked cannot be read {[k for k, _ in kept][:4]}")
    ok(all(r == ['0'] for t, c in (("entry", "fetched"), ("titles", "updated"), ("titles", "tried"), ("posters", "updated"), ("address", "updated")) for r in T(f"SELECT DISTINCT {c} % 86400 FROM {t}")), "no time is kept beyond the day"); ok((root / "cache.db.key").stat().st_mode & 0o777 == 0o600, "the key is only for the service")
    r = row("tt0133093"); ok(r["kind"] == "films" and r["title"] == "The Matrix" and r["year"] == 1999 and r["files"] == [] and r["data"]["genres"] == ["Action", "Sci-Fi"] and "OMDb" in r["data"]["sources"], f"a film is kept under its IMDb number {r}")
    r = row("tt0303461"); ok(r["kind"] == "tv" and r["title"] == "Firefly" and r["files"] == [], f"a series too {r}"); L(type="season", title="Firefly", season=1); r = row("tt0303461", 1, 3); ok(r["title"] == "Bushwhacked" and r["data"]["rating"] == 8.8, f"and each episode {r}")
    fa, fb, fc = "cd01" + "a" * 60, "cd02" + "b" * 60, "cd03" + "c" * 60; film = lambda h, v, imdb="tt0133093": S("share", hash=h, vote=v * 64, kind="films", imdb=imdb, season=0, episode=0, last=0)[0]
    ok(film(fa, "a") == film(fb, "b") == 200 and row("tt0133093")["files"] == [fa, fb] and T("SELECT file_hashes FROM metadata WHERE imdb = 'tt0133093'")[0][0] in (f"{fa}|{fb}", f"{fb}|{fa}"), "people add the hashes of their files")
    f = S("shared", prefix=fa[:5])[1]["files"]; ok(len(f) == 1 and f[0]["title"] == "The Matrix" and f[0]["year"] == 1999, f"and the title comes with the answer {f}")
    ok(film(fa, "b", "tt0113277") == film(fa, "c", "tt0113277") == 200 and row("tt0133093")["files"] == [fb] and row("tt0113277")["files"] == [fa], "a file goes where most people put it"); film(fa, "b", ""); film(fa, "c", ""); ok(row("tt0133093")["files"] == [fa, fb], "and moves back")
    film(fb, "b", ""); ok(row("tt0133093")["files"] == [fa] and row("tt0133093")["title"] == "The Matrix", "a hash is taken back, and the details stay")
    ok(S("share", hash=fc, vote="a" * 64, kind="tv", imdb="tt0303461", season=1, episode=3, last=4)[0] == 200 and row("tt0303461", 1, 3)["files"] == [fc] and row("tt0303461", 1, 6)["files"] == [hsh] and row("tt0303461")["files"] == [], "a file goes with its episode")
    L(type="season", title="Firefly", season=1); ok(row("tt0303461", 1, 4) is None or row("tt0303461", 1, 4)["files"] == [fc], "and with each episode it holds")
    ok(film(fc[:-1] + "d", "a", "tt5555555") == 200 and row("tt5555555")["title"] == "" and "title" not in S("shared", prefix=fc[:5])[1]["files"][-1] and row("tt5555555")["files"] == [fc[:-1] + "d"], "a number not looked up yet still holds its file")
    r = T("SELECT added, waiting FROM metadata WHERE imdb = 'tt0133093'")[0]; ok(r == ["OMDb", ""], f"each row says where it came from {r}"); r = T("SELECT added, waiting FROM metadata WHERE imdb = 'tt0303461' AND season = 0")[0]; ok(r == ["OMDb|TVmaze|poster", ""], f"and that nothing is outstanding {r}")
    ok({r[0] for r in T("SELECT DISTINCT kind FROM metadata")} == {"films", "tv"} and not any(r[0] for r in T("SELECT count(*) FROM metadata WHERE imdb = ''") if r[0] != "0"), "nothing without a number")
    find = lambda title, url=cport: subprocess.run([regtest, f"https://127.0.0.1:{url}", root / "c.pem", root / "search.db", "films", title], capture_output=True, text=True).stdout.strip(); n = len(asked)
    ok(json.loads(find("  HEAT ")) == [{"title": "Heat", "year": 1995, "imdb": "tt0113277"}] and len(asked) == n, "a home server's search uses the shared copy")
    ok(json.loads(find("heat", 9)) == json.loads(find("heat")) and find("other", 9) == "none", "and keeps its own, so repeats are not sent at all"); ok(find("zz") == "[]", "nothing found")
    for bad in (dict(type="search", title="heat"), dict(type="search", kind="home", title="heat"), dict(type="film", kind="film", title="heat")): ok(L(**bad)[0] == 400, f"refused {bad}")
    old = ssl.create_default_context(cafile=root / "c.pem"); old.maximum_version = ssl.TLSVersion.TLSv1_2
    try: old.wrap_socket(socket.create_connection(("127.0.0.1", cport)), server_hostname="127.0.0.1"); ok(False, "old TLS refused")
    except (ssl.SSLError, OSError): ok(True, "")
    r = subprocess.run([regtest, f"https://127.0.0.1:{cport}", root / "c.pem"], capture_output=True, text=True); ok(r.returncode == 0, r.stdout + r.stderr); print(r.stdout.strip())
    # the home server
    for d_, f in (("films", "The Matrix (1999)/secret-file-name The Matrix (1999).mp4"), ("films", "The Matrix (1999).mp4"), ("tv", "Firefly/S01E03.mp4"), ("tv", "Mystery/S01E01.mp4"), ("tv", "Mystery/S02E01.mp4"), ("tv", "Fierfly/S01E06.mp4"), ("films", "The Matirx (1999).mp4"), ("home", "Private Party.mp4"), ("off", "Quiet Film (2001).mp4")): (root / d_ / f).parent.mkdir(parents=True, exist_ok=True); (root / d_ / f).write_bytes(f.encode() * 5000)
    log = open(root / "z.log", "w"); procs.append(subprocess.Popen([zestd, "--data-dir", root / "data", "run", "--port", str(port), "--admin-port", str(admin), "--local-only", "--no-discovery", "--metadata-url", f"https://127.0.0.1:{cport}", "--relay", f"https://127.0.0.1:{rport}", "--metadata-ca", root / "c.pem", "--metadata-pause", "20"], stdout=log, stderr=subprocess.STDOUT)); wait(admin); time.sleep(.3)
    code = re.search(r"setup code: (.*)", (root / "z.log").read_text()).group(1); gen = call(admin, "POST", "/api/generate", {"setup_code": code, "style": "words"})[1]["code"]
    ok(call(admin, "POST", "/api/setup", {"setup_code": code, "password": "velvet harpoon cinnamon", "email": "me@example.com", "code": gen})[0] == 200, "setup"); C = {"Cookie": call.last.getheader("Set-Cookie").split(";")[0]}
    A = lambda p, b=None: call(admin, "POST" if b is not None else "GET", "/api/" + p, b, headers=C)
    for n_, t in (("films", "films"), ("tv", "tv"), ("home", "home"), ("off", "films")): ok(A("libraries", {"name": n_, "type": t, "folders": [str(root / n_)]})[0] == 200, n_)
    time.sleep(1); ok(not relayed, "nothing is sent until a library opts in"); libs = {l["name"]: l["id"] for l in A("libraries")[1]["libraries"]}
    ok(A("libraries/edit", {"id": libs["home"], "online": True})[0] == 400, "home videos can never be looked up"); ok(not any(l["online"] or l["ai"] for l in A("libraries")[1]["libraries"]), "lookups and AI are off until someone turns them on"); [A("libraries/edit", {"id": libs[k], "online": True, "ai": True}) for k in ("films", "tv")]
    def until(f):
        for _ in range(100):
            if (r := f()): return r
            time.sleep(.1)
        raise AssertionError("timed out")
    def get(k): r = A(f"items?{libs[k]}"); assert r[0] == 200, r; return r[1]["items"]
    film = until(lambda: next((i for i in get("films") if i["title"] == "The Matrix" and i["genres"]), None)); ok(film["summary"] == "A hacker." and film["certificate"] == "R", "film details"); ok({k: v for k, v in film["steps"].items() if k != "AI"} == {"file": "none", "OMDb": "added", "Wikipedia": "none", "poster": "none"}, f"a film says what each source gave {film['steps']}")
    ep = until(lambda: next((i for i in get("tv") if i["title"] == "Bushwhacked" and i.get("show_summary")), None)); ok(ep["show_summary"] == "Space." and ep["rating"] == 8.8 and ep["genres"] == ["Adventure"], "episode details")
    ep = until(lambda: next((i for i in get("tv") if i["file"] == "S01E06.mp4" and i["title"] == "Shindig"), None)); ok(ep["show"] == "Firefly" and ep["read"] and "AI" in ep["sources"], f"a misspelled series is worked out {ep}")
    odd = until(lambda: next((i for i in get("films") if i["file"].startswith("The Matirx") and i["genres"]), None)); ok(odd["title"] == "The Matrix" and odd["read"] and odd["unsure"] == "", f"and a film {odd}")
    def steady(asked):  # what is already on its way is let finish; asking for ever is a failure
        for _ in range(40):
            n = len(asked); time.sleep(.4)
            if n == len(asked): return n
        raise AssertionError("never stops asking")
    ok(A("libraries/edit", {"id": libs["films"], "ai": False})[0] == 200, "AI off"); n = steady(read); (root / "films" / "Teh Matrix.mp4").write_bytes(b"x"); A("scan", {}); until(lambda: any(i["file"] == "Teh Matrix.mp4" and i["match"]["state"] == "missing" for i in get("films"))); ok(len(read) == n, "off means off")
    A("libraries/edit", {"id": libs["films"], "ai": True}); until(lambda: len(read) > n); (root / "films" / "Teh Matrix.mp4").unlink()
    other = next(i for i in get("films") if i["title"] != "The Matrix"); ok(A("items/match", {"id": other["id"], "imdb": "nope"})[0] == 400, "bad id"); ok(A("items/match", {"id": other["id"], "imdb": "tt0133093"})[0] == 200, "fix match")
    until(lambda: next(i for i in get("films") if i["id"] == other["id"])["title"] == "The Matrix")
    lost = until(lambda: next((i for i in get("tv") if i["show"] == "Mystery" and i["match"]["state"] == "missing"), None)); ok(A("items/match", {"id": lost["id"], "imdb": "tt7654321"})[0] == 200, "fix series")
    until(lambda: [i["title"] for i in get("tv") if i["show"] == "Mystery"] == ["Right Episode"] * 2); ok(all(i["match"]["title"] == "Right Show" and i["genres"] == ["Drama"] for i in get("tv") if i["show"] == "Mystery"), "a series is fixed in every season")
    look = lambda k, t, **x: A("uploads/look", {"library": libs[k], "title": t, **x})[1]
    m = look("films", "The Matrix", year=1999); ok(m["asked"] and m["best"] >= 0 and m["matches"][m["best"]]["imdb"] == "tt0133093", f"a new film is looked up {m}")
    m = look("tv", "Firefly", season=1, episode=3); ok(m["best"] >= 0 and m["name"], f"and a new episode gets its title {m}"); ok(not look("off", "The Matrix")["asked"] and not look("home", "The Matrix")["asked"], "but never where lookups are off, nor a home video")
    ff = next(i for i in get("tv") if i["folder"] == "Firefly"); ok(ff["steps"]["episode"] == ff["steps"]["OMDb"] == ff["steps"]["TVmaze"] == "added", f"an episode too {ff['steps']}"); ok(all(set(i["steps"]) == {"file"} for i in get("home")) and all("online" not in i["steps"] and "OMDb" not in i["steps"] for i in get("off")), "nothing is outstanding where nothing is asked"); ok(ff["sources"] == ["OMDb", "TVmaze"], f"sources {ff}"); db = lambda q: __import__("sqlite3").connect(root / "data" / "library.db").execute(q).fetchall()
    until(lambda: db("SELECT 1 FROM picture")); until(lambda: next(i for i in get("tv") if i["folder"] == "Firefly")["image"])
    (root / "tv" / "Firefly" / "Shindig.mp4").write_bytes(b"z"); A("scan", {}); until(lambda: any(i["title"] == "Shindig" and i["season"] == 1 and i["episode"] == 6 for i in get("tv")))
    ok(all(l["suggest"] and l["contribute"] for l in A("libraries")[1]["libraries"]), "sharing starts on, and waits for online details"); ok(S("shared", prefix=db("SELECT hash FROM item WHERE hash <> ''")[0][0][:5])[1]["files"] == [], "and nothing was shared")
    ok(A("libraries/edit", {"id": libs["home"], "contribute": True})[0] == 400 and A("libraries/edit", {"id": libs["tv"], "ai": "x"})[0] == 400, "never for home videos"); ok(A("libraries/edit", {"id": libs["films"], "contribute": True})[0] == 200, "sharing on"); ok({l["name"]: l["online"] for l in A("libraries")[1]["libraries"]}["off"] is False, "an older library is left alone")
    fh = db("SELECT hash FROM item WHERE id = '" + other["id"] + "'")[0][0]; until(lambda: any(x["hash"] == fh and x["imdb"] == "tt0133093" for x in S("shared", prefix=fh[:5])[1]["files"])); ok(db("SELECT DISTINCT i.show FROM sent JOIN item i ON i.id = sent.item WHERE i.show <> ''") in ([], [("Mystery",)]), "only choices made by hand")
    A("libraries/edit", {"id": libs["films"], "contribute": False}); until(lambda: not any(x["hash"] == fh for x in S("shared", prefix=fh[:5])[1]["files"]))
    down["web"] = True; [(root / "films" / f).write_bytes(f.encode()) for f in ("Unheard One (1991).mp4", "Unheard Two (1992).mp4", "Unheard Three (1993).mp4", "Slow Heist (2002).mp4")]; A("scan", {}); state = lambda t: next((i["match"]["state"] for i in get("films") if i["file"].startswith(t)), None)
    until(lambda: state("Slow Heist") == "found"); ok({state(f"Unheard {x}") for x in ("One", "Two", "Three")} == {"waiting"}, "titles a busy source holds up do not stop the others"); s = {i["file"][:8]: i["steps"] for i in get("films")}; ok(s["Unheard "]["online"] == "waiting" and s["Slow Hei"]["OMDb"] == "added" and s["Slow Hei"]["Wikipedia"] == "waiting" == s["Slow Hei"]["poster"], f"and what is outstanding is shown {s}"); down["web"] = False; until(lambda: {state(f"Unheard {x}") for x in ("One", "Two", "Three")} == {"missing"})
    steady(relayed)  # nothing is asked for ever
    for line, h, b in relayed:
        if line == "reply": continue
        ok(line in ("POST /v1/message HTTP/1.1", "GET /v1/key HTTP/1.1") and {k.lower() for k in h} <= {"host", "accept", "connection", "content-type", "content-length"}, f"nothing extra is sent: {line} {h}")
    ok(not any(l.startswith("GET") for l, _, _ in relayed), "a relay is never asked for the key"); seen = json.dumps([[a, h, b.decode()] for a, h, b in relayed])
    ok(not any(x in seen for x in ("Matrix", "Firefly", "film", "season", "metadata", "hacker", "Mystery", "tt7654321", "Private Party", "Quiet Film", ".mp4", str(root), "tt0133093")), "a proxy in between sees no titles, IDs or kind of request")
    for q in asked: ok(set(q) <= {"apikey", "plot", "r", "t", "s", "i", "y", "type", "Season"}, "only the agreed fields reach OMDb")
    ok(not any("Private" in str(q) or "Quiet" in str(q) or "secret-file" in str(q) and q.get("i") for q in asked), "home videos and opted-out libraries never leave")
    # what a busy source held up is finished later, without OMDb's key, and rows from before that was noted are looked at too
    fp = free(); bare = {k: v for k, v in os.environ.items() if not k.startswith("PG")}; fdb = __import__("sqlite3").connect(root / "f.db"); fdb.execute("CREATE TABLE titles(imdb TEXT NOT NULL, season BIGINT NOT NULL, episode BIGINT NOT NULL, kind TEXT NOT NULL, title TEXT NOT NULL, year BIGINT NOT NULL, data TEXT NOT NULL, updated BIGINT NOT NULL, PRIMARY KEY(imdb, season, episode))")
    fdb.execute("INSERT INTO titles VALUES('tt9253284', 0, 0, 'tv', 'Andor', 2022, ?, 5)", (json.dumps({"title": "Andor", "imdb": "tt9253284", "kind": "series", "year": 2022, "genres": ["Drama"], "summary": "", "sources": ["OMDb"]}),)); fdb.execute("CREATE VIEW metadata AS SELECT imdb FROM titles"); fdb.commit(); down["web"] = True
    procs.append(subprocess.Popen([cachebin, "--data", root / "f.db", "--cert", root / "c.pem", "--key", root / "k.pem", "--port", str(fp), "--idle", "0", "--upstream", f"https://127.0.0.1:{up}/", "--upstream-ca", root / "c.pem", "--web-pause", "0", *[x for k in ("tvmaze", "wikipedia", "wikidata", "commons") for x in ("--" + k, f"https://localhost:{wport}")]], stdout=subprocess.DEVNULL, env={**bare, "OMDB_API_KEY": KEY, "DS_API_KEY": ""})); wait(fp)
    r = subprocess.run([regtest, f"https://127.0.0.1:{fp}", root / "c.pem", "metadata", json.dumps(dict(type="series", title="Firefly"))], capture_output=True, text=True).stdout.splitlines(); d = json.loads(r[1]); ok(d["partial"] and d["data"]["steps"] == {"OMDb": "added", "TVmaze": "waiting", "poster": "waiting"}, f"what is still to come goes with the answer {d}")
    marks = lambda i: fdb.execute("SELECT added, waiting FROM metadata WHERE imdb = ? AND season = 0", (i,)).fetchone(); ok(marks("tt0303461") == ("OMDb", "TVmaze|poster"), f"and is noted {marks('tt0303461')}"); n = len(asked); down["web"] = False
    until(lambda: marks("tt0303461") == ("OMDb|TVmaze|poster", "")); until(lambda: marks("tt9253284") == ("OMDb|TVmaze|poster", "")); ok(len(asked) == n and json.loads(fdb.execute("SELECT data FROM titles WHERE imdb = 'tt9253284'").fetchone()[0])["summary"], "finished by itself")
    until(lambda: len(fdb.execute("SELECT 1 FROM posters").fetchall()) >= 2); ps = fdb.execute("SELECT p.imdb, p.title, m.poster = p.ref, p.type, p.picture FROM posters p JOIN metadata m ON m.poster = p.ref ORDER BY p.imdb").fetchall(); ok([x[0] for x in ps] == ["tt0303461", "tt9253284"] and all(x[2] and x[1] in ("Firefly", "Andor") and base64.b64decode(x[4]) == PNG for x in ps), f"posters are collected before anyone asks {[x[:4] for x in ps]}")
    down["web"] = True; r = subprocess.run([regtest, f"https://127.0.0.1:{fp}", root / "c.pem", "metadata", json.dumps(dict(type="image", image=d["data"].get("image") or fdb.execute("SELECT ref FROM posters").fetchone()[0]))], capture_output=True, text=True).stdout.splitlines(); ok(base64.b64decode(json.loads(r[1])["data"]["picture"]) == PNG, "and can be fetched again from here when their source is down"); down["web"] = False
    FILMS["tt0017136"] = {**FILMS["the matrix"], "Title": "Metropolis", "Year": "1926", "imdbRating": "8.2", "imdbID": "tt0017136"}; r = subprocess.run([regtest, f"https://127.0.0.1:{fp}", root / "c.pem", "metadata", json.dumps(dict(type="film", title="Metropolis", year=1927))], capture_output=True, text=True).stdout.splitlines(); d = json.loads(r[1])["data"]; del FILMS["tt0017136"]
    ok(d["rating"] == 8.2 and d["sources"][0] == "OMDb" and d["image"] and d["steps"]["OMDb"] == "added", f"a film OMDb has under another year is found by its number {d}"); fdb.close()
    # one say about a file for each network, and a cache that keeps to its size
    lp = free(); rows = [("web|image|" + f"{i:032x}", (i + 1) * 86400 + 5, json.dumps({"picture": "iVBORw0KGgo=" if i % 2 else "/9j/4A=="})) for i in range(4005)] + [("film|gone|0", 5, ""), ("film|kept|0", 5, "{}"), ("ai|kept", 5, "{}"), ("id|tt0000001", 5, json.dumps({"kind": "movie", "title": "Old Film", "year": 1950, "imdb": "tt0000001"})), ("offer|" + f"{7:032x}", 5, "https://static.tvmaze.com/7.png"), ("film|broken|0", 5, "{")]
    if not os.environ.get("PGHOST"):
        d = __import__("sqlite3").connect(root / "p.db"); d.execute("CREATE TABLE entry(key TEXT PRIMARY KEY, fetched BIGINT NOT NULL, data TEXT NOT NULL)"); d.executemany("INSERT INTO entry VALUES(?, ?, ?)", rows)
        d.execute("CREATE TABLE shared(hash TEXT NOT NULL, vote TEXT NOT NULL, kind TEXT NOT NULL, imdb TEXT NOT NULL, season BIGINT NOT NULL, episode BIGINT NOT NULL, last BIGINT NOT NULL, extra TEXT NOT NULL, PRIMARY KEY(hash, vote))")
        d.execute("INSERT INTO shared VALUES('f', 'v', 'films', 'tt0000001', 0, 0, 0, ?)", (json.dumps({"image": f"{0:032x}"}),)); d.executemany("INSERT INTO shared VALUES(?, ?, 'films', 'tt0000001', 0, 0, 0, '')", [("e" * 64, str(i)) for i in range(100)]); d.executemany("INSERT INTO shared VALUES(?, 'v', 'films', 'tt0000077', 0, 0, 0, '')", [(f"{i:03x}" + "7" * 61,) for i in range(600)]); d.commit()
    procs.append(subprocess.Popen([cachebin, "--data", root / "p.db", "--cert", root / "c.pem", "--key", root / "k.pem", "--port", str(lp)], stdout=subprocess.DEVNULL, env={**os.environ, "OMDB_API_KEY": "", "DS_API_KEY": ""})); wait(lp)
    def V(what, **b): r = subprocess.run([regtest, f"https://127.0.0.1:{lp}", root / "c.pem", what, json.dumps(b)], capture_output=True, text=True); s, d = r.stdout.splitlines(); return int(s), json.loads(d)
    said = lambda h: [(x["imdb"], x["servers"]) for x in V("shared", prefix=h[:5])[1]["files"]]; vote = lambda h, v, imdb="tt0303461": V("share", hash=h, vote=v * 64, kind="films", imdb=imdb, season=0, episode=0, last=0)[0]; h = "dd" * 32
    ok(vote(h, "a") == vote(h, "b", "tt0000009") == vote(h, "c", "tt0000009") == 200 and said(h) == [("tt0303461", 1)], f"one network cannot outvote others {said(h)}"); vote(h, "a", "tt0133093"); ok(said(h) == [("tt0133093", 1)], "but can change its mind")
    vote(h, "a", ""); vote(h, "b"); ok(said(h) == [("tt0303461", 1)], "or take it back")
    if not os.environ.get("PGHOST"):
        r = row("tt0000001", file="p.db"); ok(r["title"] == "Old Film" and r["year"] == 1950 and r["files"] == ["e" * 64, "f"], f"an older database fills the table from what it holds {r}")
        until(lambda: d.execute("SELECT count(*) FROM posters").fetchone()[0] == 4001); left = {k for k, in d.execute("SELECT key FROM entry")} | {"web|image|" + k for k, in d.execute("SELECT ref FROM posters")}
        ok(d.execute("SELECT count(*) FROM entry WHERE key LIKE 'web|image|%'").fetchone()[0] == 0 and d.execute("SELECT address, type, picture, updated FROM posters WHERE ref = ?", (f"{7:032x}",)).fetchone() == ("https://static.tvmaze.com/7.png", "image/png", "iVBORw0KGgo=", 8 * 86400) and d.execute("SELECT type FROM posters WHERE ref = ?", (f"{8:032x}",)).fetchone()[0] == "image/jpeg", "pictures from before move to their own table")
        ok(rows[0][0] in left and rows[1][0] not in left and rows[4][0] not in left and rows[5][0] in left and sorted(k.split("~")[0] for k in left if "~" in k) == ["ai|", "film|", "film|", "id|"] and not any("kept" in k for k in left), "the oldest pictures go, except chosen ones")
        ok(V("shared", prefix="")[1] == {"length": 1, "files": []} and len(V("shared", prefix="1")[1]["files"]) == 256, "a longer list needs more of the hash")
        vote("e" * 64, "a"); ok(said("e" * 64) == [("tt0000001", 100)], "a file has only so many votes"); d.close()
    # behind a proxy: plain HTTP on this machine only, taking the visitor's address from the proxy
    pp = free(); procs.append(subprocess.Popen([cachebin, "--data", root / "p.db", "--port", str(pp), "--relays", "203.0.113.9"], stdout=subprocess.DEVNULL, env={k: v for k, v in os.environ.items() if k != "OMDB_API_KEY"})); wait(pp)
    def plain(ip): c = http.client.HTTPConnection("127.0.0.1", pp, timeout=5); c.request("GET", "/v1/key", headers={"X-Real-IP": ip}); return c.getresponse().status
    six = [plain(f"2001:db8:0:1{i % 256:02x}::{i}") for i in range(125)]; ok(six[0] == 200 and six[-1] == 429 and plain("2001:db8:0:200::1") == 200, "one home's IPv6 addresses count as one visitor")
    codes = [plain("203.0.113.1") for _ in range(125)]; ok(codes[0] == 200 and codes[-1] == 429 and plain("203.0.113.2") == 200, "limits apply to each visitor, not the proxy")
    ok(plain("203.0.113.9") == 404, "a relay may only pass on messages")
    # guessing a private code means asking about many IDs, by finding them or by trying to claim them
    gs, gp = free(), free(); procs.append(subprocess.Popen([cachebin, "--data", root / "g.db", "--cert", root / "c.pem", "--key", root / "k.pem", "--port", str(gs), "--guesses-per-hour", "3"], stdout=subprocess.DEVNULL, env={**os.environ, "OMDB_API_KEY": "", "DS_API_KEY": ""})); wait(gs)
    r = subprocess.run([regtest, f"https://127.0.0.1:{gs}", root / "c.pem", "guesses"], capture_output=True, text=True); ok(r.returncode == 0, r.stderr); known = r.stdout.strip()
    procs.append(subprocess.Popen([cachebin, "--data", root / "g.db", "--port", str(gp)], stdout=subprocess.DEVNULL, env={**os.environ, "OMDB_API_KEY": "", "DS_API_KEY": ""})); wait(gp)
    def find(ip, id): c = http.client.HTTPConnection("127.0.0.1", gp, timeout=5); c.request("POST", "/v2/locate", json.dumps({"v": 2, "lookup_id": id}), {"X-Real-IP": ip}); return c.getresponse().status
    fresh = lambda: base64.b64encode(os.urandom(32)).decode(); ok([find("203.0.113.5", known) for _ in range(40)] == [200] * 40, "people who share an address can all find their servers"); ok([find("203.0.113.5", fresh()) for _ in range(31)] == [200] * 30 + [429], "thirty guesses an hour")
    ok(find("203.0.113.5", known) == 429 and find("203.0.113.6", known) == 200, "after which even the right one is not answered, but only there"); ok([find(f"2001:db8:1:{i}::1", fresh()) for i in range(31)][-1] == 429, "a home's IPv6 addresses are one")
    # nginx has to pass on every address the service answers
    here = pathlib.Path(__file__).resolve().parent.parent; paths = set(re.findall(r'"(/v\d/\w+)"', (here / "central/src/main.cpp").read_text())); passed = re.findall(r"location ~ (\S+) \{\s+proxy_pass", (here / "deploy/zest-registration.nginx").read_text())
    ok({"/v1/key", "/v1/message", "/v2/locate"} <= paths and passed and all(any(re.search(p, x) for p in passed) for x in paths), f"nginx passes on {passed}, the service answers {paths}")
    stored = b"".join(f.read_bytes() for f in root.glob("cache.db*")) + (root / "cache.log").read_bytes(); ok(b"127.0.0.1" not in stored and KEY.encode() not in stored, "the cache keeps no addresses or keys")
    ok(all(p.poll() is None for p in procs), "still running"); print(f"{checks} checks passed")
finally:
    for p in procs: p.terminate(); p.wait()
    if sys.exc_info()[0]: print((root / "cache.log").read_text()[-3000:], (root / "z.log").read_text()[-3000:] if (root / "z.log").exists() else "")
