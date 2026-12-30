<img src="assets/brand/zestdeck-logo.png" alt="" width="96">

# Zest

Zest is a private media server for your own films, TV series and home videos. It runs on a Mac or an Ubuntu machine at home and plays on your iPhone, iPad and Apple TV. There is no account to create with anyone, no advertising and no tracking, and it is free and open source.

It is made by [ZestDeck](https://zestdeck.com).

> **Zest is new.** Nobody outside the project has reviewed its encryption yet. It has only standard, widely used algorithms, but how they are put together is our own work. Remote access is off until you turn it on, and until there has been a review we suggest leaving it off if your library is sensitive.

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

There are early apps for LG and Roku TVs from 2022 or later too, which nobody has tried on a real TV yet. [How to install them](tv/README.md).

## What it does

- **Films, TV and home videos**, in as many libraries and folders as you like. One series can be split between drives.
- **Works out what each file is** from its name, its folder, details inside the file, and any NFO files, posters and subtitles beside it. If it isn't sure, it asks you in the app.
- **Looks up posters, summaries, casts and episode names**, for the libraries where you allow it. Home videos are never looked up.
- **Plays MP4, MOV and most MKV files as they are**, with no loss of quality. The app repackages MKV on your device as it plays.
- **Converts the rest** to something Apple devices can play, for the libraries where you turn that on. The original is deleted, but only after the new copy has been read from start to finish and compared with it.
- **Library and Categories.** Two tabs at the top of the app. Library shows rows of posters. Categories shows large tiles for your libraries, genres, actors and ratings. You choose which opens first, and each profile can choose its own.
- **Shows a season as large cards**, with a picture, the length, a summary and how far you've got. The server takes the picture from the middle of an episode that has none. When an episode ends, the next one can start by itself.
- **Profiles for everyone at home**, each with its own place in every video and its own languages for sound and subtitles. A profile can have a PIN, an age limit and a list of libraries it can see, and the server enforces them.
- **Lets you fix anything it got wrong** in the app: the title, season, episode and poster, including a poster from your own photos.
- **Works away from home** without a company in the middle: your devices connect straight to your server. The app can switch between several servers, such as yours and a relative's.

It doesn't do music, live TV or offline downloads, and the Apple TV app is new and has only been tried in a simulator.

## How it works

| Part | What it is |
|---|---|
| The server, `zestd` | Runs at home. It reads your folders, keeps the library, and streams to your devices. Written in C++ |
| The app | Finds your server, unlocks the connection and plays. Written in Swift |
| The registration service, `zest-registration` | Runs at `registration.zestdeck.com`. It keeps an encrypted note of where your server is, and looks up film and TV details. You can run your own |

The server has two doors. Port 42420 is for your devices and speaks only Zest's encrypted protocol. Port 42421 is the web admin, which answers only to your home network.

At home, the app finds the server by itself with Bonjour. Away from home, it asks the registration service for the encrypted note, opens it with keys made from your email and private code, and connects to the address inside.

## Security

The aim is that you don't have to trust us, your internet provider, or whoever runs the Wi-Fi you happen to be using.

### Your private code

You choose an email and a private code when you set up the server. The two are combined, on your own devices, to make the keys that let a new device in. Neither is sent anywhere or stored by the app or server, which keep only the keys. The email doesn't have to be real, and nobody will write to it.

Because the keys come from the code, someone who can guess the code can ask to join. So:

- Zest offers to make the code for you: five random words, or twenty digits. Either would take many lifetimes to guess.
- It checks the codes people make up against common passwords, dates and patterns, and warns about easy ones.
- Turning the code into keys is slow on purpose. It takes 64 MB of memory for every guess (Argon2id).
- How strong the code is stays your choice. Zest warns you about an easy one, and works with it.

### Letting a device in

Knowing the code isn't enough. The device and the web admin both show a six-digit number, and someone signed in to the web admin has to approve it. If the numbers differ, something is between the two, and nothing is saved.

After that, the device has a key of its own and doesn't need the code again. You can remove a device at any time, which cuts it off at once, even in the middle of a film.

You can choose to approve new devices automatically, under Settings. Then the code is all that keeps people out, so it is off to begin with and turning it on needs the admin password.

### The connection

Everything between your devices and the server is encrypted: titles, posters, searches, what you watch and the video itself. Each connection makes new keys, so stealing a device or learning the code later doesn't unlock what someone recorded earlier.

It is also built to resist quantum computers. None can break today's encryption yet, but traffic can be recorded now and opened when one can. So Zest uses a newer algorithm and a proven one together, and both would have to be broken.

| Job | Algorithms |
|---|---|
| Agreeing keys | X25519 with ML-KEM-768 |
| Proving who is who | A random 256-bit secret for each device |
| Signing your address on the Zest service | Ed25519 with ML-DSA-65 |
| Encrypting | AES-256-GCM, with a separate key for each direction |
| Roku only, which has neither a key exchange nor AES-GCM | AES-256-CBC with HMAC-SHA-256, and a secret that changes after each use |
| Making keys from the private code | Argon2id, then HKDF-SHA-256 |

We didn't invent any of these. They come from OpenSSL on the server and Apple's CryptoKit in the app, except that the app has the reference version of Argon2. [The protocol](docs/PROTOCOL-2.md) is written down in full, with worked examples, for anyone who wants to check it. Nobody independent has reviewed it yet.

### Remote access

This is off until you turn it on. When you do:

- The server asks your router to open a port to its port 42420, and only that. It tries NAT-PMP, then UPnP. If your router won't, the web admin tells you what to set. The web admin itself can't be reached from outside.
- It registers its address with the registration service, encrypted so that only your devices can read it.
- The service tests the port by connecting back to you, and sends nothing.
- A stranger who finds the port gets no name, no version and no page to look at. The server stays silent until they prove they hold a key, limits how many can try, and keeps separate limits for home so that nobody outside can lock you out.

There is no relay. If your internet provider shares one address between several homes, remote access won't work, and the web admin says so.

### On the server

- The web admin needs its own password, uses HTTPS, slows down repeated guesses, and refuses requests that come from other websites. Changing who can get in needs the password again.
- On a Mac, the server's keys are in your login Keychain. On Ubuntu they are in a file that only the server's account can read. Settings and the library are in files like that on both.
- On Ubuntu, the server runs as a user with no rights of its own. It can't change your videos or write outside its own folder. The converter, which also takes a picture from each episode, is a separate service. It has to be able to replace videos, so it has no access to the network.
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
- **An easy private code**, if you choose to use one anyway. Someone on your network could guess it, or anyone who knows your email if remote access is on. They could then find your home's internet address and ask to join. They still can't get in unless you approve their device, so leave automatic approval off with an easy code.
- **Other programs on your Mac.** While you're logged in, any program running in your account can read the server's keys from the Keychain. Without a signature from Apple, each update of Zest looks like a new program, and stricter access would lock it out of its own keys.
- **A backup in the wrong hands.** The library isn't encrypted on the server's disk, and on Ubuntu neither are the keys. Use FileVault or full-disk encryption if that matters to you.

[The specification](docs/SPEC.md) lists the smaller limits we know about.

### Reporting a problem

If you find a way past any of this, please tell us privately through [our contact page](https://zestdeck.com/contact.html) before publishing it.

## Privacy

There are no analytics or crash reports. A new server contacts nobody until you turn something on.

| If you turn on | The registration service receives | It never receives |
|---|---|---|
| Remote access | An ID made from your email and code, an encrypted address, and a public key made only for this | Your email, code, or a readable address |
| Looking up details | Titles and years worked out from your file names, and season numbers | File names, or anything about home videos |
| Suggestions from other people | The first 5 characters of a file's fingerprint, which many files share | The whole fingerprint |
| Sharing your corrections | The file's fingerprint and what you said it is, such as its IMDb number and episode | Who said it. A random number, different for every file, lets you take it back later |
| AI for unknown titles | The title. It passes this to DeepSeek, an AI company in China | |

Each of these is a separate choice for each library, except remote access, which covers the whole server.

The service has to see your internet address while it answers you, as any website does. It doesn't record it, but that is a promise and not something you can check. If you would rather not rely on it, run your own service or send lookups through a proxy. The specification has [a table of what everyone involved can see](docs/SPEC.md#9-what-others-can-still-see).

Details come from [OMDb](https://www.omdbapi.com) and [TVmaze](https://www.tvmaze.com), and from Wikipedia, Wikidata and Wikimedia Commons. They are asked by the service, so they see its address and not yours.

## Using the server

The web admin is at port 42421 of the server, for example `https://localhost:42421`. Each library has an Edit button for its name, type, folders and choices, and each profile has one for its PIN, limits, languages and which tab opens first. Settings has the usual layout, automatic approval, remote access, the private code and the admin password.

If converting says it can't find FFmpeg, install it with `brew install ffmpeg` on a Mac or `sudo apt install ffmpeg` on Ubuntu.

### From the command line

On Ubuntu, start commands with `zest`. On a Mac, use `~/Library/Application\ Support/Zest/program/zestd`.

| Command | |
|---|---|
| `zest devices` | Lists devices, including any waiting |
| `zest approve ID` and `zest revoke ID` | Lets a device in, or cuts it off |
| `zest set-password` | Replaces a lost admin password |
| `zest new-code` | Replaces a lost private code. Paired devices carry on working |

### Ports and other options

On Ubuntu, put options in `/etc/default/zest`, which lists them, then run `sudo systemctl restart zestd`. On a Mac, add them to the end of the list in `~/Library/LaunchAgents/com.zestdeck.zest.plist`, then run the install command again.

On a Mac, copying the Zest folder to another machine doesn't copy the keys, because they stay in the Keychain. Set the new server up again and pair your devices with it.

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
| `docs` | [The specification](docs/SPEC.md), [the protocol](docs/PROTOCOL-2.md) and [what devices can ask for](docs/PROTOCOL.md) |
| `packaging`, `deploy` | Packages, services and the scripts behind them |

### Tests

`ctest --test-dir build -j6` runs them all in about 15 seconds. The converter's need FFmpeg, and the registration service's need a Python with OpenSSL 3.5, which Ubuntu 24.04 doesn't have. Without them, those tests are skipped. The rest are run by hand:

```
cd apple/ZestKit && ZESTD=$PWD/../../build/zestd swift test    # the app against a real server
scripts/e2e-ios.sh                                             # the app in the simulator
PLATFORM=tvOS scripts/e2e-ios.sh "Apple TV 4K (3rd generation)"  # the Apple TV app in the simulator
python3 tests/remote_test.py build/zest-registration build/zestd build/zest_register_test \
  swift test --package-path apple/ZestKit --filter away        # the app finding a server from outside
```

Add `-DPQ_ROOT=/path/to/postgresql` to test the registration service on PostgreSQL, or `-DZEST_SANITIZE=address,undefined` to look for memory errors.

`PART=layout`, `PART=next` or `PART=servers` before `scripts/e2e-ios.sh` runs one part of the app's test. `scripts/icons.sh` draws the app icons again after a change to `assets/brand/zestdeck-logo-large.png`.

### Releases

Push a tag such as `v0.1.0`. GitHub Actions builds, tests and installs Zest on each system, then publishes the packages. The install script picks up the newest release. Each release also has the apps for LG and Roku TVs.

### Running your own registration service

    OMDB_API_KEY=yourkey ./build/zest-registration --data central.db --cert cert.pem --key key.pem

That keeps its data in one SQLite file. For PostgreSQL, set `PGHOST`, `PGPORT`, `PGDATABASE`, `PGUSER` and `PGPASSWORD` instead of `--data`. Without an OMDb key it uses only the free sources. With a DeepSeek key in `DS_API_KEY`, it can also work out titles no database knows. Set `ZEST_CONTACT` to a page about your service, or Wikipedia answers only 10 requests a minute. `deploy/zest-registration.env.example` lists every setting, and the rest of `deploy` holds the setup used for registration.zestdeck.com. Leave out the certificate to run it behind a web server on the same machine.

Then start your home server with `--metadata-url` and your service's address. The app doesn't have a setting for this yet, so away from home it can only find servers registered with ours.

## Licence

Zest is under the [Apache License 2.0](LICENSE). You can use it, change it and pass it on.

It contains OpenSSL (Apache 2.0), Argon2 (CC0 or Apache 2.0), nlohmann/json (MIT), the EFF word list (CC BY 3.0 US), a list of common passwords from SecLists (MIT) and Space Grotesk (OFL 1.1). Each has its licence beside it.

The details Zest looks up have terms of their own. OMDb's data is CC BY-NC 4.0, so it needs credit and can't be used commercially. Text from TVmaze and Wikipedia is CC BY-SA 4.0, which also needs credit.
