# Zest protocol, version 2

Status: **built into the server and the Apple apps on 2026-12-30, after Zest 0.1.3. Not yet independently reviewed.** The TV apps were built on the same day. An AI review found five faults in the server, which are fixed.

This is the connection between an app and a home server. It is ordinary HTTP with encrypted JSON, so it also suits webOS and, with a simpler kind of pairing, Roku. What an app can ask for, and the registration service, are in [a document of their own](PROTOCOL.md).

Version 1, up to Zest 0.1.3, used frames over TCP and signing keys. It is gone, and is in this file's history.

## In short

1. The email and private code find the server and start pairing. They protect nothing after that.
2. Someone approves the device, and it gets a random number and a random 256-bit secret of its own.
3. Every later request is encrypted with keys made from that secret. If the server can open it, it answers. If not, it refuses, always in the same way.

The secret is sent once, inside the encrypted pairing, and never again. The design does not rely on being kept secret: everything needed to attack it is in this document and the [worked examples](protocol-2-examples.json).

## Decisions

Made on 2026-12-30.

| | Decision | What it means |
|---|---|---|
| 1 | Version 1 is removed, not kept beside this | No app had been released. Existing devices pair once more. Servers keep their email, code and libraries |
| 2 | Devices no longer have separate signing keys | The secret proves both sides, which makes TV apps much simpler. The cost: someone who steals the server's files could also pretend to be its devices |
| 3 | A Roku's one-time code is 20 letters and digits | 100 bits, and about the most that is manageable with a remote |
| 4 | A Roku may connect from outside the home | It gets an address record of its own. See [Roku away from home](#roku-away-from-home) |
| 5 | Whether Roku ships is decided after the prototype | It depends on whether the video key can stay inside the TV. See [Roku](#roku) |

## What each attacker gets

| Attacker | Gets | Does not get |
|---|---|---|
| Watches or records the network | Addresses, times, sizes, and which requests belong to one session | Titles, video, email, code. Guessing the code later does not help |
| Knows the email and guesses codes over the internet | One guess for each attempt, a few an hour at the home server. If remote access is on, 30 an hour from each address at the registration service too. A right guess shows the server's address and lets a device ask for approval | Titles or video, until someone approves the device. If approval is automatic, a right guess gets in |
| Pretends to be the server while someone is pairing at home | A way to test guesses of the code offline | The device, unless it finds the code at once **and** the person confirms a number that does not match |
| Steals the registration service's database | Can test guesses offline for an email it knows. An easy code then gives away the server's address. A Roku's record cannot be guessed | Anything on the server |
| Steals one paired device | What that device could see, until it is removed | Other devices' traffic, or this one's earlier sessions |
| Steals the server's files | Everything on the server, and it can pose as the server or its devices | Recorded sessions |
| Has a large quantum computer, later | Nothing more. Each key exchange has a post-quantum half, and the rest uses only AES and SHA-256 | |

Two improvements on version 1:

- Then, anyone who could reach the server could start pairing and take away something to test guesses against. Here the **device proves the code first**, so a wrong guess learns only that it was wrong.
- Then every device shared one access key, and a signing key told them apart. Here each secret belongs to one device.

An easy private code stays the owner's choice. Zest warns and never refuses.

## Notation

`LP(x)` is a 4-byte big-endian length, then `x`. `A(a, b, ...)` is each one's `LP`, joined. `H(...)` is SHA-256 of `A(...)`. `||` joins bytes. `u64` is 8 bytes, big endian. HKDF is HKDF-SHA-256, and `Expand` gives 32 bytes unless it says otherwise. Labels are ASCII, and binary values in JSON are standard base64.

For full devices, encryption is AES-256-GCM with a 16-byte tag at the end. Basic devices are described below, and have no nonces. `nonce(n)` is 4 zero bytes, then `u64 n`. "Zero nonce" is 12 zero bytes, used only with a key that encrypts once. JSON is padded with spaces to a power of two, at least 256 bytes, before encryption.

There are two kinds of device. The server remembers which kind each one is and refuses the other, so nobody can talk a device down to the simpler one.

| Kind | `alg` | For |
|---|---|---|
| Full | `X25519-MLKEM768/AES-256-GCM` | iPhone, iPad, Apple TV, webOS |
| Basic | `PSK/AES-256-CBC-HMAC-SHA-256` | Roku |

A Roku has AES-GCM only from Roku OS 15.2, and its published interface has no way to check the tag. So a basic device uses the older pair, which every Roku has and which protects as well when it is put together this way:

```
key    = 64 bytes: k_enc, then k_mac
iv     = first 16 bytes of HMAC-SHA-256(k_mac, A("zest/2 iv") || AAD)      not sent
body   = AES-256-CBC(k_enc, iv, plaintext with PKCS #7 padding)
sealed = body || HMAC-SHA-256(k_mac, AAD || body)
```

The HMAC is checked first, in constant time, and nothing is decrypted if it is wrong. Every AAD used with one key is different, so no `iv` repeats.

## HTTP

HTTP/1.1 on TCP port 42420. The addresses are plain `http://`, because the messages carry their own encryption. A home server cannot get a certificate that a TV would trust without a central service naming every home.

| Request | For |
|---|---|
| `POST /v2/pair` | Pairing |
| `POST /v2/session` | Starting a session |
| `POST /v2/message` | Everything else, answered in JSON |
| `POST /v2/media` | Video, posters and subtitles, answered in encrypted bytes |

- **The home server answers for itself.** There is no reverse proxy in front of it, at home or from outside, so it does what a proxy would: it gives a request 10 seconds to arrive, closes connections idle for 15 seconds, and allows 128 at once and 24 from one address, at home and outside each. From outside, only 64 at once may be waiting to prove themselves, 8 of them from one address. A connection that has proved nothing is closed after 6 requests, or after one `OPTIONS`. Once a message has opened on a connection, or it has asked for a piece of video with a valid link, it gets 60 seconds for a request and 120 idle. It counts by the address of the connection itself and ignores headers such as `X-Forwarded-For`, which anyone can write.
- The body is always JSON. What says who is asking is in the body rather than a header, so that a web-based TV need not ask permission before each request.
- `Content-Length` is required, and chunked requests are refused. Headers may be 8 KiB. Bodies may be 64 KiB, or 2 MiB **on a connection where a message has already opened**, so that a stranger cannot make the server hold more. An app with something large to send makes a small request first on a new connection.
- A device may keep connections open and use up to 6 at once.
- `Access-Control-Allow-Origin: *` is sent, because a web-based TV needs it. It is safe here: there are no cookies, and a web page without a secret can do nothing.
- Requests with an `Origin` that is a website, `http://` or `https://`, are refused, so that a page open in a browser at home cannot use up pairing attempts. Any other `Origin` is accepted only from a browser that says it is an LG TV, since the LG app is opened from a file. This stops an ordinary browser. It does not stop a program, or a page opened in the TV's own browser.
- Nothing reads `Host` or cookies.

### Refusals

Anything that cannot be opened, is unknown, repeated, badly formed or for the wrong kind of device gets the same answer:

```
HTTP/1.1 403 Forbidden
{"v":2,"error":"refused"}
```

- For an unknown device or session the server still tries to decrypt, with a random key, so that the time taken says little.
- `429`, with `{"v":2,"error":"wait"}`, means too many attempts. It is decided before looking at the contents.
- The connection closes after either.
- Errors in a request that did open, such as `not_found`, are inside the encrypted reply with status 200.
- **A refusal is not proof.** Anyone on the network can forge one. An app that gets one starts a new session, once. If that is refused too, it says it cannot connect. It never deletes its secret because of a refusal.

## Keys from the email and code

- Email: trimmed, ASCII lower case.
- Code: trimmed, runs of spaces collapsed. If it is only digits, spaces and hyphens, just the digits.

```
root        = Argon2id(code, salt = SHA-256("zest-v1" || email), t=3, m=64 MiB, p=1, 32 bytes)
prk         = HKDF-Extract("zest/1 root", root)
lookup_id   = Expand(prk, "zest/1 lookup")
record_key  = Expand(prk, "zest/1 record")
pairing_key = Expand(prk, "zest/1 pairing")
pair_key    = Expand(pairing_key, "zest/2 pair")
```

The first two find the server. The server keeps `lookup_id`, `record_key` and `pairing_key`, never the email or code. These are the same as in version 1, so nobody had to choose a new code.

## Pairing a full device

```
device                                            server
  |  start: x, ek, commit                           |
  |------------------------------------------------>|
  |  pair, x, ct, nonce                             |   nothing here depends on the code
  |<------------------------------------------------|
  |  proof: {nonce, name, kind}, encrypted          |
  |------------------------------------------------>|   opens only if the code is right
  |  {status: pending}                              |   both now show the same number
  |<------------------------------------------------|
  |  {do: wait}                                     |   someone approves
  |------------------------------------------------>|
  |  {status: approved, device, secret}             |
  |<------------------------------------------------|
```

**Start.** `{v: 2, alg, x, ek, commit}`: a new X25519 key, a new ML-KEM-768 key, and `commit = H("zest/2 commit", nonce_c)` for a random 32-byte `nonce_c`.

**Reply.** `{v: 2, pair, x, ct, nonce}`: a random 16-byte ID for this pairing, the server's new X25519 key, the ML-KEM ciphertext, and a random 32-byte `nonce_s`.

```
th     = H("zest/2 pair transcript", alg, x_c, ek, commit, pair, x_s, ct, nonce_s)
prk    = HKDF-Extract(pair_key, mlkem_secret || x25519_secret)
k_c    = Expand(prk, "zest/2 pair client" || th)
k_s    = Expand(prk, "zest/2 pair server" || th)
number = first 8 bytes of H("zest/2 number", th, nonce_c), as a number, mod 1,000,000
```

**Later requests.** `{v: 2, pair, seq, payload}`, with `seq` counting from 0. Key `k_c`, `nonce(seq)`, AAD `A("zest/2 pair", pair, u64 seq)`.
**Later replies.** `{v: 2, seq, n, payload}`, where `n` counts the server's replies from 0. Key `k_s`, `nonce(n)`, AAD `A("zest/2 pair reply", pair, u64 seq, u64 n)`.

1. The first request holds `{nonce, name, kind}`, where `kind` is `ios`, `tvos` or `webos`. The server checks `nonce` against `commit`. If it does not open or match, the pairing ends and counts as a wrong guess.
2. `{do: "wait"}` is answered when something changes, or after 25 seconds. `status` is `pending`, `approved` or `denied`. It can be asked again, on another connection too, and an approved device gets the same answer for 20 minutes.
3. `approved` holds `device`, `secret`, `alone`, and how to find the server: `places`, a list of `{host, port}` that is empty while remote access is off, and `lookup` and `record`, the keys that find it if it moves. `alone: true` means approval was automatic.
4. The app asks the person whether the server showed the same number, and saves nothing until they say yes. If they say no, or give up waiting, it sends `{do: "forget"}` and the server removes the device.
5. The device is waiting until its first session starts. One that never starts is removed after 10 minutes.

**Why the number works.** Someone in the middle who knows the code must run two pairings with the same number. The device fixes its `nonce_c` before seeing the server's, and reveals it only after, so neither side can be searched for a match. That leaves one chance in a million for each try, and a person is watching.

**What is not solved.** Someone who poses as the server during pairing receives the device's proof and can test guesses against it offline. A password-authenticated key exchange would close that, but the post-quantum ones are still drafts. When one is a standard, it can replace this section and nothing else.

### Limits

| | Home | Outside |
|---|---|---|
| Wrong codes from one address | 5 in 10 minutes | 5 in 10 minutes |
| Wrong codes altogether | 60 an hour | 30 an hour, then pairing from outside waits |
| Unfinished pairings | 20, and 5 from one address, for 30 seconds each | The same |
| Waiting for approval | 5, for 10 minutes each | 5, for 10 minutes each |

A guess is counted before the server looks at it and taken back if it was right, so sending many at once gains nothing. Outside, one address means one /64 range with IPv6.

Home and outside are counted apart, so nobody outside can stop pairing at home. Devices already paired are never affected.

At 30 an hour, a random 4-digit code lasts two weeks at most, and a random code of 4 letters and digits about 6 years. People rarely choose at random, so a real one may go much sooner.

With remote access on, codes can also be tested at the registration service, by looking for the ID that each one makes. It allows 30 unknown IDs an hour from each network, counting both `locate` and `register`, and then answers neither. That limit is for each network and not altogether, so someone with many addresses is faster. [The security review](SECURITY-REVIEW.md#1-easy-codes-can-be-guessed-through-the-service) has the details.

## Pairing a basic device

A Roku has AES and SHA-256 but no key exchange, so the secret starts from something typed.

1. In the web admin, someone presses "Add a TV with a one-time code". It shows 20 characters from `ABCDEFGHJKLMNPQRSTUVWXYZ23456789`, in groups of 4. They work once, for 10 minutes.
2. The person types the code and, if the TV does not find the server, its address.
3. Both sides ignore spaces, hyphens and capitals, and make:

```
prk    = HKDF-Extract("zest/2 one-time code", code)
device = Expand(prk, "zest/2 device", 16 bytes)
secret = Expand(prk, "zest/2 secret")
```

4. The device starts a session with them. The reply gives it a new random `device` and `secret`, which it saves instead. The code is then worthless.

There is no approval step and no number to compare: making the code was the approval. The email and private code are not used at all.

A basic device can be paired from outside too, if remote access is on and the person types the server's outside address.

## Sessions

A session starts with one request and lasts until 30 minutes without use, or 24 hours. A device may have 8, and starting a ninth ends the one used longest ago. One whose first message never comes is dropped after a minute, and a device may have 4 of those. The profile in use belongs to the session, so a new session chooses it again.

### Full

Request: `{v: 2, alg, tag, x, ek, payload}`, with a new X25519 and ML-KEM-768 key each time.
Reply: `{v: 2, sid, x, ct, payload}`, with a random 16-byte `sid`.

```
tag     = Expand(secret, A("zest/2 device tag", x_c)), 16 bytes
start   = H("zest/2 start", alg, tag, x_c, ek)
k_start = Expand(HKDF-Extract("zest/2 start", secret), "zest/2 start" || start)
th      = H("zest/2 session transcript", start, sid, x_s, ct)
prk     = HKDF-Extract(secret, mlkem_secret || x25519_secret)
k_c     = Expand(prk, "zest/2 session client" || th)
k_s     = Expand(prk, "zest/2 session server" || th)
k_r     = Expand(prk, "zest/2 session reply" || th)
```

- `tag` says which device is asking, to the server alone. The server works it out for each device it knows and looks for the one that matches. It is different every time, so someone watching two networks cannot tell that one device used both. The device number is never sent after pairing.
- The request's payload is `{}`, with key `k_start`, zero nonce and AAD `A("zest/2 start", start)`. The server checks it before doing anything slow.
- The reply's payload has the server's current `places`, `lookup` and `record`. The last two change with the private code, so the device replaces what it had saved. Key `k_r`, zero nonce, AAD `A("zest/2 start reply", th)`. If it opens, this is the right server.
- The session counts as started when the first message opens. A start request works once: the server remembers the last 4,096 `start` values of each device until it restarts, and refuses a repeat. So copying one gets an attacker nothing, and cannot push out the device's own sessions. A device that tries again makes a new one.

Both sides throw the exchange keys away at once. That is why a secret stolen later does not open earlier sessions.

### Basic

As above, with these changes:

- `nonce`, 32 random bytes, replaces `x`, `ek` and `ct` in both directions. In `tag`, `start` and `th` it takes the place of `x`, and `ek` and `ct` are empty.
- `prk = HKDF-Extract(secret, nonce_c || nonce_s)`.
- `k_start`, `k_c`, `k_s` and `k_r` are 64 bytes, and encrypt as described under Notation.
- After each session starts, both sides replace the secret: `secret = Expand(secret, "zest/2 next")`. A new one in the reply is used instead, if there is one. The device saves it before its first message. Until that message opens the server accepts either, and gives the same answer if asked again, so nothing lost on the way can lock the device out. Then it deletes the old one.

Replacing the secret protects sessions recorded before a theft. It does not protect later ones: whoever has the secret can follow it forward until the device is removed.

## Messages

Request to `/v2/message` or `/v2/media`: `{v: 2, sid, seq, payload}`. The payload opens to `{method, params}`.

| | Key | Nonce | AAD |
|---|---|---|---|
| Message | `k_c` | `nonce(seq)` | `A("zest/2 message", alg, sid, u64 seq)` |
| Its reply | `k_s` | `nonce(n)` | `A("zest/2 message reply", alg, sid, u64 seq, u64 n)` |
| Media request | `k_c` | `nonce(seq)` | `A("zest/2 media", alg, sid, u64 seq)` |
| Its reply | `k_s` | `nonce(n)` | `A("zest/2 media reply", alg, sid, u64 seq, u64 n)` |

- A JSON reply is `{v: 2, seq, n, payload}`, opening to `{result}` or `{error: {code, message}}`.
- A media reply is `u64 n || ciphertext`, with nothing in base64. If there is an error instead, the reply is JSON, encrypted as a message reply. `Content-Type` says which.
- **Pictures and subtitles are padded.** The opened bytes of `artwork.read`, `subtitle.read` and `picture.read` are `u32 length || data || zeros`, up to the next power of two and at least 32 KiB, so that a size does not give a poster away. One reply holds up to 1,048,572 bytes of the file. Pieces of video are not padded: hiding their pattern would take far more data.
- **`seq`** starts at 0 and goes up by one for each request, shared by both addresses. The server takes each number once, and accepts them out of order within the last 1,024, because requests travel on several connections.
- **`n`** counts the server's replies in this session, so no two are ever encrypted alike.
- The reply is tied to its request by `seq`. A reply moved to another request does not open.
- If a reply is lost, the app asks again with a new `seq`. Every method gives the same result when repeated.

[Methods, their parameters and their results](PROTOCOL.md#methods) are listed separately.

## What the server keeps

`devices.json` has each device's name, number and status. Its secret is encrypted with AES-256-GCM and `Expand(device_key, A("zest/2 stored device", id, salt))`, where `device_key` is random and kept with the server's other keys: in the macOS Keychain, or in a file only its owner can read on Linux.

## Playing video

The server never writes a decrypted or encrypted copy to disk. It reads the piece asked for, encrypts it in memory and sends it.

### iPhone, iPad and Apple TV

As now. The app runs a small web server that only the same device can reach, at an address with a random part. Apple's player asks it for part of the file. The app fetches that part with `media.read`, up to 1 MiB at a time, decrypts it and hands it over. This is the "serve the local file portion" idea, but without a file: nothing is left behind on the device.

The app keeps its own HTTP code on Apple's Network framework. That avoids asking Apple for an exception to its rule that apps use HTTPS.

### webOS

The app is a web page. It fetches pieces, decrypts them with the browser's own AES, and feeds them to the player through Media Source Extensions. That player takes short self-contained pieces rather than an ordinary MP4 or MKV file, so the server has two methods for it:

| Method | Parameters | Result |
|---|---|---|
| `stream.open` | `item` | `tracks: [{id, kind, codec, language}]`, where each also has `header`, the size of its header, and `pieces`: the seconds and bytes of each |
| `stream.read` | `item, track, piece, offset, length` | A media reply: up to 1 MiB of one piece, as fragmented MP4. Piece `-1` is the header. A 4K piece can be 20 MB, so it is fetched in parts and shown before all of it has arrived |

`id` is a number, and `track` is one of them. `language` is `und` if it is not known. The first time, the server has to find every part of the video, which for a large MKV can take minutes on a hard disk. It answers `preparing` after 20 seconds and carries on, and the app asks again. `unplayable` means it cannot be sent this way.

The pictures and sound are copied, not converted, so quality stays the same and the server does little work.

### Roku

Roku's player fetches video itself, so the app cannot decrypt it on the way. The nearest standard format is HLS, with each piece encrypted by AES-128. The server sends the same pieces as for webOS:

1. The app calls `stream.link` with `item` through `/v2/message`. The result is `{path, key, tracks}`: a path with a random 256-bit part, an AES-128 key for this one playback, and the tracks as from `stream.open`.
2. The app gives the player a list of pieces and the key, **both from inside the TV**: from a small server that only the TV itself can reach, or from the app's temporary files.
3. The player fetches encrypted pieces from `GET <path>/<track>/<piece>.mp4`, or `header.mp4` for the header. The IV is 0 for the header and the piece's number plus 1 for the others, as a 16-byte number.
4. A link ends with the session that made it, or 10 minutes after it was last used. It stops at once if the device is removed or the profile may no longer see the video, and works only from the side of the router it was made on. A device has 3 at most. The server reads, encrypts and sends each piece 1 MiB at a time, so a slow reader cannot fill its memory.

Step 2 is the uncertain part: **whether Roku's player accepts a key from inside the TV is not known until the app runs on one.** If the player insists on fetching the key from the server, anyone on the home network could copy it and watch. HLS encryption also hides video without detecting changes to it. So Roku video is weaker than the rest even if this works.

Away from home this matters more, because the pieces cross the internet. **If the key cannot stay inside the TV, a Roku must not play video from outside**, whatever is decided about playing it at home. Someone on the way could also damage pieces without the TV noticing, though not choose what they show.

## Finding the server

- **iPhone, iPad and Apple TV:** as now, by Bonjour, saved addresses, then the registration service.
- **webOS:** the page itself cannot use Bonjour, so the person types the address once. After that it uses saved addresses, then the registration service, which allows requests from web pages.
- **Roku:** the person types the address if the TV does not find it. After that, `places` in each session keeps it current, and away from home it asks the registration service as below.

### Roku away from home

The other devices find the server with keys made from the email and code. A Roku cannot make those: the calculation is slow on purpose, and the address record uses AES-GCM. So each basic device has **an address record of its own**:

1. When a basic device starts a session, the reply's `lookup` and `record` are a random 32-byte ID and a random 32-byte key, made for that device alone.
2. While remote access is on, the server registers a record under that ID, beside its usual one, and keeps both up to date. It is signed with a key made for that record only, from the server's registration seed and the ID, so the key does not show that the two belong together. The service can still tell from their coming from the same address, one straight after the other with consecutive times.
3. The record is `salt (32) || sealed`, encrypted as for a basic device with `Expand(key, "zest/2 address" || salt, 64 bytes)`, AAD `A("zest/2 address")` and the JSON padded to 1,000 bytes. That comes to 1,072 bytes, the same as the others.
4. The Roku asks `POST https://registration.zestdeck.com/v2/locate` with `{v: 2, lookup_id}` and gets `{v: 2, record}`. This is ordinary HTTPS, without the extra encryption other devices use, because a Roku has no key exchange. It gives little away: the ID is random, and only that Roku and the server can open the record. An unknown ID gets a fake record that looks the same, as now.
5. Removing the Roku stops its record being renewed, and the server registers an empty one in its place the next time it looks at its address, within minutes.

This has one advantage over the usual way: nothing about it comes from the email or code, so an easy code does not weaken it.

If remote access is off, a Roku outside is refused like any other device.

## The registration service

This is the one public service, so it is secured in the standard way:

- It speaks HTTP/1.1 and listens only inside its own machine. nginx stands in front and handles HTTPS for `registration.zestdeck.com`.
- The certificate is a public one from Let's Encrypt, made and renewed by certbot. Zest never makes a certificate for it, and no app or home server is told to trust anything special. An invalid certificate is refused.
- nginx also offers HTTP/2 to anything that asks for it. Nothing depends on that.
- The messages of version 1 keep their own encryption inside HTTPS, because it is post-quantum and nginx then cannot read them. `/v2/locate`, for Roku, is ordinary HTTPS alone.

Home servers are different: they have no public name to get such a certificate for. That is why their messages carry all the encryption themselves.

## For security testers

Before release:

1. **A test server** on a machine of its own, holding only made-up videos, with a paired device whose keys are published, and a second one whose keys are not.
2. **Sample records** from the registration service to attack, with codes from 4 characters to 5 words, so people can measure what an easy code costs.
3. **An OpenAPI description**, and a small example client.
4. **A `SECURITY.md`** with what is in scope and how to report through https://zestdeck.com/contact.html.

The live registration service and other people's servers are out of scope. Testers can run their own: both programs are in this repository.

### Worked examples

[`protocol-2-examples.json`](protocol-2-examples.json) has every input, key and message for a private code and its address record, a full pairing, a full session, a basic session and a Roku's address record. `scripts/protocol-examples.py` makes it. All of it is made up, and the keys must never be used.

| Check | Value |
|---|---|
| Email and code | `tester@example.com`, `lantern harbour velvet` |
| `lookup_id` | `1x3+6NfhPQ/pa5DqL7ienuTaMkixlf/gZ17lZ48W/5c=` |
| `pair_key` | `j+IP7JrAxSJ8Mogo5zs0japRQt+8XfLW0SmiDm4IYqg=` |
| Number shown when pairing | `406724` |
| One-time code | `K7MQ-2XRD-9TPA-HW4E-C6NV` |
| `device` made from it | `WPqHOYV3Rzz7P64wi29ziQ==` |

The examples were opened again with Apple's CryptoKit, and their email and code keys match the ones Zest's server makes. That shows the description is complete and consistent. It does not show that the design is secure, which needs an independent review.

## What the prototypes showed

The prototypes came before [the apps](../tv/README.md), and are in this project's history. They ran on a Mac only, on 2026-12-30: the webOS app in Chrome 132, the version in LG's 2026 TVs, and the Roku app in a simulator without a video player.

| Question | On a Mac | Still to find out on a TV |
|---|---|---|
| May an app's page use the browser's built-in AES? | Yes, when opened from a file, as TV apps are | That LG has not changed it |
| Is decrypting fast enough for 4K? | Yes, far beyond the 42 Mbps of the test video. JavaScript alone also was | The speed of a TV's processor |
| Does ML-KEM in JavaScript run well enough? | Yes, a session starts in under 30 ms | The same, above all on a TV from 2022 |
| Can it play the pieces, jump and change soundtrack? | Yes, 1080p H.264 and 4K HEVC, with no stops | How much memory a TV allows. The test held up to 63 MB of 4K |
| Can a Roku app do the basic kind of session? | Yes, and the published examples match | The speed |
| Can the key stay inside the Roku? | The app gave a list and key from its own server, which nothing else on the network could reach, and FFmpeg played from it | **Whether Roku's player accepts it.** This settles decision 5 |

## Order of work

1. ~~Decisions, and prototypes for webOS and Roku.~~ Done.
2. ~~The server and the Apple apps use version 2, and version 1 is removed.~~ Done, and tested in simulators.
3. ~~`stream.open` and `stream.read`, then the webOS app, then Roku.~~ Built, and tested without a TV. **They need a try on real ones**, which also settles decision 5.
4. The test server and material for testers.
5. An independent review of the pairing and session sections, before anything is released to the public.
6. The App Store build.
