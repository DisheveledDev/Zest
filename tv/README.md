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

Developer mode runs out after some weeks, and then the TV removes the app. Open "Developer Mode" and press Extend before that.

## On a Roku

Needs a Roku player or TV that came out in 2022 or later.

1. On the remote: Home three times, Up twice, Right, Left, Right, Left, Right. Turn on the installer and choose a password.
2. Download `zest-roku.zip` from a release, or make it with `node build-roku.mjs`.
3. Open `http://ROKU-ADDRESS` in a browser, sign in as `rokudev`, and upload the file.
4. In your server's web admin, under Devices, choose "Add a TV with a one-time code". Enter your server's address and that code on the Roku.

A Roku can't do the encryption the other apps use, so it has a simpler kind of its own. [The protocol](../docs/PROTOCOL-2.md) explains the difference. Its video is encrypted, but a Roku can't tell if someone on the network has damaged it.

## Checking them without a TV

These start a server of their own with made-up videos, and need FFmpeg.

    npx @puppeteer/browsers install chrome@132 --path out/chrome
    node check-webos.mjs ../build/zestd ../build/zest-registration CHROME

`CHROME` is the program that the first line installed. It is the version in LG's 2026 TVs. The check also takes away newer features that the browser in a 2022 TV, Chrome 87, doesn't have. How to check the Roku app is at the top of `check-roku.mjs`.
