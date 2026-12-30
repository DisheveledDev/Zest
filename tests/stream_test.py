#!/usr/bin/env python3
"""Cuts small films into the pieces TVs are given, and checks with FFmpeg that nothing is lost or moved. Usage: stream_test.py ZEST_STREAM_TOOL"""
import concurrent.futures, json, os, pathlib, random, re, shutil, struct, subprocess, sys, tempfile
tool = os.path.abspath(sys.argv[1]); checks = 0
if not shutil.which("ffmpeg") or not shutil.which("ffprobe"): print("skipped: needs ffmpeg"); sys.exit(77)
encoders = subprocess.run(["ffmpeg", "-hide_banner", "-encoders"], capture_output=True, text=True).stdout
has = lambda e: f" {e} " in encoders
def ok(x, what):
    global checks; checks += 1
    if not x: raise SystemExit(f"FAIL: {what}")
def run(*a, **k): return subprocess.run([str(x) for x in a], capture_output=True, **k)
def ff(*a):
    r = run("ffmpeg", "-v", "error", "-y", *a, env={**os.environ, "SVT_LOG": "1"}); ok(r.returncode == 0, f"ffmpeg {a[-1]}: {r.stderr[-400:]}")
def packets(f, which, known=()):
    r = run("ffprobe", "-v", "error", "-select_streams", which, "-show_packets", "-show_data_hash", "md5", "-show_entries", "packet=pts_time,dts_time,duration_time,flags,data_hash", "-of", "json", f)
    ok(r.returncode == 0 and moans(r.stderr) <= set(known), f"{f} can be read: {r.stderr[-300:]}"); return json.loads(r.stdout)["packets"]
def moans(err): return {re.sub(r"0x[0-9a-f]+", "", l) for l in (err if isinstance(err, str) else err.decode()).splitlines() if l.strip() and "Last message repeated" not in l}
def boxes(b, path):  # every box with this path, such as moof/traf/trun
    at = 0
    while at + 8 <= len(b):
        n, name = struct.unpack(">I4s", b[at:at + 8]); ok(8 <= n <= len(b) - at, f"box {name} fits")
        if name.decode("latin1") == path[0]: yield from boxes(b[at + 8:at + n], path[1:]) if len(path) > 1 else [b[at + 8:at + n]]
        at += n
def lengths(b):  # in seconds, as the file gives them. FFmpeg 6 leaves them out of its answers for files in fragments.
    h = next(boxes(b, ["moov", "trak", "mdia", "mdhd"])); scale = struct.unpack(">I", h[20:24] if h[0] else h[12:16])[0]; out = []
    for x in boxes(b, ["moof", "traf", "trun"]):
        flags, n = struct.unpack(">II", x[:8]); ok(flags & 0x100, "every sample has its length"); width = 4 * bin(flags & 0xf00).count("1"); at = 8 + 4 * bool(flags & 1) + 4 * bool(flags & 4)
        out += [struct.unpack(">I", x[at + i * width:at + i * width + 4])[0] / scale for i in range(n)]
    return out
def frames(f, which="0:v:0", known=()):  # what each picture looks like and when it is shown. known: what FFmpeg may complain about
    r = run("ffmpeg", "-v", "error", "-xerror", "-i", f, "-map", which, "-fps_mode", "passthrough", "-f", "framemd5", "-", text=True)
    ok(r.returncode == 0 and moans(r.stderr) <= set(known), f"{f} decodes: {r.stderr[-300:]}")
    base = next(l for l in r.stdout.splitlines() if l.startswith("#tb"))[7:].split("/")
    rows = [l.split(",") for l in r.stdout.splitlines() if l and l[0] != "#"]
    return [(int(x[2]) * int(base[0]) / int(base[1]), x[5].strip()) for x in rows]
def cut(f, out):
    out.mkdir(); r = run(tool, f, out, timeout=20, text=True); ok(r.returncode == 0, f"{f.name} can be cut up: {r.returncode} {r.stderr[-300:]}"); return json.loads(r.stdout)
def join(out, t, pieces, name):
    f = out / name; f.write_bytes(b"".join((out / f"{t['id']}_{n}").read_bytes() for n in [-1, *pieces])); return f

def check(f, codecs, languages, late=0.0):
    out = f.with_suffix(f.suffix + ".d"); tracks = cut(f, out); name = f.name
    ok([t["codec"].split(".")[0] for t in tracks] == codecs, f"{name} codecs {[t['codec'] for t in tracks]}")
    ok([t["language"] for t in tracks[1:]] == languages, f"{name} languages {[t['language'] for t in tracks]}")
    v = tracks[0]; whole = join(out, v, range(len(v["pieces"])), "v.mp4"); known = moans(run("ffmpeg", "-v", "error", "-i", f, "-f", "null", "-").stderr); mine, theirs = frames(whole), frames(f, known=known)  # FFmpeg 8 complains about Opus it made itself
    ok([m for _, m in mine] == [m for _, m in theirs], f"{name} has every picture, unchanged ({len(mine)} of {len(theirs)})")
    ok(abs(mine[0][0]) < .002 and all(abs(a - b) < .0016 for (a, _), (b, _) in list(zip(mine, theirs))[1:]), f"{name} shows them at the right times {mine[:3]} {theirs[:3]}")
    p = packets(whole, "v:0"); d = [float(x["dts_time"]) for x in p]
    ok(all(a < b for a, b in zip(d, d[1:])) and all(float(x["dts_time"]) <= float(x["pts_time"]) + 1e-6 for x in p), f"{name} decodes in order")
    ok(abs(sum(s for s, _ in v["pieces"]) - (mine[-1][0] + 1 / 24)) < .06, f"{name} is as long as it says")
    at = 0.0
    for n, (seconds, _) in enumerate(v["pieces"]):
        one = join(out, v, [n], "one.mp4"); q = packets(one, "v:0")
        ok("K" in q[0]["flags"] and abs(float(q[0]["pts_time"]) - at) < .002, f"{name} piece {n} begins with a whole picture at {at}, not {q[0]}"); at += seconds
    if not name.startswith(("open", "hevc")): ok(len(frames(one)) == len(q), f"{name} last piece plays by itself")  # in those, a few pictures lean on the piece before
    ok(len(v["pieces"]) >= 2 and all(3.5 < s < 6.5 for s, _ in v["pieces"][:-1]), f"{name} pieces {v['pieces']}")
    for k, t in enumerate(tracks[1:]):
        whole = join(out, t, range(len(t["pieces"])), f"a{k}.mp4"); mine, theirs = packets(whole, "a:0"), packets(f, f"a:{k}", known)
        times = {}
        for x in theirs: times.setdefault(x["data_hash"], []).append(float(x["pts_time"]))
        long = lengths(whole.read_bytes()); ok(len(long) == len(mine) and min(long) > 0, f"{name} sound {k} lengths")
        real = [x for x in mine if x["data_hash"] in times]; ends = [float(x["pts_time"]) + n for x, n in zip(mine, long)]
        ok(len(real) >= len([x for x in theirs if float(x["pts_time"]) >= 0]) and len(mine) - len(real) <= (late * 50 + 2 if late else 0), f"{name} sound {k} is whole: {len(real)} {len(mine)} of {len(theirs)}")
        ok(all(min(abs(float(x["pts_time"]) - a) for a in times[x["data_hash"]]) < .003 for x in real[1:]), f"{name} sound {k} stays with the picture")
        ok(float(mine[0]["pts_time"]) < .001 and all(abs(e - float(x["pts_time"])) < .0015 for e, x in zip(ends[1:], mine[2:])) and 0 < float(mine[1]["pts_time"]) <= ends[0] + .0015, f"{name} sound {k} has no gaps")
        ok(abs(sum(s for s, _ in t["pieces"]) - ends[-1]) < .03, f"{name} sound {k} is as long as it says"); ok(all(s < 6.5 for s, _ in t["pieces"]), f"{name} sound {k} pieces")
        r = run("ffmpeg", "-v", "error", "-xerror", "-i", whole, "-f", "null", "-"); ok(r.returncode == 0 and moans(r.stderr) <= known, f"{name} sound {k} decodes: {r.stderr[-300:]}")
    return tracks

def damage(files, root):  # cut short or altered: any answer will do, but quickly and without falling over
    r = random.Random(7); jobs = []
    for f in files:
        b = f.read_bytes(); m = b.find(b"moov"); hot = range(m, len(b)) if m > len(b) // 2 else range(0, min(len(b), 6000 if m < 0 else m + 9000))
        for i in range(24):
            x = bytearray(b)
            if i % 6 == 0: x = x[:r.randrange(len(x))]
            else:
                for _ in range(r.choice([1, 3, 20])): x[r.choice(hot)] = r.choice([0, 1, 0x7f, 0x80, 0xff, r.randrange(256)])
            p = root / f"bad{len(jobs)}{f.suffix}"; p.write_bytes(x); jobs.append(p)
    def one(p):
        try: return p, run(tool, p, timeout=15).returncode
        except subprocess.TimeoutExpired: return p, "too slow"
    with concurrent.futures.ThreadPoolExecutor(4) as e: done = list(e.map(one, jobs))
    ok(all(c in (0, 3) for _, c in done), f"damaged files: {[(p.name, c) for p, c in done if c not in (0, 3)]}"); ok(any(c == 0 for _, c in done) and any(c == 3 for _, c in done), "some damaged files still play")

with tempfile.TemporaryDirectory(dir=os.environ.get("ZEST_KEEP")) as d:
    d = pathlib.Path(d); V = ["-f", "lavfi", "-i", "testsrc2=s=320x180:r=24:d=11"]; A = ["-f", "lavfi", "-i", "sine=f=440:r=48000:d=11", "-f", "lavfi", "-i", "sine=f=880:r=44100:d=11"]
    x264 = ["-c:v", "libx264", "-preset", "veryfast", "-pix_fmt", "yuv420p", "-g", "48", "-bf", "3"]; lang = ["-metadata:s:a:0", "language=eng", "-metadata:s:a:1", "language=fra"]; both = ["-map", "0", "-map", "1", "-map", "2"]
    ff(*V, *A, *both, *x264, "-c:a", "aac", "-ac", "2", *lang, d / "h264.mp4")
    made = {"h264.mp4": (["avc1", "mp4a", "mp4a"], ["en", "fr"])}
    def more(name, codecs, languages, *a, late=0.0): made[name] = (codecs, languages, late); return lambda: ff(*a, d / name)
    src = ["-i", d / "h264.mp4"]; jobs = [
        more("h264.mkv", ["avc1", "mp4a", "mp4a"], ["en", "fr"], *src, "-map", "0", "-c", "copy"),
        more("open.mov", ["avc1", "ac-3"], ["en"], *src, "-map", "0:v", "-map", "0:a:0", *x264, "-x264-params", "open-gop=1", "-c:a", "ac3", "-movflags", "+faststart", "-video_track_timescale", "24"),
        more("late.mp4", ["avc1", "mp4a"], ["en"], *src, "-itsoffset", "1.5", *src, "-map", "0:v", "-map", "1:a:0", "-c", "copy", late=1.5),
        more("late.mkv", ["avc1", "mp4a"], ["en"], *src, "-itsoffset", "1.5", *src, "-map", "0:v", "-map", "1:a:0", "-c", "copy", late=1.5),
        more("live.mkv", ["avc1", "ec-3"], ["en"], *src, "-map", "0:v", "-map", "0:a:0", "-c:v", "copy", "-c:a", "eac3", "-f", "matroska", "-live", "1")]
    if has("libx265"):
        x265 = [*src, "-map", "0:v", "-map", "0:a:0", "-c:v", "libx265", "-preset", "ultrafast", "-pix_fmt", "yuv420p10le", "-x265-params", "log-level=none:keyint=48:bframes=3:open-gop=1", "-tag:v", "hvc1"]
        jobs += [more("hevc.mkv", ["hvc1", "ac-3"], ["en"], *x265, "-c:a", "ac3"), more("hevc.mp4", ["hvc1", "ec-3"], ["en"], *x265, "-c:a", "eac3")]
    if has("libvpx-vp9") and has("libopus"): jobs.append(more("vp9.webm", ["vp09", "opus"], ["en"], *src, "-map", "0:v", "-map", "0:a:0", "-c:v", "libvpx-vp9", "-deadline", "realtime", "-cpu-used", "8", "-g", "48", "-c:a", "libopus"))
    if has("libsvtav1"): jobs.append(more("av1.mp4", ["av01", "flac"], ["en"], *src, "-map", "0:v", "-map", "0:a:0", "-c:v", "libsvtav1", "-preset", "12", "-g", "48", "-c:a", "flac", "-strict", "-2"))
    with concurrent.futures.ThreadPoolExecutor(4) as e: [j.result() for j in [e.submit(f) for f in jobs]]
    with concurrent.futures.ThreadPoolExecutor(4) as e: results = dict(zip(made, e.map(lambda n: check(d / n, *made[n]), made)))
    # A clip taken from the middle without encoding it again starts part of the way between whole pictures.
    ff("-ss", "2.7", *src, "-map", "0", "-c", "copy", "-avoid_negative_ts", "disabled", d / "clip.mp4"); t = cut(d / "clip.mp4", d / "clip"); whole = join(d / "clip", t[0], range(len(t[0]["pieces"])), "v.mp4")
    ok(len(frames(whole)) == 11 * 24 - 48 and abs(sum(s for s, _ in t[0]["pieces"]) - sum(s for s, _ in t[1]["pieces"])) < .1, "a clip begins at the whole picture before")
    ff("-f", "lavfi", "-i", "sine=d=2", d / "sound.mp4"); ff(*V[:3], "testsrc2=s=64x64:d=1", "-c:v", "mpeg4", d / "old.mp4"); (d / "junk.mkv").write_bytes(b"\x1a\x45\xdf\xa3" + os.urandom(4000)); (d / "empty.mp4").write_bytes(b""); (d / "link.mp4").symlink_to(d / "h264.mp4")
    for n in ("sound.mp4", "old.mp4", "junk.mkv", "empty.mp4", "link.mp4", "missing.mp4"): ok(run(tool, d / n, timeout=10).returncode == 3, f"{n} is refused")
    damage([d / "h264.mp4", d / "open.mov", d / "h264.mkv", d / "live.mkv"], d)
print(f"{checks} checks passed")
