# Zest for LG and Roku TVs

The apps for LG and Roku TVs from 2022 or later. Both work with a real Zest server from version 0.1.4. **Neither has run on a real TV yet**, only on a Mac, so expect faults and please report them.

Neither is in a store. To install one, the TV has to be in developer mode, which is free.

## On an LG TV

Needs a TV from 2022 or later, with webOS TV 22 or newer.

1. On the TV, install "Developer Mode" from LG's store, sign in with an LG developer account and turn it on. Turn on "Key Server" too.
2. On a computer with Node, in this folder: `npm ci --ignore-scripts`
3. With the TV's address: `npx ares-setup-device --add tv -i "host=TV-ADDRESS" -i "port=9922" -i "username=prisoner"`, then `npx ares-novacom --device tv --getkey`. Enter the passphrase the TV shows.
4. Download `zest-webos.ipk` from [a release](https://github.com/DisheveledDev/Zest/releases), or make it with `node build-webos.mjs`.
5. `npx ares-install --device tv zest-webos.ipk`, then open Zest on the TV. If you made it yourself, it is in `out`.
6. Enter your server's address, your email and your private code. Approve the TV in the web admin if both show the same number.

The app decrypts everything inside the TV and gives it to the TV's own player, so the picture and sound arrive unchanged. Whether a video plays depends on what the TV supports.

Developer mode runs out after some weeks, and then the TV removes the app. Open "Developer Mode" and press Extend before that.

## On a Roku

Needs a Roku player or TV that came out in 2022 or later.

1. On the remote: Home three times, Up twice, Right, Left, Right, Left, Right. Turn on the installer and choose a password.
2. Download `zest-roku.zip` from a release, or make it with `node build-roku.mjs`.
3. Open `http://ROKU-ADDRESS` in a browser, sign in as `rokudev`, and upload the file.
4. In your server's web admin, under Devices, choose "Add a TV with a one-time code". Enter your server's address and that code on the Roku.

A Roku can't do the encryption the other apps use, so it has a simpler kind of its own. [The protocol](../docs/PROTOCOL-2.md) explains the difference. Its video is encrypted, but a Roku can't tell if someone on the way has damaged it.

Two things are still open:

- Whether Roku's player accepts the video's key from inside the TV. Only a real one can show that, and it decides whether we release the app.
- Finding a server that has moved, or finding it away from home. The registration service has to be updated first, so for now a Roku relies on the addresses it has saved.

## What the apps do

Both show your libraries, search, resume where you stopped, play the next episode, and show text subtitles. They respect each profile's PIN and limits, which the server enforces. They can't correct details or choose posters.

| | LG | Roku |
|---|---|---|
| Joins with | Email and private code, then your approval | A one-time code from the web admin |
| Encryption | The same as the Apple apps, resistant to quantum computers | Its own simpler kind, with a secret that changes after each use |
| Away from home | At an address it has saved. It can find a new one once our registration service is updated | The same |
| Keeps its secret in | The browser's storage in the TV | The TV's storage for apps |

[The security review](../docs/SECURITY-REVIEW.md) covers both, from reading the code.

## Checking them without a TV

These start a server of their own with made-up videos, and need FFmpeg.

    npx @puppeteer/browsers install chrome@132 --path out/chrome
    node check-webos.mjs ../build/zestd ../build/zest-registration CHROME

`CHROME` is the program that the first line installed. It is the version in LG's 2026 TVs. The check also takes away newer features that the browser in a 2022 TV, Chrome 87, doesn't have. How to check the Roku app is at the top of `check-roku.mjs`.
