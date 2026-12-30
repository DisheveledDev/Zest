// The app's side of docs/PROTOCOL-2.md for a browser. AES comes from the browser if it allows that, and from JavaScript if not.
import { ml_kem768 } from '@noble/post-quantum/ml-kem.js'
import { x25519 } from '@noble/curves/ed25519.js'
import { sha256 } from '@noble/hashes/sha2.js'
import { hmac } from '@noble/hashes/hmac.js'
import { gcm } from '@noble/ciphers/aes.js'
import { argon2id } from 'hash-wasm'

const ALG = 'X25519-MLKEM768/AES-256-GCM', text = new TextEncoder(), subtle = (window.crypto || {}).subtle
export const b64 = b => { let s = ''; for (let i = 0; i < b.length; i += 8192) s += String.fromCharCode.apply(null, b.subarray(i, i + 8192)); return btoa(s) }
export const raw = s => Uint8Array.from(atob(s), c => c.charCodeAt(0))
const random = n => crypto.getRandomValues(new Uint8Array(n)), bytes = x => typeof x === 'string' ? text.encode(x) : x
const join = (...a) => { const p = a.map(bytes), o = new Uint8Array(p.reduce((n, x) => n + x.length, 0)); let i = 0; for (const x of p) { o.set(x, i); i += x.length } return o }
const u32 = n => new Uint8Array([n >>> 24, n >>> 16, n >>> 8, n]), u64 = n => join(u32(Math.floor(n / 2 ** 32)), u32(n >>> 0))
const A = (...a) => join(...a.reduce((o, x) => { const b = bytes(x); o.push(u32(b.length), b); return o }, []))
const H = (...a) => sha256(A(...a)), extract = (salt, ikm) => hmac(sha256, bytes(salt), bytes(ikm)), expand = (prk, info) => hmac(sha256, prk, join(info, new Uint8Array([1])))
const nonce = n => join(new Uint8Array(4), u64(n)), ZERO = new Uint8Array(12)
const pad = j => { const s = text.encode(JSON.stringify(j)); let n = 256; while (n < s.length) n *= 2; const o = new Uint8Array(n).fill(32); o.set(s); return o }
const parse = b => JSON.parse(new TextDecoder().decode(b))
const sized = (s, n) => { const b = raw(s); if (b.length !== n) throw new Problem('bad'); return b }
async function cipher(key) {
  if (!subtle) return { seal: async (n, aad, p) => gcm(key, n, aad).encrypt(p), open: async (n, aad, c) => gcm(key, n, aad).decrypt(c) }
  const k = await subtle.importKey('raw', key, 'AES-GCM', false, ['encrypt', 'decrypt'])
  return { seal: async (n, aad, p) => new Uint8Array(await subtle.encrypt({ name: 'AES-GCM', iv: n, additionalData: aad }, k, p)), open: async (n, aad, c) => new Uint8Array(await subtle.decrypt({ name: 'AES-GCM', iv: n, additionalData: aad }, k, c)) }
}

/** `code` is one the server sent, such as `not_found`, or `refused`, `busy`, `offline` or `bad` for what happened on the way. */
export class Problem extends Error { constructor(code) { super(code); this.code = code } }
// The whole answer has to arrive within `seconds`.
async function post(url, j, seconds, read = r => r.json()) {
  const stop = new AbortController(), timer = setTimeout(() => stop.abort(), seconds * 1000)
  try {
    let r
    try { r = await fetch(url, { method: 'POST', body: JSON.stringify(j), signal: stop.signal, cache: 'no-store', credentials: 'omit', referrer: '' }) } catch { throw new Problem('offline') }
    if (r.status === 403) throw new Problem('refused')
    if (r.status === 429) throw new Problem('busy')
    if (r.status !== 200) throw new Problem('bad')
    try { return await read(r) } catch { throw new Problem('offline') }
  } finally { clearTimeout(timer) }
}

const usual = 42420
/** “192.168.1.20”, “nas.local:42420”, “fd00::5” or “[fd00::5]:42420”, as an address to ask. */
export function baseOf(typed) {
  let a = typed.trim().replace(/^https?:\/\//i, '').replace(/\/.*$/, ''), port = usual
  const m = a.match(/^\[([^\]]+)\](?::(\d+))?$/) || (a.split(':').length === 2 && a.match(/^([^:]+):(\d+)$/))
  if (m) { a = m[1]; port = m[2] ? +m[2] : usual }
  return `http://${a.includes(':') ? `[${a}]` : a}:${port}`
}

const placeOf = p => baseOf(p.host.includes(':') ? `[${p.host}]:${p.port}` : `${p.host}:${p.port}`)

export function tidyCode(code) { const c = code.trim().replace(/ +/g, ' '); return /^[\d -]+$/.test(c) ? c.replace(/[ -]/g, '') : c }
export async function pairKey(email, code) {
  const root = await argon2id({ password: tidyCode(code), salt: sha256(join('zest-v1', email.trim().replace(/[A-Z]/g, c => c.toLowerCase()))), parallelism: 1, iterations: 3, memorySize: 65536, hashLength: 32, outputType: 'binary' })
  return expand(expand(extract('zest/1 root', root), 'zest/1 pairing'), 'zest/2 pair')
}

export class Pairing {
  static async start(base, key) {
    const p = new Pairing(), kem = ml_kem768.keygen(), xs = x25519.utils.randomSecretKey(), x = x25519.getPublicKey(xs)
    p.base = base; p.nonce = random(32); p.seq = 0
    const commit = H('zest/2 commit', p.nonce), r = await post(base + '/v2/pair', { v: 2, alg: ALG, x: b64(x), ek: b64(kem.publicKey), commit: b64(commit) }, 10)
    return p.agree(r, { x, ek: kem.publicKey, commit, key, xs, kem: kem.secretKey })
  }
  async agree(r, m) {
    const sx = sized(r.x, 32), ct = sized(r.ct, 1088), theirs = sized(r.nonce, 32); this.pair = sized(r.pair, 16)
    const th = H('zest/2 pair transcript', ALG, m.x, m.ek, m.commit, this.pair, sx, ct, theirs), prk = extract(m.key, join(ml_kem768.decapsulate(ct, m.kem), x25519.getSharedSecret(m.xs, sx)))
    this.out = await cipher(expand(prk, join('zest/2 pair client', th))); this.in = await cipher(expand(prk, join('zest/2 pair server', th)))
    let n = 0; for (const b of H('zest/2 number', th, this.nonce).subarray(0, 8)) n = (n * 256 + b) % 1000000
    this.number = String(n).padStart(6, '0'); return this
  }
  async step(what, seconds = 10) {
    const seq = this.seq++, r = await post(this.base + '/v2/pair', { v: 2, pair: b64(this.pair), seq, payload: b64(await this.out.seal(nonce(seq), A('zest/2 pair', this.pair, u64(seq)), pad(what))) }, seconds)
    return parse(await this.in.open(nonce(r.n), A('zest/2 pair reply', this.pair, u64(seq), u64(r.n)), raw(r.payload)))
  }
  prove(name) { return this.step({ nonce: b64(this.nonce), name, kind: 'webos' }) }
  /** Answered when someone decides, or after 25 seconds. The server remembers the pairing if the connection is lost. */
  async wait() { for (let tries = 1; ; tries++) try { return await this.step({ do: 'wait' }, 40) } catch (e) { if (e.code !== 'offline' || tries > 4) throw e; await new Promise(r => setTimeout(r, 1000)) } }
  async forget() { try { await this.step({ do: 'forget' }, 5) } catch {} }
}

export class Session {
  static async start(base, secret, seconds = 10) {
    const s = new Session(), kem = ml_kem768.keygen(), xs = x25519.utils.randomSecretKey(), x = x25519.getPublicKey(xs)
    // Says which TV this is, to the server alone, and is different for every session
    const tag = expand(secret, A('zest/2 device tag', x)).slice(0, 16), start = H('zest/2 start', ALG, tag, x, kem.publicKey)
    const k = await cipher(expand(extract('zest/2 start', secret), join('zest/2 start', start)))
    const r = await post(base + '/v2/session', { v: 2, alg: ALG, tag: b64(tag), x: b64(x), ek: b64(kem.publicKey), payload: b64(await k.seal(ZERO, A('zest/2 start', start), pad({}))) }, seconds)
    s.base = base; s.seq = 0
    try { return await s.agree(r, { start, secret, xs, kem: kem.secretKey }) } catch { throw new Problem('refused') }  // whatever answered does not know the secret
  }
  async agree(r, m) {
    this.sid = sized(r.sid, 16); const sx = sized(r.x, 32), ct = sized(r.ct, 1088)
    const th = H('zest/2 session transcript', m.start, this.sid, sx, ct), prk = extract(m.secret, join(ml_kem768.decapsulate(ct, m.kem), x25519.getSharedSecret(m.xs, sx))), key = l => expand(prk, join('zest/2 session ' + l, th))
    this.hello = parse(await (await cipher(key('reply'))).open(ZERO, A('zest/2 start reply', th), raw(r.payload)))
    this.out = await cipher(key('client')); this.in = await cipher(key('server')); return this
  }
  async message(label, method, params) { const seq = this.seq++; return { v: 2, sid: b64(this.sid), seq, payload: b64(await this.out.seal(nonce(seq), A(label, ALG, this.sid, u64(seq)), pad({ method, params }))) } }
  async read(seq, j) {
    let o
    try { o = parse(await this.in.open(nonce(j.n), A('zest/2 message reply', ALG, this.sid, u64(seq), u64(j.n)), raw(j.payload))) } catch { throw new Problem('refused') }
    if (o.error) throw new Problem(o.error.code)
    return o.result
  }
  async ask(method, params = {}) { const m = await this.message('zest/2 message', method, params); return this.read(m.seq, await post(this.base + '/v2/message', m, 30)) }
  async media(method, params) {
    const m = await this.message('zest/2 media', method, params), r = await post(this.base + '/v2/media', m, 60, async r => (r.headers.get('Content-Type') || '').startsWith('application/json') ? r.json() : new Uint8Array(await r.arrayBuffer()))
    return r instanceof Uint8Array ? this.bytes(m.seq, r) : this.read(m.seq, r)
  }
  async bytes(seq, b) {
    if (b.length < 24) throw new Problem('refused')
    const n = new DataView(b.buffer, b.byteOffset).getUint32(0) * 2 ** 32 + new DataView(b.buffer, b.byteOffset).getUint32(4)
    try { return await this.in.open(nonce(n), A('zest/2 media reply', ALG, this.sid, u64(seq), u64(n)), b.subarray(8)) } catch { throw new Problem('refused') }
  }
}

// The registration service, which knows where a server is under an ID made from the email and code. It cannot read the address.
const SERVICE = 'https://registration.zestdeck.com'
export async function registered(lookup, record, service = window.ZEST_SERVICE || SERVICE) {
  const about = await (await fetch(service + '/v1/key', { cache: 'no-store', credentials: 'omit', referrer: '' })).json(); if (about.alg !== ALG) throw new Problem('bad')
  const theirs = sized(about.x, 32), ek = raw(about.ek), xs = x25519.utils.randomSecretKey(), x = x25519.getPublicKey(xs), { cipherText, sharedSecret } = ml_kem768.encapsulate(ek)
  const th = H('zest/1 central', ALG, about.key, theirs, ek, x, cipherText), prk = extract('zest/1 central', join(sharedSecret, x25519.getSharedSecret(xs, theirs))), key = l => cipher(expand(prk, join('zest/1 central ' + l, th)))
  const ask = text.encode(JSON.stringify({ do: 'locate', body: { lookup_id: lookup } })), padded = new Uint8Array(1024).fill(32); padded.set(ask)
  const r = await post(service + '/v1/message', { v: 1, alg: ALG, key: about.key, x: b64(x), ct: b64(cipherText), payload: b64(await (await key('request')).seal(ZERO, bytes('zest/1 central request'), padded)) }, 10)
  const said = parse(await (await key('reply')).open(ZERO, bytes('zest/1 central reply'), raw(r.payload))); if (said.status !== 200) throw new Problem('bad')
  const b = sized(said.body.record, 1072), k = await cipher(expand(raw(record), join('zest/1 address', b.subarray(0, 32))))
  return parse(await k.open(ZERO, bytes('zest/1 address'), b.subarray(32)))
}

// Pictures and subtitles come with their length in front and zeros after, so that their size does not give the title away.
function unpad(b) { const n = b.length < 4 ? -1 : new DataView(b.buffer, b.byteOffset).getUint32(0); if (n < 0 || n > b.length - 4) throw new Problem('bad'); return b.subarray(4, 4 + n) }
/** A paired server. Makes a new session when it needs one. `keep` is called when something worth saving has changed. */
export class Server {
  constructor(saved, keep = () => {}) { this.saved = saved; this.keep = keep; this.session = null; this.going = null; this.who = null }
  bases() { return [...new Set([this.saved.last, this.saved.address && baseOf(this.saved.address), ...(this.saved.places || []).map(placeOf)].filter(Boolean))] }
  connect() {
    if (this.session) return Promise.resolve(this.session)
    if (!this.going) { this.going = this.open(); const done = () => { this.going = null }; this.going.then(done, done) }
    return this.going
  }
  async open() {
    const secret = raw(this.saved.secret), all = this.bases()
    // All at once, and the first that is the right server wins. A refusal says more than an address that does not answer.
    const s = await new Promise((ok, no) => {
      let left = 1, last = new Problem('offline'), done = false, asked = false
      const lost = e => { if (e && e.code !== 'offline') last = e; if (--left === 1 && !asked) look(); if (!left) no(last) }, go = b => { left++; Session.start(b, secret).then(s => { done = true; ok(s) }, lost) }
      // Where it is registered, if none of the known addresses answers soon.
      const look = async () => { if (asked || done) return; asked = true; try { if (this.saved.lookup) (await registered(this.saved.lookup, this.saved.record)).map(placeOf).filter(b => !all.includes(b)).forEach(go) } catch {} lost() }
      all.forEach(go); setTimeout(look, all.length ? 1500 : 0)
    })
    const { places, lookup, record } = s.hello
    this.saved.last = s.base; if (places && places.length) this.saved.places = places
    if (lookup && record) { this.saved.lookup = lookup; this.saved.record = record }
    this.keep(this.saved)
    if (this.who) try { await s.ask('profile.use', this.who) } catch (e) { if (['offline', 'refused'].includes(e.code)) throw e }  // with a new PIN, the next request says to choose again
    return this.session = s
  }
  async try(f) {
    const s = await this.connect()
    try { return await f(s) } catch (e) {
      if (!['offline', 'refused'].includes(e.code)) throw e
      if (this.session === s) this.session = null  // it ended, or the connection was lost: once more with a new one
      return f(await this.connect())
    }
  }
  ask(method, params) { return this.try(s => s.ask(method, params)) }
  media(method, params) { return this.try(s => s.media(method, params)) }
  async use(profile, pin = '') { await this.ask('profile.use', { profile, pin }); this.who = { profile, pin } }
  leave() { this.who = null; this.session = null }
  /** A whole picture or subtitle file, which comes in parts. */
  async file(method, params) {
    const parts = []; let at = 0
    for (;;) { const p = unpad(await this.media(method, { ...params, offset: at })); parts.push(p); at += p.length; if (p.length < (1 << 20) - 4 || at > 40 << 20) return join(...parts) }
  }
  async list() {
    const all = { libraries: [], items: [], continue: [] }; let offset = 0
    for (;;) {
      const p = await this.ask('library.list', { offset })
      if (!offset) { all.libraries = p.libraries; all.continue = p.continue || [] }
      all.items.push(...p.items); if (p.next == null || p.next <= offset) return all; offset = p.next
    }
  }
}
