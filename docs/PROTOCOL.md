# What devices can ask for, and the registration service

How a device connects to a home server, and how it is all encrypted, is in [Zest protocol, version 2](PROTOCOL-2.md). This document has the rest: the methods a device can use once it is connected, and the registration service, which still uses version 1 of its own messages.

`LP(x)` is a 4-byte big-endian length followed by `x`. Labels are ASCII. Binary values in JSON are standard base64.

# Methods

`media.read`, `artwork.read`, `subtitle.read`, `picture.read` and `stream.read` go to `/v2/media` and are answered with bytes. The others go to `/v2/message`. Asking at the wrong address is `unknown_method`.

| Method | Parameters | Result |
|---|---|---|
| `profile.list` | | `profiles: [{id, name, pin, history, unlimited, next_episode, audio, subtitles, layout}]`, `current`, or null, and `layout`: what profiles that have not chosen one use. A profile's `audio` and `subtitles` are the languages to start with, or empty. `subtitles` can also be `off`. Its `layout` is `library`, `categories` or empty. Servers up to 0.1.2 leave these out. `pin` says whether one is needed. `next_episode` says whether the client may go on to the next episode when one ends; servers up to 0.1.2 leave it out, which means yes |
| `profile.use` | `profile, pin` | Empty. Lasts as long as the session |
| `profile.set` | Any of `audio, subtitles, layout` | Empty. Changes them for the profile in use, and nothing else about it |
| `category.list` | | `genre`, `actor` and `age`: `[{name, count, item}]`, where `item` is one of its titles, and `best`: how many titles are among the highest rated |
| `category.get` | `kind`: `genre`, `actor`, `age` or `best`, and `name`, which is empty for `best` | `items`: up to 5,000 item IDs. One episode stands for a whole series |
| `library.list` | `offset` | `libraries`, `items`, and `next`: the offset of the next page, or null. The first page has `continue`: item IDs to carry on with. Items that were started have `position`, `duration` and `watched`. `last` is the last episode in a file with several, or 0. `kind` is `films`, `tv` or `home`. `unidentified` counts what `identify.list` holds |
| `identify.list` | | `videos`: up to 200 that Zest is unsure about, `[{item, file, folder, library, kind, title, show, year, season, episode, reason, together, nearby}]`, and `total` |
| `identify.suggest` | `item`, and optionally `kind` and `query` | `guess: {kind, title, year, season, episode, last}`, `file`, the search as understood (`title, year`), `online`, `trouble` if a search failed, `upload` if `identify.set` takes a `picture`, and `suggestions: [{title, year, imdb, source}]` |
| `identify.set` | `item, kind, title, year, imdb, season, episode, last`. An empty `kind` keeps the name. `whole: true` for every episode, `folder: true` for every unsure video in the folder. Optionally a poster: `image`, one that `identify.pictures` offered, or `picture`, the person's own as a base64 JPEG or PNG of up to 700 KiB, which is what fits in a request. `edits: {name, certificate, genres, private}` win over other sources | Empty |
| `identify.keep_all` | | Empty. Accepts films that only lack a year |
| `identify.forget` | `item` | Empty. Back to the file name after the next scan |
| `progress.set` | `item, position, duration` in seconds, or `item, watched` | Empty |
| `season.get` | `item` | `episodes: [{id, summary, seconds, picture}]`, for every episode of the season this one is in. `seconds` is 0 until it is known. `picture` is empty without one and changes when the picture does; read it with `artwork.read` |
| `item.get` | `item` | `summary, show_summary, certificate, rating, genres, cast, subtitles: [{language, format, kind}], credit`. `credit` is true when OMDb details are included |
| `media.read` | `item, offset, length` (up to 1 MiB) | Those bytes of the file |
| `artwork.read` | `item, offset`, and `show: true` for a series poster | Up to 1,048,572 bytes of the picture, [padded](PROTOCOL-2.md#messages). A shorter or empty one is the last |
| `subtitle.read` | `item, index, offset` | As `artwork.read`: the original subtitle file, or WebVTT made from one stored inside the video |
| `stream.open`, `stream.read`, `stream.link` | | Video for TVs. See [Playing video](PROTOCOL-2.md#playing-video) |
| `picture.read` | `image, offset` | As `artwork.read`: one of the posters `identify.pictures` offered |

Every method except the first two answers `choose_profile` until a profile is chosen, unless there is only one and it has no PIN.
What a profile may not see is `not_found`, as if it did not exist. `profile.use` can answer `wrong_pin`, or `too_many` after 5 wrong tries in 5 minutes.

The `identify` methods answer `not_allowed` to a profile with an age limit or restricted libraries.

# Registration service

Ordinary HTTPS, with every message also encrypted to the service. Binary values are base64.

- `GET /v1/key` returns `{v: 1, alg, key, x, ek}`: a key ID, an X25519 key and an ML-KEM-768 key. Clients keep it until refused. Keys are replaced daily, and the previous one works for another hour.
- `POST /v1/message` takes `{v: 1, alg, key, x, ct, payload}`: the key ID, the client's one-time X25519 key, the ML-KEM ciphertext and the encrypted request. The reply is `{v: 1, payload}`. 409 means the key has been replaced: fetch it again.
- `th = SHA-256(LP("zest/1 central") || LP(alg) || LP(key) || LP(service x) || LP(ek) || LP(client x) || LP(ct))`
- `prk = HKDF-Extract("zest/1 central", ML-KEM secret || X25519 secret)`; keys are HKDF-Expand with `"zest/1 central request" || th` and `"zest/1 central reply" || th`.
- `POST /v2/locate` takes `{v: 2, lookup_id}` and returns `{v: 2, record}`, without the encryption below. It is for Roku, which has no key exchange. See [Roku away from home](PROTOCOL-2.md#roku-away-from-home).
- The first two may be read by web pages from anywhere, as the webOS app is one.
- Each network may ask about, or try to register, 30 IDs an hour that nobody has registered. After that `locate` gets 429 for any other ID, known or not, and so does `register`, except for renewing one's own. A network is one IPv4 address or an IPv6 /48.
- Payloads are AES-256-GCM with a zero nonce (each key is used once) and the label as AAD. JSON is padded with spaces to a power of two, at least 1,024 bytes.
- Request: `{do, body}`. Reply: `{status, body}`, so errors are encrypted too.

| `do` | Request | Reply |
|---|---|---|
| `register` | `lookup_id, time, record, ed, mldsa, sig_ed, sig_mldsa` | `{}`, or 409 if the ID belongs to another key or `time` is not newer |
| `locate` | `lookup_id` | `record`. An unknown ID gets a consistent fake that looks the same |
| `hand_over` | `lookup_id, time, to`, and `ed, mldsa, sig_ed, sig_mldsa` of the present owner | `{}`. The record then belongs to `to`, the hash of another pair of keys. Servers use it once, to move from one signing key to one for each record |
| `address` | nothing | `address`: the caller's public IP |
| `reach` | `port`, 1024 to 65535 | `address` and `open`: whether that port on the caller's own public IP accepts a connection. The service sends nothing over it and closes it. No other address can be asked about |
| `metadata` | `type` (`film`, `series`, `season`, `id`, `search`) with `title`, `year`, `season` or `imdb`. A `search` also has `kind` (`film` or `series`) and returns up to 10 `results`. A `season` takes either `title` or the series' `imdb` | `found`, `data` |
| `shared` | `prefix`, the first 0 to 5 characters of a file's fingerprint | `length` and `files`: what people said about each file whose fingerprint starts with the first `length` characters. The service asks for no more characters than it needs for each beginning to cover many files, and a home server starts with none |

- **Relays.** `POST /v1/message` may come through a relay, which sees who asks and not what. The service has a list of the relays it knows, and accepts only `metadata`, `shared` and `share` from them. A home server started with `--relay` still fetches the service's key directly, so a relay cannot put its own in its place. `deploy/zest-relay.nginx` sets one up.
- Each record has signing keys of its own, so that nobody can match two records of one server: `prk = HKDF-Extract("zest/1 registration", seed)`, where `seed = HKDF-Expand(HKDF-Extract("zest/2 device record", server Ed25519 seed), lookup_id)`, then HKDF-Expand with `zest/1 ed25519` and `zest/1 mldsa65`.
- Both keys sign `LP("zest/1 register") || LP(lookup_id) || LP(u64 time) || LP(record)`.
- Record, always 1,072 bytes: `salt (32) || AES-256-GCM(HKDF-Expand(record_key, "zest/1 address" || salt), zero nonce, AAD "zest/1 address", JSON padded to 1,024 bytes)`.
- Record JSON: a list of `{host, port}`, the public address first. An empty list means remote access is off.
- Records expire 30 days after their last update.

# Finding a server

At home a device uses Bonjour (`_zest._tcp`) and the addresses it saved. It tries them together and keeps the first that proves to be the right server. If none has after 1.5 seconds, it also asks the registration service with `locate`, and tries the addresses in the record. A new device looks at home for 3 seconds before asking.

A wrong email or code gives an ID nobody registered, or a record that does not open. The app cannot tell these apart, and neither can anyone else.

# Opening the port

With remote access on, the server asks the router for its TCP port with NAT-PMP (RFC 6886), for 2 hours at a time, and asks again well before that. It then asks the service to try it with `reach`, and registers the result. Switching off gives the port up and registers an empty list. If the router refuses or does not know NAT-PMP, the port has to be forwarded by hand.
