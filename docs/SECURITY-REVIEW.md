# Security and privacy review, December 2026

Two AI models inspected Zest separately, by reading the code: DeepSeek V4.1 and Claude Fable 5.2. A third, Claude Opus 5.6, checked each of their findings against the current code, tried the main ones on a private copy with made-up data, and wrote this report. It also helped write the code, so treat its opinion as that of an interested party.

**No independent person has reviewed Zest yet.** This doesn't replace that.

| | Code read | Report |
|---|---|---|
| DeepSeek V4.1 | `4b62908`, before version 2 of the protocol | [Full report](security/deepseek-security-inspection.md) |
| Fable 5.2 | `a2d4e31`, with version 2 | [Full report](security/fable-security-inspection.md) |
| This assessment | `4a4b067`, the current code, 30 December 2026 | |

## The short answer

The encryption between devices and a home server held up. Neither review found a way to read titles or video on the way, or to get in without the private code or a paired device.

Privacy from our own registration service is weaker. The question was whether someone who breaks into it could learn who has what:

| What they get | What they learn |
|---|---|
| A copy of the database | Which films and series have been looked up, by nobody in particular. Nothing with a home's address, unless its private code is easy to guess |
| Control of the running service | Each home's internet address beside every title it looks up, from then on |

So "nobody can find out what is on your server" is true of our database and not of the service itself. Zest should not claim more than that until lookups go through a relay run by someone else.

## Findings

**Tried** means we made it happen on a private copy. **Read** means the code plainly does it. Findings 1, 3 and 12 were fixed the same day and are in version 0.1.4. The rest were fixed in the code after that, except for the part of finding 2 that needs another organisation. They need a newer registration service, server and apps, all updated together.

| | Finding | Severity | Found by | Checked |
|---|---|---|---|---|
| [1](#1-easy-codes-can-be-guessed-through-the-service) | Easy private codes can be guessed quickly through the service. **Fixed** | High with automatic approval, otherwise medium | Fable | Tried |
| [2](#2-whoever-controls-the-running-service-sees-addresses-with-titles) | Whoever controls the running service sees addresses with titles. **Software ready**, needs someone to run it | High, already documented | Both | Read |
| [3](#3-online-choices-are-ticked-for-you) | Online details, suggestions, sharing and AI are ticked for you on a new library. **Fixed** for details and AI | Medium | Both, in part | Read |
| [4](#4-unknown-titles-travel-furthest) | Titles nobody knows, which may be personal, travel furthest and are kept 30 days. **Fixed** for what is kept | Medium | Fable | Tried |
| [5](#5-the-database-holds-readable-titles-and-exact-times) | The database holds readable titles and exact times. **Fixed**, apart from public titles | Medium | Fable | Tried |
| [6](#6-a-fingerprint-points-at-one-file) | A file's fingerprint, or its first 5 characters, points at one file. **Fixed** | Medium | Both | Tried |
| [7](#7-the-same-device-can-be-recognised-on-any-network) | A device can be recognised on any network. **Fixed** | Low to medium | Fable | Read |
| [8](#8-sizes-can-give-a-title-away) | Sizes of posters, subtitles and video can give a title away. **Fixed** for pictures and subtitles | Low to medium | Fable | Read |
| [9](#9-records-meant-to-be-separate-can-be-matched) | Records meant to be separate can be matched. **Fixed** in the database | Low | Fable, DeepSeek in part | Tried |
| [10](#10-addresses-are-kept-in-memory-unhashed) | Internet addresses are kept in memory, unhashed, for up to a day. **Fixed** | Low | Both | Read |
| [11](#11-a-web-page-can-use-up-pairing-attempts-at-home) | A web page can use up pairing attempts at home. **Fixed** for ordinary browsers | Low | Fable | Read |
| [12](#12-the-web-server-in-front-does-not-pass-on-the-rokus-request) | A Roku can't find a server that has moved. **Fixed** | A fault, not a risk | This assessment | Read |

### 1. Easy codes can be guessed through the service

A home server allows a few wrong codes an hour. The registration service had no such limit of its own: `locate` fell under the general 120 requests a minute for each address (`central/src/main.cpp:92`). Someone who knows the email can turn a guess into a lookup ID, ask for its record and see whether it opens. In our test 120 different IDs were answered in a tenth of a second before the limit, and the right 4-digit code opened the address record.

| Random code | Longest it lasts against one address |
|---|---|
| 4 digits | 83 minutes |
| 6 digits | 6 days |
| 8 digits | 19 months |
| 20 digits, or five random words (what Zest suggests) | Far beyond reach |

Many addresses at once shorten these in proportion. It works only on servers with remote access on.

A right guess shows the server's outside and home addresses. The person must still be approved, **unless new devices are approved automatically, and then they are in** at their first attempt. The home server's limits never come into it.

The strength of a code stays its owner's choice. The faults are that the service makes guessing cheap and that our warnings understate it.

While fixing this we found a second way to test a guess, which both reviews and the first version of this report missed. Trying to register an ID that belongs to someone was refused in a way that showed it exists, at the same 120 a minute.

**Fixed.** Each network can now ask about, or try to claim, 30 IDs an hour that nobody has registered. After that it gets no answers, even for a right guess. Finding your own server isn't counted, nor is asking again about the same ID, so people who share an address don't use up each other's. When we repeated the attack, it stopped at 30.

| Random code | Longest it lasts against one address now |
|---|---|
| 4 digits | 2 weeks |
| 6 digits | 4 years |
| 8 digits | 380 years |

The warnings about easy codes and remote access now say that someone who knows the email could learn the home's address.

**What remains:** someone with a thousand addresses is a thousand times faster, so a 4-digit code would still fall within the hour. No limit can fix that without locking people out of their own servers. Fable suggested a limit for each ID, which would not help, because every guess makes a different one.

### 2. Whoever controls the running service sees addresses with titles

Requests are encrypted to the service, which has to open them to answer. At that moment it has the caller's address and the title (`central/src/main.cpp:107-128`). Our code records neither, but an intruder's could. The same service also handles server addresses, so an intruder could tie the two together.

DeepSeek suggests splitting the service into separate parts. That helps only if different people run them.

**Software ready, not closed.** Zest can now send lookups through a relay. The relay sees addresses but not contents, and the service sees contents but only the relay's address. The home server still fetches the service's key directly, so a relay can't swap it, and the service accepts only lookups from relays, never address records. `deploy/zest-relay.nginx` sets one up. We used our own message encryption, which is already post-quantum, and not the standard called Oblivious HTTP.

**What remains:** it protects nobody until an organisation other than ZestDeck runs one. A relay of our own would be the same promise in two places. Until then, `--proxy` or your own service avoids it.

### 3. Online choices are ticked for you

When someone added a film or TV library, the page had "Look up details online" and the three choices below it already ticked (`server/web/app.js`, `choices`). The page explains each one, so it isn't hidden, but [the specification](SPEC.md) says lookups are something you choose. Its decision that suggestions, sharing and AI start on assumed that person had switched lookups on first.

DeepSeek says that switching lookups on later sets the other three. It doesn't: they show their own state, and it is the starting value that is on.

**Fixed.** "Look up details online" and AI now start unticked. Suggestions and sharing still start ticked, as decided earlier, but do nothing until lookups are on. Libraries that already exist keep their settings.

### 4. Unknown titles travel furthest

A title is worked out from a file name. If no database knows it, it goes to OMDb, TVmaze, Wikimedia and, if AI is on, DeepSeek. The service keeps it for 30 days as "not found". In our test a made-up family title in a film library was stored in full. Those are the names most likely to be personal. Home videos libraries are never looked up.

**Fixed.** AI is off to begin with, and its help says that unknown names can be personal. A title that wasn't found is now stored only as a keyed hash.

**What remains:** the title still goes to those services when it is asked about. That can't be avoided without knowing beforehand which names are personal.

### 5. The database holds readable titles and exact times

Each answer is stored under a name such as `film|the matrix|1999` with the second it was fetched. A home's lookups come about 3 seconds apart, so while there are few users a run of them is probably one home's library. No address or server is stored with it.

**Fixed.** What was asked is stored as a keyed hash, and the answers are encrypted. The key is in a file on the service's machine, not in the database. Times are rounded to the day. Rows written before are converted when the new version first starts.

**What remains:** the list of titles and posters stays readable. That was a decision, so that the database can be searched by IMDb number. It holds only films and series that public databases know. The order of the rows still hints at which were asked about together.

### 6. A fingerprint points at one file

A fingerprint is the same for every copy of a file. The shared corrections hold whole fingerprints beside IMDb numbers, so someone who has a file can check whether a user corrected it. They can't tell who.

To get suggestions, Zest sends only 5 characters, "which many files share". With 1,048,576 possible values and few corrections so far, they usually match one file or none. In our test they matched one.

**Fixed.** The service now says how many characters are useful. While it knows few files the answer is none: it sends the whole list, and the home server picks from it. It asks for another character only when a beginning would cover more than 512 files. The wording is corrected.

**What remains:** someone who has the same file can still see that somebody corrected it. Storing keyed fingerprints, as DeepSeek suggests, would break matching, because every home server has to work out the same value.

### 7. The same device can be recognised on any network

Each session starts with the device's fixed number, unencrypted. Someone watching two networks can tell that the same device used both. The app also tries its saved home addresses wherever it is, so a machine that has such an address in a hotel receives the number. It can't use it to get in.

**Fixed.** The number is replaced by one made from the device's secret, different for every session. We found that a Roku could be recognised in the same way, and fixed that too.

**What remains:** addresses, and the pattern of use.

### 8. Sizes can give a title away

Lists and details are padded to hide their length. Pictures, subtitles and video aren't. Public posters have sizes that anyone can look up, so someone watching the connection might recognise some. This matters mostly away from home.

**Fixed for pictures and subtitles.** They are padded to the next power of two, and to at least 32 KB.

**What remains:** two pictures of very different sizes can still be told apart. The pattern of a video's sizes isn't hidden, as that would take much more data.

### 9. Records meant to be separate can be matched

A server signs with one key whatever its private code, so its old and new records have the same owner. A Roku's record has its own key, but in our test it was registered in the same second as the main one, with the next number. A stolen database shows both. The records themselves stay encrypted.

**Fixed.** Every record has a signing key of its own and its own count, and the stored time is rounded to the day. Servers that are already registered hand their record over to the new key by themselves.

**What remains:** records sent moments apart from one address can be tied together by whoever controls the running service, as in finding 2.

### 10. Addresses are kept in memory unhashed

To apply its limits, the service remembers addresses for up to 24 hours. They are never written to disk, crash copies are off, and the live machine has no swap space. Hashing them with a random key, as both reviews suggest, protects against part of the memory leaking. It wouldn't stop someone who can read all of it, since the key is there too.

**Fixed.** They are hashed with a random key that is made at each start and never stored.

### 11. A web page can use up pairing attempts at home

The home server answers web pages from anywhere, because the LG app is one. A page open in a browser at home could make wrong guesses that count as coming from home, 60 an hour, and stop new devices pairing for a while. Many browsers now ask first. Paired devices aren't affected.

**Fixed.** Requests from websites are refused. A page with no address of its own is accepted only from a browser that says it is an LG TV, because the LG app is one.

**What remains:** a page opened in an LG TV's own browser could still do it.

### 12. The web server in front does not pass on the Roku's request

The Roku asks at `/v2/locate`, but the live web server and the setup in `deploy/zest-registration.nginx` passed on only `/v1/`. A Roku away from home, or whose server has moved, would get nothing. Neither review noticed, and our tests don't go through that web server.

**Fixed** in the file. A test now compares it with every address the service answers. The live service has it too, and answers there.

## Uploads, added since

The web admin can now receive videos. Neither review has seen this code. It was tested against forged and oversized requests, unsafe names, links put in its way, and a server that lies to the part that writes files.

- Only someone signed in to the web admin can send anything, and only from the home network.
- The server that faces the network still can't write among your media. It leaves files in its own folder, and the converter, which has no network, puts them in place after checking them again.
- Someone who took over the server could use this to add videos, pictures and subtitles to folders. They couldn't replace a file or add one of another kind.

## Smaller points

| Point | Our view |
|---|---|
| No single "security level" setting (DeepSeek) | A fair idea. A summary on one page of what is switched on would do more than a preset |
| The admin's log has addresses, device names and folders (DeepSeek) | Accepted. It stays in the server's memory, is seen only by the admin, and is how they spot an intruder |
| The service's daily key is vouched for only by its certificate (both) | True, and documented. A long-term signing key built into the apps would close it |
| Recent messages could be opened by someone who reads the service's memory (DeepSeek) | True of any service that answers questions. Finding 2 covers it |
| One-time setup code and pairing number in the server's own log (Fable) | Accepted. The code works only until setup is finished, and the number isn't a secret |
| The library file at home isn't encrypted (Fable) | Accepted and in the README. Use disk encryption |
| The LG app keeps its secret in the browser's storage (Fable) | True. We should find out whether LG lets apps use safer storage. Remove the TV from the server if you sell it |
| PostgreSQL might log slow requests, with titles in them (Fable) | Not checked. We couldn't read that setting |
| Wording that leaves something out (Fable) | Agreed. See the next table |

| Text in the web admin | What is wrong |
|---|---|
| "The address is encrypted, and only your devices can read it" | Not true with an easy code. **Fixed** |
| Easy code: "You'd still have to approve their device" | Left out that they can learn your address, and that automatic approval removes this step. **Fixed** |
| AI: "When no database knows a title…" | Left out that those can be personal names. **Fixed** |
| Suggestions: "which many files share" | Wasn't true. **Fixed** |
| Roku one-time code | Doesn't say that a Roku's video is protected less well |

## What held up

Both reviews checked these in the code.

- The email and private code never leave your home. Each app and the home server keep only keys made from them.
- The service's database has no column for an internet address, and the service logs no requests.
- The service refuses any request with a field it doesn't expect, so a mistake in Zest can't quietly send more.
- Home videos are never looked up or shared. File names and paths are never sent as they are.
- Each session has new keys, so learning a secret later doesn't open old recordings. Copies of a request are refused.
- Someone pairing must prove that they know the code before the server tells them anything.
- Registering an address needs two signatures and a newer time. An unknown ID gets a fake record.
- The web admin's sign-in, its protection from other websites, and the limits placed on the services.

DeepSeek also read the tests and listed the kinds of attack that they cover. It didn't run them. Some it describes were for version 1 of the protocol and have since been replaced.

## Fixed before this report

An earlier AI review of version 2 found five faults that could be used in practice. They were fixed on 30 December 2026 and the attacks repeated.

| Fault | After the fix |
|---|---|
| Strangers could fill every connection | One address can hold 8 of the 64 places for strangers |
| A copied start message could push out a device's sessions | Each works once. Of 80 sessions under attack, none was lost |
| Slow readers could fill the server's memory | It peaked at 48 MB, down from 1.4 GB |
| A removed Roku's address record could outlive it | It is always emptied |
| A Roku's second session could fail | It works |

## What to do, in order

1. Done: limit guesses, pass on the Roku's request, and untick online details and AI (1, 3, 12).
2. Done: update the live registration service.
3. Done in the code: the database, addresses in memory, websites at home, fingerprints, device numbers, padding and separate records (4 to 11).
4. Update the registration service first, then servers and apps together. Older apps can't start a session with a newer server.
5. Find an organisation to run a relay (2).
6. An independent review by people.

## Not covered

- The mathematics of the encryption. The reviews looked for mistakes in how it is used.
- The code that reads video files, for memory faults, beyond our own tests.
- Third-party code, the packages and the build system.
- A real LG or Roku TV. Neither app has run on one.
