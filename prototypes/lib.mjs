// The key schedule of docs/PROTOCOL-2.md on Node's own cryptography, for the test server.
import { createCipheriv, createDecipheriv, createHash, createHmac, timingSafeEqual } from 'node:crypto'
export const FULL = 'X25519-MLKEM768/AES-256-GCM', BASIC = 'PSK/AES-256-CBC-HMAC-SHA-256'
const B = x => typeof x === 'string' ? Buffer.from(x) : Buffer.from(x)
export const u64 = n => { const b = Buffer.alloc(8); b.writeBigUInt64BE(BigInt(n)); return b }
export const A = (...a) => Buffer.concat(a.flatMap(x => { const b = B(x), l = Buffer.alloc(4); l.writeUInt32BE(b.length); return [l, b] }))
export const H = (...a) => createHash('sha256').update(A(...a)).digest()
export const extract = (salt, ikm) => createHmac('sha256', B(salt)).update(ikm).digest()
export function expand(prk, info, n = 32) {
  let out = Buffer.alloc(0), t = Buffer.alloc(0)
  for (let i = 1; out.length < n; i++) { t = createHmac('sha256', prk).update(t).update(B(info)).update(Buffer.from([i])).digest(); out = Buffer.concat([out, t]) }
  return out.subarray(0, n)
}
export const pad = j => { const s = JSON.stringify(j); let n = 256; while (n < Buffer.byteLength(s)) n *= 2; return Buffer.concat([Buffer.from(s), Buffer.alloc(n - Buffer.byteLength(s), 32)]) }
const nonce = n => Buffer.concat([Buffer.alloc(4), u64(n)])
// Full devices use AES-GCM. Basic ones use AES-CBC, then an HMAC over everything: a 64-byte key, half for each.
export const size = alg => alg === FULL ? 32 : 64
export function seal(alg, key, n, aad, plain) {
  if (alg === FULL) { const c = createCipheriv('aes-256-gcm', key, nonce(n)); c.setAAD(aad); return Buffer.concat([c.update(plain), c.final(), c.getAuthTag()]) }
  const mac = key.subarray(32), iv = createHmac('sha256', mac).update(A('zest/2 iv')).update(aad).digest().subarray(0, 16), c = createCipheriv('aes-256-cbc', key.subarray(0, 32), iv)
  const body = Buffer.concat([c.update(plain), c.final()])
  return Buffer.concat([body, createHmac('sha256', mac).update(aad).update(body).digest()])
}
export function open(alg, key, n, aad, sealed) {
  if (alg === FULL) { const d = createDecipheriv('aes-256-gcm', key, nonce(n)); d.setAAD(aad); d.setAuthTag(sealed.subarray(-16)); return Buffer.concat([d.update(sealed.subarray(0, -16)), d.final()]) }
  const mac = key.subarray(32), body = sealed.subarray(0, -32), tag = createHmac('sha256', mac).update(aad).update(body).digest()
  if (sealed.length < 48 || !timingSafeEqual(tag, sealed.subarray(-32))) throw Error('refused')
  const iv = createHmac('sha256', mac).update(A('zest/2 iv')).update(aad).digest().subarray(0, 16), d = createDecipheriv('aes-256-cbc', key.subarray(0, 32), iv)
  return Buffer.concat([d.update(body), d.final()])
}
export const startHash = (alg, device, x, ek) => H('zest/2 start', alg, device, x, ek)
export const startKey = (alg, secret, start) => expand(extract('zest/2 start', secret), Buffer.concat([B('zest/2 start'), start]), size(alg))
export function sessionKeys(alg, secret, shared, start, sid, x, ct) {
  const th = H('zest/2 session transcript', start, sid, x, ct), prk = extract(secret, shared), k = l => expand(prk, Buffer.concat([B('zest/2 session ' + l), th]), size(alg))
  return { th, client: k('client'), server: k('server'), reply: k('reply') }
}
