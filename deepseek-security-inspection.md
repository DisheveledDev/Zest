# Security and Privacy Inspection

**Branch:** `deepseek-v4-1-1214-security-audit` (worktree, based on `main` at `4b62908`)
**Scope:** Static inspection of the server, central registration/metadata service, shared corrections, web admin, Apple client, and test suite. No code was changed. Tests were reviewed, not executed.

## Request recorded for transparency

> can you create a brnach called deepseek-v4-1-1214-security-audit.  Once you have created that branch please go ahead and inspect the security and privacy in place to ensure complete anonynimity and output your findings in the deepseek-security-inspection.md file.  This is a privacy focussed project so it is important that it is not possible at the implementation level to identify what videos people have on their server, what they contain and what they are watching.  Users have to option to lower the security level but it should be clearly noted. We should be using hashing to anonymise requests, ip addresses and activity so anyone compromising the registration server simply cannot gain access to information about the local servers people run and what is on them. Another agent is working so it would be best to fork the branch from main separately in a new folder to avoid any conflicts if that is possible.  Please generate consise notes about the security of the implementation against the goals.  Also record this prompt for transparency. Oh as an addition please list the test types you looked at and the kind of exploits that failed/passed. Don't change code, only produce the report.

## Executive verdict

The implementation has a strong cryptographic core and good local/admin hardening, but **it does not currently meet "complete anonymity" at the implementation level**.

- Traffic to the central service necessarily reveals the caller's source IP/network while a request is handled. No relay, proxy, or mixnet is built in.
- Rate-limit state in the central service stores unhashed IP/network keys in memory for up to 24 hours. A process/memory compromise therefore exposes recent client addresses.
- The same service handles directory registration and metadata lookups. If an operator or attacker can observe timing/IPs, registration and title lookups can be correlated. The spec itself describes no-logging as a promise, not a technical guarantee.
- A database compromise exposes full contributed content fingerprints mapped to IMDb IDs, titles, seasons/episodes, and metadata. These are exact file identifiers, not anonymous buckets.
- There is no single user-facing "security level" setting. Privacy is controlled by per-library toggles and account/remote settings. However, enabling online lookups automatically enables suggestions, contributions, and AI lookups, which is a privacy-by-default concern.

**Goal status**

| Goal | Status |
|---|---|
| Requests, IPs, and activity cannot be linked to a local server | **Not achieved** — IPs are seen and retained unhashed in memory; metadata and directory share an operator; database exposes stable IDs and content fingerprints |
| Impossible to identify videos, their contents, or what is being watched from central data | **Partially achieved** — titles/hashes are not logged and home libraries are excluded, but contributed full file hashes plus titles are stored centrally, and live metadata requests contain titles |
| Users can lower security with clear notice | **Partially achieved** — clear per-feature warnings exist, but no unified security-level control, and online lookups silently turn on sharing/AI |
| Compromise of registration server cannot reveal local servers/content | **Not achieved** — address records are encrypted, but process memory, rate-limit state, and shared-correction tables reveal substantial data |

## What is implemented well

- **Protocol and record cryptography:** Hybrid X25519 + ML-KEM-768 request envelope, Ed25519 + ML-DSA-65 signatures, AES-256-GCM records, Argon2id key derivation, padded fixed-size records, replay protection, and deterministic fake records for unknown lookup IDs (`core/src/registration.cpp`, `docs/PROTOCOL.md`).
- **No central request logs by default:** nginx access logging is disabled and error logging is sent to `/dev/null`; metadata requests carrying IDs or titles in URLs are rejected (`deploy/zest-registration.nginx`, `central/src/main.cpp`, `tests/central_test.py`).
- **Home/private content exclusions:** home libraries are forced offline; shared corrections only include manual non-private edits; filenames, local paths, and private titles are not sent (`server/src/catalog.cpp`, `server/src/identify.cpp`).
- **Server-side pseudonymisation:** votes use `sha256(local_random_secret + hash)` and no account/server ID is sent. Shared lookup only sends a 5-character hash prefix (`server/src/identify.cpp:291-336`, `server/src/lookup.cpp:65-80`).
- **Local hardening:** private key files at mode `0600`, directory `0700`, macOS Keychain option, Argon2id admin password, strict session cookies, CSRF and DNS-rebinding protection, local-only admin access, CSP/security headers, login rate limiting, and explicit password confirmation for remote access/auto-approval (`server/src/state.cpp`, `server/src/admin.cpp`, `server/src/http.cpp`).
- **Clear warnings where they exist:** weak private codes, automatic approval, remote access, DeepSeek/AI lookups, online bulk enable, and each sharing toggle are explained in the web admin (`server/web/strings.js`, `server/web/app.js`). Remote access is off by default; weak settings require explicit confirmation.

## Findings and gaps

### Critical / High

1. **Source IP is visible in real time and retained unhashed in memory (High).**
   - `central/src/main.cpp:39-61`: `network()` maps IPv6 to `/56` but leaves IPv4 intact; `Limiter` stores the resulting IP/network strings directly in `std::map` for up to 24 hours (minute/day/shares/readDay windows; `reaches_` 1 hour).
   - `central/src/main.cpp:90-121`: the raw peer/network is passed into request handling and metadata lookups. A compromised process or memory dump exposes recent addresses and timing.
   - There is no anonymising relay, OHTTP, mixnet, or mandatory client proxy. Docs (`docs/SPEC.md` §9) acknowledge that the operator sees IP and timing and that no-logging is a promise, not a technical guarantee.

2. **Directory and metadata are linkable by the same operator (High).**
   - Registration, address lookup, reachability, metadata, and shared corrections are all served by one process/operator (`central/src/main.cpp`). If IPs/timings are observed or recorded, a household registration can be linked to subsequent title lookups.
   - Contributed corrections also reveal associations between file fingerprints and titles/episodes in the central DB (`central/src/store.cpp:129-152, 255-314`).

3. **Central database compromise reveals content fingerprints and metadata (High).**
   - `shared(hash, vote, kind, imdb, season, episode, last, extra)` persists the full 64-character content hash plus IMDB IDs, season/episode, and extra metadata.
   - The hash is an exact, unkeyed content fingerprint (`server/src/identify.cpp:17-39`: SHA-256 of file size plus 16 sampled 64 KiB blocks). It can identify a specific file/edition and map it to a title or episode.
   - Address rows store stable `lookup_id`, owner fingerprint, timestamps, and encrypted records. Weak private codes remain offline-guessable for a known email (documented in the spec); the stable lookup/owner values allow longitudinal linking even without decryption.

4. **Enabling online lookups silently enables sharing and AI (High, privacy-by-default).**
   - New libraries default to `suggest=1, contribute=1, ai=1`, and `setOnline` sets all three when online lookups are enabled (`server/src/catalog.cpp:215-234, 629-636`; confirmed by tests).
   - The individual toggle descriptions are clear, and the bulk "online all" action has a strong warning, but enabling only "online lookups" in the normal library editor does not explicitly state that sharing corrections and DeepSeek lookups are also turned on. This does not match a "sharing is opt-in" expectation.

### Medium

5. **No unified security-level control (Medium, product gap).**
   - There is no named "security level" preset. Security posture is a mix of per-library online/suggest/contribute/ai/convert toggles, easy private code, auto-approval, and remote access.
   - The UI does warn clearly for weak code, automatic approval, remote access, AI, and bulk online mode. Per-toggle descriptions explain data sent, but the overall security state is not presented as one clearly labelled level.

6. **Local admin activity log stores raw admin IPs and operational metadata (Medium, local only).**
   - `server/src/admin.cpp` records admin sign-in peer addresses (`from(r)`), device names, folder paths, and library names in the local activity log. Video titles and secrets are excluded and tests assert this (`tests/server_tests.cpp:702`, `tests/admin_test.py:113`). This is not sent centrally, but it is sensitive local data and the log has no visible redaction option.

7. **Full hash responses and fallback lookups reduce unlinkability (Medium).**
   - `answerShared` returns full matching hashes and associated titles to any client that knows a 5-character prefix (`central/src/main.cpp:150-180`). A 5-character prefix narrows candidates substantially.
   - `lookup.cpp:76` can fall back to metadata ID lookup when a shared result has no title, creating an additional exact-hash-to-title association.

### Low / Accepted risks

8. **Key rotation still permits memory compromise of recent messages (Low).** Daily key rotation with a one-hour overlap (`central/src/main.cpp:516-522`) limits but does not eliminate decryption of current/recent traffic from process memory.

9. **Local admin trust assumptions (Low).** nginx trusts `X-Real-IP` only from a plainly local proxy (`server/src/http.cpp:127`), matching the documented local deployment assumption. Encryption has not been independently reviewed (`README.md`); message keys are authenticated only by the HTTPS web server certificate, so a compromised web server can defeat PQ message encryption (`docs/SPEC.md` §9).

10. **Vote hashing details (Low).** Votes are hashed in memory, but IPv4 addresses are not truncated by `network(address, 48)` and the `Limiter` maps remain unhashed (see finding 1). No central persistent vote-to-server link was found when a per-server random secret is used.

## Test review: types and exploit outcomes

Tests were inspected statically; they were not re-run in this worktree. In the tables below, **"failed"** means the attack was refused/blocked by the design and test, and **"passed"** means a successful attack or bypass was found in this inspection.

### Test types reviewed

- **C++ protocol/crypto unit tests** — `tests/tests.cpp`: tampered handshakes/fields, replay, sequence gaps, algorithm downgrade, malformed/junk input, deep JSON, invalid UTF-8, known vectors, record encryption.
- **C++ server tests** — `tests/server_tests.cpp`: path/symlink traversal, file redirects, file hashing, profile/PIN restrictions, media access, logs, pairing/approval, router/NAT-PMP/UPnP, migrations, correction filtering.
- **Python central integration tests** — `tests/central_test.py`: validation, malformed input, metadata privacy, upstream injection, caching/limits, DeepSeek minimisation, shared correction prefix/vote rules, proxy-visible data, IP rate limiting, DB/log secret checks, TLS 1.3.
- **Python web admin integration tests** — `tests/admin_test.py`: CSP, path traversal, DNS rebinding/Host checks, CSRF, auth/session, weak secrets, file permissions, no secrets in logs/disk, XSS, login throttling, malformed traffic.
- **Python remote-access integration tests** — `tests/remote_test.py`: reach only caller, remote-off default, password confirmation, router mapping, encrypted address records, easy-code warning, duplicates, cleanup, persistence.
- **C++ registration-service tests** — `tests/register_test.cpp`: fake-record consistency, signatures, replay/timestamp/identity checks, malformed envelopes, padded ciphertexts, key IDs/replies, metadata ID leakage refusal.
- **Malformed/fuzz-style and media tests** — `tests/malformed.py` (concurrent malformed frames/TLS), `tests/convert_test.py` (converter path/symlink escape and conversion).
- **Apple Swift tests** — `VectorTests.swift`, `AwayTests.swift`, `SearchTests.swift`, `MatroskaTests.swift`, plus UI tests: crypto vectors, Keychain storage, pairing/rejection, path traversal, token invalidation, HTTP refusal, lost-server handling.

### Attacks/exploits that failed (blocked in tests or design)

- Handshake/envelope tampering, replayed requests/replies, downgrade to `alg:none`, wrong keys/signatures, malformed or deeply nested JSON, invalid UTF-8, and junk TLS/frames.
- Forged registration records/signatures, replayed or expired identity updates, wrong registration key, metadata requests carrying lookup IDs, and distinguishing unknown lookup IDs via response shape/size.
- Path traversal and symlink escapes in libraries, artwork, subtitles, converter input, and admin static files; malicious file/redirect handling; unsafe file reads.
- DNS rebinding, CSRF, forged/expired cookies, unauthorised setup, path traversal, XSS via filenames, weak passwords/codes without explicit confirmation, login flooding (throttled even for the correct password afterwards).
- Unauthorised remote access while off, reachability probes for third-party addresses/ports, stranger/duplicate/flood registration attempts, and router mapping without admin confirmation.
- Metadata titles/IDs in URLs, query injection into upstream APIs, excess user metadata sent to DeepSeek/free providers, central logs/cache containing addresses/keys, and TLS 1.2 downgrade.
- Home/private libraries being looked up or shared; private/manual-only filtering; full hash submitted without a valid vote pair; vote flooding beyond limits; invalid certificate/genre/image data.
- Tests asserting no video titles or secrets in logs; malformed concurrent traffic leaving the server responsive.

### Successful attacks/gaps found in this review (passed)

- Reading recent IP/network keys from central process memory via `Limiter` state (including unhashed IPv4), independent of request logging.
- Linking directory registration and metadata lookups when the same operator observes source IP/timing or process memory.
- Extracting full contributed file fingerprints, IMDb/title/episode metadata, and stable registration lookup/owner IDs from a central DB compromise.
- Turning on sharing and DeepSeek lookups implicitly by enabling online lookups at library level (privacy-by-default bypass of separate consent).
- Deriving full shared hashes/titles from a 5-character prefix query, and obtaining local admin login IPs/operational metadata from the local activity log.
- Offline guessing of weak private codes for a known email when registration ciphertext/ID material is stolen (documented and warned, but still an accepted compromise path).

## Recommendations (prioritised)

1. **Hash/truncate IPs before any in-memory map**, using a per-process keyed HMAC and short-lived rotating buckets; avoid retaining raw peer strings in `Limiter`, `Waiting`, `reaches_`, and admin attempt queues beyond the immediate request.
2. **Separate directory, metadata, and shared-correction roles**, or add a relay/OHTTP/proxy path so the metadata operator cannot see the household IP and the directory operator cannot see titles. Document deployment requirements clearly.
3. **Do not persist raw content hashes centrally.** Store a keyed/truncated match token or bucketed identifier with a documented collision/abuse trade-off, and avoid returning full hashes/titles on prefix queries where possible.
4. **Make sharing and AI separate opt-ins** when online lookups are enabled; do not enable `suggest`, `contribute`, and `ai` implicitly. Keep the existing strong bulk warnings.
5. **Add an explicit security-level/preset UI** (e.g. private/local-only, balanced, connected) that summarises active sharing/AI/remote/weak-code state in one place, with clear consequences before applying.
6. **Minimise local admin logging:** drop or hash admin IPs by default, redact option for device/folder details, and document local log retention.
7. **Reduce registration linkability:** consider rotating/deriving unlinkable lookup IDs, tighten weak-code guidance (or require stronger codes for remote/registered use), and specify a privacy page before enabling live sharing.
8. **Schedule independent cryptography review** and bring forward protocol v2 review for Roku/PSK constraints; keep remote off by default.

## Conclusion

For a local-only deployment, Zest has solid transport/record cryptography, strong admin hardening, and good minimisation of titles in logs/URLs. For the stated anonymity goal, however, the current design relies on operator honesty rather than technical unlinkability: IPs are necessarily seen and retained unhashed in memory, metadata and directory are co-located, and full content fingerprints with metadata are persisted centrally. The per-feature warnings are generally clear, but implicit sharing/AI on online enable and the absence of a single security-level control should be addressed before claiming privacy-by-default or complete anonymity against a compromised registration server.
