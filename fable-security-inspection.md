# Zest security and privacy inspection

| | |
|---|---|
| Reviewer | Claude Fable 5.2 (AI), asked by the project owner |
| Date | 2026-12-30 |
| Code | `main` at `a2d4e31`, on branch `fable5-2-security-audit` |
| Method | Reading the code and documents only. Nothing was built, run or changed |

This is not the independent review that `docs/SPEC.md` asks for before release. It is one reader's notes, and anything marked as a fault should be confirmed by a person.

## Verdict

The design is careful and mostly does what the documents say. The email and private code never leave a device, the registration database holds no IP addresses and nothing that names a home, and the service logs nothing.

The goal as stated, that a compromised registration server *cannot* learn about home servers and their contents, is met only for a stolen copy of the database, and only for homes with a strong private code. It is not met for someone who takes over the running service: that person sees each home's IP address beside every title it looks up. The documents already call this "a promise, not a technical guarantee".

## Against the goals

| Goal | Result | Why |
|---|---|---|
| Nobody can tell what videos a home has | Partly | Met for a stolen database. Not met for a live takeover of the service (F1), and weakened by F2 to F4 |
| Nobody can tell what videos contain | Met | Video, frames, descriptions and file names stay at home. Only a title, year, season or IMDb number is sent, and only for libraries switched on |
| Nobody can tell what people are watching | Met at the service, partly on the network | Watch history never leaves the home server. On the network, contents are encrypted but sizes are not hidden (F7) |
| Lowered security is clearly noted | Partly | Every option warns and most need the admin password. Three warnings leave out a consequence (see the table below) |
| Hashing anonymises requests, IP addresses and activity | Partly | Used for the account and for sharing votes. Not used for IP addresses or for titles in the cache (F3, F9) |
| A compromised registration server learns nothing about home servers | Partly | See the verdict. An easy code also gives away the home's address (F5) |

## Findings

Highest first. "Documented" means the project's own documents already admit it.

### F1. A live takeover of the service sees IP addresses with titles. High against the goal. Documented.
The inner encryption ends inside the service, where the caller's address sits beside the decrypted request (`central/src/main.cpp:107-127`). Anyone running code there, or an operator who chose to, can record which home looked up which title, shared which file fingerprint and registered which lookup ID. Nothing in the code prevents it. A home can avoid it today with `--proxy` or its own service.
**Fix:** put a relay run by someone else between homes and the service, so that no one machine sees both the address and the contents (Oblivious HTTP is the standard way). The message format already suits it.

### F2. A title is a tidied file name, and unknown ones travel furthest. Medium.
A video in a film or TV library that no database knows is sent as its cleaned-up file name. It is kept in the cache as a miss for 30 days (`central/src/store.cpp:251`, `286`), sent to OMDb in a web address (`central/src/main.cpp:632`), to TVmaze and Wikimedia, and to DeepSeek when AI is on. These are the names most likely to be personal. Switching on online details for a library also switches on suggestions, sharing and AI unless each is unticked (`server/src/catalog.cpp:220-222`, `server/src/admin.cpp:122`). The spec's "DeepSeek never gets a file name" is true only in the narrow sense.
**Fix:** leave AI off until someone chooses it by itself, and say in the help text that unknown names are the ones passed on.

### F3. The stolen database shows titles in clear, timed to the second. Medium.
Cache keys are readable titles, such as `film|the matrix|1999`, with the second each was fetched (`entry.fetched`, `titles.updated`, `posters.updated`). One home's lookups arrive about 3 seconds apart (`server/src/lookup.cpp:99`, `107`), so with few users a run of rows is one home's library. It is not tied to an address or a lookup ID.
**Fix:** store the key as an HMAC with a secret kept outside the database (the `secret` table is inside it), and keep times to the day, which is all the 7, 30 and 180-day rules need.

### F4. A file fingerprint identifies an exact copy of a file. Medium.
The fingerprint is a plain SHA-256 of the size and 16 samples (`server/src/identify.cpp:18-39`), so the same file has the same fingerprint everywhere. The `shared` table holds whole fingerprints beside IMDb numbers. Someone who has a file can check whether any user has it, and with F1 can see which address sent it. The 5-character prefix used for suggestions is 20 bits: while the table has fewer than about a million rows, a prefix that matches a row points at that one file. The README's "which many files share" is not yet true.
**Fix:** ask with 3 or 4 characters until the table is large, and correct the README.

### F5. An easy code can be guessed through the service, far faster than the documents say. Medium.
`locate` is limited only by the general 120 requests a minute for each network (`central/src/main.cpp:92`). Someone who knows an email can test about 170,000 codes a day from one address: a 4-digit code falls in under 90 minutes, and 6 digits in about 6 days. A right guess shows the home's public and local addresses and gives the pairing key. `docs/PROTOCOL-2.md` says "a few an hour", which is true of the home server but not of this route. It needs no stolen database.
**Fix:** limit lookups for each ID as well, or make each one cost the asker some work, and correct the table in the protocol.

### F6. Each device has a fixed number, sent in clear. Low to medium. Partly documented.
Every session start carries the device's 16-byte number unencrypted over plain HTTP (`server/src/server.cpp:348`). Anyone on the path can follow one device between networks and see that it uses Zest. The app also tries its saved home addresses on whatever network it is on (`apple/ZestKit/Sources/ZestKit/Client.swift:226`), so it shows the number to whichever machine has that address in a hotel or office.
**Fix:** send a number that changes each session, made from the secret.

### F7. Sizes give titles away to someone watching the connection. Low to medium.
JSON replies are padded, but pictures, subtitles and video are sent at their exact size (`server/src/methods.cpp:138`, `149`; `server/src/server.cpp:465`). Posters come unchanged from public sources, so their sizes can be looked up. This matters with remote access, on the way through an internet provider or public Wi-Fi. Roku video pieces also show their sizes, with no check against tampering (documented).
**Fix:** pad pictures and subtitles to a few fixed sizes.

### F8. A web page may be able to find a Zest server at home and try codes through the browser. Low.
Port 42420 answers pages from anywhere, including the browser's question about private networks (`server/src/server.cpp:87-88`), and its refusal is recognisable. Guesses made this way count as coming from home, 60 an hour, and can use up the home's allowance. Current browsers restrict or ask about such requests, so this depends on the browser.
**Fix:** answer the private-network question only for the webOS app's own origin, if LG's allows telling it apart.

### F9. IP addresses are held unhashed in memory for up to a day. Low.
The limiters keep addresses as text (`central/src/main.cpp:49-61`, `531`; `server/src/http.cpp:87-100`), some for 24 hours. The votes table uses a plain, shortened SHA-256 of the network and the file fingerprint (`central/src/main.cpp:549`). There are few enough IPv4 addresses to try them all, so that ties a network to a file for the day. All of it is in memory only and core dumps are off, but swap is not prevented.
**Fix:** HMAC each address with a random key made at start and replaced with each period. This stops a partial leak being readable. It does not stop someone who can read all of the memory, as the key is there too.

### F10. The database can link records that are meant to be separate. Low.
- A server's signing key is the same for every private code it has had (`core/src/registration.cpp:38`, `server/src/remote.cpp:182`), so `owner` links its old and new lookup IDs.
- A Roku's record is registered straight after the main one with the next `time` value and the same `updated` second (`server/src/state.cpp:129-135`, `server/src/remote.cpp:247-248`). `docs/PROTOCOL-2.md` says the service "is not told that the two belong together", but its own table shows it.

**Fix:** make the signing key from the seed and the lookup ID for every record, count `time` for each record apart, and keep `updated` to the day.

### F11. Smaller points
- **`/v2/locate` for Roku** has only HTTPS, so nginx sees the ID and the TV's address. The ID is random. Documented.
- **The service's daily key** is vouched for only by its HTTPS certificate. Whoever controls nginx can swap it and read everything. Documented. A long-term signing key built into the apps and servers would close it.
- **PostgreSQL's own logs** are outside the code. Slow-statement logging would write titles and lookup IDs to disk. Check it is off on the live machine.
- **The home server's log** gets the one-time setup code and each pairing number (`server/src/admin.cpp:45`, `server/src/server.cpp:304`), and a failed scan may name a path (`server/src/watch.cpp:138`). No titles are logged.
- **`library.db` at home** is not encrypted: titles, paths and each profile's history with times. It relies on the folder's permissions and the disk's own encryption.
- **The webOS app** keeps its secret in the browser's `localStorage` (`tv/webos/main.js:8`).

## Lowered security, and how clearly it is noted

| Option | Starts | Guard | What the wording leaves out |
|---|---|---|---|
| Easy private code | Refused | Tick box "Use this code anyway", with a warning. Shown again when remote access or automatic approval is switched on | That someone who knows the email can read the server's address (`strings.js:13`, `68`). No lasting sign on the main pages |
| Remote access | Off | Admin password | "The address is encrypted, and only your devices can read it" (`strings.js:69`) is not true with an easy code |
| Automatic approval | Off | Admin password, warning, log entry, and the app says nobody was asked | Nothing |
| Online details | Off for each library | Help text lists what is sent | That the service sees the home's IP address, and that three more choices come on with it (F2) |
| AI for unknown titles | On once online details are | Names DeepSeek and China | That it is the unknown, possibly personal, names that are sent |
| Roku | Needs a one-time code | Code works once, for 10 minutes | That Roku video is protected less well than on other devices. It is in the protocol only |

## Where hashing is used

| Data | Treatment | Enough? |
|---|---|---|
| Email and private code | Argon2id (64 MiB, 3 passes), then HKDF into separate keys | Yes, with a strong code |
| Address record | AES-256-GCM, fixed 1,072 bytes, fresh salt | Yes |
| Sharing vote | SHA-256 of a home secret and the file fingerprint, different for each file | Yes |
| Pictures | Named by a hash of where they came from | Yes |
| Admin password, profile PINs | Argon2id with salt | Yes |
| Admin sign-in cookie | Stored as SHA-256 | Yes |
| File fingerprint | Plain SHA-256 of contents | By design, but see F4 |
| Titles in the service's cache | None | No, F3 |
| IP addresses in limiters | None, or plain SHA-256 | No, F9 |
| Device number on the wire | None | No, F6 |

## What holds up

Checked in the code, not only in the documents.

- **The service's database has no IP address column anywhere**, and `address` holds only the ID, sealed record, key fingerprint and times (`central/src/store.cpp:129-145`).
- **Nothing is logged.** nginx has `access_log off` and errors to `/dev/null`, and bodies never touch disk (`deploy/zest-registration.nginx`). The service prints one line at start and one fixed message.
- **Metadata requests are checked field by field** and anything extra is refused (`central/src/main.cpp:577`). They carry no server ID or `User-Agent`, and each uses a new connection.
- **Home videos are never looked up** (`server/src/catalog.cpp:644`), and personal videos are never shared.
- **Registrations** need both signatures and a newer time, in one statement (`central/src/store.cpp:255-261`). Unknown IDs get a steady fake.
- **Pairing** makes the device prove the code before the server says anything useful, and the number cannot be searched for by either side (`server/src/server.cpp:249-333`).
- **Sessions** use a new hybrid key exchange each time, per-device secrets, replay protection, one refusal for everything, and separate limits for home and outside.
- **Secrets at rest:** device secrets are sealed in `devices.json`; the app's Keychain entry is this-device-only and never synced (`Client.swift:47`).
- **Players:** Apple's player is fed only from `127.0.0.1` inside the device, and a Roku's gets its list and key from there.
- **Service hardening:** core dumps off, a throwaway user, and a tight systemd sandbox.

## Suggested order

1. Hash cache keys and round stored times to the day (F3, F10). Small change, large gain for a stolen database.
2. Limit `locate` for each ID, and correct the three warnings and the protocol table (F5).
3. Make AI a choice of its own, off to begin with (F2).
4. Changing device number, and padded pictures and subtitles (F6, F7).
5. HMAC for addresses in memory (F9).
6. A relay for lookups and sharing (F1). The largest job, and the only one that turns the promise into a guarantee.

## Not covered

- Nothing was run, so no fault here has been shown to work in practice.
- The cryptographic design was read for mistakes in use, not analysed formally.
- The video readers (`embedded.cpp`, `stream.cpp`, `Matroska.swift`) and converter were not checked for memory faults.
- The TV apps were skimmed for storage and key handling only.
- `third_party`, the build workflow and the packaging scripts were not reviewed beyond file permissions.

## The request, as given

Recorded for transparency, exactly as received. The branch name was typed with a long dash, and was made with a plain hyphen to match the other audit branch.

> can you create a branch called fable5—2-security-audit.  Once you have created that branch please go ahead and inspect the security and privacy in place to ensure complete anonynimity and output your findings in the fable-security-inspection.md file.  This is a privacy focussed project so it is important that it is not possible at the implementation level to identify what videos people have on their server, what they contain and what they are watching.  Users have to option to lower the security level but it should be clearly noted. We should be using hashing to anonymise requests, ip addresses and activity so anyone compromising the registration server simply cannot gain access to information about the local servers people run and what is on them. Another agent is working so it would be best to fork the branch from main separately in a new folder to avoid any conflicts if that is possible.  Please generate consise notes about the security of the implementation against the goals.  Also record this prompt for transparency. Please inspect only the code, do not build and run anything. Don't change code, only produce the report.
