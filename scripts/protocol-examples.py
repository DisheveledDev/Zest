#!/usr/bin/env python3
"""Works through docs/PROTOCOL-2.md with fixed inputs, checks each step from the other side and prints the results as JSON.
Needs: pip install cryptography. Usage: scripts/protocol-examples.py > new.json, then move it to docs/protocol-2-examples.json
ML-KEM ciphertexts are random, so the ones already in that file are used again and the examples stay the same.
Everything here is made up. Never use these keys, and never use fixed keys or nonces in a real client."""
import base64, hashlib, hmac, json, os, sys
from cryptography.hazmat.primitives.asymmetric.mlkem import MLKEM768PrivateKey
from cryptography.hazmat.primitives.asymmetric.x25519 import X25519PrivateKey, X25519PublicKey
from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes
from cryptography.hazmat.primitives.ciphers.aead import AESGCM
from cryptography.hazmat.primitives.kdf.argon2 import Argon2id

RAW = lambda k: k.public_key().public_bytes_raw()
b64 = lambda b: base64.b64encode(b).decode()
u32, u64 = lambda n: n.to_bytes(4, "big"), lambda n: n.to_bytes(8, "big")
LP = lambda x: u32(len(x)) + x
raw = lambda x: x.encode() if isinstance(x, str) else x
H = lambda *a: hashlib.sha256(b"".join(LP(raw(x)) for x in a)).digest()
extract = lambda salt, ikm: hmac.new(raw(salt), ikm, hashlib.sha256).digest()
def expand(prk, info, n=32):
    out = t = b""
    while len(out) < n: t = hmac.new(prk, t + raw(info) + bytes([len(out) // 32 + 1]), hashlib.sha256).digest(); out += t
    return out[:n]
fixed = lambda name, n=32: expand(hashlib.sha256(b"zest example").digest(), name, n)  # stands in for random bytes
aad = lambda *a: b"".join(LP(raw(x)) for x in a)
ZERO = bytes(12)
nonce = lambda n: bytes(4) + u64(n)
def pad(j):
    s = json.dumps(j, separators=(",", ":")).encode(); n = 256
    while n < len(s): n *= 2
    return s + b" " * (n - len(s))
def seal(key, n, a, plain):
    c = AESGCM(key).encrypt(n, plain, a)
    assert AESGCM(key).decrypt(n, c, a) == plain
    return c

def seal_basic(key, n, a, plain):  # AES-256-CBC, then an HMAC over everything. n is not used: it is already part of a
    enc, mac = key[:32], key[32:]
    iv = hmac.new(mac, aad("zest/2 iv") + a, hashlib.sha256).digest()[:16]
    c = Cipher(algorithms.AES(enc), modes.CBC(iv)).encryptor(); fill = 16 - len(plain) % 16
    body = c.update(plain + bytes([fill]) * fill) + c.finalize()
    return body + hmac.new(mac, a + body, hashlib.sha256).digest()

out = {"about": "Worked examples for docs/PROTOCOL-2.md, made by scripts/protocol-examples.py. Binary values are base64. All of it is made up."}

# 1. The private code
email, code = "tester@example.com", "lantern harbour velvet"
root = Argon2id(salt=hashlib.sha256(b"zest-v1" + email.encode()).digest(), length=32, iterations=3, lanes=1, memory_cost=65536).derive(code.encode())
prk = extract("zest/1 root", root)
lookup, record_key, pairing = (expand(prk, "zest/1 " + x) for x in ("lookup", "record", "pairing"))
pair_key = expand(pairing, "zest/2 pair")
salt = fixed("record salt")
places = json.dumps([{"host": "203.0.113.7", "port": 42420}, {"host": "192.168.1.20", "port": 42420}], separators=(",", ":")).encode()
record = salt + seal(expand(record_key, b"zest/1 address" + salt), ZERO, b"zest/1 address", places + b" " * (1024 - len(places)))
assert len(record) == 1072
out["private_code"] = {"email": email, "code": code, "root": b64(root), "lookup_id": b64(lookup), "record_key": b64(record_key), "pairing_key": b64(pairing), "pair_key": b64(pair_key), "record": b64(record), "record_opens_to": json.loads(places)}

try: OLD = json.load(open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "../docs/protocol-2-examples.json")))
except FileNotFoundError: OLD = None
def exchange(name):
    x, k = X25519PrivateKey.from_private_bytes(fixed(name + " client x25519")), MLKEM768PrivateKey.from_seed_bytes(fixed(name + " client mlkem", 64))
    xs = X25519PrivateKey.from_private_bytes(fixed(name + " server x25519"))
    ek = RAW(k)
    if OLD: ct = base64.b64decode(OLD["pairing" if name == "pair" else name]["start_reply"]["ct"]); kem = k.decapsulate(ct)
    else:
        kem, ct = k.public_key().encapsulate()
        assert k.decapsulate(ct) == kem
    dh = xs.exchange(X25519PublicKey.from_public_bytes(RAW(x)))
    assert dh == x.exchange(X25519PublicKey.from_public_bytes(RAW(xs)))
    return {"x_c": RAW(x), "ek": ek, "x_s": RAW(xs), "ct": ct, "secret": kem + dh, "mlkem_seed": fixed(name + " client mlkem", 64), "x25519_private": fixed(name + " client x25519")}

# 2. Pairing
FULL, BASIC = "X25519-MLKEM768/AES-256-GCM", "PSK/AES-256-CBC-HMAC-SHA-256"
e = exchange("pair"); pair = fixed("pair id", 16); n_c, n_s = fixed("pair nonce c"), fixed("pair nonce s"); commit = H("zest/2 commit", n_c)
th = H("zest/2 pair transcript", FULL, e["x_c"], e["ek"], commit, pair, e["x_s"], e["ct"], n_s)
prk = extract(pair_key, e["secret"])
k_c, k_s = expand(prk, b"zest/2 pair client" + th), expand(prk, b"zest/2 pair server" + th)
number = int.from_bytes(H("zest/2 number", th, n_c)[:8], "big") % 1_000_000
device, secret = fixed("device number", 16), fixed("device secret")
ask = {"nonce": b64(n_c), "name": "Living room", "kind": "webos"}
given = {"status": "approved", "alone": False, "device": b64(device), "secret": b64(secret)}
out["pairing"] = {"start": {"v": 2, "alg": FULL, "x": b64(e["x_c"]), "ek": b64(e["ek"]), "commit": b64(commit)},
    "start_reply": {"v": 2, "pair": b64(pair), "x": b64(e["x_s"]), "ct": b64(e["ct"]), "nonce": b64(n_s)},
    "client_x25519_private": b64(e["x25519_private"]), "client_mlkem_seed": b64(e["mlkem_seed"]), "mlkem_secret_then_x25519_secret": b64(e["secret"]),
    "transcript": b64(th), "client_key": b64(k_c), "server_key": b64(k_s), "number_shown": f"{number:06d}",
    "proof": {"v": 2, "pair": b64(pair), "seq": 0, "payload": b64(seal(k_c, nonce(0), aad("zest/2 pair", pair, u64(0)), pad(ask)))}, "proof_opens_to": ask,
    "last_reply": {"v": 2, "seq": 1, "n": 1, "payload": b64(seal(k_s, nonce(1), aad("zest/2 pair reply", pair, u64(1), u64(1)), pad(given)))}, "last_reply_opens_to": given}

# 3. A session, then a request and a piece of video
def talk(alg, sid, k_c, k_s, seal=seal):
    ask, answer, want, video = {"method": "library.list", "params": {"offset": 0}}, {"result": {"libraries": [], "items": [], "next": None}}, {"method": "media.read", "params": {"item": "abc", "offset": 0, "length": 1048576}}, b"(the bytes of the video file)"
    return {"request": {"v": 2, "sid": b64(sid), "seq": 0, "payload": b64(seal(k_c, nonce(0), aad("zest/2 message", alg, sid, u64(0)), pad(ask)))}, "request_opens_to": ask,
        "reply": {"v": 2, "seq": 0, "n": 0, "payload": b64(seal(k_s, nonce(0), aad("zest/2 message reply", alg, sid, u64(0), u64(0)), pad(answer)))}, "reply_opens_to": answer,
        "media_request": {"v": 2, "sid": b64(sid), "seq": 1, "payload": b64(seal(k_c, nonce(1), aad("zest/2 media", alg, sid, u64(1)), pad(want)))}, "media_request_opens_to": want,
        "media_reply_body": b64(u64(1) + seal(k_s, nonce(1), aad("zest/2 media reply", alg, sid, u64(1), u64(1)), video)), "media_reply_opens_to": video.decode()}
e = exchange("session"); sid = fixed("session id", 16); first = {"places": [], "lookup": b64(lookup), "record": b64(record_key)}
tag = expand(secret, aad("zest/2 device tag", e["x_c"]), 16); start = H("zest/2 start", FULL, tag, e["x_c"], e["ek"]); k_start = expand(extract("zest/2 start", secret), b"zest/2 start" + start)
th = H("zest/2 session transcript", start, sid, e["x_s"], e["ct"]); prk = extract(secret, e["secret"])
k_c, k_s, k_r = (expand(prk, raw("zest/2 session " + x) + th) for x in ("client", "server", "reply"))
out["session"] = {"device": b64(device), "device_secret": b64(secret),
    "start": {"v": 2, "alg": FULL, "tag": b64(tag), "x": b64(e["x_c"]), "ek": b64(e["ek"]), "payload": b64(seal(k_start, ZERO, aad("zest/2 start", start), pad({})))},
    "start_reply": {"v": 2, "sid": b64(sid), "x": b64(e["x_s"]), "ct": b64(e["ct"]), "payload": b64(seal(k_r, ZERO, aad("zest/2 start reply", th), pad(first)))}, "start_reply_opens_to": first,
    "client_x25519_private": b64(e["x25519_private"]), "client_mlkem_seed": b64(e["mlkem_seed"]), "mlkem_secret_then_x25519_secret": b64(e["secret"]),
    "start_hash": b64(start), "start_key": b64(k_start), "transcript": b64(th), "client_key": b64(k_c), "server_key": b64(k_s), "reply_key": b64(k_r), **talk(FULL, sid, k_c, k_s)}

# 4. The simpler kind, for a device that has AES-CBC and SHA-256 but no key exchange
typed = "K7MQ-2XRD-9TPA-HW4E-C6NV"; plain = typed.replace("-", "")
first_secret = expand(extract("zest/2 one-time code", plain.encode()), "zest/2 secret"); dev = expand(extract("zest/2 one-time code", plain.encode()), "zest/2 device", 16)
n_c, n_s, sid = fixed("basic nonce c"), fixed("basic nonce s"), fixed("basic session id", 16)
tag = expand(first_secret, aad("zest/2 device tag", n_c), 16); start = H("zest/2 start", BASIC, tag, n_c, b""); k_start = expand(extract("zest/2 start", first_secret), b"zest/2 start" + start, 64)
th = H("zest/2 session transcript", start, sid, n_s, b""); prk = extract(first_secret, n_c + n_s)
k_c, k_s, k_r = (expand(prk, raw("zest/2 session " + x) + th, 64) for x in ("client", "server", "reply"))
fresh = fixed("basic fresh secret"); find, find_key = fixed("basic lookup"), fixed("basic record key")
told = {"places": [], "lookup": b64(find), "record": b64(find_key), "device": b64(fixed("basic device number", 16)), "secret": b64(fresh)}
out["basic"] = {"one_time_code": typed, "first_device": b64(dev), "first_secret": b64(first_secret),
    "start": {"v": 2, "alg": BASIC, "tag": b64(tag), "nonce": b64(n_c), "payload": b64(seal_basic(k_start, ZERO, aad("zest/2 start", start), pad({})))},
    "start_reply": {"v": 2, "sid": b64(sid), "nonce": b64(n_s), "payload": b64(seal_basic(k_r, ZERO, aad("zest/2 start reply", th), pad(told)))}, "start_reply_opens_to": told,
    "start_hash": b64(start), "start_key": b64(k_start), "transcript": b64(th), "client_key": b64(k_c), "server_key": b64(k_s), "reply_key": b64(k_r),
    "secret_after_the_next_session": b64(expand(fresh, "zest/2 next")), **talk(BASIC, sid, k_c, k_s, seal_basic)}
salt = fixed("basic record salt")
record = salt + seal_basic(expand(find_key, b"zest/2 address" + salt, 64), ZERO, aad("zest/2 address"), places + b" " * (1000 - len(places)))
assert len(record) == 1072
out["basic_address"] = {"lookup_id": b64(find), "record_key": b64(find_key), "record": b64(record), "record_opens_to": json.loads(places)}
some = fixed("a small picture", 40); out["padded_file"] = {"data": b64(some), "padded_size": 32768, "starts_with": b64(u32(len(some)) + some)}
json.dump(out, sys.stdout, indent=1); print()
