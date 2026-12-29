#!/usr/bin/env python3
"""Stands in for TVmaze and Wikipedia in scripts/e2e-ios.sh, so the app test never touches the real ones. Usage: standin-tv.py PORT CERT KEY POSTER-FOLDER"""
import http.server, json, pathlib, re, ssl, sys, urllib.parse
port, cert, key, posters = int(sys.argv[1]), sys.argv[2], sys.argv[3], pathlib.Path(sys.argv[4]); me = f"https://localhost:{port}"
SHOW = {"id": 1, "name": "Harbour Lights", "premiered": "2011-03-01", "summary": "<p>A keeper returns to the coast.</p>", "genres": ["Drama"], "externals": {"imdb": "tt9999901"}, "image": {"original": me + "/0.jpg"}}
class H(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a): pass
    def do_GET(self):
        p = self.path.split("?")[0]; f = posters / p[1:]; s, b = 200, b"{}"
        if p == "/search/shows": b = json.dumps([{"show": SHOW}] if "arbour" in self.path else []).encode()
        elif p == "/shows/1/images": b = json.dumps([{"type": "poster", "resolutions": {"original": {"url": f"{me}/{n}.jpg"}}} for n in range(len(list(posters.iterdir())))]).encode()
        elif p == "/shows/1/episodes": b = json.dumps([{"season": 1, "number": 3, "name": "The Lighthouse", "summary": "", "rating": {}}]).encode()
        elif p == "/w/api.php":  # knows every film whose year is given
            m = re.fullmatch(r"(.+) (\d{4}) film", urllib.parse.parse_qs(self.path.split("?")[1]).get("gsrsearch", [""])[0])
            if m: b = json.dumps({"query": {"pages": [{"index": 1, "title": m[1], "description": f"{m[2]} film", "extract": f"{m[1]} is a film."}]}}).encode()
        elif f.is_file(): b = f.read_bytes()
        else: s = 404
        self.send_response(s); self.send_header("Content-Length", str(len(b))); self.end_headers(); self.wfile.write(b)
s = http.server.ThreadingHTTPServer(("127.0.0.1", port), H); c = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); c.load_cert_chain(cert, key); s.socket = c.wrap_socket(s.socket, server_side=True); s.serve_forever()
