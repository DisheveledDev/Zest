// Opens the session, basic and Roku address examples with the test server's own code, which shares nothing with the script that made them.
import { readFileSync } from 'node:fs'; import assert from 'node:assert'
import { A, BASIC, FULL, expand, extract, open, sessionKeys, startHash, startKey, u64 } from './lib.mjs'
import { ml_kem768 } from '@noble/post-quantum/ml-kem.js'; import { x25519 } from '@noble/curves/ed25519.js'
const e = JSON.parse(readFileSync(new URL('../docs/protocol-2-examples.json', import.meta.url))), b = s => Buffer.from(s, 'base64'), j = x => JSON.parse(x), none = Buffer.alloc(0)
for (const [name, alg] of [['session', FULL], ['basic', BASIC]]) {
  const s = e[name], full = alg === FULL, secret = full ? b(s.device_secret) : expand(extract('zest/2 one-time code', Buffer.from(s.one_time_code.replaceAll('-', ''))), 'zest/2 secret')
  const start = startHash(alg, b(s.start.device), b(full ? s.start.x : s.start.nonce), full ? b(s.start.ek) : none), r = s.start_reply, sid = b(r.sid)
  assert.deepEqual(j(open(alg, startKey(alg, secret, start), 0, A('zest/2 start', start), b(s.start.payload))), {})
  const shared = full ? Buffer.concat([ml_kem768.decapsulate(b(r.ct), ml_kem768.keygen(b(s.client_mlkem_seed)).secretKey), x25519.getSharedSecret(b(s.client_x25519_private), b(r.x))]) : Buffer.concat([b(s.start.nonce), b(r.nonce)])
  const k = sessionKeys(alg, secret, shared, start, sid, b(full ? r.x : r.nonce), full ? b(r.ct) : none)
  assert.deepEqual(j(open(alg, k.reply, 0, A('zest/2 start reply', k.th), b(r.payload))), s.start_reply_opens_to)
  assert.deepEqual(j(open(alg, k.client, 0, A('zest/2 message', alg, sid, u64(0)), b(s.request.payload))), s.request_opens_to)
  assert.deepEqual(j(open(alg, k.server, 0, A('zest/2 message reply', alg, sid, u64(0), u64(0)), b(s.reply.payload))), s.reply_opens_to)
  const m = b(s.media_reply_body); assert.equal(open(alg, k.server, 1, A('zest/2 media reply', alg, sid, u64(1), u64(1)), m.subarray(8)).toString(), s.media_reply_opens_to)
  const bad = b(s.request.payload); bad[3] ^= 1; assert.throws(() => open(alg, k.client, 0, A('zest/2 message', alg, sid, u64(0)), bad))
  console.log('ok', name)
}
const a = e.basic_address, r = b(a.record); assert.equal(r.length, 1072)
assert.deepEqual(j(open(BASIC, expand(b(a.record_key), Buffer.concat([Buffer.from('zest/2 address'), r.subarray(0, 32)]), 64), 0, A('zest/2 address'), r.subarray(32))), a.record_opens_to); console.log('ok Roku address')
