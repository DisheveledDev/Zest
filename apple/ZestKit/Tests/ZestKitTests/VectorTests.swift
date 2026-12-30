import CryptoKit
import Foundation
import Network
import Synchronization
import Testing
@testable import ZestKit

private let root = URL(filePath: #filePath).appending(path: "../../../../..").standardizedFileURL

/// What the registration service keeps, against values produced by the C++ side.
@Test func matchesCxxVectors() throws {
    struct V: Decodable {
        struct A: Decodable { let email, code: String; let lookup, record, pairing: Data }
        struct Address: Decodable { let record: Data, places: [Place] }
        let account: A, address: Address
    }
    let v = try JSONDecoder().decode(V.self, from: Data(contentsOf: root.appending(path: "tests/vectors/protocol.json")))
    let a = try AccountKeys(email: v.account.email, code: v.account.code)
    #expect(a.lookup == v.account.lookup && a.record == v.account.record && a.pairing == v.account.pairing)
    #expect(Directory.read(v.address.record, a.record) == v.address.places)
    #expect(Directory.read(v.address.record, a.lookup) == nil && Directory.read(Data(count: 1072), a.record) == nil && Directory.read(v.address.record.dropLast(), a.record) == nil)
}

/// The worked examples of docs/PROTOCOL-2.md, made by a program that shares nothing with this one.
@Test func protocol2Examples() throws {
    let all = try #require(try JSONSerialization.jsonObject(with: Data(contentsOf: root.appending(path: "docs/protocol-2-examples.json"))) as? [String: Any])
    func at(_ path: String) -> Any { path.split(separator: ".").reduce(all as Any) { ($0 as! [String: Any])[String($1)]! } }
    func text(_ p: String) -> String { at(p) as! String }
    func bin(_ p: String) -> Data { Data(base64Encoded: text(p))! }
    func json(_ p: String) -> Data { try! JSONSerialization.data(withJSONObject: at(p)) }
    func same(_ d: Data, _ p: String) -> Bool { (try? JSONSerialization.jsonObject(with: d) as? NSDictionary) == at(p) as? NSDictionary }

    let a = try AccountKeys(email: text("private_code.email"), code: text("private_code.code"))
    #expect(a.lookup == bin("private_code.lookup_id") && a.record == bin("private_code.record_key") && a.pairing == bin("private_code.pairing_key"))
    #expect(PairingStart.key(a) == bin("private_code.pair_key") && Directory.read(bin("private_code.record"), a.record)?.count == 2)

    let p = try PairingStart(mine: Exchange(x: bin("pairing.client_x25519_private"), kem: bin("pairing.client_mlkem_seed")), nonce: bin("pairing.proof_opens_to.nonce"))
    #expect(try same(p.message(), "pairing.start"))
    let k = try p.finish(json("pairing.start_reply"), key: PairingStart.key(a))
    #expect(k.client == bin("pairing.client_key") && k.server == bin("pairing.server_key") && k.number == text("pairing.number_shown"))
    #expect(try same(open(k.client, 0, aad: lpJoin(Data("zest/2 pair".utf8), k.pair, Data(be64: 0)), bin("pairing.proof.payload")), "pairing.proof_opens_to"))
    #expect(try same(k.open(1, json("pairing.last_reply")), "pairing.last_reply_opens_to"))
    #expect(throws: (any Error).self) { try k.open(0, json("pairing.last_reply")) }

    let s = try SessionStart(mine: Exchange(x: bin("session.client_x25519_private"), kem: bin("session.client_mlkem_seed")), secret: bin("session.device_secret"))
    #expect(s.tag == bin("session.start.tag") && s.hash == bin("session.start_hash"))
    #expect(try unpadFile(bin("padded_file.starts_with") + Data(count: 32724)) == bin("padded_file.data"))
    #expect(try open(bin("session.start_key"), 0, aad: lpJoin(Data("zest/2 start".utf8), s.hash), bin("session.start.payload")).starts(with: Data("{}".utf8)))
    let (keys, about) = try s.finish(json("session.start_reply"))
    #expect(keys.client == bin("session.client_key") && keys.server == bin("session.server_key") && same(about, "session.start_reply_opens_to"))
    #expect(try same(keys.open(0, json("session.reply")), "session.reply_opens_to"))
    #expect(try !keys.openMedia(1, bin("session.media_reply_body")).isEmpty)
    // A reply moved to another request, and one to a different kind of request
    #expect(throws: (any Error).self) { try keys.openMedia(0, bin("session.media_reply_body")) }
    var moved = try #require(at("session.reply") as? [String: Any]); moved["seq"] = 1
    #expect(throws: (any Error).self) { try keys.open(1, JSONSerialization.data(withJSONObject: moved)) }
    // Someone else answering in the server’s place
    #expect(throws: ZestError.wrongServer) { _ = try SessionStart(mine: s.mine, secret: Data(count: 32)).finish(json("session.start_reply")) }
}

@Test func replyHeads() throws {
    let (status, fields) = try Wire.head(Data("HTTP/1.1 403 Forbidden\r\nContent-Length: 29\r\nConnection:close".utf8))
    #expect(status == 403 && fields == ["content-length": "29", "connection": "close"])
    for bad in ["", "HTTP/1.0 200 OK", "HTTP/1.1 abc", "HTTP/1.1 200 OK\r\nno colon", "HTTP/1.1 200 OK\r\nA: 1\r\na: 2"] { #expect(throws: ZestError.badMessage) { try Wire.head(Data(bad.utf8)) } }
}

@Test func ranges() {
    #expect(PlaybackServer.parse(nil, size: 10) == 0..<10)
    #expect(PlaybackServer.parse("bytes=0-1", size: 10) == 0..<2)
    #expect(PlaybackServer.parse("bytes=5-", size: 10) == 5..<10)
    #expect(PlaybackServer.parse("bytes=-3", size: 10) == 7..<10)
    #expect(PlaybackServer.parse("bytes=2-99", size: 10) == 2..<10)
    for bad in ["bytes=10-", "bytes=3-2", "bytes=0-1,4-5", "bytes=-0", "x"] { #expect(PlaybackServer.parse(bad, size: 10) == nil) }
}

@Test func subtitles() {
    func S(_ s: String, _ f: String = "srt") -> Subtitles { Subtitles(Data(s.utf8), format: f) }
    let srt = S("\u{feff}1\r\n00:00:01,000 --> 00:00:03,500\r\n<i>Hello</i> {\\an8}there\r\nsecond line\r\n\r\n2\r\n00:00:03,000 --> 00:00:04,000\r\n5 < 6 & more\r\n\r\nrubbish\r\n99:xx --> 1\r\nno\r\n")
    #expect(srt.cues.count == 2 && srt.text(at: 0.9) == nil && srt.text(at: 1) == "Hello there\nsecond line")
    #expect(srt.text(at: 3.2) == "Hello there\nsecond line\n5 < 6 & more" && srt.text(at: 3.5) == "5 < 6 & more" && srt.text(at: 4) == nil)
    let vtt = S("WEBVTT\n\nNOTE a comment\n\nid\n00:01.000 --> 00:02.000 align:start position:10%\n<v Neo>Tom &amp; Jerry</v>\n\n01:00:00.000 --> 01:00:01.000\nLate", "vtt")
    #expect(vtt.text(at: 1.5) == "Tom & Jerry" && vtt.text(at: 3600.5) == "Late")
    let ass = S("[Script Info]\nTitle: x\n[Events]\nFormat: Layer, Start, End, Style, Text\nDialogue: 0,0:00:01.00,0:00:02.00,Default,{\\b1}One, two\\Nthree\nComment: 0,0:00:01.00,0:00:02.00,Default,no\nDialogue: 0,0:00:05.00,0:00:06.00,Default,{\\p1}m 0 0 l 1 1", "ass")
    #expect(ass.cues == [.init(start: 1, end: 2, text: "One, two\nthree")])
    #expect(Subtitles(Data([0x31, 0x0a]) + Data("00:00:01,000 --> 00:00:02,000\ncaf".utf8) + [0xe9], format: "srt").text(at: 1) == "café")
    // Files made to be slow: one endless line, thousands at once, and tags that never close.
    let began = ContinuousClock.now
    let many = S((0..<30_000).map { "\($0)\n00:00:01,000 --> 01:00:02,000\nline \($0)\n\n" }.joined())
    #expect(many.cues.count == 20_000 && many.text(at: 2)?.split(separator: "\n").count == 8)
    #expect((S("1\n00:00:01,000 --> 00:00:02,000\n" + String(repeating: "<a", count: 500_000)).text(at: 1)?.count ?? 0) <= 1000)
    #expect(ContinuousClock.now - began < .seconds(20))
    #expect(Subtitles("1\n00:00:01,000 --> 00:00:02,000\nŌkami".data(using: .utf16)!, format: "srt").text(at: 1) == "Ōkami")
    for bad in ["", "-->", "00:00:02,000 --> 00:00:01,000\nbackwards", String(repeating: "\n", count: 1000)] { #expect(S(bad).cues.isEmpty && S(bad, "ass").cues.isEmpty) }
    // a long line that is still showing must be found behind many short ones
    let long = S("00:00:00,000 --> 01:00:00,000\nlong\n\n" + (1...500).map { "00:00:\(String(format: "%02d", $0 % 60)),000 --> 00:00:\(String(format: "%02d", $0 % 60)),500\nx\n\n" }.joined())
    #expect(long.text(at: 1800) == "long")
}

#if os(macOS)
/// Relays TCP and records every byte, as someone on the network would see it.
private final class Tap: Sendable {
    private let listener: NWListener, target: NWEndpoint, log = Mutex(Data())
    var recorded: Data { log.withLock { $0 } }
    init(to port: Int) throws {
        target = .hostPort(host: "127.0.0.1", port: .init(rawValue: UInt16(port))!)
        let p = NWParameters.tcp
        p.requiredLocalEndpoint = .hostPort(host: "127.0.0.1", port: .any)
        listener = try NWListener(using: p)
    }
    func start() async throws -> Int {
        listener.newConnectionHandler = { [self] a in
            let b = NWConnection(to: target, using: .tcp)
            a.start(queue: .global()); b.start(queue: .global())
            pump(a, b); pump(b, a)
        }
        listener.start(queue: .global())
        while listener.port == nil || listener.port == .any { try await Task.sleep(for: .milliseconds(20)) }
        return Int(listener.port!.rawValue)
    }
    private func pump(_ a: NWConnection, _ b: NWConnection) {
        a.receive(minimumIncompleteLength: 1, maximumLength: 1 << 20) { [self] d, _, end, e in
            if let d { log.withLock { $0 += d }; b.send(content: d, completion: .contentProcessed { _ in }) }
            if end || e != nil { b.cancel(); a.cancel() } else { pump(a, b) }
        }
    }
}

@Test func addresses() {
    func split(_ s: String) -> [String] { let r = Discovery.split(s); return [r.host, String(r.port)] }
    #expect(split("192.168.1.20") == ["192.168.1.20", "42420"] && split("nas.local:4000") == ["nas.local", "4000"])
    #expect(split("fd00::5") == ["fd00::5", "42420"] && split("[fd00::5]:4000") == ["fd00::5", "4000"] && split("[fd00::5]") == ["fd00::5", "42420"])
}

/// What a connection learns does not undo a new name, and a pairing from version 1 is not taken for one of these.
@Test func keptServers() throws {
    let old = #"{"serverFingerprint":"AQ==","keys":{"lookup":"AQ==","record":"AQ==","pairing":"AQ=="},"accessKey":"AQ==","edSeed":"AQ==","mldsaSeed":"AQ==","address":"nas.local"}"#
    #expect(throws: (any Error).self) { try JSONDecoder().decode(PairedServer.self, from: Data(old.utf8)) }
    func paired(_ id: UInt8, _ lookup: UInt8) -> PairedServer { PairedServer(device: Data([id]), secret: Data([9]), keys: FindKeys(lookup: Data([lookup]), record: Data([3]))) }
    var a = paired(1, 1)
    #expect(a.same(as: paired(2, 1)) && !a.same(as: paired(1, 2)))
    #expect(try JSONDecoder().decode(PairedServer.self, from: JSONEncoder().encode(a)) == a)
    var found = a
    found.places = [Place(host: "10.0.0.2", port: 42420)]
    a.name = "Cabin"; a.used = .now
    let kept = found.keeping(a)
    #expect(kept.name == "Cabin" && kept.used == a.used && kept.places == found.places)
    #expect(SecretStore.newestFirst([found, a]).map(\.name) == ["Cabin", nil])
}

/// Runs the real server: pair, approve, list, play, seek, revoke.
@Test(.enabled(if: ProcessInfo.processInfo.environment["ZESTD"] != nil)) func endToEnd() async throws {
    let zestd = ProcessInfo.processInfo.environment["ZESTD"]!
    let dir = FileManager.default.temporaryDirectory.appending(path: "zest-\(UUID())"), media = dir.appending(path: "media")
    try FileManager.default.createDirectory(at: media, withIntermediateDirectories: true)
    defer { try? FileManager.default.removeItem(at: dir) }
    func atom(_ name: String, _ body: Data) -> Data { Data(be32: UInt32(body.count + 8)) + Data(name.utf8) + body }
    let film = atom("ftyp", Data("isom".utf8)) + atom("mdat", randomData(3_000_000)) + atom("moov", atom("mvhd", Data(count: 100)) + atom("free", Data(count: 30)))
    try film.write(to: media.appending(path: "Film.mp4"))
    try Data("secret".utf8).write(to: media.appending(path: "notes.txt"))
    let poster = Data([0xff, 0xd8, 0xff, 0xc0, 0, 11, 8, 0, 90, 0, 60, 1, 1, 0x11, 0]) + randomData(1_500_000)  // needs two messages
    try poster.write(to: media.appending(path: "Film.jpg"))
    try Data("1\n00:00:01,000 --> 00:00:02,000\nA spoken line".utf8).write(to: media.appending(path: "Film.en.srt"))
    try Data("<movie><title>Film</title><plot>A quiet summary.</plot></movie>".utf8).write(to: media.appending(path: "Film.nfo"))
    let port = Int.random(in: 45000...55000)
    @Sendable func run(_ args: [String], input: String? = nil, wait: Bool = true) throws -> (Process, String) {
        let p = Process(), out = Pipe(), inp = Pipe()
        p.executableURL = URL(filePath: zestd); p.arguments = ["--data-dir", dir.appending(path: "data").path] + args
        if wait { p.standardOutput = out } else { p.standardOutput = FileHandle.nullDevice }
        p.standardInput = inp
        try p.run()
        if let input { inp.fileHandleForWriting.write(Data(input.utf8)) }
        try inp.fileHandleForWriting.close()
        guard wait else { return (p, "") }
        let d = out.fileHandleForReading.readDataToEndOfFile(); p.waitUntilExit()
        return (p, String(decoding: d, as: UTF8.self))
    }
    let setup = try run(["setup", "--media", media.path, "--style", "number"], input: "me@example.com\n").1
    let code = try #require(setup.split(separator: "\n").first { $0.contains("Private code: ") }.map { String($0.split(separator: ": ").last!) })
    let server = try run(["run", "--port", "\(port)", "--local-only", "--no-discovery", "--no-admin"], wait: false).0
    defer { server.terminate() }
    try await Task.sleep(for: .seconds(1))
    let tap = try Tap(to: port)
    let address = "127.0.0.1:\(try await tap.start())"

    await #expect(throws: ZestError.wrongDetails) {
        _ = try await ZestClient.pair(email: "me@example.com", code: "00000000000000000000", address: address, deviceName: "x", onNumber: { _ in }, confirm: { _, _ in true })
    }
    @Sendable func approve(_ number: String) {
        let list = try? run(["devices"]).1
        #expect(list?.contains("pending  number \(number)  Test phone") == true)
        _ = try? run(["approve", String(list?.prefix(8) ?? "")])
    }
    // Approved, but the person says the server showed another number.
    await #expect(throws: ZestError.notConfirmed) {
        _ = try await ZestClient.pair(email: "me@example.com", code: code, address: address, deviceName: "Test phone", onNumber: approve, confirm: { _, _ in false })
    }
    #expect(try run(["devices"]).1.isEmpty)  // the app asked the server to forget it
    let paired = try await ZestClient.pair(email: " ME@example.com", code: code, address: address, deviceName: "Test phone", onNumber: approve, confirm: { n, alone in n.count == 6 && !alone })
    let client = ZestClient(paired, directory: nil)
    #expect(try await client.profiles().profiles.map(\.name) == ["Everyone"])
    let listing = try await client.list(), items = listing.items
    #expect(listing.libraries.count == 1 && listing.continue.isEmpty)
    #expect(items.map(\.title) == ["Film"])
    let item = try #require(items.first)
    let details = try await client.details(item.id)
    #expect(item.artwork && details.summary == "A quiet summary." && details.subtitles == [.init(language: "en", format: "srt", kind: "")])
    #expect(try await client.artwork(item.id) == poster)
    #expect(try await client.subtitles(item.id, index: 0, format: "srt").text(at: 1.5) == "A spoken line")
    await #expect(throws: ZestError.missing) { _ = try await client.artwork("../notes.txt") }
    await #expect(throws: ZestError.missing) { _ = try await client.subtitles(item.id, index: 1, format: "srt") }
    try await client.progress(item.id, position: 1234.5, duration: 5000)
    let later = try await client.list()
    #expect(later.continue == [item.id] && later.items.first?.position == 1234.5 && later.items.first?.watched == false)
    let everyone = try #require(try await client.profiles().profiles.first)
    #expect(!everyone.pin)
    try await client.use(everyone)
    #expect(everyone.audio == "" && everyone.layout == "")
    try await client.choose(audio: "fr", layout: "categories")
    let kept = try await client.profiles()
    #expect(kept.layout == "library" && kept.profiles[0].audio == "fr" && kept.profiles[0].subtitles == "" && kept.profiles[0].layout == "categories")
    await #expect(throws: (any Error).self) { try await client.choose(layout: "grid") }
    let groups = try await client.categories()
    #expect(groups.actor.isEmpty && groups.best == 0)
    #expect(try await client.category(.genre, "None").isEmpty)
    await client.leaveProfile()  // drops the connection too
    try await client.setWatched(item.id, true)
    let done = try await client.list()
    #expect(done.items.first?.watched == true && done.continue.isEmpty)
    await #expect(throws: ZestError.missing) { try await client.setWatched("nothing", true) }
    let asked = try await client.suggestions(item.id, query: "Heat 1995")
    #expect(asked.title == "Heat" && asked.year == 1995 && !asked.online && asked.file.hasSuffix(".mp4"))
    var id = Identification(kind: .tv); id.title = "Firefly"; id.season = 1; id.episode = 2
    try await client.identify(item.id, as: id)
    let changed = try #require(try await client.list().items.first)
    #expect(changed.kind == .tv && changed.show == "Firefly" && changed.episode == 2)
    // A poster of the person's own, for the series
    #expect(asked.upload == true)
    let own = Data([0xff, 0xd8, 0xff, 0xc0, 0, 11, 8, 0, 90, 0, 60, 1, 1, 0x11, 0]) + randomData(700 << 10 - 15)
    id.picture = own; id.edits = .init(); id.edits?.name = "The Train Job"
    try await client.identify(item.id, as: id)
    #expect(try await client.artwork(item.id, show: true) == own)
    #expect(try await client.list().items.first?.title == "The Train Job")
    id.picture = Data("not a picture".utf8)
    await #expect(throws: (any Error).self) { try await client.identify(item.id, as: id) }
    #expect(try await client.unidentified().isEmpty)
    try await client.keepNames()
    try await client.forgetIdentity(item.id)
    // More at once than there are connections, each answer going to its own question
    try await withThrowingTaskGroup(of: Void.self) { g in
        for i in 0..<40 { g.addTask { let at = i * 70_000, got = try await client.read(item.id, offset: UInt64(at), length: 60_000); #expect(got == film[at..<(at + 60_000)]) } }
        try await g.waitForAll()
    }
    let play = try PlaybackServer(client: client, item: item)
    let url = try await play.start()
    #expect(try await URLSession.shared.data(from: url).0 == film)
    var seek = URLRequest(url: url)
    seek.setValue("bytes=2000000-2999999", forHTTPHeaderField: "Range")
    let (part, response) = try await URLSession.shared.data(for: seek)
    #expect((response as? HTTPURLResponse)?.statusCode == 206 && part == film[2_000_000..<3_000_000])
    #expect(try await play.leadsElsewhere() == false)
    for bad in ["rmra", "cmov"] {  // the same size, but sending the player to another address, or able to hide that it does
        let file = try FileHandle(forWritingTo: media.appending(path: "Film.mp4"))
        try file.seek(toOffset: UInt64(film.count - 34)); try file.write(contentsOf: Data(bad.utf8)); try file.close()
        #expect(try await play.leadsElsewhere(), "\(bad) was missed")
    }
    let stranger = try await URLSession.shared.data(from: url.deletingLastPathComponent().appending(path: "other")).1
    #expect((stranger as? HTTPURLResponse)?.statusCode == 404)
    await #expect(throws: ZestError.missing) { _ = try await client.read("../notes.txt", offset: 0, length: 10) }
    // An MKV added while it is running is found, listed because the server knows it will play, and played.
    try small.write(to: media.appending(path: "Reel (2001).mkv"))
    var reel: MediaItem?
    for _ in 0..<150 where reel == nil { try await Task.sleep(for: .milliseconds(100)); reel = try await client.list().items.first { $0.title.hasPrefix("Reel") } }
    #expect(try await inApplesPlayer(PlaybackServer(client: client, item: #require(reel))).contains("plays, 14."))

    _ = try run(["revoke", String(try run(["devices"]).1.prefix(8))])
    await #expect(throws: ZestError.denied) { _ = try await client.list() }            // already connected
    await #expect(throws: ZestError.denied) { _ = try await ZestClient(paired, directory: nil).list() }  // reconnecting

    let seen = tap.recorded
    #expect(seen.count > film.count)  // the recording really does include the video
    let plainCode = code.filter(\.isNumber)
    var secrets: [(String, Data)] = ["me@example.com", "example.com", code, plainCode, "Film", "Test phone", item.id, "library.list", "media.read", "progress.set", "1234.5", "Everyone", "A spoken line", "A quiet summary", "secret"].map { ($0, Data($0.utf8)) }
    let pairing = try AccountKeys(email: "me@example.com", code: code)
    for (n, k) in [("device secret", paired.secret),
                   ("lookup", paired.keys.lookup), ("record key", paired.keys.record), ("pairing key", pairing.pairing), ("pair key", PairingStart.key(pairing)), ("email hash", Data(SHA256.hash(data: Data("me@example.com".utf8)))), ("video", film[1_500_000..<1_500_032])] {
        secrets += [(n, Data(k)), (n + " base64", Data(k.base64EncodedString().utf8)), (n + " hex", Data(k.map { String(format: "%02x", $0) }.joined().utf8))]
    }
    for (name, bytes) in secrets { #expect(seen.range(of: bytes) == nil, "\(name) is visible on the network") }
}
#endif

@Test func nextEpisodes() throws {
    func e(_ season: Int, _ episode: Int, last: Int = 0, _ id: String = "") throws -> MediaItem {
        try JSONDecoder().decode(MediaItem.self, from: Data(#"{"id":"\#(id)S\#(season)E\#(episode)","title":"","show":"Show","folder":"","type":"","library":1,"year":0,"season":\#(season),"episode":\#(episode),"last":\#(last),"size":1,"artwork":false}"#.utf8))
    }
    let all = try [e(0, 1), e(0, 2), e(1, 0), e(1, 1), e(1, 1, "copy "), e(1, 2, last: 3), e(1, 3), e(1, 4), e(2, 1)]
    func after(_ i: Int) -> String? { all.next(after: all[i])?.id }
    #expect(after(3) == "S1E2" && after(4) == "S1E2")  // not the other copy
    #expect(after(5) == "S1E4")  // the file held episode 3 as well
    #expect(after(7) == "S2E1" && after(8) == nil)
    #expect(after(0) == "S0E2" && after(1) == nil && after(2) == nil)  // specials keep to themselves
}
