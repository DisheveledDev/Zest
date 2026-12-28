// swift-tools-version: 6.2
import PackageDescription

let package = Package(
    name: "ZestKit",
    platforms: [.iOS(.v26), .tvOS(.v26), .macOS(.v26)],
    products: [.library(name: "ZestKit", targets: ["ZestKit"])],
    targets: [
        // Argon2 reference implementation, tag 20190702, unmodified (CC0 / Apache 2.0).
        .target(name: "CArgon2", exclude: ["LICENSE"], cSettings: [.define("ARGON2_NO_THREADS")]),
        .target(name: "ZestKit", dependencies: ["CArgon2"]),
        .testTarget(name: "ZestKitTests", dependencies: ["ZestKit"]),
    ]
)
