#!/usr/bin/env python3
"""Converts small films with a real FFmpeg, then gives the converter every reason to leave one alone. Usage: convert_test.py ZESTD"""
import concurrent.futures, hashlib, json, os, pathlib, shutil, signal, socket, sqlite3, subprocess, sys, tempfile, time
zestd = os.path.abspath(sys.argv[1]); checks = 0
if not shutil.which("ffmpeg") or not shutil.which("ffprobe"): print("skipped: needs ffmpeg"); sys.exit(77)
def ok(x, what):
    global checks; checks += 1
    if not x: raise SystemExit(f"FAIL: {what}")
def ff(*a): subprocess.run(["ffmpeg", "-v", "error", "-y", *map(str, a)], check=True, env={**os.environ, "SVT_LOG": "1"})
def probe(f): return json.loads(subprocess.run(["ffprobe", "-v", "error", "-show_format", "-show_streams", "-show_chapters", "-of", "json", str(f)], capture_output=True, text=True, check=True).stdout)
def codecs(f): return [s["codec_name"] if "codec_name" in s else s["codec_type"] for s in probe(f)["streams"]]
def digest(f): return hashlib.sha256(pathlib.Path(f).read_bytes()).hexdigest()
def packets(f, m): return subprocess.run(["ffmpeg", "-v", "error", "-i", str(f), "-map", m, "-c", "copy", "-f", "md5", "-"], capture_output=True, text=True).stdout
encoders = subprocess.run(["ffmpeg", "-hide_banner", "-encoders"], capture_output=True, text=True).stdout
av1 = next((e for e in ("libsvtav1", "libaom-av1") if f" {e} " in encoders), None)
V = ["-f", "lavfi", "-i", "testsrc2=s=320x180:r=24:d=3"]; A = ["-f", "lavfi", "-i", "sine=f=440:r=48000:d=3"]; X = ["-c:v", "libx264", "-preset", "ultrafast", "-pix_fmt", "yuv420p"]; AV1 = ["-c:v", av1, "-pix_fmt", "yuv420p10le"] + (["-preset", "12"] if av1 == "libsvtav1" else ["-cpu-used", "8"]); DTS = ["-c:a", "dca", "-strict", "-2", "-ac", "6"]

class Server:
    def __init__(self, root, *more, apart=False):
        self.apart = apart or "ZEST_APART" in os.environ  # as a service of its own, as it is when installed
        self.data, self.media = root / "data", root / "media"; self.media.mkdir(parents=True, exist_ok=True); self.more = more; self.root = root
    def start(self):
        if not (self.data / "server.json").exists(): subprocess.run([zestd, "--data-dir", self.data, "setup", "--media", self.media, "--type", "films"], input="me@example.com\n", text=True, check=True, capture_output=True)
        self.log = open(self.root / "log", "a"); how = ["--convert-pause", "150", *map(str, self.more)]
        with socket.socket() as k: k.bind(("127.0.0.1", 0)); port = k.getsockname()[1]
        self.p = subprocess.Popen([zestd, "--data-dir", self.data, "run", "--local-only", "--no-discovery", "--no-admin", "--port", str(port), *([] if self.apart else ["--convert", *how])], stdout=self.log, stderr=self.log)
        self.c = subprocess.Popen([zestd, "--data-dir", self.data, "convert", *how], stdout=self.log, stderr=self.log) if self.apart else None
    def stop(self, how=signal.SIGTERM):
        for p in filter(None, (self.c, self.p)): p.send_signal(how); p.wait()
        self.log.close()
    def db(self, sql, *v):
        d = sqlite3.connect(self.data / "library.db", timeout=20)
        try:
            with d: return d.execute(sql, v).fetchall()
        finally: d.close()
    def item(self, rel): return dict(zip(("id", "needs", "playable", "state", "why"), (self.db("SELECT item.id, needs, playable, coalesce(state, ''), coalesce(why, '') FROM item LEFT JOIN conversion c ON c.item = item.id AND c.stamp = item.stamp WHERE rel = ?", rel) or [("", "", 0, "", "")])[0]))
    def until(self, f, what, seconds=120):  # it only gets time nobody else wants, so a busy machine is slow
        end = time.time() + seconds
        while time.time() < end:
            ok(self.p.poll() is None and (not self.c or self.c.poll() is None), "still running")
            try:
                if f(): return
            except sqlite3.OperationalError: pass
            time.sleep(.1)
        raise SystemExit(f"FAIL: {what} took too long: {self.db('SELECT rel, needs, playable FROM item')} {self.db('SELECT * FROM conversion')} {(self.root / 'log').read_text()[-1500:]}")
    def settled(self, *rels): self.until(lambda: all(self.item(r)["id"] and self.db("SELECT cover FROM item WHERE rel = ?", r)[0][0] >= 0 for r in rels), "looking inside")
    def left(self): return [f for f in self.media.rglob(".zest*")]

def works(root):
    s = Server(root, apart=True); m = s.media; (root / "a.srt").write_text("1\n00:00:01,000 --> 00:00:02,000\nHello\n"); (root / "font.ttf").write_bytes(os.urandom(3000)); (root / "c.txt").write_text(";FFMETADATA1\ntitle=Kept\n[CHAPTER]\nTIMEBASE=1/1000\nSTART=0\nEND=2000\ntitle=One\n[CHAPTER]\nTIMEBASE=1/1000\nSTART=2000\nEND=4000\ntitle=Two\n")
    jobs = [lambda: ff(*V, *A, "-i", root / "a.srt", "-f", "ffmetadata", "-i", root / "c.txt", "-map", "0:v", "-map", "1:a", "-map", "1:a", "-map", "2", "-map", "2", "-attach", root / "font.ttf", "-metadata:s:t", "mimetype=font/ttf", "-map_metadata", "3", "-map_chapters", "3", *X, *DTS, "-c:a:1", "aac", "-c:s:0", "srt", "-c:s:1", "ass", "-metadata:s:a:0", "language=eng", "-metadata:s:a:1", "language=fre", m / "Sound (2001).mkv"),
            lambda: ff(*V, *A, *X, "-c:a", "aac", m / "Good (2003).mkv"), lambda: ff(*V, *A, "-c:v", "mpeg4", "-c:a", "libmp3lame", m / "Old (2004).avi"), lambda: ff(*V, *A, "-c:v", "libx264", "-preset", "ultrafast", "-pix_fmt", "yuv420p10le", "-c:a", "libmp3lame", m / "Deep (2005).mkv")]
    if av1: jobs.append(lambda: ff(*V, *A, *AV1, "-c:a", "libopus", m / "Picture (2002).mkv"))
    with concurrent.futures.ThreadPoolExecutor(3) as ex: list(ex.map(lambda f: f(), jobs))
    (m / "Zero (2006).mkv").write_bytes(bytes(300000)); os.chmod(m / "Sound (2001).mkv", 0o640); os.utime(m / "Sound (2001).mkv", (1e9, 1e9)); old = m / "Old (2004).avi"
    everything = {f.name: digest(f) for f in m.iterdir()}; picture = packets(m / "Sound (2001).mkv", "0:v:0"); french = packets(m / "Sound (2001).mkv", "0:a:1"); s.start()
    try:
        s.settled(*everything); needs = {r: s.item(r)["needs"] for r in everything}
        ok(needs == {"Sound (2001).mkv": "sound", "Good (2003).mkv": "", "Old (2004).avi": "all", "Deep (2005).mkv": "video sound", "Zero (2006).mkv": "unreadable", **({"Picture (2002).mkv": "video sound"} if av1 else {})}, f"what each needs {needs}")
        time.sleep(.6); ok({f.name: digest(f) for f in m.iterdir()} == everything and not s.db("SELECT 1 FROM conversion WHERE item <> ''"), "nothing is touched until it is switched on")
        ids = {r: s.item(r)["id"] for r in everything}
        for r in ("Sound (2001).mkv", "Old (2004).avi"): s.db("INSERT INTO progress VALUES(1, ?, 2, 4, 0, 1)", ids[r]); s.db("INSERT INTO match VALUES(?, 'tt0000009')", ids[r])
        s.db("UPDATE library SET convert = 1"); new = [r.replace(".avi", ".mkv") for r in everything if "Zero" not in r]
        s.until(lambda: all(s.item(r)["playable"] for r in new) and not s.item("Old (2004).avi")["id"], "converting"); time.sleep(.5)
        ok(sorted(f.name for f in m.iterdir()) == sorted(new + ["Zero (2006).mkv"]), f"only the new files are left {sorted(f.name for f in m.iterdir())}")
        a = probe(m / "Sound (2001).mkv"); ok(codecs(m / "Sound (2001).mkv")[:5] == ["h264", "eac3", "aac", "subrip", "ass"] and a["streams"][5]["codec_type"] == "attachment", f"every track is kept {codecs(m / 'Sound (2001).mkv')}")
        ok(packets(m / "Sound (2001).mkv", "0:v:0") == picture and packets(m / "Sound (2001).mkv", "0:a:1") == french, "what already played is not changed"); ok(a["format"]["tags"]["title"] == "Kept" and [c["tags"]["title"] for c in a["chapters"]] == ["One", "Two"] and a["streams"][1]["tags"]["language"] == "eng" and a["streams"][1]["channels"] == 6, "names, chapters, languages and channels")
        st = os.stat(m / "Sound (2001).mkv"); ok(st.st_mode & 0o777 == 0o640 and int(st.st_mtime) == 10**9, "permissions and date"); ok(digest(m / "Good (2003).mkv") == everything["Good (2003).mkv"] and digest(m / "Zero (2006).mkv") == everything["Zero (2006).mkv"], "the rest are left alone")
        for f in ["Deep (2005).mkv"] + (["Picture (2002).mkv"] if av1 else []): p = probe(m / f)["streams"]; ok(p[0]["codec_name"] == "hevc" and p[0]["pix_fmt"] == "yuv420p10le" and p[1]["codec_name"] == "aac", f"10-bit stays 10-bit {codecs(m / f)}")
        ok(s.item("Sound (2001).mkv")["id"] == ids["Sound (2001).mkv"] and s.item("Old (2004).mkv")["id"] != ids["Old (2004).avi"], "ids")
        for r in ("Sound (2001).mkv", "Old (2004).mkv"): ok(s.db("SELECT position FROM progress WHERE item = ?", s.item(r)["id"]) == [(2.0,)] and s.db("SELECT imdb FROM match WHERE item = ?", s.item(r)["id"]) == [("tt0000009",)], f"places and corrections follow {r}")
        ok(not s.left(), "nothing left behind"); ok(not any(w in (root / "log").read_text() for w in ("2001", "Picture", "Old")), "no names in the log")
    finally: s.stop()

def refuses(root):
    s = Server(root); m = s.media; shut = m / "Shut"; shut.mkdir(); (root / "elsewhere").mkdir(); away = root / "elsewhere" / "Away (2006).mkv"; (m / "Link").symlink_to(root / "elsewhere")
    jobs = [lambda: ff(*V, *A, *X, *DTS, m / "Hurt (2001).mkv"), lambda: ff(*V, *A, "-c:v", "mpeg4", "-c:a", "libmp3lame", m / "Taken (2002).avi"), lambda: ff(*V, *A, *X, "-c:a", "aac", m / "Taken (2002).mkv"), lambda: ff(*V, *A, *X, *DTS, shut / "Shut (2003).mkv")]
    if av1: jobs.append(lambda: ff(*V, *A, *AV1, "-vf", "format=yuv420p10le,setparams=color_primaries=bt2020:color_trc=smpte2084:colorspace=bt2020nc", "-c:a", "libopus", m / "Bright (2004).mkv")); jobs.append(lambda: ff(*V, *A, *AV1, "-colorspace", "bt2020nc", "-c:a", "libopus", m / "Perhaps (2005).mkv"))
    with concurrent.futures.ThreadPoolExecutor(3) as ex: list(ex.map(lambda f: f(), jobs))
    shutil.copy(shut / "Shut (2003).mkv", away); theirs = digest(away)
    d = bytearray((m / "Hurt (2001).mkv").read_bytes()); n = len(d); d[n // 2:n // 2 + 20000] = os.urandom(20000); (m / "Hurt (2001).mkv").write_bytes(d); os.chmod(shut, 0o555)
    want = {"Hurt (2001).mkv": ("damaged", "check"), "Taken (2002).avi": ("name_taken",), "Shut/Shut (2003).mkv": ("permission",), **({"Bright (2004).mkv": ("hdr",), "Perhaps (2005).mkv": ("hdr",)} if av1 else {})}; before = {str(f.relative_to(m)): digest(f) for f in m.rglob("*") if f.is_file()}; s.start()
    try:
        s.settled(*before); s.db("UPDATE library SET convert = 1"); s.until(lambda: all(s.item(r)["state"] == "failed" for r in want), "giving up")
        for r, why in want.items(): ok(s.item(r)["why"] in why, f"{r}: {s.item(r)}")
        time.sleep(.5); ok({str(f.relative_to(m)): digest(f) for f in m.rglob("*") if f.is_file()} == before, "every original is as it was")
        # a row that points out of the library through a link, as if one had been put there since the last scan
        s.db("UPDATE item SET rel = 'Link/Away (2006).mkv' WHERE rel = 'Hurt (2001).mkv'"); s.db("DELETE FROM conversion WHERE item <> ''"); s.until(lambda: s.item("Link/Away (2006).mkv")["state"] == "failed" or not s.item("Link/Away (2006).mkv")["id"], "a link"); ok(digest(away) == theirs and len(list(away.parent.iterdir())) == 1, "nothing outside the library is touched")
    finally: s.stop(); os.chmod(shut, 0o755)

def cheats(root, name, script, why):
    """An FFmpeg that says all is well when it is not."""
    fake = root / "bin"; fake.mkdir(parents=True); (fake / "ffmpeg").write_text("#!/usr/bin/env python3\nimport os, sys, time\na = sys.argv[1:]; real = %r; media = %r\nmaking = 'matroska' in a\n%s\nos.execv(real, [real] + a)\n" % (shutil.which("ffmpeg"), str(root / "media"), script)); os.chmod(fake / "ffmpeg", 0o755)
    s = Server(root, "--ffmpeg", fake / "ffmpeg"); f = s.media / "Film (2001).mkv"; ff(*V, *A, *X, *DTS, "-attach", __file__, "-metadata:s:t", "mimetype=text/plain", f); ff("-t", "2", "-i", f, "-map", "0:v", "-map", "0:a", "-c", "copy", root / "other.mkv"); was = digest(f); s.start()
    try:
        s.settled(f.name); s.db("UPDATE library SET convert = 1")
        if why: s.until(lambda: s.item(f.name)["state"] == "failed", name); ok(s.item(f.name)["why"] == why, f"{name}: {s.item(f.name)}"); ok(digest(f) == was, f"{name}: the original is as it was")
        else:  # someone put a shorter film there meanwhile, so what was being made is thrown away and theirs is converted instead
            s.until(lambda: s.item(f.name)["playable"], name); ok((root / "changed").exists() and abs(float(probe(f)["format"]["duration"]) - 2) < .2 and codecs(f)[1] == "eac3", f"{name}: someone else's film is kept")
        ok(not s.left(), f"{name}: nothing left behind")
    finally: s.stop()

def stops(root):
    fake = root / "bin"; fake.mkdir(parents=True); (fake / "ffmpeg").write_text("#!/bin/sh\ncase \"$*\" in *matroska*) echo x >&4; echo $$ >> %s; exec sleep 60;; esac\nexec %s \"$@\"\n" % (root / "pids", shutil.which("ffmpeg"))); os.chmod(fake / "ffmpeg", 0o755)
    s = Server(root, "--ffmpeg", fake / "ffmpeg"); f = s.media / "Film (2001).mkv"; ff(*V, *A, *X, *DTS, f); was = digest(f); s.start()
    try:
        s.settled(f.name); s.db("UPDATE library SET convert = 1"); s.until(lambda: s.left() and (root / "pids").exists(), "starting"); s.stop(signal.SIGKILL); ok(len(s.left()) == 1, "cut off half way")
        s.db("UPDATE library SET convert = 0"); s.start(); s.until(lambda: not s.left(), "clearing up after being cut off")
        s.db("UPDATE library SET convert = 1"); s.until(lambda: s.left(), "starting again"); s.db("UPDATE library SET convert = 0"); s.until(lambda: not s.left(), "stopping when switched off"); ok(digest(f) == was and s.item(f.name)["state"] == "", "untouched")
        ok(s.db("SELECT why FROM conversion WHERE item = ''") == [("",)], "it says it is there")
    finally:
        s.stop()
        for p in (root / "pids").read_text().split():
            try: os.kill(int(p), signal.SIGKILL)
            except OSError: pass

def pictures(root):
    s = Server(root, apart=True); d = s.media / "Show (2001)" / "Season 1"; d.mkdir(parents=True); red, blue = [["-f", "lavfi", "-i", f"color={c}:s=320x180:r=24:d=3"] for c in ("red", "blue")]
    one, two, bad = d / "S01E01 One.mkv", d / "S01E02 Two.mp4", d / "S01E03 Bad.mp4"
    ff(*red, *blue, *red, "-filter_complex", "[0]trim=0:1[a];[1]trim=0:2[b];[2]trim=0:1[c];[a][b][c]concat=n=3", *X, one)  # blue only in the middle
    ff("-f", "lavfi", "-i", "color=blue:s=360x576:r=24:d=4", "-vf", "setsar=16/9", *X, two); bad.write_bytes(os.urandom(50000)); film = s.media / "Film (2001).mp4"; ff(*V, *X, film)
    was = {f: (digest(f), os.stat(f).st_mtime_ns) for f in (one, two, bad, film)}; s.start()
    def row(f): return (s.db("SELECT length, data, frame.stamp FROM frame JOIN item ON item.id = frame.item WHERE rel LIKE ?", "%" + f.name) or [None])[0]
    def look(f, name):
        (root / name).write_bytes(row(f)[1]); v = probe(root / name)["streams"][0]
        return v["codec_name"], v["width"], v["height"], list(subprocess.run(["ffmpeg", "-v", "error", "-i", str(root / name), "-vf", "scale=1:1", "-f", "rawvideo", "-pix_fmt", "rgb24", "-"], capture_output=True).stdout)
    try:
        s.until(lambda: all(row(f) for f in (one, two, bad)), "taking pictures"); a, b = look(one, "a.jpg"), look(two, "b.jpg")
        ok(a[:3] == ("mjpeg", 640, 360) and a[3][2] > 200 and a[3][0] < 60, f"it is from half way through {a}"); ok(b[:3] == ("mjpeg", 640, 576), f"its shape is right {b}")
        ok(abs(row(one)[0] - 4) < .2 and abs(row(two)[0] - 4) < .2 and row(bad)[0] == 0 and row(bad)[1] == b"", "how long they are"); ok(not row(film), "episodes only")
        ok({f: (digest(f), os.stat(f).st_mtime_ns) for f in was} == was, "nothing is changed"); ok(not s.left(), "nothing left behind")
        first = row(one)[2]; s.stop(); ff(*red, *X, one); two.unlink(); s.start()  # another file under the same name, and one gone
        s.until(lambda: row(one) and row(one)[2] != first and look(one, "c.jpg")[3][0] > 200, "a new picture for a new file"); ok(s.db("SELECT count(*) FROM frame WHERE item NOT IN (SELECT id FROM item)") == [(0,)] and not row(two), "the picture goes with its video")
        ok(not any(w in (root / "log").read_text() for w in ("Show", "One")), "no names in the log")
    finally: s.stop()

with tempfile.TemporaryDirectory() as t:
    t = pathlib.Path(t).resolve(); short = "if making: i = a.index('-f', a.index('-progress')); a[i:i] = ['-t', '2']"
    todo = [lambda: works(t / "works"), lambda: pictures(t / "pictures"), lambda: refuses(t / "refuses"), lambda: stops(t / "stops"), lambda: cheats(t / "short", "cut short", short, "check"),
            lambda: cheats(t / "less", "a track missing", "if making: i = a.index('-map'); j = len(a) - 1 - a[::-1].index('-map'); del a[j:j + 2]; a = [x for x in a]", "check"), lambda: cheats(t / "quiet", "sound that stops early", "if making: i = a.index('-f', a.index('-progress')); a[i:i] = ['-af:0', 'atrim=end=2']", "check"), lambda: cheats(t / "gap", "one frame lost", "if making: i = a.index('-f', a.index('-progress')); a[i:i] = ['-bsf:0', 'noise=drop=not(n-50)']", "check"), lambda: cheats(t / "none", "nothing made", "if making: print('progress=end'); sys.exit(0)", "failed"),
            lambda: cheats(t / "bad", "failing", "if making: sys.exit(1)", "damaged"), lambda: cheats(t / "same", "still not playable", "if making: a = [{'eac3': 'dca', '640k': '1536k'}.get(x, x) for x in a]; i = a.index('-f', a.index('-progress')); a[i:i] = ['-strict', '-2']", "check"),
            lambda: cheats(t / "other", "changed meanwhile", "if making and not os.path.exists(media + '/../changed'): open(media + '/Film (2001).mkv', 'wb').write(open(media + '/../other.mkv', 'rb').read()); open(media + '/../changed', 'w').close()", "")]
    with concurrent.futures.ThreadPoolExecutor(3) as ex:
        for f in [ex.submit(x) for x in todo]:
            try: f.result()
            except SystemExit as e: print(e); sys.stdout.flush(); os._exit(1)
print(f"{checks} checks passed" + ("" if av1 else ", without AV1"))
