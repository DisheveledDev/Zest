#!/usr/bin/env python3
"""Makes a library of invented films and series, with drawn posters, for App Store screenshots. Usage: store-art.py FOLDER"""
import math, os, pathlib, random, sys
out = pathlib.Path(sys.argv[1]); art = out / "art"; art.mkdir(parents=True, exist_ok=True)
def hills(w, h, y, amp, colour, seed):
    r = random.Random(seed); a, b, c = r.random() * 6, r.random() * 6, r.random() * 2 + 1.5
    p = [(x, h * y + amp * h * (math.sin(x / w * c * 3 + a) + .5 * math.sin(x / w * c * 7 + b))) for x in range(0, w + 21, 20)]
    return f'<path d="M0 {h} ' + " ".join(f"L{x} {v:.0f}" for x, v in p) + f' L{w} {h} Z" fill="{colour}"/>'
def peaks(w, h, y, colour, seed, n=5):
    r = random.Random(seed); s = w / n; d = f"M{-s} {h} "
    for i in range(-1, n + 1): d += f"L{i*s:.0f} {h*(y+.12):.0f} L{(i+.5)*s:.0f} {h*(y-.06-.12*r.random()):.0f} "
    return f'<path d="{d} L{w+s} {h} Z" fill="{colour}"/>'
def waves(w, h, y, cs):
    return "".join(f'<path d="M0 {h} L0 {h*(y+i*.07):.0f} ' + " ".join(f"Q{x+w/16:.0f} {h*(y+i*.07)-14:.0f} {x+w/8:.0f} {h*(y+i*.07):.0f}" for x in [k * w / 8 for k in range(8)]) + f' L{w} {h} Z" fill="{c}"/>' for i, c in enumerate(cs))
def disc(x, y, r, c): return f'<circle cx="{x:.0f}" cy="{y:.0f}" r="{r:.0f}" fill="{c}"/>'
def stars(w, h, seed, n=70): r = random.Random(seed); return "".join(disc(r.random() * w, r.random() * h * .6, 1 + r.random() * 2.2, "#fff6dc") for _ in range(n))
def city(w, h, y, c, lit, seed):
    r = random.Random(seed); s = ""; x = 0
    while x < w:
        bw = r.randint(w // 14, w // 8); bh = h * (.15 + .3 * r.random()); s += f'<rect x="{x}" y="{h*y-bh:.0f}" width="{bw+1}" height="{h}" fill="{c}"/>'
        s += "".join(f'<rect x="{x+a}" y="{h*y-bh+b:.0f}" width="8" height="12" fill="{lit}"/>' for a in range(12, bw - 12, 20) for b in range(16, int(bh + h * .2), 28) if r.random() < .3); x += bw
    return s
def tree(x, y, s, c): return f'<path d="M{x} {y-s} L{x+s*.32:.0f} {y} L{x-s*.32:.0f} {y} Z M{x} {y-s*.65:.0f} L{x+s*.42:.0f} {y+s*.4:.0f} L{x-s*.42:.0f} {y+s*.4:.0f} Z" fill="{c}"/>'
def forest(w, h, y, c, seed, n=9): r = random.Random(seed); return "".join(tree(int((i + .5) * w / n), int(h * (y + .05 * r.random())), int(h * (.13 + .1 * r.random())), c) for i in range(n)) + f'<rect y="{h*(y+.06):.0f}" width="{w}" height="{h}" fill="{c}"/>'
def lighthouse(w, h, c, beam): x, y = w * .66, h * .3; return f'<path d="M{x} {y} L{-w*.2} {y-h*.12} L{-w*.2} {y+h*.14} Z" fill="{beam}" opacity=".45"/><path d="M{x-16} {y} L{x+16} {y} L{x+34} {h} L{x-34} {h} Z" fill="{c}"/><rect x="{x-22}" y="{y-26}" width="44" height="28" fill="{beam}"/><path d="M{x-28} {y-26} L{x+28} {y-26} L{x} {y-56} Z" fill="{c}"/>'
def boat(x, y, s, c, sail): return f'<path d="M{x-s} {y} L{x+s} {y} L{x+s*.65} {y+s*.36} L{x-s*.65} {y+s*.36} Z" fill="{c}"/><path d="M{x} {y-s*1.7} L{x+s*.8} {y-6} L{x} {y-6} Z M{x-6} {y-s*1.3} L{x-s*.55} {y-6} L{x-6} {y-6} Z" fill="{sail}"/>'
def lanterns(w, h, seed, n=9): r = random.Random(seed); return "".join((lambda x, y, s: f'<circle cx="{x:.0f}" cy="{y:.0f}" r="{s*1.9:.0f}" fill="#ffb04d" opacity=".16"/>' + f'<rect x="{x-s*.6:.0f}" y="{y-s*.8:.0f}" width="{s*1.2:.0f}" height="{s*1.6:.0f}" rx="{s*.35:.0f}" fill="#ffc46b"/>')(r.random() * w, h * (.34 + .3 * r.random()), w * (.025 + .04 * r.random())) for _ in range(n))
def road(w, h, y, c, line): return f'<path d="M{w*.47} {h*y} L{w*.53} {h*y} L{w*.95} {h} L{w*.05} {h} Z" fill="{c}"/><path d="M{w*.497} {h*y} L{w*.503} {h*y} L{w*.53} {h} L{w*.47} {h} Z" fill="{line}"/>'
S = {  # each scene: sky top, sky bottom, what is in it
    "harbour": ("#12355b", "#e08e45", lambda w, h: disc(w * .3, h * .5, w * .13, "#ffd27a") + waves(w, h, .58, ["#1c5470", "#17435d", "#102f45", "#0b2233"]) + boat(w * .62, h * .66, w * .1, "#0a1a28", "#f7e7c6")),
    "night": ("#0b1238", "#3d3a7a", lambda w, h: stars(w, h, 3) + disc(w * .68, h * .26, w * .11, "#f8ecc8") + peaks(w, h, .62, "#232656", 4) + forest(w, h, .74, "#0c0f2a", 5)),
    "city": ("#3a1c4a", "#f0785a", lambda w, h: disc(w * .5, h * .46, w * .24, "#ffb870") + city(w, h, .72, "#48264f", "#ffcf7d", 7) + city(w, h, .9, "#1f1230", "#ffb04d", 9)),
    "desert": ("#f2a65a", "#f7d9a0", lambda w, h: disc(w * .7, h * .42, w * .12, "#fff3d6") + hills(w, h, .6, .05, "#d9763f", 2) + hills(w, h, .72, .05, "#b3502f", 6) + hills(w, h, .86, .04, "#74301f", 8)),
    "light": ("#0e2a3f", "#4d8a94", lambda w, h: stars(w, h, 8, 40) + lighthouse(w, h, "#0a1a26", "#ffe3a0") + waves(w, h, .78, ["#155061", "#0f3b4a", "#0a2935"])),
    "snow": ("#9cc3d5", "#eef3f0", lambda w, h: peaks(w, h, .5, "#6d97ad", 1, 4) + peaks(w, h, .66, "#47728b", 6, 6) + forest(w, h, .82, "#1d3d4f", 3)),
    "lanterns": ("#2a1038", "#8c2f4b", lambda w, h: lanterns(w, h, 5, 13) + city(w, h, .92, "#1b0a26", "#ffb04d", 12)),
    "valley": ("#f6d9a8", "#b9d3a4", lambda w, h: disc(w * .3, h * .4, w * .1, "#fff8e2") + hills(w, h, .52, .05, "#86ad7a", 4) + hills(w, h, .66, .05, "#527f5c", 9) + hills(w, h, .82, .04, "#27503f", 11)),
    "road": ("#1b1f4b", "#ee6c4d", lambda w, h: disc(w * .5, h * .53, w * .17, "#ffd08a") + hills(w, h, .56, .025, "#4b2a55", 5) + f'<rect y="{h*.62}" width="{w}" height="{h}" fill="#2a1a3c"/>' + road(w, h, .62, "#170f26", "#ffb04d")),
    "forest": ("#17403a", "#d5c67a", lambda w, h: disc(w * .6, h * .38, w * .15, "#f6eeb4") + forest(w, h, .58, "#3b6f58", 2, 11) + forest(w, h, .72, "#1f4a40", 4, 8) + forest(w, h, .88, "#0d2925", 6, 6)),
    "storm": ("#232a38", "#6d7a86", lambda w, h: f'<path d="M{w*.58} {h*.2} L{w*.5} {h*.4} L{w*.58} {h*.4} L{w*.46} {h*.62} L{w*.7} {h*.35} L{w*.61} {h*.35} L{w*.7} {h*.2} L{w*.58} {h*.2} Z" fill="#ffe08a"/>' + waves(w, h, .66, ["#33475a", "#263748", "#1a2734", "#111a24"]) + boat(w * .3, h * .72, w * .07, "#0a1017", "#dfe5e8")),
    "hut": ("#5b86a6", "#f3d9c0", lambda w, h: disc(w * .72, h * .46, w * .1, "#fff1d8") + peaks(w, h, .6, "#8fb3c6", 8, 3) + hills(w, h, .74, .03, "#e9f0f1", 5) + f'<path d="M{w*.3} {h*.76} L{w*.3} {h*.64} L{w*.41} {h*.56} L{w*.52} {h*.64} L{w*.52} {h*.76} Z" fill="#7a2f2a"/><rect x="{w*.375}" y="{h*.66}" width="{w*.07}" height="{h*.045}" fill="#ffcf7d"/>' + hills(w, h, .8, .02, "#cfdfe4", 9)),
    "moon": ("#101010", "#3a3f58", lambda w, h: stars(w, h, 21, 110) + disc(w * .5, h * .54, w * .3, "#d9d3c2") + disc(w * .42, h * .5, w * .05, "#bfb8a5") + disc(w * .6, h * .61, w * .07, "#c6bfad") + disc(w * .53, h * .42, w * .03, "#bfb8a5") + hills(w, h, .84, .03, "#0a0b12", 3)),
}
def draw(name, scene, w, h, title="", font="Futura", ink="#fff4df"):
    a, b, f = S[scene]; words = title.split(); lines = []
    for x in words:
        if lines and len(lines[-1]) + len(x) < 11: lines[-1] += " " + x
        else: lines.append(x)
    size = min(w * .15, w * .84 / max([len(l) for l in lines] or [1]) * 1.55)
    text = "".join(f'<text x="{w*.08:.0f}" y="{h*.1+size*(.6+i*1.02):.0f}" font-family="{font}" font-weight="600" font-size="{size:.0f}" fill="{ink}">{l}</text>' for i, l in enumerate(lines))
    (art / f"{name}.svg").write_text(f'<svg xmlns="http://www.w3.org/2000/svg" width="{w}" height="{h}" viewBox="0 0 {w} {h}"><defs><linearGradient id="s" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="{a}"/><stop offset="1" stop-color="{b}"/></linearGradient></defs><rect width="{w}" height="{h}" fill="url(#s)"/>{f(w, h)}{text}</svg>')
films = [  # title, year, scene, font, genres, rating, score, plot
    ("The Last Ferry", 2021, "harbour", "Futura", "Drama,Romance", "PG", 8.1, "The night ferry is about to stop running. Its captain and six regular passengers make one more crossing, and nobody wants to be the first to get off."),
    ("Night Over Ashby", 2018, "night", "Didot", "Mystery,Thriller", "12", 7.8, "A power cut leaves a village in the dark, and by morning the church bell is gone."),
    ("Second Street", 2023, "city", "Impact", "Comedy,Drama", "12", 7.2, "Two rival bakers find out that their landlord has rented them the same shop."),
    ("Copper Desert", 1974, "desert", "Rockwell", "Adventure,Western", "PG", 7.9, "A map-maker crosses a desert that is not on any map, with a guide who says it should stay that way."),
    ("The Keeper", 2016, "light", "Didot", "Drama,Mystery", "12", 8.4, "A lighthouse keeper answers a ship that sank forty years ago."),
    ("Above the Snow Line", 2020, "snow", "Futura", "Adventure,Documentary", "U", 7.6, "Four friends carry a piano up a mountain."),
    ("Green Valley", 1998, "valley", "Rockwell", "Family,Comedy", "U", 7.1, "A family inherits a farm, and forty-one goats who were there first."),
    ("Route Nine", 2019, "road", "Impact", "Adventure,Comedy", "12", 7.4, "A father and daughter drive a broken ice cream van across the country."),
    ("The Long Wood", 2022, "forest", "Didot", "Fantasy,Family", "PG", 8.0, "Every path in the wood leads home, but not always to the same one."),
    ("Force Ten", 1987, "storm", "Impact", "Thriller,Adventure", "15", 7.5, "A small boat, a large storm and a radio that only listens."),
    ("Moon for Beginners", 2024, "moon", "Futura", "Science Fiction,Comedy", "PG", 8.2, "The first moon hotel opens a year early, with one guest and no staff."),
]
cast = ["Mara Ellwood", "Tom Adeyemi", "Iris Calder", "Jonah Pike", "Leena Rao", "Owen Marsh", "Ada Fenn"]
def nfo(kind, title, plot, genres="", rating="", score="", year="", people=()):
    return f"<{kind}><title>{title}</title><year>{year}</year><plot>{plot}</plot><mpaa>{rating}</mpaa><rating>{score}</rating>" + "".join(f"<genre>{g}</genre>" for g in genres.split(",") if g) + "".join(f"<actor><name>{p}</name></actor>" for p in people) + f"</{kind}>"
r = random.Random(4)
for t, y, s, f, g, c, n, p in films:
    d = out / "films" / f"{t} ({y})"; d.mkdir(parents=True, exist_ok=True); draw(t, s, 600, 900, t, f, *(["#24483a"] if s == "valley" else [])); (d / f"{t} ({y}).nfo").write_text(nfo("movie", t, p, g, c, n, y, r.sample(cast, 4))); (d / "poster.name").write_text(t)
series = {"Paper Lanterns": (2022, "lanterns", "Drama,Mystery", "Futura", [("First Light", "harbour", "Mara opens the lantern shop before dawn and finds a letter that was never meant for her."), ("The Crossing", "storm", "The harbour freezes over, and the only way to answer the letter is on foot."), ("Glass Weather", "night", "A stranger asks for a lantern that will not go out."), ("Home Again", "city", "The letter's owner comes to collect it.")]),
          "The Weather Station": (2023, "hut", "Comedy", "Rockwell", [("Light Winds", "hut", "Three forecasters start work in a hut with one chair."), ("Sunny Spells", "valley", "The forecast is right for the first time, and everyone blames them.")])}
for t, (y, s, g, f, eps) in series.items():
    d = out / "tv" / t / "Season 1"; d.mkdir(parents=True, exist_ok=True); draw(t, s, 600, 900, t, f); (d.parent / "poster.name").write_text(t); (d.parent / "tvshow.nfo").write_text(nfo("tvshow", t, eps[0][2], g, "12", 8.0, y, cast[:4]))
    for i, (e, sc, p) in enumerate(eps, 1): b = f"S01E{i:02d} {e}"; draw(b, sc, 1280, 720); (d / f"{b}.nfo").write_text(nfo("episodedetails", e, p)); (d / f"{b}-thumb.name").write_text(b)
draw("screen", "harbour", 1920, 1080)
