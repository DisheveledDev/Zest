// The app's side of docs/PROTOCOL-2.md for a browser. AES comes from the browser if it allows that, and from JavaScript if not.
import { ml_kem768 } from '@noble/post-quantum/ml-kem.js'
import { x25519 } from '@noble/curves/ed25519.js'
import { sha256 } from '@noble/hashes/sha2.js'
import { hmac } from '@noble/hashes/hmac.js'
import { gcm } from '@noble/ciphers/aes.js'
const ALG = 'X25519-MLKEM768/AES-256-GCM', text = new TextEncoder()
export const subtle = (window.crypto || {}).subtle
export const b64 = b => { let s = ''; for (let i = 0; i < b.length; i += 8192) s += String.fromCharCode.apply(null, b.subarray(i, i + 8192)); return btoa(s) }
export const raw = s => Uint8Array.from(atob(s), c => c.charCodeAt(0))
const bytes = x => typeof x === 'string' ? text.encode(x) : x
export const join = (...a) => { const p = a.map(bytes), o = new Uint8Array(p.reduce((n, x) => n + x.length, 0)); let i = 0; for (const x of p) { o.set(x, i); i += x.length } return o }
const u32 = n => new Uint8Array([n >>> 24, n >>> 16, n >>> 8, n]), u64 = n => join(u32(Math.floor(n / 2 ** 32)), u32(n >>> 0))
const A = (...a) => join(...a.reduce((o, x) => { const b = bytes(x); o.push(u32(b.length), b); return o }, []))
const H = (...a) => sha256(A(...a)), extract = (salt, ikm) => hmac(sha256, bytes(salt), ikm), expand = (prk, info) => hmac(sha256, prk, join(info, new Uint8Array([1])))
const nonce = n => join(new Uint8Array(4), u64(n)), ZERO = new Uint8Array(12)
const pad = j => { const s = text.encode(JSON.stringify(j)); let n = 256; while (n < s.length) n *= 2; const o = new Uint8Array(n).fill(32); o.set(s); return o }
const parse = b => JSON.parse(new TextDecoder().decode(b))
export async function cipher(key, native = !!subtle) {
  if (!native) return { seal: async (n, aad, p) => gcm(key, n, aad).encrypt(p), open: async (n, aad, c) => gcm(key, n, aad).decrypt(c) }
  const k = await subtle.importKey('raw', key, 'AES-GCM', false, ['encrypt', 'decrypt'])
  return { seal: async (n, aad, p) => new Uint8Array(await subtle.encrypt({ name: 'AES-GCM', iv: n, additionalData: aad }, k, p)), open: async (n, aad, c) => new Uint8Array(await subtle.decrypt({ name: 'AES-GCM', iv: n, additionalData: aad }, k, c)) }
}
const post = async (url, j) => { const r = await fetch(url, { method: 'POST', body: JSON.stringify(j) }); if (!r.ok) throw Error('refused'); return r }
export class Session {
  constructor(base, device, secret) { Object.assign(this, { base, device: raw(device), secret: raw(secret), seq: 0, times: {} }) }
  async start() {
    const t0 = performance.now(), kem = ml_kem768.keygen(), t1 = performance.now(), xs = x25519.utils.randomSecretKey(), x = x25519.getPublicKey(xs)
    const start = H('zest/2 start', ALG, this.device, x, kem.publicKey), k = await cipher(expand(extract('zest/2 start', this.secret), join('zest/2 start', start)))
    const m = { v: 2, alg: ALG, device: b64(this.device), x: b64(x), ek: b64(kem.publicKey), payload: b64(await k.seal(ZERO, A('zest/2 start', start), pad({}))) }
    const t2 = performance.now(), r = await (await post(this.base + '/v2/session', m)).json(), t3 = performance.now()
    this.sid = raw(r.sid); const ct = raw(r.ct), sx = raw(r.x), shared = join(ml_kem768.decapsulate(ct, kem.secretKey), x25519.getSharedSecret(xs, sx))
    const th = H('zest/2 session transcript', start, this.sid, sx, ct), prk = extract(this.secret, shared), key = l => expand(prk, join('zest/2 session ' + l, th))
    this.hello = parse(await (await cipher(key('reply'))).open(ZERO, A('zest/2 start reply', th), raw(r.payload)))
    this.out = await cipher(key('client')); this.in = await cipher(key('server'))
    this.times = { kemKeys: Math.round(t1 - t0), network: Math.round(t3 - t2), total: Math.round(performance.now() - t0) }
    return this
  }
  async send(path, label, method, params) {
    const seq = this.seq++, payload = b64(await this.out.seal(nonce(seq), A(label, ALG, this.sid, u64(seq)), pad({ method, params })))
    return [seq, await post(this.base + path, { v: 2, sid: b64(this.sid), seq, payload })]
  }
  async ask(method, params = {}) {
    const [seq, r] = await this.send('/v2/message', 'zest/2 message', method, params), j = await r.json()
    const o = parse(await this.in.open(nonce(j.n), A('zest/2 message reply', ALG, this.sid, u64(seq), u64(j.n)), raw(j.payload)))
    if (o.error) throw Error(o.error.code); return o.result
  }
  async media(method, params) {
    const [seq, r] = await this.send('/v2/media', 'zest/2 media', method, params), b = new Uint8Array(await r.arrayBuffer()), t = performance.now()
    const v = new DataView(b.buffer), n = v.getUint32(0) * 2 ** 32 + v.getUint32(4), o = await this.in.open(nonce(n), A('zest/2 media reply', ALG, this.sid, u64(seq), u64(n)), b.subarray(8))
    this.times.decrypt = (this.times.decrypt || 0) + performance.now() - t; this.times.bytes = (this.times.bytes || 0) + o.length
    return o
  }
}
