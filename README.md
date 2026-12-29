# Zest

A private, self-hosted media player by [ZestDeck](https://zestdeck.com): a C++ server for macOS and Ubuntu, and apps for Apple devices.

**Early development.** The encryption protocol has not been independently reviewed. Use it on a home network only.

- [Specification](docs/SPEC.md)
- [Protocol](docs/PROTOCOL.md)

## Server

Needs CMake, Ninja, a C++20 compiler, SQLite and OpenSSL 3.5 or later.

    brew install cmake ninja sqlite openssl@4
    cmake -S . -B build -G Ninja && cmake --build build
    ./build/zestd run

Then open the web admin at https://localhost:42421 and enter the one-time setup code the server printed. Your browser will
warn about the certificate, because the server makes its own; compare its fingerprint with the one printed.
The admin page is available to your home network; add `--admin-local-only` to limit it to the server itself.

To install it on an Ubuntu 24.04 machine as a service that starts by itself, run `deploy/install-home.sh root@HOST`. Run it again to update; your library and paired devices are kept.
There, commands need Zest's own account: `sudo -u zest /opt/zest/zestd --data-dir /var/lib/zest devices`.

The app plays most MKV files as they are. For the rest, install FFmpeg and switch on converting for a library in the web admin. **This deletes each original** once its new copy has been checked. The Ubuntu installer sets it up as a separate service; elsewhere, add `--convert` to `zestd run`.

Everything also works from the command line: run `./build/zestd` for the list. `set-password` and `new-code` replace a lost password or private code.

## Registration service

`zest-registration` is the central service. It stores encrypted server addresses, and looks films and TV up in [OMDb](https://www.omdbapi.com), [TVmaze](https://www.tvmaze.com), Wikipedia, Wikidata and Wikimedia Commons, and remembers the answers. Without an OMDb key it uses only the free sources. With a DeepSeek key in `DS_API_KEY`, it can also work out titles no database knows. To run your own:

    OMDB_API_KEY=yourkey ./build/zest-registration --data central.db --cert cert.pem --key key.pem

That keeps its data in one SQLite file. For PostgreSQL, set `PGHOST`, `PGPORT`, `PGDATABASE`, `PGUSER` and `PGPASSWORD` instead of `--data`. `deploy/zest-registration.env.example` lists every setting. Set `ZEST_CONTACT` to a page about your service, or Wikipedia answers only 10 requests a minute. It needs libpq when you build it, and a database of its own.

Leave out the certificate to run it behind a web server on the same machine, as in `deploy/zest-registration.nginx`.

Point a server at it with `zestd run --metadata-url https://registration.zestdeck.com`, or your own service's address, then switch on online details for a library in the web admin.
OMDb data is licensed CC BY-NC 4.0: credit OMDb, and do not use it commercially. TVmaze and Wikipedia text is CC BY-SA 4.0, which also needs credit. `deploy/` holds the setup used for registration.zestdeck.com.

## iOS app

Needs Xcode 27 and XcodeGen. Run `xcodegen -s apple/App/project.yml`, then open `apple/App/Zest.xcodeproj`.

## Tests

    ctest --test-dir build                                         # core, server, converter (needs ffmpeg), web admin and registration service
    cd apple/ZestKit && ZESTD=$PWD/../../build/zestd swift test    # Swift against the real server
    cmake -S . -B build -DPQ_ROOT=/path/to/postgresql              # adds a test on a throwaway PostgreSQL server
    scripts/e2e-ios.sh                                             # the app in the simulator (needs ffmpeg)
    python3 tests/malformed.py PORT                                # bad input, against a running test server

Configure with `-DZEST_SANITIZE=address,undefined` or `-DZEST_SANITIZE=thread` to check for memory or threading errors.

## Third-party code

Argon2 (CC0 or Apache 2.0), nlohmann/json (MIT), the EFF word list (CC BY 3.0 US), a common-password list from SecLists (MIT) and Space Grotesk (OFL 1.1). Licences sit beside each.
