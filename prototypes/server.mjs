// A stand-in for a version 2 home server: sessions, messages and pieces of video for the TV prototypes. For trials on a home network only.
// Usage: node server.mjs [port]. The device and its secret are the published ones from docs/protocol-2-examples.json.
import { createServer } from 'node:http'
import { createCipheriv, createPublicKey, diffieHellman, encapsulate, generateKeyPairSync, randomBytes } from 'node:crypto'
import { appendFileSync, existsSync, mkdirSync, readFileSync, readdirSync, statSync } from 'node:fs'
import { networkInterfaces } from 'node:os'
import { A, BASIC, FULL, expand, extract, open, pad, seal, sessionKeys, startHash, startKey, u64 } from './lib.mjs'
const here = new URL('.', import.meta.url).pathname, ex = JSON.parse(readFileSync(here + '../docs/protocol-2-examples.json')), b = s => Buffer.from(s, 'base64')
const code = ex.basic.one_time_code.replaceAll('-', ''), first = extract('zest/2 one-time code', Buffer.from(code))
const devices = new Map([[ex.session.device, { alg: FULL, secret: b(ex.session.device_secret) }], [expand(first, 'zest/2 device', 16).toString('base64'), { alg: BASIC, secret: expand(first, 'zest/2 secret') }]])
const sessions = new Map(), links = new Map()
const spki = (oid, raw) => createPublicKey({ key: Buffer.concat([Buffer.from(oid, 'hex'), raw]), format: 'der', type: 'spki' })
const X = '302a300506032b656e032100', K = '308204b2300b0609608648016503040402038204a100'
const tracks = { hd: ['avc1.640028', 'High'], uhd: ['hvc1.2.4.L156.B0', 'Main10'] }
const pieces = (item, dir) => { const t = readFileSync(`${here}media/${item}/${dir}/list.m3u8`, 'utf8'); return [...t.matchAll(/#EXTINF:([\d.]+),\s*(\S+)/g)].map(m => ({ seconds: +m[1], bytes: statSync(`${here}media/${item}/${dir}/${m[2]}`).size, file: m[2] })) }
const file = (item, dir, piece) => readFileSync(`${here}media/${item}/${dir}/${piece < 0 ? 'init.mp4' : pieces(item, dir)[piece].file}`)
const known = item => { if (!Object.hasOwn(tracks, item)) throw { code: 'not_found' } }
const methods = {
  'library.list': () => ({ libraries: [{ id: 1, name: 'Trials' }], items: ['hd', 'uhd'].filter(x => existsSync(here + 'media/' + x)), next: null }),
  'stream.open': ({ item }) => { known(item); return { tracks: [{ id: 'v', kind: 'video', codec: tracks[item][0] }, { id: 'a0', kind: 'audio', codec: 'mp4a.40.2', language: 'en' }, { id: 'a1', kind: 'audio', codec: 'mp4a.40.2', language: 'fr' }].map(t => ({ ...t, header: file(item, t.id, -1).length, pieces: pieces(item, t.id).map(p => [p.seconds, p.bytes]) })) } },
  'stream.link': ({ item, kind }) => {  // for Roku: ordinary HLS pieces, each encrypted with a key for this playback
    known(item); if (!['ts', 'mp4'].includes(kind)) throw { code: 'bad_request' }
    const id = randomBytes(32).toString('hex'), key = randomBytes(16); links.set(id, { item, kind, key, used: Date.now() })
    return { path: `/v2/hls/${id}/`, key: key.toString('base64'), header: kind === 'mp4', pieces: pieces(item, kind).map(p => p.seconds) }
  },
  report: r => { mkdirSync(here + 'out', { recursive: true }); appendFileSync(here + 'out/reports.jsonl', JSON.stringify({ at: new Date().toISOString(), ...r }) + '\n'); console.log('REPORT', JSON.stringify(r, null, 1)); return {} },
}
const read = req => new Promise((ok, no) => { const c = []; let n = 0; req.on('data', d => { if ((n += d.length) > 2 << 20) { no(Error('big')); req.destroy() } else c.push(d) }).on('end', () => ok(JSON.parse(Buffer.concat(c)))).on('error', no) })
function session(m) {
  const d = devices.get(m.device); if (!d || d.alg !== m.alg) throw Error('refused')
  const full = d.alg === FULL, xc = b(full ? m.x : m.nonce), ek = full ? b(m.ek) : Buffer.alloc(0), start = startHash(d.alg, b(m.device), xc, ek)
  // A basic device moves to its next secret after each session. Until its first message arrives, either will do. This server also lets it begin again with the code.
  let secret; for (const s of [d.secret, d.next, d.first].filter(Boolean)) try { open(d.alg, startKey(d.alg, s, start), 0, A('zest/2 start', start), b(m.payload)); secret = s; break } catch {}
  if (!secret) throw Error('refused')
  const sid = randomBytes(16); let x, ct, shared
  if (full) {
    const k = generateKeyPairSync('x25519'); x = k.publicKey.export({ format: 'der', type: 'spki' }).subarray(12)
    const e = encapsulate(spki(K, ek)); ct = e.ciphertext; shared = Buffer.concat([e.sharedKey, diffieHellman({ privateKey: k.privateKey, publicKey: spki(X, xc) })])
  } else { x = randomBytes(32); ct = Buffer.alloc(0); shared = Buffer.concat([xc, x]); d.first ??= d.secret; d.secret = secret; d.next = expand(secret, 'zest/2 next') }
  const k = sessionKeys(d.alg, secret, shared, start, sid, x, ct)
  sessions.set(sid.toString('base64'), { alg: d.alg, sid, k, seen: new Set(), top: -1, n: 0, d })
  return { v: 2, sid: sid.toString('base64'), ...(full ? { x: x.toString('base64'), ct: ct.toString('base64') } : { nonce: x.toString('base64') }), payload: seal(d.alg, k.reply, 0, A('zest/2 start reply', k.th), pad({ places: [] })).toString('base64') }
}
const server = createServer(async (req, res) => {
  const cors = { 'Access-Control-Allow-Origin': '*' }, json = (s, j) => { res.writeHead(s, { ...cors, 'Content-Type': 'application/json' }); res.end(JSON.stringify(j)) }
  try {
    const h = req.method === 'GET' && req.url.match(/^\/v2\/hls\/([0-9a-f]{64})\/(-1|\d{1,5})\.(ts|mp4)$/)
    if (h) {
      const l = links.get(h[1]); if (!l || Date.now() - l.used > 600e3) throw Error('refused')
      l.used = Date.now(); const iv = Buffer.alloc(16); iv.writeInt32BE(+h[2] + 1, 12)
      const c = createCipheriv('aes-128-cbc', l.key, iv), body = Buffer.concat([c.update(file(l.item, l.kind, +h[2])), c.final()])
      console.log('hls', h[2], h[3], req.headers.range ?? ''); res.writeHead(200, { ...cors, 'Content-Type': h[3] === 'ts' ? 'video/mp2t' : 'video/mp4', 'Content-Length': body.length }); return res.end(body)
    }
    if (req.method !== 'POST') throw Error('refused')
    const m = await read(req)
    if (req.url === '/v2/session') return json(200, session(m))
    const media = req.url === '/v2/media'; if (!media && req.url !== '/v2/message') throw Error('refused')
    const s = sessions.get(m.sid), label = media ? 'zest/2 media' : 'zest/2 message'
    if (!s || !Number.isSafeInteger(m.seq) || m.seq < 0 || s.seen.has(m.seq) || m.seq <= s.top - 1024) throw Error('refused')
    const { method, params = {} } = JSON.parse(open(s.alg, s.k.client, m.seq, A(label, s.alg, s.sid, u64(m.seq)), b(m.payload)))
    s.seen.add(m.seq); s.top = Math.max(s.top, m.seq); for (const x of s.seen) if (x <= s.top - 1024) s.seen.delete(x)
    if (s.d.next) { s.d.secret = s.d.next; s.d.next = null }
    if (media && method === 'stream.read') {
      known(params.item); if (!['v', 'a0', 'a1'].includes(params.track)) throw Error('refused')
      const f = file(params.item, params.track, params.piece), n = s.n++, part = f.subarray(params.offset, params.offset + Math.min(params.length, 1 << 20))
      const body = Buffer.concat([u64(n), seal(s.alg, s.k.server, n, A('zest/2 media reply', s.alg, s.sid, u64(m.seq), u64(n)), part)])
      res.writeHead(200, { ...cors, 'Content-Type': 'application/octet-stream', 'Content-Length': body.length }); return res.end(body)
    }
    let out; try { if (media || !Object.hasOwn(methods, method)) throw { code: 'bad_request' }; out = { result: methods[method](params) } } catch (e) { out = { error: { code: e.code ?? 'failed' } } }
    const n = s.n++
    json(200, { v: 2, seq: m.seq, n, payload: seal(s.alg, s.k.server, n, A('zest/2 message reply', s.alg, s.sid, u64(m.seq), u64(n)), pad(out)).toString('base64') })
  } catch (e) { if (process.env.DEBUG) console.log(req.url, e); if (!res.headersSent) json(403, { v: 2, error: 'refused' }) }
})
server.requestTimeout = 10e3
server.listen(+(process.argv[2] ?? 42425), () => console.log('Ready on', Object.values(networkInterfaces()).flat().filter(i => i.family === 'IPv4' && !i.internal).map(i => `${i.address}:${server.address().port}`).join(', ')))
