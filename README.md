<img src="assets/brand/zestdeck-logo.png" alt="" width="96">

# Zest

Zest is a private media server for your own films, TV series and home videos. It runs on a Mac or an Ubuntu machine at home and plays on your iPhone, iPad and Apple TV, with early apps for LG and Roku TVs. There is no account to create with anyone, no advertising and no tracking, and it is free and open source.

It is made by [ZestDeck](https://zestdeck.com).

> **Zest is new.** Nobody outside the project has reviewed its encryption yet. It has only standard, widely used algorithms, but how they are put together is our own work. AI models have inspected it, and [what they found](docs/SECURITY-REVIEW.md) isn't all fixed. Remote access is off until you turn it on. Until people have reviewed it, we suggest leaving it off if your library is sensitive.

- [Install](#install)
- [What it does](#what-it-does)
- [How it works](#how-it-works)
- [Security](#security)
- [Privacy](#privacy)
- [Using the server](#using-the-server)
- [Building it yourself](#building-it-yourself)

## Install

On Ubuntu 24.04 or 26.04, or a Mac with macOS 14 or later, run this in a terminal:

```
curl -fsSL https://raw.githubusercontent.com/DisheveledDev/Zest/main/install.sh | bash
```

It prints the address of the web admin and a one-time code. Open the address, enter the code, and choose an admin password, your email and a private code. Then add a library by giving it a name and a folder.

Your browser will warn you about the certificate. The server makes its own, because no public authority can vouch for an address inside your home.

**To update**, run the same command again. Your library, settings and paired devices are kept. The one exception is the update from 0.1.3 or earlier: update the app as well, then pair each device once more. Your email and private code stay the same.

**To remove it**, run the command with `-s -- --uninstall` after `bash`. Your videos, library and settings stay where they are.

You may prefer to [read the script](install.sh) before running it. It downloads one package from [this project's releases](https://github.com/DisheveledDev/Zest/releases), refuses it if it doesn't match the release's checksums, and installs it:

| | Ubuntu | macOS |
|---|---|---|
| Installed as | A package called `zest`, managed by apt | A program in your own account. It doesn't need an administrator |
| Program | `/opt/zest` | `~/Library/Application Support/Zest/program` |
| Library and settings | `/var/lib/zest` | `~/Library/Application Support/Zest` |
| Keys | `/var/lib/zest` | Your login Keychain, as "Zest server" |
| Starts | With the machine | When you log in |
| Processors | Intel and AMD, or Arm | Apple silicon, or Intel |

Zest has not been signed by Apple as a known developer. If the macOS firewall is on, it may ask whether `zestd` can accept connections.

### The apps

The app for iPhone, iPad and Apple TV isn't in the App Store yet. For now you need a Mac with Xcode 27 and [XcodeGen](https://github.com/yonaskolb/XcodeGen). Run `xcodegen -s apple/App/project.yml`, open `apple/App/Zest.xcodeproj`, choose the scheme (`Zest` for iPhone and iPad, `ZestTV` for Apple TV), choose your own development team, and run it on your device. It needs version 26 of iOS, iPadOS or tvOS.

In the app, enter the same email and private code. The app shows a six-digit number, and so does the web admin. If they match, approve the device.

There are early apps for LG and Roku TVs from 2022 or later too. [How to install them](tv/README.md). Here is where each app stands:

| | Tested on | Pairs with |
|---|---|---|
| iPhone and iPad | The simulator. Earlier versions ran on a real iPad | Email and private code |
| Apple TV | The simulator | Email and private code |
| LG, webOS TV 22 or later | A desktop browser, with features missing from older TVs taken away | Email and private code |
| Roku, from 2022 or later | A Roku simulator that can't show video | A one-time code from the web admin |

## What it does

- **Films, TV and home videos**, in as many libraries and folders as you like. One series can be split between drives.
- **Works out what each file is** from its name, its folder, details inside the file, and any NFO files, posters and subtitles beside it. If it isn't sure, it asks you in the app.
- **Looks up posters, summaries, casts and episode names**, for the libraries where you allow it. Home videos are never looked up.
- **Plays MP4, MOV and most MKV files as they are**, with no loss of quality. The picture and sound are repackaged where a device needs that, and never converted while you watch.
- **Converts the rest**, for the libraries where you turn that on. That covers pictures in AV1, VP9 or MPEG-2 and sound in DTS, TrueHD or Opus, among others. The original is deleted, but only after the new copy has been read from start to finish and compared with it.
- **Takes uploads from your browser.** Drop a video on the web admin with its poster and subtitles. Zest works out what it is, looks it up if that library allows it, and shows you the folders and names before anything is sent. You can add a whole season at once.
- **Library and Categories.** Two tabs at the top of the app. Library shows rows of posters. Categories shows large tiles for your libraries, genres, actors and ratings. You choose which opens first, and each profile can choose its own.
- **Shows a season as large cards**, with a picture, the length, a summary and how far you've got. The server takes the picture from the middle of an episode that has none. When an episode ends, the next one can start by itself.
- **Profiles for everyone at home**, each with its own place in every video and its own languages for sound and subtitles. A profile can have a PIN, an age limit and a list of libraries it can see, and the server enforces them.
- **Lets you fix anything it got wrong** in the app: the title, season, episode and poster, including a poster from your own photos.
- **Works away from home** without a company in the middle: your devices connect straight to your server. The app can switch between several servers, such as yours and a relative's.

It doesn't do music, live TV or offline downloads.

The apps for LG and Roku browse, search, play, resume and show text subtitles. They can't correct details or posters.

## How it works

| Part | What it is |
|---|---|
| The server, `zestd` | Runs at home. It reads your folders, keeps the library, and streams to your devices. Written in C++ |
| The apps | Find your server, unlock the connection and play. Written in Swift for Apple devices, JavaScript for LG and BrightScript for Roku |
| The converter, `zest-convert` | A separate service on Ubuntu. It converts videos and takes pictures from episodes, using FFmpeg |
| The registration service, `zest-registration` | Runs at `registration.zestdeck.com`. It keeps an encrypted note of where your server is, and looks up film and TV details. You can run your own |

The server has two doors. Port 42420 is for your devices. It uses ordinary HTTP, which TVs can manage, and everything inside is encrypted by Zest, apart from the numbers that say which session and message it is. A browser that opens it gets nothing useful. Port 42421 is the web admin, which answers only to your home network.

At home, the app finds the server by itself with Bonjour. Away from home, it asks the registration service for the encrypted note, opens it with keys made from your email and private code, and connects to the address inside. LG and Roku TVs can't use Bonjour, so you type the server's address once.

The server reads only the part of a video that is needed, encrypts it in memory and sends it. No copy of it is left on the server's disk or on your device. On Apple devices the app decrypts each part and hands it to the player from inside the device. The LG app does the same in the TV's browser. A Roku's player fetches the parts itself, so they are encrypted in a way that it can open.

## Security

The aim is that you don't have to trust us, your internet provider, or whoever runs the Wi-Fi you happen to be using.

### Overview

In December 2026 two AI models inspected the code separately, and a third checked their findings. This is how Zest stands against its own aims:

| Aim | Met? |
|---|---|
| Nobody on the way can read your titles or video | **Yes.** They can see addresses, times and sizes. The pattern of a video's sizes could tell someone who has the same file what it is |
| Nobody gets into your server without your code or a paired device | **Yes**, and you approve each new device. With remote access, an easy code and automatic approval all on, someone who knows your email could get in |
| Your email and private code are never sent to us | **Yes** |
| Someone who steals our database can't tell what you have | **Mostly.** The list of films and series is readable, because it is public information, and it shows which have been looked up, but not by whom. An easy private code would give away your home's address |
| Someone who takes over our service can't tell what you have | **No.** They would see your internet address beside each title your server looks up |
| We never learn about home videos | **Yes**, if they are in a home videos library |

Neither inspection found a way past the encryption. Between them, the three found twelve things to improve. Eleven are fixed in the code, some of them as far as they can be. These still matter:

- **Easy private codes can still be guessed.** If remote access is on, someone who knows your email can try 30 codes an hour through our service from each internet address they have. Someone with many addresses could find a 4-digit code quickly, and with it your home's address. The codes Zest suggests are far out of reach.
- **Lookups rely on our honesty.** We keep no record of who asks, but you can't check that. A relay run by someone else would remove the need to trust us. Zest can now use one, but nobody runs one yet.
- **Titles that nobody knows are still sent.** They come from your file names, so they could be personal if a home video is in a film library. The service no longer keeps them in readable form.

**For the most privacy:** use a code that Zest makes, leave remote access, automatic approval and "Look up details online" off, and keep personal videos in a home videos library. Then nothing about your library leaves your home. All of these are off to begin with.

[The security review](docs/SECURITY-REVIEW.md) has every finding, how it was checked and what we plan to do. No independent person has reviewed Zest yet.

### Your private code

You choose an email and a private code when you set up the server. The two are combined, on your own devices, to make the keys that let a new device in. Neither is sent anywhere or stored by the app or server, which keep only the keys. The email doesn't have to be real, and nobody will write to it.

Because the keys come from the code, someone who can guess the code can ask to join. So:

- Zest offers to make the code for you: five random words, or twenty digits. Either would take many lifetimes to guess.
- It checks the codes people make up against common passwords, dates and patterns, and warns about easy ones.
- Turning the code into keys is slow on purpose. It takes 64 MB of memory for every guess (Argon2id).
- How strong the code is stays your choice. Zest warns you about an easy one, and works with it.

### Letting a device in

Knowing the code isn't enough. The device and the web admin both show a six-digit number, and someone signed in to the web admin has to approve it. If the numbers differ, something is between the two, and nothing is saved.

After that, the device has a secret of its own and doesn't need the code again. You can remove a device at any time, which cuts it off at once, even in the middle of a film.

You can choose to approve new devices automatically, under Settings. Then the code is all that keeps people out, so it is off to begin with and turning it on needs the admin password.

A Roku can't do the slow calculation, so the web admin makes a one-time code for it: 20 letters and digits that work once, within 10 minutes. Making the code counts as approval.

Wrong guesses at the server are limited:

| | At home | From outside |
|---|---|---|
| Wrong codes from one address | 5 in 10 minutes | 5 in 10 minutes |
| Wrong codes altogether | 60 an hour | 30 an hour |

The two are counted apart, so nobody outside can stop you pairing at home, and paired devices are never affected.

### The connection

Everything between your devices and the server is encrypted: titles, posters, searches, what you watch and the video itself. Each session makes new keys, so stealing a device or learning the code later doesn't unlock what someone recorded earlier. A session ends after 30 minutes without use, or after 24 hours. Every message is numbered and works once, so a copy of one is refused.

It is also built to resist quantum computers. None can break today's encryption yet, but traffic can be recorded now and opened when one can. So Zest uses a newer algorithm and a proven one together, and both would have to be broken.

| Job | Algorithms |
|---|---|
| Agreeing keys | X25519 with ML-KEM-768 |
| Proving who is who | A random 256-bit secret for each device |
| Signing your address on the Zest service | Ed25519 with ML-DSA-65 |
| Encrypting | AES-256-GCM, with a separate key for each direction |
| Roku only, which has neither a key exchange nor AES-GCM | AES-256-CBC with HMAC-SHA-256, and a secret that changes after each use |
| Making keys from the private code | Argon2id, then HKDF-SHA-256 |

We didn't invent any of these. They come from OpenSSL on the server, Apple's CryptoKit in the Apple apps, and the TV's own system on a Roku. Argon2 in the Apple apps is the reference version. The LG app uses the [noble](https://paulmillr.com/noble/) libraries and hash-wasm for what the TV's browser lacks. [The protocol](docs/PROTOCOL-2.md) is written down in full, with worked examples, for anyone who wants to check it. A Roku's video is the weakest part: it is encrypted, but a Roku can't tell if someone has damaged it on the way.

### Remote access

This is off until you turn it on. When you do:

- The server asks your router to open a port to its port 42420, and only that. It tries NAT-PMP, then UPnP. If your router won't, the web admin tells you what to set. The web admin itself can't be reached from outside.
- It registers its address with the registration service, encrypted so that only your devices can read it. Anyone who guesses your code can read it too.
- The service tests the port by connecting back to you, and sends nothing.
- A stranger who finds the port gets no name, no version and no page to look at. Every refusal looks the same. Strangers share 64 connections, with at most 8 for one address, and each is closed after a few requests, so they can't crowd out your devices.

There is no relay. If your internet provider shares one address between several homes, remote access won't work, and the web admin says so.

### On the server

- The web admin needs its own password, uses HTTPS, slows down repeated guesses, and refuses requests that come from other websites. Changing who can get in needs the password again.
- On a Mac, the server's keys are in your login Keychain. On Ubuntu they are in a file that only the server's account can read. Settings and the library are in files like that on both.
- On Ubuntu, the server runs as a user with no rights of its own. It can't change your videos or write outside its own folder. The converter, which also takes a picture from each episode and puts uploaded videos in their folders, is a separate service. It has to be able to write among your videos, so it has no access to the network.
- Video files can come from anywhere, so every part that reads one checks each length and limits how much work it will do. FFmpeg runs separately, with less access still.
- Zest won't play a video that tells the player to fetch something from another address, since that would show whoever made the file when and where you watched it.

### Checking a download

Releases are built by [GitHub Actions](.github/workflows/build.yml) from the code you see here, and nobody uploads them by hand. Each file comes with a signed statement of the commit it was built from. With [GitHub's command-line tool](https://cli.github.com) you can check one yourself:

```
gh attestation verify zest-ubuntu-24.04-amd64.deb --repo DisheveledDev/Zest
```

The install script checks checksums but not this statement. It trusts GitHub to deliver what this project published.

### What Zest can't protect you from

- **Someone who controls your server or your unlocked phone.** They can see what you can.
- **Being seen to use it.** Your internet provider can see that two addresses are talking, when, and how much. It can't see what.
- **An easy private code**, if you choose to use one anyway. If remote access is on, anyone who knows your email could work it out, find your home's internet address and ask to join. They still can't get in unless you approve their device, so leave automatic approval off with an easy code.
- **Our registration service being taken over.** Whoever controls it would see your address with the titles your server looks up, though never your videos.
- **Other programs on your Mac.** While you're logged in, any program running in your account can read the server's keys from the Keychain. Without a signature from Apple, each update of Zest looks like a new program, and stricter access would lock it out of its own keys.
- **A backup in the wrong hands.** The library isn't encrypted on the server's disk, and on Ubuntu neither are the keys. Use FileVault or full-disk encryption if that matters to you.

[The specification](docs/SPEC.md) lists the smaller limits we know about.

### Reporting a problem

If you find a way past any of this, please tell us privately through [our contact page](https://zestdeck.com/contact.html) before publishing it.

## Privacy

There are no analytics or crash reports. A new server contacts nobody until you turn something on. In versions up to 0.1.3, the online choices were already ticked when you added a film or TV library, so check yours under Edit.

| If you turn on | The registration service receives | It never receives |
|---|---|---|
| Remote access | An ID made from your email and code, an encrypted address, and a public key made only for this | Your email, code, or a readable address |
| Looking up details | Titles and years worked out from your file names, season numbers and IMDb numbers | Whole file names or folders, or anything about home videos |
| Suggestions from other people | At most the first 5 characters of a file's fingerprint. While few files are known it is none at all, and the service sends the whole list | Enough to tell which file you have |
| Sharing your corrections | The file's fingerprint and what you said it is, such as its IMDb number and episode | Who said it. A random number, different for every file, lets you take it back later |
| AI for unknown titles | A title that no database knows. It passes this to DeepSeek, an AI company in China | Anything about you or your server |

Each of these is a separate choice for each library, except remote access, which covers the whole server. The last three do nothing unless details are looked up. Suggestions and sharing are ticked in advance, so untick them if you only want details.

If no database knows a title, the service remembers for 30 days that it wasn't found, in a form that nobody can read back, with no note of who asked. A name such as "Sam's birthday" in a film library would be sent like any other title, so put personal videos in a home videos library.

The service has to see your internet address while it answers you, as any website does. It doesn't record it, but that is a promise and not something you can check. If you would rather not rely on it, run your own service, or send lookups through a proxy with `--proxy` or a relay with `--relay`. The specification has [a table of what everyone involved can see](docs/SPEC.md#9-what-others-can-still-see).

Details come from [OMDb](https://www.omdbapi.com) and [TVmaze](https://www.tvmaze.com), and from Wikipedia, Wikidata and Wikimedia Commons. They are asked by the service, so they see its address and not yours.

## Using the server

The web admin is at port 42421 of the server, for example `https://localhost:42421`. Each library has an Edit button for its name, type, folders and choices, and each profile has one for its PIN, limits, languages, playing the next episode and which tab opens first. Settings has the usual layout, automatic approval, remote access, the private code and the admin password. Devices lists what is paired, approves new ones, and makes one-time codes for Rokus. Activity shows what is playing and the server's latest events, without titles.

### Adding videos

On the Libraries page, choose Add videos, then drop files or a folder. A video and the pictures, subtitles and NFO file dropped with it are kept together and named after it. If you drop several videos, Zest matches the other files to them by name and asks about any it can't place.

| Library | Where it goes |
|---|---|
| Films | `Metropolis (1927)/Metropolis (1927).mp4`, with `Metropolis (1927).jpg` and `Metropolis (1927).en.srt` beside it |
| TV series | `Firefly/Season 01/Episode 06/Firefly - S01E06 - Shindig.mkv`. If the series is already in the library, its own folder is used |
| Home videos | `Beach day/Beach day.mov` |

You can correct every detail first. Zest never replaces a file that is already there. Keep the page open until everything is sent. Uploads wait in Zest's own folder first, so that disk needs room for them as well.

If converting says it can't find FFmpeg, install it with `brew install ffmpeg` on a Mac or `sudo apt install ffmpeg` on Ubuntu.

### From the command line

On Ubuntu, start commands with `zest`. On a Mac, use `~/Library/Application\ Support/Zest/program/zestd`.

| Command | |
|---|---|
| `zest devices` | Lists devices, including any waiting |
| `zest approve ID` and `zest revoke ID` | Lets a device in, or cuts it off |
| `zest set-password` | Replaces a lost admin password |
| `zest new-code` | Replaces a lost private code. Paired devices carry on working |
| `zest version` | Shows which version is installed |

### Ports and other options

On Ubuntu, put options in `/etc/default/zest`, which lists them, then run `sudo systemctl restart zestd`. On a Mac, add them to the end of the list in `~/Library/LaunchAgents/com.zestdeck.zest.plist`, then run the install command again.

On a Mac, copying the Zest folder to another machine doesn't copy the keys, because they stay in the Keychain. Set the new server up again and pair your devices with it.

| Option | |
|---|---|
| `--port N` | The port for devices, normally 42420 |
| `--admin-port N` | The port for the web admin, normally 42421 |
| `--admin-local-only` | Opens the web admin on this machine only |
| `--no-discovery` | Doesn't announce the server on your network, so you type its address in the app |
| `--metadata-url URL` | Uses another registration service |
| `--proxy HOST:PORT` | Sends everything for the registration service through a proxy, so it doesn't see your address. Remote access then can't be tested |
| `--relay URL` | Sends lookups through a relay, which sees your address but not what you ask. The service then sees the question but not your address |
| `--router ADDRESS` | For remote access, if Zest can't find your router |

To see what the server is saying, use `journalctl -u zestd` on Ubuntu or open `~/Library/Logs/Zest.log` on a Mac.

## Building it yourself

You need CMake, Ninja, a C++20 compiler, SQLite, and OpenSSL 3.5 or later. On a Mac:

```
brew install cmake ninja openssl@4
cmake -S . -B build -G Ninja && cmake --build build
./build/zestd run
```

Without `--metadata-url https://registration.zestdeck.com`, a server you start this way has no lookups or remote access.

Ubuntu 24.04's OpenSSL is too old. `packaging/openssl.sh deps` builds one, and `-DOPENSSL_ROOT_DIR=$PWD/deps/ssl -DOPENSSL_USE_STATIC_LIBS=ON` uses it. `deploy/install-home.sh root@HOST` does all of this on an Ubuntu machine and installs the result.

| Folder | |
|---|---|
| `core` | The encryption and the protocol |
| `server` | The home server and its web admin |
| `central` | The registration service |
| `apple` | The app for iPhone, iPad and Apple TV, and the library it is built on |
| `tv` | [The apps for LG and Roku TVs](tv/README.md) |
| `docs` | [The specification](docs/SPEC.md), [the protocol](docs/PROTOCOL-2.md), [what devices can ask for](docs/PROTOCOL.md) and [the security review](docs/SECURITY-REVIEW.md) |
| `tests`, `scripts` | The tests, and tools for the apps' tests and pictures |
| `third_party` | Code and word lists by others, each with its licence |
| `packaging`, `deploy` | Packages, services and the scripts behind them |

### Tests

`ctest --test-dir build -j6` runs them all in about 20 seconds. The converter's need FFmpeg, and the registration service's need a Python with OpenSSL 3.5, which Ubuntu 24.04 doesn't have. Without them, those tests are skipped. The rest are run by hand:

```
cd apple/ZestKit && ZESTD=$PWD/../../build/zestd swift test    # the app against a real server
scripts/e2e-ios.sh                                             # the app in the simulator
PLATFORM=tvOS scripts/e2e-ios.sh "Apple TV 4K (3rd generation)"  # the Apple TV app in the simulator
python3 tests/remote_test.py build/zest-registration build/zestd build/zest_register_test \
  swift test --package-path apple/ZestKit --filter away        # the app finding a server from outside
```

The TV apps have [checks of their own](tv/README.md#checking-them-without-a-tv).

Add `-DPQ_ROOT=/path/to/postgresql` to test the registration service on PostgreSQL, or `-DZEST_SANITIZE=address,undefined` to look for memory errors.

`PART=layout`, `PART=next` or `PART=servers` before `scripts/e2e-ios.sh` runs one part of the app's test. `scripts/icons.sh` draws the app icons again after a change to `assets/brand/zestdeck-logo-large.png`.

### Releases

Push a tag such as `v0.1.0`. GitHub Actions builds, tests and installs Zest on Ubuntu 24.04 and 26.04 and on both kinds of Mac, then publishes the packages. It builds the apps for LG and Roku TVs too and adds them to the release. Nothing runs there at any other time. Between releases, `deploy/install-home.sh --check root@HOST` builds and tests Zest on an Ubuntu machine of yours without installing it. The install script picks up the newest release.

### Running your own registration service

    OMDB_API_KEY=yourkey ./build/zest-registration --data central.db --cert cert.pem --key key.pem

That keeps its data in one SQLite file. For PostgreSQL, set `PGHOST`, `PGPORT`, `PGDATABASE`, `PGUSER` and `PGPASSWORD` instead of `--data`. Without an OMDb key it uses only the free sources. With a DeepSeek key in `DS_API_KEY`, it can also work out titles no database knows. Set `ZEST_CONTACT` to a page about your service, or Wikipedia answers only 10 requests a minute. The service also makes a key file, `central.db.key` in this example, which opens what the database holds. Keep a copy, apart from copies of the database. With PostgreSQL, say where it goes with `--key-file`. `deploy/zest-registration.env.example` lists every setting, and the rest of `deploy` holds the setup used for registration.zestdeck.com. Leave out the certificate to run it behind a web server on the same machine.

To run a relay for someone else's service, start from `deploy/zest-relay.nginx`. It hides addresses only if you and they are different people.

Then start your home server with `--metadata-url` and your service's address. The app doesn't have a setting for this yet, so away from home it can only find servers registered with ours.

## Licence

Zest is under the [Apache License 2.0](LICENSE). You can use it, change it and pass it on.

It contains OpenSSL (Apache 2.0), Argon2 (CC0 or Apache 2.0), nlohmann/json (MIT), the EFF word list (CC BY 3.0 US), a list of common passwords from SecLists (MIT) and Space Grotesk (OFL 1.1). Each has its licence beside it.

The details Zest looks up have terms of their own. OMDb's data is CC BY-NC 4.0, so it needs credit and can't be used commercially. Text from TVmaze and Wikipedia is CC BY-SA 4.0, which also needs credit.
