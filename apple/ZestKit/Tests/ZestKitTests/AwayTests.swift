import CryptoKit
import Foundation
import Testing
@testable import ZestKit

#if os(macOS)
/// Pairs with a server that can only be found through the registration service, as from outside the home. Run by tests/remote_test.py:
///     tests/remote_test.py REGISTRATION ZESTD REGISTER_TEST swift test --package-path apple/ZestKit --filter away
@Test(.enabled(if: ProcessInfo.processInfo.environment["ZEST_AWAY"] != nil)) func away() async throws {
    struct About: Decodable { let service, email, code, zestd, data, cookie: String; let outside: UInt16, admin: Int }
    let about = try JSONDecoder().decode(About.self, from: Data(ProcessInfo.processInfo.environment["ZEST_AWAY"]!.utf8))
    let directory = Directory(service: URL(string: about.service)!)
    @Sendable func zestd(_ args: String...) -> String {
        let p = Process(), out = Pipe()
        p.executableURL = URL(filePath: about.zestd); p.arguments = ["--data-dir", about.data] + args; p.standardOutput = out
        try? p.run()
        let d = out.fileHandleForReading.readDataToEndOfFile(); p.waitUntilExit()
        return String(decoding: d, as: UTF8.self)
    }
    // The service gives the address only to someone who knows the email and code, and gives others nothing they could tell apart.
    let keys = try AccountKeys(email: about.email, code: about.code)
    let places = try #require(try await directory.places(keys))
    #expect(places.first == Place(host: "127.0.0.1", port: about.outside))
    #expect(try await directory.places(AccountKeys(email: about.email, code: "wrong")) == nil)
    #expect(try await directory.places(AccountKeys(lookup: keys.lookup, record: Data(count: 32), pairing: keys.pairing)) == nil)
    await #expect(throws: (any Error).self) { _ = try await Directory(service: URL(string: "http://127.0.0.1:9")!).places(keys) }

    // Pairing without an address
    let paired = try await ZestClient.pair(email: about.email, code: about.code, address: nil, deviceName: "Tablet", directory: directory, onNumber: { _ in
        _ = zestd("approve", String(zestd("devices").prefix(8)))
    }, confirm: { _, alone in !alone })
    #expect(paired.places == places)
    // Later, with what was kept
    let kept = Kept(), client = ZestClient(paired, directory: nil) { kept.add($0) }
    #expect(try await client.list().items.map(\.title) == ["Film"])
    #expect(kept.all.isEmpty)  // nothing was new

    // Everything kept is out of date, so the service is asked, and the answer is kept.
    var lost = paired
    lost.places = [Place(host: "127.0.0.1", port: 9)]; lost.address = "127.0.0.1:9"
    let again = ZestClient(lost, directory: directory) { kept.add($0) }
    #expect(try await again.list().items.count == 1)
    #expect(kept.all.map(\.places) == [places])
    // Without the service there is no way to find it.
    await #expect(throws: (any Error).self) { _ = try await ZestClient(lost, directory: nil).list() }

    // A new private code: this device stays paired, and learns how to find the server with it.
    try await admin(about.admin, about.cookie, "code", ["current": "correct zebra staple 91", "email": about.email, "code": "7302 5518 6494 2087 1365"])
    let new = try AccountKeys(email: about.email, code: "7302 5518 6494 2087 1365")
    for _ in 0..<100 where (try? await directory.places(new)) == .some(nil) { try await Task.sleep(for: .milliseconds(100)) }
    await client.leaveProfile()  // drops the connection
    #expect(try await client.list().items.count == 1)
    #expect(kept.all.last?.keys.lookup == new.lookup && kept.all.last?.keys.record == new.record && kept.all.last?.accessKey == paired.accessKey)

    // Switched off: the connection that is open ends, and new ones are refused.
    try await admin(about.admin, about.cookie, "remote", ["on": false])
    await #expect(throws: (any Error).self) { _ = try await client.list() }
}
private final class Kept: @unchecked Sendable {
    private let lock = NSLock()
    private var list: [PairedServer] = []
    var all: [PairedServer] { lock.withLock { list } }
    func add(_ s: PairedServer) { lock.withLock { list.append(s) } }
}
/// Asks the web admin for something, with curl, as its certificate is its own.
private func admin(_ port: Int, _ cookie: String, _ path: String, _ body: [String: Any]) async throws {
    let p = Process(), out = Pipe()
    p.executableURL = URL(filePath: "/usr/bin/curl")
    p.arguments = ["-sk", "-w", "%{http_code}", "-o", "/dev/null", "-H", "X-Zest: 1", "-H", "Content-Type: application/json", "-H", "Cookie: \(cookie)", "-d", String(decoding: try JSONSerialization.data(withJSONObject: body), as: UTF8.self), "https://127.0.0.1:\(port)/api/\(path)"]
    p.standardOutput = out
    try p.run()
    let d = out.fileHandleForReading.readDataToEndOfFile(); p.waitUntilExit()
    #expect(String(decoding: d, as: UTF8.self) == "200")
}
#endif
