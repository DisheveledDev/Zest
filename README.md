# Zest

A private, self-hosted media player by [ZestDeck](https://zestdeck.com): a C++ server for macOS and Ubuntu, and apps for Apple devices.

**Early development.** The encryption protocol has not been independently reviewed. Use it on a home network only.

- [Specification](docs/SPEC.md)
- [Protocol](docs/PROTOCOL.md)

## Server

Needs CMake, Ninja, a C++20 compiler and OpenSSL 3.5 or later.

    brew install cmake ninja openssl@4
    cmake -S . -B build -G Ninja && cmake --build build
    ./build/zestd setup --media ~/Movies     # prints your private code once
    ./build/zestd run

When a device asks to pair, compare the number on both screens, then run `./build/zestd approve ID`.
`zestd devices` lists devices and `zestd revoke ID` removes one.

## iOS app

Needs Xcode 27 and XcodeGen. Run `xcodegen -s apple/App/project.yml`, then open `apple/App/Zest.xcodeproj`.

## Tests

    ctest --test-dir build                                         # core
    cd apple/ZestKit && ZESTD=$PWD/../../build/zestd swift test    # Swift against the real server
    scripts/e2e-ios.sh                                             # the app in the simulator (needs ffmpeg)
    python3 tests/malformed.py PORT                                # bad input, against a running test server

Configure with `-DZEST_SANITIZE=address,undefined` or `-DZEST_SANITIZE=thread` to check for memory or threading errors.

## Third-party code

Argon2 (CC0 or Apache 2.0), nlohmann/json (MIT), the EFF word list (CC BY 3.0 US) and Space Grotesk (OFL 1.1). Licences sit beside each.
