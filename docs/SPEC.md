# Zest v1 specification

Status: agreed for milestone 1, 2026-12-28.

Items marked **[decided]** were chosen by the project owner. Items marked **[proposed]** are engineering defaults that still need agreement.

## 1. Overview

Zest is a privacy-focused, self-hosted media system with three parts:

| Part | Purpose | Platform |
|---|---|---|
| Server | Indexes, converts and streams media | C++ on macOS and Ubuntu |
| Client | Browses and plays media | iOS, iPadOS, tvOS, and LG and Roku TVs from 2022 or later |
| Directory | Lets clients find a server's current address | Small hosted service, self-hostable |

### In v1 [decided]

- Films, TV series and home videos
- Household profiles with PINs and restrictions
- Direct remote access, without a relay
- Server-side conversion for formats Apple devices can't play

### Not in v1 [decided]

- Music
- Offline downloads (the API must leave room for them)
- Relay servers or NAT hole punching
- Separate user accounts for sharing with friends

### Ports [decided]

| Port | Use | Exposure |
|---|---|---|
| 42420 | Encrypted client protocol | Home network, plus internet if remote access is enabled |
| 42421 | Web admin | Home network only |

## 2. Privacy rules

1. The email address and private code never leave the client in any form that reveals them.
2. Nothing identifiable appears outside an encrypted payload.
3. Private codes are never written to logs, crash reports or analytics. There is no analytics.
4. Online metadata lookups are off until the admin opts in.
5. Documentation must state plainly what each party can still observe (section 9).

## 3. Private code

- Three styles **[decided]**: number, multiple words, or password.
- Codes below the minimum strength are refused unless the person ticks "Use this code anyway" **[decided]**. The page says why it is a bad idea. Even then a code needs 4 letters or numbers.
- An easy code weakens the directory record too: someone who knows the email could work out the lookup ID and read the address. How strong the code is remains the person's own choice, with remote access as well **[decided]**. The web admin warns, and never refuses or switches anything off.
- Minimum is about 64 bits **[decided]**: 20 random digits (66 bits) or 5 random words from a 7,776-word list (65 bits).
- Setup generates a passing code by default.
- User-written codes are rated by an estimator that checks common passwords, patterns, dates and repeated characters. Length alone is not sufficient.
- The displayed time assumes a million guesses a second, far beyond one graphics card against Argon2id.
- The strength display gives an honest estimated cracking time and the reason for any rejection.

The estimator can only guess at human-chosen codes, so the interface recommends generated ones.

## 4. Cryptography [proposed]

Use established libraries only; no custom primitives.

| Purpose | Algorithm |
|---|---|
| Stretching the private code | Argon2id |
| Key derivation | HKDF-SHA-256 |
| Key exchange | Hybrid X25519 + ML-KEM-768 |
| Encrypting | AES-256-GCM |
| Proving who is who | A random 256-bit secret for each device, given to it when it is approved |
| Signing the address record on the registration service | Hybrid Ed25519 + ML-DSA-65 |
| Roku, which has neither AES-GCM nor a key exchange | AES-256-CBC with HMAC-SHA-256, and that secret |

The hybrid approach stays secure if either the classical or the post-quantum half is broken.

- Server: OpenSSL 3.5 or later, bundled where the operating system version is older.
- Client: Apple CryptoKit, which sets a minimum of iOS, iPadOS and tvOS 26 **[decided]**. An Argon2id library must be added separately.

### Keys derived from the email and code

    root = Argon2id(password = code, salt = SHA-256("zest-v1" || normalised email))

HKDF derives independent values from `root`:

- `lookup_id`: where the record lives in the directory
- `record_key`: encrypts the address record
- `pairing_key`: authenticates first-time pairing

Argon2id starting parameters are 64 MiB and 3 passes, to be tuned on the oldest supported Apple TV.

### Sessions

- Every session starts with a fresh key exchange, so a leaked code or device secret does not unlock recorded traffic.
- Each direction has its own key, every message its own nonce, and a repeated request is refused.
- The server remembers which kind each device is, so nobody can talk one down to weaker encryption.

[The protocol](PROTOCOL-2.md) is written up separately, and must be independently reviewed before a public release.

## 5. Pairing and devices

1. The user enters the email and private code on the client.
2. The client finds the server through Bonjour or the directory.
3. They exchange keys, and the client proves that it knows the code before it learns anything from the server.
4. Both the client and web admin show the same short verification number.
5. The admin approves the device **[decided]**. The app then asks whether the server showed the same number, and saves nothing until the person says yes. Someone who knows the code could otherwise answer in the server's place.
6. The server gives it a secret of its own. Later connections use that, not the private code.

- Approving new devices automatically can be turned on in the web admin **[decided]**. It is off to begin with and needs the admin password, because the private code is then all that keeps people out. The log records each device let in this way, and the app says that nobody was asked.
- Each device can be revoked individually.
- Pairing attempts are rate-limited, and pending requests expire.
- Changing the private code does not disconnect paired devices; they receive the new directory details over their encrypted connection.
- After pairing, a client keeps only the keys that find the server and its own secret, not the email or code.
- Client secrets are stored in the Keychain as this-device-only, never synced to iCloud **[decided]**.
- Server secrets use the macOS Keychain, or an owner-only file on Linux. An older Mac server moves its keys when it next starts, and the file lets go of them only once they have been read back from the Keychain. If the Keychain cannot be used then, they stay in the file. A data folder chosen by hand, other than the usual one, keeps using the file.
- The Keychain entry is open to every program in the same Mac account. Zest has no developer certificate yet, so macOS sees each update as a different program and would refuse it. With a certificate, the entry can be limited to Zest.

### Local discovery

The server advertises a generic Zest service over Bonjour with a random ID. It never includes the email, a hash of it, or the server's owner. Clients need the iOS local network permission.

## 6. Protocol on port 42420

Encrypted JSON over ordinary HTTP/1.1, and video as encrypted bytes **[decided]**. [The protocol](PROTOCOL-2.md) has every detail, with worked examples, and [the list of methods](PROTOCOL.md#methods) what a device can ask for.

- A home server answers for itself, with no reverse proxy in front of it **[decided]**, so it limits slow and excess connections itself.
- Anything it cannot open gets one and the same refusal, so a stranger learns nothing from trying.
- The registration service is separate: HTTP/1.1 behind nginx, with a public certificate from Let's Encrypt **[decided]**.

## 7. Registration service

One central service, `zest-registration`, holds server addresses and the film and TV cache **[decided]**. It runs at `https://registration.zestdeck.com` behind nginx, which picks it out by host name **[decided]**, on a machine shared with other ZestDeck projects **[decided]**. The service speaks HTTP/1.1, and its certificate is a public one from Let's Encrypt, made and renewed by certbot, never one of our own **[decided]**. Zest stays free **[decided]**.

The two jobs share a program and database but no data: they use separate tables with nothing linking them, a metadata request that carries an ID is refused, and home servers use a separate connection for each request.

### Storage

- The production service keeps its data in PostgreSQL **[decided]**. What was looked up is stored under keyed hashes, whether it was found or not, and stored answers are encrypted. The key is in a file on the service's machine and not in the database. Times are kept to the day. `titles` and `posters` stay readable, so that the database can be searched by IMDb number **[decided]**. Connection details, including the password, are in an owner-only settings file on its machine, never in the code or logs.
- A database on another machine must be reached over TLS with its certificate checked. The service refuses to start otherwise. The link is post-quantum if the database server supports it, which needs OpenSSL 3.5 or later there.
- If the database goes away, the service answers with an error and reconnects by itself.
- SQLite remains for tests and for people who run a small service of their own.

### Addresses

- Self-hostable **[decided]**. The address is configurable on both server and client.
- Stores only: `lookup_id`, encrypted address record, a fingerprint of the server's signing key, last update time. Each record has a signing key made only for it, so the service never sees a server's real identity and cannot match two records of one server.
- The address record holds public and local addresses and the port, padded to a fixed size.
- The first registration for a `lookup_id` records a signing key; later updates must be signed by it. A server reinstalled with the same email and code must wait for the old record to expire, or make a new code.
- Servers update on address change and periodically. Stale records expire after 30 days **[proposed]**.
- Lookups are rate-limited. A missing record returns a random-looking response, so probing reveals little.
- The service keeps no IP address logs.

### Central metadata cache

A central service looks up film and TV details in OMDb with the project's own key and in free sources, and keeps them so the key is not used twice for the same title **[decided]**. This replaces direct lookups from each server. Lookups are opt-in per library, and home videos are never looked up **[decided]**.

How it works:

- A request holds only type, title, year, season or IMDb ID, or for a search, whether it is for a film or a series. The cache refuses anything else, so a later mistake cannot send it private data.
- Free sources fill what OMDb lacks **[decided]**: TVmaze for series, seasons, every episode's name and summary, and posters; Wikipedia and Wikidata for films; Wikimedia Commons for film posters. They work without an OMDb key. The service keeps within what each asks for: 20 requests in 10 seconds for TVmaze, and for all Wikimedia sites together 200 a minute, three at once. Wikimedia allows only 10 a minute unless the service names a contact page, which is the `ZEST_CONTACT` setting. If one cannot be reached, the answer is marked as partial and the home server asks again the next day.
- Posters are fetched by the service, stored in its `posters` table in base64, and sent to home servers in encrypted messages. A server that loses its copies gets them again from there. A home server can only ask for a picture the service has offered, by reference, so the service cannot be made to fetch any other address.
- Titles travel in the encrypted body, never the address. The cache logs nothing about requests, and holds IP addresses only in memory for rate limiting.
- Every request and reply is encrypted to the service itself with X25519 + ML-KEM-768, inside ordinary HTTPS. The web server in front sees only that an IP address sent a message, not its contents or kind. The service's keys are held in memory and replaced daily.
- Each server uses a new connection per title, in random order with pauses, so a library is not one recognisable list.
- TV uses one request per series and one per season, not one per episode. Season results have episode titles and ratings but no summaries.
- Details saved beside the media file win over online ones. A wrong film or series can be fixed by entering its IMDb ID. A series is fixed as a whole, including episodes added later.
- The OMDb key is given to the cache when it starts, and is never in the code. Anyone hosting their own cache supplies their own.
- OMDb answers with its nearest title, which can be a podcast episode about the film. If its title is not the one asked for, or its entry is empty, a free source with that exact title decides which IMDb number is right. The same goes for a film OMDb has under another year. An empty entry with another title is never used.
- If a source is too busy to say whether a title exists, the home server sets that title aside for 10 minutes and carries on with the rest. After five in a row it stops for 10 minutes.
- An entry starts with the video file: its name, and the title, series, description, genre and year stored inside it. Files beside it come next, then online sources, which only fill gaps. What the file says about itself stays on the home server, except for a title, year or IMDb number used to look it up.
- Each video has a checklist **[decided]**: the file, the files beside it, each online source, AI, the episode and the poster are marked as added, nothing found or waiting. The web admin shows it for each title with a count for the library, and the app says what is still to come. A title that lacks a source is asked about again after six hours.
- When an update of Zest changes what is looked up, the old details stay until newer ones arrive.
- Details are refreshed after 180 days when asked for again; missing titles are retried after 7 days. If the key runs out or OMDb is down, stored details are still served.
- A daily limit protects the key, with a smaller limit per visitor. An IPv6 visitor counts by network (/56), because one home has more addresses than anyone could count.
- One visitor can have 12 questions waiting on other services, and everyone together 60, so nobody can take up every connection.
- Each film, series and episode also has a row of its own under its IMDb number **[decided]**, with its details and the hashes of its files. See "Titles and their files" below.
- The cache is tidied every hour. Titles not found go after 30 days, and only 4,000 pictures and the newest 500,000 free pages stay. Titles' own posters are the last pictures to go. OMDb and AI answers, and pictures people have chosen, are never dropped.

### Titles and their files [decided]

The database can be searched by IMDb number or by file hash. A view called `metadata` puts the two together, one row for each title:

| Column | Example |
|---|---|
| `imdb`, `season`, `episode` | `tt0303461`, 1, 6. An episode goes under its series' number, and season and episode are 0 for a film or a whole series |
| `kind`, `title`, `year` | `tv`, `Shindig`, 0 |
| `file_hashes` | `abc123\|bcd321\|bbb411` |
| `data` | Everything else known about it, as JSON, with where it came from |
| `added`, `waiting` | `OMDb\|TVmaze`, `poster`. The sources that have given something, and those still to be asked |
| `poster` | The picture's `ref` in the `posters` table |

The `posters` table has one row for each picture: `ref`, the `imdb` number and `title` it belongs to, the `address` it came from, its `type`, the `picture` in base64 and when it was `updated`. A picture that was offered as a choice, and is not a title's own poster, has no number or title.

- Only choices people make by hand add a hash **[decided]**. Automatic matches do not: they would tell the service about far more of each library, and every server would make the same mistake.
- The hashes come from people's corrections, one row for each in the `shared` table, and the list is made from those when it is read. So two people adding a hash at once cannot lose one, and taking back a correction removes its hash.
- If people disagree about a file, its hash is listed only under the answer most of them gave. A file holding several episodes is listed under each.
- The details come from lookups. An answer that lacks a source for the moment never replaces a whole one, nor does one without OMDb replace one that has it.
- A number that people have used but nobody has looked up yet has a row with no title. It is filled at the first lookup.
- Up to 500,000 rows with neither OMDb details nor a file are kept, newest first. The others are never dropped.
- When nobody has asked anything for 20 seconds, the service goes back to a title that is still waiting for a free source or a poster, at most once an hour for each. It leaves OMDb for when someone asks, to save its key. It also downloads one poster at a time for titles that name one, until it holds 4,000.
- When a home server asks what a file is, the title now comes with the answer. Before, it had to ask about the IMDb number next, which hinted at which file it had.

### AI reading [decided]

When no database knows a title, or an article lists no genres, the service can ask DeepSeek. It is off unless the service has a `DS_API_KEY`.

- It works out what a title might be, such as "fierfly", and picks genres and a two-sentence summary from a public article.
- DeepSeek is sent only a title the service had already received, or a passage of a public article. It never gets a file name, a folder, or anything about who asked. It sees the service's address, not the home server's. DeepSeek is based in China, and people are told this before they switch it on.
- A guess counts only if a database confirms the title exists. If it does not plainly fit the name, it is offered as a suggestion and never applied.
- Thinking is off and answers are capped at a few dozen words. Measured on 2026-12-28: about 95 tokens for a title and 350 for an article. Each question is asked once and kept. There are daily limits, 300,000 tokens for the service and 200 questions for each visitor.
- Text from outside is treated as data. Instructions hidden in a title or article can at worst produce a wrong guess, which still needs a database to confirm it.
- Each library has a switch for it, "Let AI work out unknown titles".

Licence, read 2026-12-28: OMDb's home page licenses its content under CC BY-NC 4.0, which permits keeping and sharing it with credit, for non-commercial use only. So:

- Zest is free, which fits. Charging for the app or service later would need OMDb's agreement.
- Every source is credited wherever its details are shown. TVmaze and Wikipedia are CC BY-SA 4.0, and Wikidata is CC0.
- Film posters are used only if Wikimedia marks them as public domain, because other free licences need the artist credited beside the picture. Few modern films have one. TMDB would fill that gap, with its permission and a key.
- OMDb's separate terms page (2015) is stricter: it limits copying to personal use and bars redistribution, building an index or a business without written permission. The two pages conflict, so **get written confirmation from OMDb before public launch**.
- Posters are not fetched from OMDb. It limits its poster service to patrons and does not state who owns the images. Posters saved beside media files still work.

## 8. Remote access

- Off by default. Switching it on needs the admin password. Any private code will do, even one of 4 characters **[decided]**. The page warns if the code is easy to guess, and says more if new devices are also approved automatically.
- Direct connections only **[decided]**: IPv6, NAT-PMP, UPnP, or manual port forwarding. UPnP is tried when NAT-PMP does not open the port. Only answers from the home router itself are used, and it cannot send the server to another address. A port another device already has is left alone, and two others are tried. Some routers only open ports for good, and those stay open until remote access is switched off.
- The server registers its public address, then its home addresses, in the encrypted record. It asks the router every 5 minutes, so a new address is registered within minutes. If the router doesn't say what its address is, the server asks the registration service every 10 minutes instead.
- The admin page says whether devices can connect. The registration service tests this by connecting back to the address that asked, and to no other.
- Only port 42420 of the server is opened. The web admin stays on the home network.
- Outside connections have their own limits, so a flood of them cannot lock out devices at home. At most 64 may be waiting to prove who they are, and 8 from one address.
- While remote access is off, connections from outside are refused as before. Switching it off ends any that are open.
- Slow uploads get the original file. A lower quality for slow connections is not planned for v1.
- Users behind CGNAT without IPv6 cannot connect remotely in v1. The interface must say so clearly.

## 9. What others can still see

| Observer | Can see | Cannot see |
|---|---|---|
| Directory operator | Source IP of servers and clients when they connect, and timing | Email, code, record contents, media activity |
| Internet provider | That two addresses communicate, timing and volume | Contents, titles, account |
| Metadata cache operator (the project) | Server IP and each title looked up, while handling the request, if enabled | Email, code, account, file names, who is watching, profiles |
| OMDb, TVmaze, Wikimedia and DeepSeek | Titles the cache has not already stored, and the cache's own IP | Which server or household asked |

The same service handles addresses and metadata. Not linking or logging them is a promise, not a technical guarantee: an operator who recorded IP addresses could link a household's registration to the titles it looks up. Hosting your own, using an outbound proxy, or a relay run by another organisation avoids relying on it. The relay is built (`--relay`), but nobody runs one yet. The message encryption protects against recording traffic now and decrypting it later. The service's key is vouched for only by its HTTPS certificate, so it does not protect against someone who controls the web server and actively swaps the key.

The directory cannot *read* the encrypted record, but it necessarily sees the IP of whatever connects to it. The no-logs rule is a promise, not a technical guarantee. Self-hosting or an outbound proxy avoids relying on it.

## 10. Server

### Stack [proposed]

C++20, CMake, SQLite, OpenSSL and Asio. FFmpeg runs as a separate process, which isolates crashes and malicious files and keeps its licence separate from Zest's.

### Libraries

- Each library has a type (films, TV or home videos), one or more folders and its own settings. All of these, and its name, can be changed later in the web admin. The last folder stays, and folders cannot overlap.
- Changing the type works every title out again and keeps corrections made by hand. A library made into home videos is no longer looked up, and what it shared is taken back.
- A series can be split between folders and drives. Zest shows it as one, even when the spelling differs or only one of the folders gives the year.
- Folder watching plus scheduled rescans.
- Home video libraries are never looked up online **[decided]**.
- Media folders are only ever read, unless converting is switched on for a library **[decided]**. Files are never moved. The one other thing written there is what someone uploads, below.

### Working out titles

Everything comes from names, in this order. Details in an NFO file or a correction made by hand win over all of it.

**Films**

1. The file name up to the last year, so `The.Matrix.1999.1080p.mkv` is The Matrix (1999). A year in the future is part of the title.
2. If the file has no year, a folder such as `The Matrix (1999)`, when it holds one video or the file starts with the same title.
3. A folder without a year only replaces names that say nothing, such as `movie.mp4` or `title_t00.mkv`.

**Which series**

1. `tvshow.nfo` in the series folder.
2. The folder above a season folder, so `Kids/Bluey/Season 2` is Bluey. `Bluey Season 2` and `Bluey.S02.1080p` work too.
3. Without a season folder, the nearest folder, unless the file names a different series. `Kids/the.office.s02e11.mkv` is The Office.
4. The start of the file name.

Names are compared without capitals, punctuation, accents, "The" at the start, or the difference between "&" and "and". A year in brackets separates series with the same name. If a library has just one year for a name, folders without the year join it. If it has two, they are shown as "Doctor Who (1963)" and "Doctor Who (2005)", and folders without a year stay apart.

**Season and episode**, first match wins

1. `S01E02`, also `S01E02-E03` and `S01E02E03` for files with several episodes
2. `1x02`
3. `Season 1 Episode 2`
4. A date, `2024-03-15`, for daily programmes: the season is the year
5. `Episode 2`, `Ep 2` or `E02`, with the season from the folder, or season 1
6. A number at the start or after the series name, such as `02 - Title`. `203` in season 2 is episode 3

Videos with none of these are listed under the series without a number. IDs in names, such as `{imdb-tt0083658}`, are used for looking up details.

Trailers, samples and folders such as `Extras` and `Featurettes` inside a film's or series' folder are left out.

### Identifying videos by hand [decided]

- Each video gets a hash of its size and 16 samples from across the file, about 1 MiB of reading. Corrections and watch progress follow it when the file is renamed or moved, within a server. A copy gets the corrections but not the progress. Files under 64 KiB are not hashed.
- Zest is unsure when a title has no match online, a film has no year, a video in a TV library has no series or episode number, or a film's name looks like an episode. A title from an NFO file is trusted.
- A series without a match is asked about once, and the answer covers every episode. A folder of clips can be marked as personal videos in one go.
- Films that only lack a year come last in the list, and can all be accepted together.
- Videos Zest is unsure about go in a "Needs identifying" list. The app shows it as a row in the library, only to profiles with no age limit and access to every library.
- The app shows the file name, asks for film, series or personal video, and offers suggestions from connected services, plus a search.
- The same screen edits any video later. Titles and episode names come from what is found online, and year, season, episode, age rating and genres are chosen from lists. Typing is only for a title nobody knows and the IMDb number. The score cannot be edited **[decided]**.
- A video marked as another kind stays in its library and is shown as the chosen kind. Files are never moved.
- A personal video in a film or TV library stays hidden from profiles with an age limit, so a wrong answer cannot show them something unsuitable. It is not looked up online from then on.
- Searches happen only when someone opens a video to identify it or presses search, and only in libraries with online lookups on. They go through the central cache, and the home server keeps the answers for 30 days.
- After choosing a title, a person can choose its poster from those found online. The choice covers the whole series, and wins over a poster beside the files.
- A person can also use a picture of their own, from Photos, a file, or copied from a web search that opens in their browser **[decided]**. The app shrinks it and writes it out again, so details such as where a photo was taken are left behind. It is kept on the home server, and is never shared.
- Any video can be corrected later from its own page, or set back to its file name.

### Sharing identifications [decided]

Built, but not for public release until the privacy page describes it.

- Settings per library: get suggestions, contribute corrections, and AI reading. The first two start on **[decided]**, but do nothing until online details are switched on for the library. AI starts off **[decided]**, since the 2026-12-30 security review.
- Libraries made before this existed start with all three off. The web admin asks about them once, so nothing corrected earlier is sent without a question.
- Only choices people make by hand are contributed: the hash, film or series, IMDb ID, season and episode, and the age rating, genres and poster if they were changed. File names, accounts and server IDs are never sent. A correction to a series is sent for each of its episodes.
- Age ratings and genres come from fixed lists, and shared posters are ones the service has offered, so nobody can put their own words or pictures in front of other people.
- The app shows a switch with each correction, to keep that one on the server.
- Nothing about personal videos is ever sent, including that a file is one.
- Lookups send at most the first 5 characters of a hash, and the server picks the match from the results. The service says how many are useful: none while it knows few files, and one more each time a beginning would cover over 512.
- Each choice is sent with a random-looking number made from a secret on the home server and the hash. It stops one server counting twice, and cannot link a server's choices to each other. Undoing a choice, or switching the setting off, takes it back.
- A network has one say about each file a day, and a file at most 100, so nobody can outvote everyone else. The service knows the network only in memory.
- One server's answer is enough to be suggested. The number of servers that agree is shown, and nothing is applied automatically.
- The privacy page must describe this before it goes live.
- Sharing subtitles and cover images is an open item (section 17).

**Linking to a series**

- Tags such as "Complete Series", "S01-S04" and release details are dropped from series names, and a series found in a film library is treated as one.
- An episode without a number is matched by its title against the series' full episode list, so `Firefly/Shindig.mp4` becomes season 1, episode 6. Only an exact match with one episode counts.
- Descriptions stored inside MP4, M4V, MOV and MKV files (title, series, season, episode, year, summary, genre) fill gaps. They never overrule a name, an NFO file or a correction, because many are wrong or adverts.

### Uploading [decided]

The web admin can add videos to a library. What is dropped together is one video with its pictures, subtitles and NFO file, or several of those.

- The name is read as the scanner would read it. If the library has online details on, the title and year are looked up, and an exact match is chosen. Everything can be corrected before anything is sent. A home video is never looked up.
- A film goes in `Title (Year)/`. An episode goes in `Series/Season 01/Episode 01/` **[decided]**. A series that is already in the library keeps its own folder and its own way of naming seasons.
- Everything takes the video's new name: the main picture `.jpg`, other pictures `-fanart.jpg` and so on, subtitles `.en.srt`, `.en.forced.srt` or `.pt-BR.srt`.
- Only videos, JPEG and PNG pictures, SRT, VTT and ASS subtitles, and NFO files are accepted. Nothing is ever replaced.
- Files arrive in pieces of 8 MiB. If the connection drops, sending carries on where it stopped while the page is open. The size of a big request is checked with the sign-in before any of it is read.
- They wait in Zest's own folder. The converter's service, which has no network, puts them in place, and checks every name, type and folder again for itself. So the part of Zest that talks to the network still cannot write among the media. On a Mac one program does both.
- New files and folders belong to whoever owns the folder they are put in. Links are never followed.
- Uploads that stop part way are cleared after a day.

### Files beside the videos

- Film posters: the video's name with `-poster`, `-cover`, `-thumb` or nothing added. If the folder holds one video, also `poster`, `folder`, `cover`, `movie` or the folder's name. JPEG and PNG.
- Series posters: `poster`, `folder`, `cover` or `show` in the series folder, then in a season folder, in any of the library's folders.
- Subtitles: the video's name followed by a language, such as `Film.en.srt` or `Film.English.forced.srt`. Also in a `Subs` or `Subtitles` folder, and in a folder in there named after the video. If the folder holds one video, `English.srt` is enough.
- Inside the video: a JPEG or PNG cover in MP4, M4V, MOV and MKV, and text subtitles in MP4, M4V and MOV. Files beside the video are used first. A series with no poster of its own uses the first episode that has a cover.
- Text subtitles inside MKV files are in the player's own menu, with the sound tracks. Subtitles stored as pictures are not shown.
- Videos can come from anywhere, so the reader checks every length and limits the work for each file. Nothing is copied out of the video or kept.
- An MP4 or MOV file can tell the player to fetch another address, which would show whoever made it when and where it is played. The server does not list these, and the app checks again before playing.
- Pictures larger than 50 megapixels are not shown, because a small file can unpack to gigabytes.
- A subtitle goes to the video whose name matches most of it. Full subtitles are listed before forced ones and those with sounds described.

### Metadata and subtitles [decided]

- Film and TV details come through the central cache (section 7), opt-in per library, with proxy support.
- Subtitles: OpenSubtitles, route undecided. Its terms could not be read automatically and still need checking.
- Stored locally: title, summary, genres, cast, ratings, categories, artwork and subtitles.
- Local NFO files, artwork and subtitles are used first. Manual match correction is supported.

### Playback [decided]

In order of preference:

1. Play the file as it is: MP4, M4V and MOV
2. Rewrap it in the app, for MKV
3. Convert it on the server beforehand, for the rest

**MKV in the app [decided].** Apple's player cannot open MKV, but it can play what most MKV files hold. The app reads the file in pieces from the server and hands them to the player, inside the phone or tablet, in a form it accepts (HLS with fragmented MP4). The picture and sound are not touched, so there is no loss and almost no work.

| | Plays | Needs converting |
|---|---|---|
| Picture | H.264 (8-bit), HEVC (8 and 10-bit) | AV1, VP9, MPEG-2, MPEG-4 and 10-bit H.264 |
| Sound | AAC, AC-3, E-AC-3, FLAC, ALAC | DTS, TrueHD, Opus, Vorbis, MP3 and PCM |
| Subtitles | SRT, ASS, SSA and WebVTT, as plain text | None. Pictures are left out |

If the main sound cannot be played but another in the same language can, and it is not a commentary, the file plays with that one. The server applies the same rules when it reads a file, so the app lists only what it can play.

**Converting on the server [decided].** For each library, off until someone switches it on, because the original is deleted. The web admin says so before it starts.

- What already plays is copied exactly. A picture that does not becomes H.264, or HEVC if it is 10-bit. Sound becomes E-AC-3 for surround (at most 5.1) or AAC for stereo.
- The new file is an MKV with every sound track, subtitle, chapter, attachment and description the old one had. It keeps the name, owner, permissions and date, and goes in the same folder. Other kinds of file, such as AVI, get the same name ending in `.mkv`, unless there is one already.
- It is made under a hidden name, then read back from start to finish. The original goes only if the new file has the same tracks, each ending when it did before, with nothing missing from what was copied, reads without an error, and is something the app can play, and only if the original has not changed since. Otherwise the original stays and the web admin says why.
- Damaged files are left alone, and so are HDR pictures that would need making again, because the details for each scene would be lost.
- Sound-only jobs come first, then the smallest files. One runs at a time, on half the processors and only when nothing else wants them.
- A correction, a chosen poster and the place someone had reached stay with the video.
- It runs as a service of its own (`zest-convert`) with no network, so the part of Zest that talks to phones still cannot change a video. FFmpeg gets two open files and none of the service's rights.
- Other programs that use the same files, such as Plex, see them as changed.

Converting while someone watches is not planned. It would be needed for slow connections with remote access.

## 11. Web admin on port 42421

- Available on the home network by default **[decided]**. “Home network” means private addresses, plus public IPv6 addresses on the same subnet (/64 or smaller) as the server. VPN links don’t count. The log records refused app connections, without the address.
- Connections from non-local addresses are refused, and the port is never opened automatically on the router.
- First-time setup requires a one-time code shown by the installer or in the server log.
- The private code and admin password can be changed in the web admin. Both need the current admin password, not just a signed-in browser. Changing the password signs out every other browser.
- A lost admin password is reset on the server machine only, never by email **[decided]**. A lost private code can be replaced in the web admin or on the server machine.
- A password is mandatory, login attempts are rate-limited, and HTTPS uses a certificate generated by the server.
- Host header checks and CSRF protection guard against malicious websites targeting the local network.

Pages: setup, libraries, adding videos, metadata matching, profiles, devices and approvals, settings, activity and log. Settings holds automatic approval, remote access, the private code and the admin password **[decided]**, and shows what is fixed when Zest starts. Converting is on the libraries page. Layout (milestone 3) gets its page when the feature exists.

- Activity shows connected devices and the video each is being sent now. It does not show profiles' watched marks or resume points.
- The log holds the latest 500 events since the server started, in memory only. It never names videos. It does show device names, folder paths and the home network addresses of admin sign-ins.

## 12. Profiles

- Each has its own watch history, resume points, layout and preferred audio and subtitle languages.
- Optional PIN, age limit and library restrictions **[decided]**, always enforced by the server.
- A new server has one open profile, "Everyone", and the app only asks who is watching once there is a choice or a PIN.
- PINs have 4 to 8 digits and are stored with Argon2id. After 5 wrong tries for a profile, everyone waits 5 minutes. The app keeps the PIN in memory only.
- Age limits hide films and TV with a higher rating, or with none Zest recognises. Home videos have no ratings, so they are limited by library.
- Changes to a profile's limits apply at once, even during a video.
- Watched marks and resume points can be turned off for a profile, which also erases them. A video counts as watched at 92%.
- Going on to the next episode is a setting of the profile and of each device **[decided]**. Both start on, and it only happens while both are on.
- Continue watching lists up to 20 videos, latest first. A series appears once, with the episode in progress or the next one.

## 13. Client

- Swift and SwiftUI, with shared code across iOS, iPadOS and tvOS **[proposed]**.
- Two tabs, side by side at the top of the app on every device **[decided]**. "Library" has what to continue watching and a row of posters for each library. "Categories" has large tiles for the libraries, genres, actors, age ratings and the 100 highest rated films. Actors are listed if they are in at least 2 titles, up to 200 of them. The server works the groups out from what the profile may see.
- The server sets which of the two opens first and each profile can override it **[decided]**. The protocol and database call this the layout. Overrides follow the profile across devices, and so do the languages for sound and subtitles. They can be changed in the app or the web admin.
- Standard features: continue watching, next episode, search, subtitle and audio selection.
- Playback uses Apple's native player.
- A device can be paired with several servers, and is connected to one at a time **[decided]**. Settings adds, renames, switches and forgets them. Each has its own Keychain entry, kept on this device only, and the app opens the one used last.
- The code is in `apple/App`: `Sources` is shared, `Touch` is for iPhone and iPad, and `TV` is for Apple TV. All three use ZestKit.
- The Apple TV app pairs, plays, searches, goes on to the next episode and has settings, all with the remote. Identifying videos, editing details and choosing posters are left to iPhone and iPad.
- The Apple TV app does not use the email keyboard, because tvOS remembers addresses typed there and offers them to every app.
- When an episode ends, the next one starts after a 10-second countdown that can be cancelled. It goes on into the next season, skips other copies of the same episode, and leaves out specials unless a special was playing. Subtitles stay in the chosen language.
- A season is a list of large cards, each with a picture, the title, the length, how far the person has got and a summary **[decided]**.
- An episode opened from continue watching or a search has a link to all the episodes of its series. It opens at that episode, and another season can be chosen there **[decided]**.
- The picture is the episode's own: one beside the file or inside it. Without one, the server uses FFmpeg to take a frame from half way through **[decided]**. A proper picture takes its place as soon as there is one. Frames stay in the server's library and are never shared or sent to the registration service.
- `zest-convert` takes the frames, reading each video without changing it. It starts with series someone is watching, and does them before any conversion. A frame is taken again if the file changes, and goes when the video does. Frames from HDR videos can look pale.
- Settings on the device: servers, subtitle language and size, whether to play the next episode, and whether to use mobile data **[decided]**. Servers are not told about them. With mobile data off, personal hotspots and VPNs over mobile data are not used either.
- Anything that loads or is being saved shows a spinner, and says what it is doing where it covers the screen.
- Playing starts at the saved place before the picture is shown. If the app cannot get there, it keeps the saved place until a minute has been watched.
- English at launch, with all text translatable from the start **[decided]**.

### Main technical risk

AVPlayer cannot read Zest's encrypted chunks directly. The proposed approach is a small server inside the app, reachable only by the app's own device, which decrypts chunks and passes them to AVPlayer as HLS.

AirPlay is the uncertain part: an AirPlay receiver may be unable to reach that in-app server. This must be tested in milestone 1, before AirPlay is promised as a feature.

### Branding

ZestDeck Limited is the parent organisation, and Zest takes its branding from https://zestdeck.com **[decided]**. Values below were read from the live site on 2026-12-28. How they are applied to Zest is **[proposed]**.

| Role | Value |
|---|---|
| Background | `#0b1020`, deepest `#070a17`, raised `#121731` |
| Slate | `#272c48` |
| Text | `#eef2f8`, secondary `#a6b3c8`, faint `#78869d` |
| Accent | `#ff7a00`, bright `#ff9a2e`, deep `#f4511e` |
| Primary button | Gradient `#ffb04d` to `#ff8a1f` to `#f4511e`, with dark text `#1b0d02` |
| Supporting colours | Cyan `#4fd8ff`, violet `#b18cff` |
| Headings | Space Grotesk |
| Body text | System font |
| Shapes | 18px card corners, pill-shaped buttons |

- The app and web admin share these values and are dark by default, matching the site.
- Zest's icon is the ZestDeck Z, shown with the name "Zest". "by ZestDeck" appears on the setup and about screens **[decided]**.
- Logo: `assets/brand/zestdeck-logo.png` (512 x 512) and `zestdeck-logo-large.png` (860 x 860), both transparent. `scripts/icons.sh` draws every app icon and the tvOS artwork from the large one.
- Orange is the brand colour, so warnings and errors must also use an icon and wording, not colour alone.
- All brand files are bundled. Neither the app nor the admin page loads anything from zestdeck.com or a font service at run time.
- Space Grotesk must be bundled with its own licence text.

## 14. Licensing

- Fully open source **[decided]**. The repository currently uses Apache 2.0, which suits App Store distribution.
- The ZestDeck name and logo should be excluded from the code licence by a short notice **[proposed]**, so forks cannot present themselves as official.
- Because FFmpeg is a separate program, a GPL build can be used, but anyone distributing it must meet its licence terms.

## 15. Milestones

### 1. Secure end-to-end slice [decided]

- Protocol library with test vectors shared between C++ and Swift
- Minimal server: one folder, pairing, listing and media chunks
- Minimal iOS app: Bonjour discovery, code entry, listing, playback
- Command-line device approval

Done when an iPhone pairs with a macOS or Ubuntu server, plays and seeks within one video on the home network, a network capture shows nothing identifiable, and a revoked device is refused. AirPlay behaviour is recorded.

Status, 2026-12-28: built, and tested on macOS and in the iOS simulator. Still to do: a real iPhone, AirPlay, and building on Ubuntu.

Simplifications to revisit:

- The server uses one thread per connection rather than Asio.

### 2. Library
Scanning, database, metadata, subtitles, web admin.

Status, 2026-12-28, first part built:

- Database and scanner for films, TV and home videos, reading local NFO files, artwork and subtitles
- Web admin: first-time setup, sign-in, libraries, devices and approvals
- Choosing your own private code, with the strength checker
- Resetting the password (`zestd set-password`) or private code (`zestd new-code`) on the server machine, or changing them in the web admin
- Posters, details, series pages and subtitles in the iPhone and iPad app. Subtitle files (SRT, WebVTT, ASS) are drawn by the app and chosen before playing, so they do not appear over AirPlay or in picture in picture. Posters are kept in memory only
- Online film and TV details through the central cache, off until switched on for a library, and fixing a wrong film or series match. Film, series, season and ID lookups were checked against the real OMDb on 2026-12-28
- Watching folders for changes on macOS and Linux. Scans start after 3 quiet seconds, or within 2 minutes if changes keep coming. Drives are checked every 30 seconds, and everything is rescanned every 15 minutes, because network drives do not always report changes
- Activity and log pages in the web admin
- Covers and subtitles stored inside video files

- Posters, summaries and episode names from free sources, choosing a poster, and descriptions stored inside video files

Still to do: subtitles from OpenSubtitles.

### 3. Full client
Layouts, profiles, search, continue watching, iPadOS and tvOS.

Status, 2026-12-28: profiles, continue watching, libraries spread over several folders, identifying videos in the app, and search are built. Search ignores capitals, accents, punctuation and "the" at the start. A series opens to its seasons, then episodes. Added on 2026-12-29: the Apple TV app, layouts and preferred languages. The Apple TV app has only been tried in a simulator.

### 4. Conversion
Playing MKV in the app, and converting the rest on the server.

Status, 2026-12-29: both are built. MKV playback was tested in Apple's player on a Mac with generated films, comparing every frame with the original, and not yet on an iPhone, over AirPlay or in picture in picture. Hardware encoding is not used, because it gives a worse picture for the size.

### 5. Remote access
Registering servers automatically, finding them from the app, port mapping, reachability test.

Status, 2026-12-29: built. NAT-PMP and UPnP were tested on one machine with a stand-in for the router, and not yet over a real internet connection or a mobile network.

### 6. Release
External security review, fuzz testing, installers, documentation.

Status, 2026-12-29: GitHub Actions builds, tests and installs packages for Ubuntu 24.04 and 26.04 and for macOS, and publishes them, only when a version tag is pushed **[decided]**. Between releases, Linux is checked on a local Ubuntu machine **[decided]**. `install.sh` installs the newest **[decided]**. Mac packages are not signed with a developer certificate. The external review has not happened, and the README says so.

## 16. Known limits

[The security review of 2026-12-30](SECURITY-REVIEW.md) lists twelve findings. All but one are fixed in the code. The other needs a relay run by another organisation. What remains of each is described there.

Found in the review of 2026-12-28 and accepted for now:

- The registration service trusts the visitor's address given by the web server in front of it. Another program on the same machine could make one up, which only gets it past limits.
- Limits count within fixed periods, so someone can use two periods' worth around the moment one ends.
- Browsers share cookies between ports of one address. Another website run on the same machine as Zest would receive the web admin's sign-in cookie.
- "Forget server" in the app does not remove the device from the server. The app says so.

## 17. Open items

1. Written confirmation from OMDb that a shared, central cache is allowed.
2. A source for modern film posters with clear rights, such as TMDB.
3. OpenSubtitles' terms, and whether subtitles go through the central server or directly.
4. Whether subtitles and cover images can be shared between users. Needs legal advice and a takedown process first.
