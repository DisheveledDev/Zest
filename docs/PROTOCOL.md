# Zest protocol, version 1

Status: implemented. **Not yet independently reviewed.** Remote access puts it on the internet, so that is off until someone turns it on.

`LP(x)` is a 4-byte big-endian length followed by `x`. `H(a, b, ...)` is SHA-256 over `LP(a) || LP(b) || ...`.
Labels are ASCII. Binary values in JSON are standard base64.

## Frames

`u32 length (big endian) || u8 type || body`, where length covers type and body.
Types: 1 handshake, 2 API, 3 media. Limits: 64 KiB until the client is authenticated, then 2 MiB.

## Keys from the email and code

- email: trimmed, ASCII lower case. Code: trimmed, runs of spaces collapsed; if only digits, spaces and hyphens, separators are removed.
- `root = Argon2id(code, salt = SHA-256("zest-v1" || email), t=3, m=64 MiB, p=1, 32 bytes)`
- `prk = HKDF-Extract("zest/1 root", root)`; `lookup_id`, `record_key`, `pairing_key` = HKDF-Expand with info `zest/1 lookup`, `zest/1 record`, `zest/1 pairing`.

The server stores these derived keys, never the code or email.

## Identities

Each side has an Ed25519 and an ML-DSA-65 key. Both signatures must verify.
Fingerprint: `fp = H("zest/1 identity", ed25519_pub, mldsa65_pub)`.

## Handshake

`alg` = `X25519-MLKEM768/AES-256-GCM`. `mode` is `pair` or `device`. The pre-shared key `psk` is `pairing_key` for
`pair`, or the random 256-bit `access_key` issued when a device is approved for `device`.

1. Client: `{v, alg, mode, x, ek, commit}`: fresh X25519 and ML-KEM-768 public keys, and `commit = H("zest/1 commit", nonce_c, fp_c)`.
2. Server: `{v, alg, sid, x, ct, payload}`. Payload: `{ed, mldsa, nonce, sig_ed, sig_mldsa}`.
3. Client: `{v, sid, payload}`. Payload as above, plus `name`.

```
th    = H("zest/1 transcript", alg, mode, x_c, ek, commit, sid, x_s, ct)
prk   = HKDF-Extract(psk, mlkem_secret || x25519_secret)
hs_s  = HKDF-Expand(prk, "zest/1 hs server" || th)
hs_c  = HKDF-Expand(prk, "zest/1 hs client" || th)
th2   = H("zest/1 session", th, fp_s, nonce_s, fp_c, nonce_c)
app_s = HKDF-Expand(prk, "zest/1 app server" || th2)
app_c = HKDF-Expand(prk, "zest/1 app client" || th2)
number = first 8 bytes of H("zest/1 sas", th2), big endian, mod 1,000,000
```

Server signs `LP("zest/1 server auth") || LP(th) || LP(fp_s) || LP(nonce_s)`.
Client signs `LP("zest/1 client auth") || LP(th) || LP(fp_s) || LP(nonce_s) || LP(fp_c) || LP(nonce_c)`.
Handshake payloads use AES-256-GCM, a zero nonce (each key encrypts once) and AAD `LP("zest/1 hs server" or "zest/1 hs client") || LP(sid)`.

The commitment stops someone in the middle, even with the code, from searching for a matching verification number.
In `device` mode the client also requires `fp_s` to equal the fingerprint saved at pairing.

## After the handshake

Each direction has its own key and a sequence number starting at 0. The receiver accepts only the next number.
GCM nonce: 4 zero bytes, then the 8-byte sequence number. API and media frames share the counter.

- API: `{v, alg, sid, seq, payload}`, AAD `LP("zest/1 api") || LP(alg) || LP(sid) || LP(u64 seq)`.
  Plaintext JSON is padded with trailing spaces to a power of two, at least 256 bytes.
- Media: `u64 seq || ciphertext`, AAD `LP("zest/1 media") || LP(sid) || LP(u64 seq)`.
  Plaintext: `u32 request id || u64 offset || data`.

The server's first message is `{"event":"session","status":...}`: `pending`, `approved` or `denied`.
A `pending` connection stays open until a decision. `approved` after pairing includes `access_key`.
`approved` also says how to find the server from outside: `places`, a list of `{host, port}`, empty while remote access is off. On a normal connection it adds `lookup` and `record`, base64, which change with the private code. A client replaces what it had saved with these, so a device that connects after the code changes can go on finding the server without being given the new code.
Every pairing uses a new identity, so a client treats `approved` without an earlier `pending` as an error. After approval it asks the person whether the server showed the same number, and saves nothing until they say yes.
If the server approves devices by itself, it still sends `pending` first, and `approved` has `alone: true`. Nobody was looking at the number, so the client asks whether the person expected that instead.

Requests are `{id, method, params}`; replies are `{id, result}` or `{id, error: {code, message}}`.

| Method | Parameters | Result |
|---|---|---|
| `profile.list` | | `profiles: [{id, name, pin, history, unlimited, next_episode, audio, subtitles, layout}]`, `current`, or null, and `layout`: what profiles that have not chosen one use. A profile's `audio` and `subtitles` are the languages to start with, or empty. `subtitles` can also be `off`. Its `layout` is `library`, `categories` or empty. Servers up to 0.1.2 leave these out. `pin` says whether one is needed. `next_episode` says whether the client may go on to the next episode when one ends; servers up to 0.1.2 leave it out, which means yes |
| `profile.use` | `profile, pin` | Empty. Lasts until the connection closes |
| `profile.set` | Any of `audio, subtitles, layout` | Empty. Changes them for the profile in use, and nothing else about it |
| `category.list` | | `genre`, `actor` and `age`: `[{name, count, item}]`, where `item` is one of its titles, and `best`: how many titles are among the highest rated |
| `category.get` | `kind`: `genre`, `actor`, `age` or `best`, and `name`, which is empty for `best` | `items`: up to 5,000 item IDs. One episode stands for a whole series |
| `library.list` | `offset` | `libraries`, `items`, and `next`: the offset of the next page, or null. The first page has `continue`: item IDs to carry on with. Items that were started have `position`, `duration` and `watched`. `last` is the last episode in a file with several, or 0. `kind` is `films`, `tv` or `home`. `unidentified` counts what `identify.list` holds |
| `identify.list` | | `videos`: up to 200 that Zest is unsure about, `[{item, file, folder, library, kind, title, show, year, season, episode, reason, together, nearby}]`, and `total` |
| `identify.suggest` | `item`, and optionally `kind` and `query` | `guess: {kind, title, year, season, episode, last}`, `file`, the search as understood (`title, year`), `online`, `trouble` if a search failed, `upload` if `identify.set` takes a `picture`, and `suggestions: [{title, year, imdb, source}]` |
| `identify.set` | `item, kind, title, year, imdb, season, episode, last`. An empty `kind` keeps the name. `whole: true` for every episode, `folder: true` for every unsure video in the folder. Optionally a poster: `image`, one that `identify.pictures` offered, or `picture`, the person's own as a base64 JPEG or PNG of up to 700 KiB, which is what fits in a message. `edits: {name, certificate, genres, private}` win over other sources | Empty |
| `identify.keep_all` | | Empty. Accepts films that only lack a year |
| `identify.forget` | `item` | Empty. Back to the file name after the next scan |
| `progress.set` | `item, position, duration` in seconds, or `item, watched` | Empty |
| `season.get` | `item` | `episodes: [{id, summary, seconds, picture}]`, for every episode of the season this one is in. `seconds` is 0 until it is known. `picture` is empty without one and changes when the picture does; read it with `artwork.read` |
| `item.get` | `item` | `summary, show_summary, certificate, rating, genres, cast, subtitles: [{language, format, kind}], credit`. `credit` is true when OMDb details are included |
| `media.read` | `item, offset, length` (up to 1 MiB) | A media frame |
| `artwork.read` | `item, offset`, and `show: true` for a series poster | A media frame of up to 1 MiB. A shorter or empty one is the last |
| `subtitle.read` | `item, index, offset` | As `artwork.read`: the original subtitle file, or WebVTT made from one stored inside the video |

Every method except the first two answers `choose_profile` until a profile is chosen, unless there is only one and it has no PIN.
What a profile may not see is `not_found`, as if it did not exist. `profile.use` can answer `wrong_pin`, or `too_many` after 5 wrong tries in 5 minutes.

The `identify` methods answer `not_allowed` to a profile with an age limit or restricted libraries.

## Known limits

- An observer sees `mode`, so can tell pairing from normal use. Media sizes and timing are visible.
- Someone who actively starts a pairing can test code guesses offline against the reply. This is why the web admin warns about weak codes. Whoever finds one still has to be approved, unless that is automatic.
  Passive recordings do not allow it.

# Registration service

Ordinary HTTPS, with every message also encrypted to the service. Binary values are base64.

- `GET /v1/key` returns `{v: 1, alg, key, x, ek}`: a key ID, an X25519 key and an ML-KEM-768 key. Clients keep it until refused. Keys are replaced daily, and the previous one works for another hour.
- `POST /v1/message` takes `{v: 1, alg, key, x, ct, payload}`: the key ID, the client's one-time X25519 key, the ML-KEM ciphertext and the encrypted request. The reply is `{v: 1, payload}`. 409 means the key has been replaced: fetch it again.
- `th = SHA-256(LP("zest/1 central") || LP(alg) || LP(key) || LP(service x) || LP(ek) || LP(client x) || LP(ct))`
- `prk = HKDF-Extract("zest/1 central", ML-KEM secret || X25519 secret)`; keys are HKDF-Expand with `"zest/1 central request" || th` and `"zest/1 central reply" || th`.
- Payloads are AES-256-GCM with a zero nonce (each key is used once) and the label as AAD. JSON is padded with spaces to a power of two, at least 1,024 bytes.
- Request: `{do, body}`. Reply: `{status, body}`, so errors are encrypted too.

| `do` | Request | Reply |
|---|---|---|
| `register` | `lookup_id, time, record, ed, mldsa, sig_ed, sig_mldsa` | `{}`, or 409 if the ID belongs to another key or `time` is not newer |
| `locate` | `lookup_id` | `record`. An unknown ID gets a consistent fake that looks the same |
| `address` | nothing | `address`: the caller's public IP |
| `reach` | `port`, 1024 to 65535 | `address` and `open`: whether that port on the caller's own public IP accepts a connection. The service sends nothing over it and closes it. No other address can be asked about |
| `metadata` | `type` (`film`, `series`, `season`, `id`, `search`) with `title`, `year`, `season` or `imdb`. A `search` also has `kind` (`film` or `series`) and returns up to 10 `results`. A `season` takes either `title` or the series' `imdb` | `found`, `data` |

- Signing keys: `prk = HKDF-Extract("zest/1 registration", server Ed25519 seed)`, then HKDF-Expand with `zest/1 ed25519` and `zest/1 mldsa65`.
- Both keys sign `LP("zest/1 register") || LP(lookup_id) || LP(u64 time) || LP(record)`.
- Record, always 1,072 bytes: `salt (32) || AES-256-GCM(HKDF-Expand(record_key, "zest/1 address" || salt), zero nonce, AAD "zest/1 address", JSON padded to 1,024 bytes)`.
- Record JSON: a list of `{host, port}`, the public address first. An empty list means remote access is off.
- Records expire 30 days after their last update.

# Finding a server

At home a device uses Bonjour (`_zest._tcp`) and the addresses it saved. It tries them together and keeps the first that proves to be the right server. If none has after 1.5 seconds, it also asks the registration service with `locate`, and tries the addresses in the record. A new device looks at home for 3 seconds before asking.

A wrong email or code gives an ID nobody registered, or a record that does not open. The app cannot tell these apart, and neither can anyone else.

# Opening the port

With remote access on, the server asks the router for its TCP port with NAT-PMP (RFC 6886), for 2 hours at a time, and asks again well before that. It then asks the service to try it with `reach`, and registers the result. Switching off gives the port up and registers an empty list. If the router refuses or does not know NAT-PMP, the port has to be forwarded by hand.
