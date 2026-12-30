# TV prototypes

Trials for [protocol version 2](../docs/PROTOCOL-2.md) on LG webOS and Roku. They are not part of Zest and nothing in Zest uses them. **They cannot connect to a real Zest server**, only to the test server here. Releases include both, so that people can try them on more kinds of TV.

The test server has made-up videos and a published key, so run it only while testing, on your own network.

## Setting up

Needs Node 24.7 or later, FFmpeg and a Mac.

    npm install
    ./media.sh
    node server.mjs

The last one prints its address. Leave it running. Results appear there and in `out/reports.jsonl`.

## On an LG TV

1. On the TV, install "Developer Mode" from LG's store, sign in with an LG developer account and turn it on. Turn on "Key Server" too.
2. On the Mac, with the TV's address: `npx ares-setup-device --add tv -i "host=TV-ADDRESS" -i "port=9922" -i "username=prisoner"`, then `npx ares-novacom --device tv --getkey` and enter the passphrase the TV shows.
3. `node build-webos.mjs`, or download `zest-trial-webos.ipk` from a release into `out`.
4. `npx ares-install --device tv out/zest-trial-webos.ipk`, then `npx ares-launch --device tv com.zestdeck.trial`
5. Enter the address the test server printed and press Start. It takes about a minute. The pitch should rise when it changes soundtrack.

## On a Roku

1. On the remote: Home three times, Up twice, Right, Left, Right, Left, Right. Turn on the installer and choose a password.
2. `node build-roku.mjs`, or download `zest-trial-roku.zip` from a release into `out`.
3. Open `http://ROKU-ADDRESS` in a browser, sign in as `rokudev`, and upload `out/zest-trial-roku.zip`.
4. It starts by itself. Enter the address the test server printed and choose Start. It takes up to three minutes.

## Without a TV

- `node check-examples.mjs` opens the published examples.
- `node check-hls.mjs http://localhost:42425` plays the Roku pieces with FFmpeg.
- `npx @puppeteer/browsers install chrome@132 --path out/chrome`, then `node try-webos.mjs CHROME http://SERVER-ADDRESS:42425` runs the webOS app from a file, as a TV does.
- `npm install --no-save brs-node`, then `npx brs-cli -c 0 out/zest-trial-roku.zip` runs the Roku app without a player.
