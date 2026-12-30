// Runs everything in the Roku app except its screens, against a real server with a library made up for the occasion.
// Usage: node check-roku.mjs [path to zestd]. It needs FFmpeg, and the brs-node package for running Roku code without a Roku: BRS=path/to/brs.cli.js, or `npm install --no-save brs-node`.
// With SERVE=1 it only starts the server and prints a code for trying the app by hand.
import { execFileSync, spawn } from 'node:child_process'
import { appendFileSync, cpSync, existsSync, mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs'
import { createServer } from 'node:http'
import { createCipheriv, createHmac, randomBytes } from 'node:crypto'
import { tmpdir } from 'node:os'
process.chdir(new URL('.', import.meta.url).pathname)
const zestd = process.argv[2] ?? '../build/zestd', brs = process.env.BRS ?? 'node_modules/brs-node/bin/brs.cli.js', w = mkdtempSync(tmpdir() + '/zest-roku-'), port = process.env.SERVE ? 42420 : 43920, admin = 43921
if (!existsSync(brs)) { console.log('brs-node is missing: see the top of this file'); process.exit(2) }
process.env.NODE_TLS_REJECT_UNAUTHORIZED = '0'; process.removeAllListeners('warning')  // only the server started below is asked anything
const run = (c, a, o) => execFileSync(c, a, { encoding: 'utf8', ...o }), dir = d => { mkdirSync(d, { recursive: true }); return d }, ff = (...a) => run('ffmpeg', ['-v', 'error', '-y', ...a])
const children = [], stop = () => { children.forEach(c => c.kill()); rmSync(w, { recursive: true, force: true }) }
process.on('exit', stop); process.on('SIGINT', () => process.exit(130)); process.on('SIGTERM', () => process.exit(143))
// A film with two soundtracks, subtitles and a poster, a series with two episodes, and a home video
const films = dir(w + '/films'), tv = dir(w + '/tv/Paper Lanterns/Season 1'), home = dir(w + '/home'), v = ['-f', 'lavfi', '-i', 'testsrc2=size=640x360:rate=30:duration=20'], a = n => ['-f', 'lavfi', '-i', `sine=frequency=${n}:duration=20`], h264 = ['-c:v', 'libx264', '-preset', 'ultrafast', '-g', '60', '-pix_fmt', 'yuv420p', '-c:a', 'aac']
ff(...v, ...a(440), ...a(880), '-map', '0', '-map', '1', '-map', '2', ...h264, '-metadata:s:a:0', 'language=eng', '-metadata:s:a:1', 'language=fra', films + '/Test Card (2024).mp4')
ff(...v, ...a(440), ...h264, '-t', '6', tv + '/S01E01 First Light.mp4'); cpSync(tv + '/S01E01 First Light.mp4', tv + '/S01E02 The Crossing.mp4'); cpSync(tv + '/S01E01 First Light.mp4', home + '/Beach day.mp4')
ff('-f', 'lavfi', '-i', 'gradients=s=600x900:c0=0x1d5c63:c1=0xedb458:d=1', '-frames:v', '1', films + '/Test Card (2024).jpg')
writeFileSync(films + '/Test Card (2024).en.srt', '1\r\n00:00:01,000 --> 00:00:04,500\r\n<i>First</i> line\r\nand more\r\n\r\n2\r\n00:00:04,000 --> 00:00:06,000\r\nSecond &amp; last\r\n')
writeFileSync(films + '/Test Card (2024).nfo', '<movie><title>Test Card</title><year>2024</year><plot>A short summary.</plot><mpaa>PG</mpaa><rating>7.4</rating><genre>Documentary</genre></movie>')
const Z = (args, input) => run(zestd, ['--data-dir', w + '/data', ...args], { input })
Z(['setup', '--type', 'films', '--media', films], 'tester@example.com\n'); Z(['set-password'], 'lantern harbour velvet nine\n')
children.push(spawn(zestd, ['--data-dir', w + '/data', 'run', '--port', port, '--admin-port', admin, '--admin-local-only', '--no-discovery', '--metadata-url', 'https://127.0.0.1:1'], { stdio: 'ignore' }))
let cookie = ''
const api = async (p, body) => { const r = await fetch(`https://127.0.0.1:${admin}/api/${p}`, body ? { method: 'POST', headers: { 'Content-Type': 'application/json', 'X-Zest': '1', cookie }, body: JSON.stringify(body) } : { headers: { cookie } }); cookie ||= (r.headers.get('set-cookie') ?? '').split(';')[0]; if (!r.ok) throw Error(p + ' ' + r.status + ' ' + await r.text()); return r.json() }
for (let i = 0; ; i++) try { await api('login', { password: 'lantern harbour velvet nine' }); break } catch (e) { if (i > 50) throw e; await new Promise(r => setTimeout(r, 100)) }
await api('libraries', { name: 'Series', type: 'tv', folders: [w + '/tv'] }); await api('libraries', { name: 'Family videos', type: 'home', folders: [home] })
for (let i = 0; i < 100 && (await api('libraries')).libraries.some(l => !l.count); i++) await new Promise(r => setTimeout(r, 100))
await api('profiles', { name: 'Kids', age: 8, restricted: false, libraries: [], history: true, next_episode: false, pin: '' }); await api('profiles', { id: 1, name: 'Everyone', age: -1, restricted: false, libraries: [], history: true, pin: '2468' })
const { code } = await api('devices/code', { name: 'Test Roku' })
if (process.env.SERVE) { console.log(`Server address: 127.0.0.1:${port}\nOne-time code: ${code}\nPIN for Everyone: 2468\nIt runs until you press Ctrl-C.`); await new Promise(() => {}) }

// Stands in for the registration service, with one address record under a known number and key
const example = JSON.parse(readFileSync('../docs/protocol-2-examples.json')).basic_address, key = randomBytes(32), lp = s => { const l = Buffer.alloc(4); l.writeUInt32BE(s.length); return Buffer.concat([l, Buffer.from(s)]) }, mac = (k, ...d) => createHmac('sha256', k).update(Buffer.concat(d)).digest()
const record = (() => { const salt = randomBytes(32), t1 = mac(key, Buffer.from('zest/2 address'), salt, Buffer.from([1])), t2 = mac(key, t1, Buffer.from('zest/2 address'), salt, Buffer.from([2])), aad = lp('zest/2 address'), c = createCipheriv('aes-256-cbc', t1, mac(t2, lp('zest/2 iv'), aad).subarray(0, 16)), body = Buffer.concat([c.update(JSON.stringify([{ host: '127.0.0.1', port }]).padEnd(1000)), c.final()]); return Buffer.concat([salt, body, mac(t2, aad, body)]) })()
const service = createServer((q, r) => { let b = ''; q.on('data', d => b += d).on('end', () => { const good = q.url === '/v2/locate' && JSON.parse(b).v === 2 && JSON.parse(b).lookup_id === 'bnVtYmVy'; r.writeHead(good ? 200 : 400, { 'Content-Length': good ? Buffer.byteLength(JSON.stringify({ v: 2, record: record.toString('base64') })) : 0 }); r.end(good ? JSON.stringify({ v: 2, record: record.toString('base64') }) : '') }) }).listen(admin + 1, '127.0.0.1')

const main = String.raw`
sub Main()
    m.said = {}
    m.good = 0
    port = CreateObject("roMessagePort")
    ApiStart(port, sub(o as object)
            GetGlobalAA().said[o.id.toStr()] = o
        end sub)
    m.port = port
    code = "@CODE@"
    ' Text
    check("addresses", BaseOf(" 192.168.1.20 ") = "http://192.168.1.20:42420" and BaseOf("https://Box.local:99/x") = "http://box.local:99" and BaseOf("2001:db8::1") = "http://[2001:db8::1]:42420" and BaseOf("[2001:db8::1]:5") = "http://[2001:db8::1]:5" and BaseOf("a b") = "")
    check("codes", CleanCode("abcd-efgh jkmn-pqrs-tuvw") = "ABCDEFGHJKMNPQRSTUVW" and CleanCode("abcd") = "" and CleanCode("0bcd-efgh-jkmn-pqrs-tuvw") = "")
    check("times", ClockText(65) = "1:05" and ClockText(3725) = "1:02:05" and LengthText(6120) = "1 hr 42 min" and LengthText(3600) = "1 hr" and LengthText(20) = "1 min" and Decimal(5.005) = "5.00500" and Decimal(0.00002) = "0.00002")
    ass = "[Events]" + chr(10) + "Dialogue: 0,0:00:01.00,0:00:02.50,Default,,0,0,0,,{\i1}One,\Ntwo" + chr(10)
    c = ReadCues(ass, "ass")
    check("styled subtitles", c.count() = 1 and c[0].text = "One," + chr(10) + "two" and c[0].till = 2.5)
    e = [{ season: 1, episode: 1, last: 2 }, { season: 1, episode: 2, last: 0 }, { season: 2, episode: 1, last: 0 }, { season: 0, episode: 1, last: 0 }]
    check("episode after", EpisodeAfter(e, e[0]).season = 2 and EpisodeAfter(e, e[2]) = invalid and EpisodeAfter(e, e[3]) = invalid)
    ' Pairing
    check("nothing saved yet", not ask({ do: "saved" }).saved)
    check("a wrong code", ask({ do: "pair", address: "127.0.0.1:@PORT@", code: "ABCDEFGHJKMNPQRSTUVW" }).problem = "refused" and LoadServer() = invalid)
    check("nobody there", ask({ do: "pair", address: "127.0.0.1:1", code: CleanCode(code) }).problem = "unreachable")
    first = DeviceFromCode(CleanCode(code))
    lost = StartSession("http://127.0.0.1:@PORT@", first.device, first.secret)  ' an answer that went missing
    check("pairs", lost.problem = invalid and ask({ do: "pair", address: "127.0.0.1:@PORT@", code: CleanCode(code) }).problem = invalid)
    s = LoadServer()
    check("keeps its own secret", s <> invalid and s.device <> first.device.toBase64String() and s.secret = lost.hello.secret and s.lookup <> invalid and s.record <> invalid)
    check("the code is used up", StartSession(s.base, first.device, first.secret).problem = "refused")
    ' Moving on to the next secret, whatever goes missing
    before = s.secret
    StartSession(s.base, From64(s.device), From64(s.secret))
    m.z.session = invalid
    check("after a lost answer", ask({ do: "profile.list", params: {} }).result <> invalid)
    s = LoadServer()
    check("moves to the next secret", s.secret = NextSecret(From64(before)).toBase64String())
    StartSession(s.base, From64(s.device), From64(s.secret))
    m.z.saved.secret = NextSecret(From64(s.secret)).toBase64String()
    m.z.session = invalid
    check("after a lost first message", ask({ do: "profile.list", params: {} }).result <> invalid)
    m.z.session.sid[0] = (m.z.session.sid[0] + 1) and 255
    check("after the server started again", ask({ do: "profile.list", params: {} }).result <> invalid)
    m.z.session = invalid
    m.z.saved.places = [{ host: "127.0.0.1", port: @PORT@ }]
    m.z.saved.base = "http://127.0.0.1:1"
    check("when the server has moved", ask({ do: "profile.list", params: {} }).result <> invalid and LoadServer().base = "http://127.0.0.1:@PORT@")
    x = OpenRecord(From64("@XKEY@"), From64("@XRECORD@"))
    check("opens the published address record", x <> invalid and x.count() = 2 and x[0].host = "203.0.113.7" and x[0].port = 42420 and OpenRecord(From64("@KEY@"), From64("@XRECORD@")) = invalid)
    m.z.session = invalid
    m.z.service = "http://127.0.0.1:@SERVICE@"
    m.z.saved.append({ places: [], base: "http://127.0.0.1:1", lookup: "bnVtYmVy", record: "@KEY@" })
    check("found where it is registered", ask({ do: "profile.list", params: {} }).result <> invalid and LoadServer().base = "http://127.0.0.1:@PORT@" and LoadServer().lookup <> "bnVtYmVy")
    ' Profiles
    p = ask({ do: "profile.list", params: {} }).result
    check("profiles", p.profiles.count() = 2 and p.current = invalid and p.layout = "library" and p.profiles[0].pin)
    check("one has to be chosen", ask({ do: "library" }).problem = "choose_profile")
    check("a wrong PIN", ask({ do: "use", profile: 1, pin: "0000" }).problem = "wrong_pin")
    check("the right PIN", ask({ do: "use", profile: 1, pin: "2468" }).problem = invalid)
    m.z.session = invalid
    ' The library
    l = ask({ do: "library" })
    check("library, with the profile kept", l.problem = invalid and l.items.count() = 4 and l.shelves.count() = 3 and l.rows.getChildCount() = 3)
    film = invalid
    show = invalid
    for each id in l.items
        if l.items[id].title = "Test Card" then film = l.items[id]
        if l.items[id].title = "First Light" then show = l.items[id]
    end for
    check("a series is one title", l.shelves[1].titles.count() = 1 and l.shelves[1].titles[0].series and l.shelves[1].titles[0].ids.count() = 2)
    d = ask({ do: "item.get", params: { item: film.id } }).result
    check("details", d.summary = "A short summary." and d.certificate = "PG" and d.subtitles.count() = 1)
    check("season", ask({ do: "season.get", params: { item: show.id } }).result.episodes.count() = 2)
    check("categories", ask({ do: "category.list", params: {} }).result.genre.count() = 1 and ask({ do: "category.get", params: { kind: "genre", name: "Documentary" } }).result.items[0] = film.id)
    a = ask({ do: "picture", key: "k", item: film.id, show: false })
    data = CreateObject("roByteArray")
    check("poster", a.picture <> "" and data.readFile(a.picture) and data.count() > 5000 and data[0] = 255 and ask({ do: "picture", key: "k", item: film.id, show: false }).picture = a.picture)
    check("no poster", ask({ do: "picture", key: "n", item: "nope", show: false }).picture = "")
    c = ask({ do: "subtitles", item: film.id, index: 0, format: "srt" }).cues
    at = { at: 0 }
    check("subtitles", c.count() = 2 and CueAt(c, 0.5, at) = "" and CueAt(c, 4.2, at) = "First line" + chr(10) + "and more" + chr(10) + "Second & last" and CueAt(c, 5, at) = "Second & last" and CueAt(c, 1, at) = "First line" + chr(10) + "and more" and CueAt(c, 9, at) = "")
    check("place saved", ask({ do: "progress.set", params: { item: film.id, position: 12, duration: 20 } }).problem = invalid and ask({ do: "library" }).rows.getChild(0).getChildCount() = 1)
    check("choices saved", ask({ do: "profile.set", params: { audio: "fr" } }).problem = invalid and ask({ do: "profile.list", params: {} }).result.profiles[0].audio = "fr")
    ' Playing
    t = ask({ do: "tracks", item: film.id })
    check("soundtracks", t.sounds.count() = 2 and t.sounds[1].language = "fr")
    p = ask({ do: "play", item: film.id, sound: -1, language: "fr" })
    check("a link", p.problem = invalid and p.url <> invalid and p.sound = t.sounds[1].id and p.seconds > 19)
    check("nothing to play", ask({ do: "play", item: "nope", sound: -1, language: "" }).problem = "not_found")
    print "PLAY "; p.url
    while true
        e = wait(200, port)
        ApiEvent(e)
    end while
end sub
function ask(c as object) as object
    m.asked = m.good + 1
    m.number = CreateObject("roDateTime").asSeconds().toStr() + rnd(1000000).toStr()
    c.id = m.number
    ApiDo(c)
    t = CreateObject("roTimespan")
    while m.said[m.number] = invalid or m.said[m.number].more = true
        ApiEvent(wait(50, m.port))
        if t.totalSeconds() > 25 then return { problem: "no answer" }
    end while
    return m.said[m.number]
end function
sub check(name as string, good as boolean)
    if good
        m.good = m.good + 1
        print "good  "; name
    else
        print "WRONG "; name
    end if
end sub
`
const app = w + '/app'; cpSync('roku', app, { recursive: true }); rmSync(app + '/components', { recursive: true })
writeFileSync(app + '/source/main.brs', main.replaceAll('@PORT@', port).replaceAll('@CODE@', code).replaceAll('@SERVICE@', admin + 1).replaceAll('@KEY@', key.toString('base64')).replaceAll('@XKEY@', example.record_key).replaceAll('@XRECORD@', example.record)); run('zip', ['-qr', '../app.zip', '.'], { cwd: app })
const p = spawn(process.execPath, [brs, '-c', '0', w + '/app.zip'], { stdio: ['ignore', 'pipe', 'pipe'] }); children.push(p)
let text = '', wrong = 0
const url = await new Promise((ok, no) => {
  const read = d => { text += d; const u = text.match(/^PLAY\s+(\S+)/m); if (u) ok(u[1]) }
  p.stdout.on('data', read); p.stderr.on('data', read); p.on('exit', () => no(Error('it stopped early:\n' + text))); setTimeout(() => no(Error('too slow:\n' + text)), 50000)
}).catch(e => { console.log(e.message); process.exit(1) })
for (const l of text.split('\n')) if (/^(good|WRONG)/.test(l)) { console.log(l); if (l[0] === 'W') wrong++ }
const say = (name, good, more = '') => { console.log((good ? 'good  ' : 'WRONG ') + name + (more && ' (' + more + ')')); if (!good) wrong++ }
const play = (...x) => new Promise(ok => { const c = spawn('ffmpeg', ['-v', 'error', '-nostdin', '-allowed_extensions', 'ALL', '-protocol_whitelist', 'http,tcp,crypto', '-extension_picky', '0', ...x]); let o = '', e = ''; c.stdout.on('data', d => o += d); c.stderr.on('data', d => e += d); c.on('close', s => ok([s, o, e])) })
const list = async u => (await fetch(u)).text(), top = await list(url)
say('main list', top.includes('LANGUAGE="fr",DEFAULT=YES') && top.includes('LANGUAGE="en",DEFAULT=NO') && /CODECS="avc1\.\w+,mp4a\.40\.2",AUDIO="a"/.test(top))
say('other addresses inside the TV', (await fetch(url.replace(/[0-9a-f]{64}/i, 'x'))).status === 404 && (await fetch(new URL('/', url))).status === 404)
{ const [s, o, e] = await play('-i', url, '-map', '0:v', '-f', 'framemd5', '-'), n = o.split('\n').filter(l => l && l[0] !== '#').length; say('picture plays to the end', !s && !e && n === 600, `${n} of 600 frames ${e.slice(0, 300)}`) }
{ const [, , e] = await play('-i', url, '-map', '0', '-f', 'null', '-'); say('picture and all sound together', !e, e.slice(0, 200)) }
{ const fr = top.match(/LANGUAGE="fr".*URI="([^"]+)"/)[1], c = spawn('ffmpeg', ['-v', 'error', '-nostdin', '-allowed_extensions', 'ALL', '-extension_picky', '0', '-i', new URL(fr, url).href, '-t', '4', '-ac', '1', '-ar', '8000', '-f', 's16le', '-']); const b = []; c.stdout.on('data', d => b.push(d)); await new Promise(r => c.on('close', r)); const s = Buffer.concat(b); let up = 0; for (let i = 3; i < s.length / 2; i++) if (s.readInt16LE(i * 2 - 2) < 0 && s.readInt16LE(i * 2) >= 0) up++; const hz = up / (s.length / 2 / 8000); say('the French soundtrack is the French one', Math.abs(hz - 880) < 15, Math.round(hz) + ' Hz') }
{ const [s, o] = await play('-ss', '15', '-i', url, '-map', '0:v', '-f', 'framemd5', '-'), n = o.split('\n').filter(l => l && l[0] !== '#').length; say('jumping ahead', !s && n >= 148 && n <= 215, n + ' frames from 0:15') }
console.log(wrong ? wrong + ' WRONG' : 'All good'); process.exit(wrong ? 1 : 0)
