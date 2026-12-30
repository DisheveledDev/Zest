// Plays both kinds of Roku piece with FFmpeg, through the test server, starting from the one-time code. Usage: node check-hls.mjs http://localhost:42425
import { execFileSync } from 'node:child_process'; import { mkdirSync, readFileSync, writeFileSync } from 'node:fs'; import { randomBytes } from 'node:crypto'
import { A, BASIC, expand, extract, open, pad, seal, sessionKeys, startHash, startKey, u64 } from './lib.mjs'
const base = process.argv[2], e = JSON.parse(readFileSync(new URL('../docs/protocol-2-examples.json', import.meta.url))).basic, b = s => Buffer.from(s, 'base64'), s64 = x => x.toString('base64'), none = Buffer.alloc(0)
const post = async (p, j) => { const r = await fetch(base + p, { method: 'POST', body: JSON.stringify(j) }); return r.ok ? r.json() : Promise.reject(Error('refused')) }
const one = extract('zest/2 one-time code', Buffer.from(e.one_time_code.replaceAll('-', ''))), device = expand(one, 'zest/2 device', 16), secret = expand(one, 'zest/2 secret'), mine = randomBytes(32), start = startHash(BASIC, device, mine, none)
const hello = { v: 2, alg: BASIC, device: s64(device), nonce: s64(mine), payload: s64(seal(BASIC, startKey(BASIC, secret, start), 0, A('zest/2 start', start), pad({}))) }, r = await post('/v2/session', hello)
const sid = b(r.sid), k = sessionKeys(BASIC, secret, Buffer.concat([mine, b(r.nonce)]), start, sid, b(r.nonce), none); let seq = 0, last
const ask = async (method, params) => { const n = seq++; last = { v: 2, sid: r.sid, seq: n, payload: s64(seal(BASIC, k.client, n, A('zest/2 message', BASIC, sid, u64(n)), pad({ method, params }))) }; const a = await post('/v2/message', last); return JSON.parse(open(BASIC, k.server, a.n, A('zest/2 message reply', BASIC, sid, u64(n), u64(a.n)), b(a.payload))).result }
mkdirSync('out', { recursive: true })
for (const kind of ['ts', 'mp4']) {
  const l = await ask('stream.link', { item: 'hd', kind }), iv = n => `#EXT-X-KEY:METHOD=AES-128,URI="key.bin",IV=0x${n.toString(16).padStart(32, '0')}`; writeFileSync('out/key.bin', b(l.key))
  writeFileSync('out/list.m3u8', ['#EXTM3U', '#EXT-X-VERSION:7', '#EXT-X-TARGETDURATION:5', ...(l.header ? [iv(0), `#EXT-X-MAP:URI="${base}${l.path}-1.mp4"`] : []), ...l.pieces.flatMap((s, i) => [iv(i + 1), `#EXTINF:${s},`, `${base}${l.path}${i}.${kind}`]), '#EXT-X-ENDLIST', ''].join('\n'))
  const out = execFileSync('ffmpeg', ['-v', 'error', '-stats', '-allowed_extensions', 'ALL', '-protocol_whitelist', 'http,tcp,crypto,file', '-ss', '40', '-i', 'out/list.m3u8', '-t', '4', '-progress', '-', '-nostats', '-f', 'null', '-'], { stdio: ['ignore', 'pipe', 'inherit'] }).toString()
  console.log(kind, 'frames decoded:', out.match(/frame=(\d+)/g).pop())
}
console.log('repeated request refused:', await post('/v2/message', last).then(() => 'NO', () => 'yes'))
const bad = b(hello.payload); bad[0] ^= 1; console.log('changed start refused:', await post('/v2/session', { ...hello, payload: s64(bad) }).then(() => 'NO', () => 'yes'))
