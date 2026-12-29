import CryptoKit
import Foundation
import Network
import Synchronization
import Testing
@testable import ZestKit

private let root = URL(filePath: #filePath).appending(path: "../../../../..").standardizedFileURL

/// Checks the CryptoKit implementation against values produced by the C++ one.
@Test func matchesCxxVectors() throws {
    struct V: Decodable {
        struct A: Decodable { let email, code: String; let lookup, record, pairing: Data }
        struct H: Decodable {
            let x_seed, kem_seed, server_x, ek, ct, client_ed_seed, client_mldsa_seed, client_fp, server_ed, server_mldsa, server_fp: Data
            let msg, sig_ed, sig_mldsa, nonce_s, nonce_c, sid, commit, th, hs_server, hs_client, th2, app_server: Data
            let number: String
        }
        struct Address: Decodable { let record: Data, places: [Place] }
        let account: A, handshake: H, api_frame: String, media_frame: Data, address: Address
    }
    let v = try JSONDecoder().decode(V.self, from: Data(contentsOf: root.appending(path: "tests/vectors/protocol.json")))
    let a = try AccountKeys(email: v.account.email, code: v.account.code), h = v.handshake
    #expect(a.lookup == v.account.lookup && a.record == v.account.record && a.pairing == v.account.pairing)
    #expect(Directory.read(v.address.record, a.record) == v.address.places)
    #expect(Directory.read(v.address.record, a.lookup) == nil && Directory.read(Data(count: 1072), a.record) == nil && Directory.read(v.address.record.dropLast(), a.record) == nil)
    let x = try Curve25519.KeyAgreement.PrivateKey(rawRepresentation: h.x_seed)
    let kem = try MLKEM768.PrivateKey(seedRepresentation: h.kem_seed, publicKey: nil)
    #expect(kem.publicKey.rawRepresentation == h.ek)
    let me = try Identity(edSeed: h.client_ed_seed, mldsaSeed: h.client_mldsa_seed)
    #expect(me.fingerprint == h.client_fp && Identity.fingerprint(h.server_ed, h.server_mldsa) == h.server_fp)
    #expect(try Curve25519.Signing.PublicKey(rawRepresentation: h.server_ed).isValidSignature(h.sig_ed, for: h.msg))
    #expect(try MLDSA65.PublicKey(rawRepresentation: h.server_mldsa).isValidSignature(h.sig_mldsa, for: h.msg))
    #expect(commitment(h.nonce_c, h.client_fp) == h.commit)
    let th = Hello(mode: "pair", x: x.publicKey.rawRepresentation, ek: h.ek, commit: h.commit, sid: h.sid, sx: h.server_x, ct: h.ct).transcript
    #expect(th == h.th)
    let xs = try x.sharedSecretFromKeyAgreement(with: .init(rawRepresentation: h.server_x)).withUnsafeBytes { Data($0) }
    let k = Schedule(psk: a.pairing, kem: try kem.decapsulate(h.ct).withUnsafeBytes { Data($0) }, x: xs, th: th)
    #expect(k.hsServer == h.hs_server && k.hsClient == h.hs_client)
    let th2 = sessionHash(th, h.server_fp, h.nonce_s, h.client_fp, h.nonce_c)
    #expect(th2 == h.th2 && verificationNumber(th2) == h.number)
    var ch = Channel(sendKey: Data(count: 32), recvKey: h.app_server, sid: h.sid)
    let api = try ch.openApi(Data(v.api_frame.utf8))
    #expect(String(decoding: api, as: UTF8.self).contains("library.list"))
    let m = try ch.openMedia(v.media_frame)
    #expect(m.id == 7 && m.offset == 1_234_567_890_123 && m.data == Data("media".utf8))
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

/// Pairings from before there could be several still open, and what a connection learns does not undo a new name.
@Test func keptServers() throws {
    let old = #"{"serverFingerprint":"AQ==","keys":{"lookup":"AQ==","record":"AQ==","pairing":"AQ=="},"accessKey":"AQ==","edSeed":"AQ==","mldsaSeed":"AQ==","address":"nas.local"}"#
    var a = try JSONDecoder().decode(PairedServer.self, from: Data(old.utf8))
    #expect(a.name == nil && a.used == nil && a.id == Data([1]))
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
    _ = try run(["revoke", String(try run(["devices"]).1.prefix(8))])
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
    var secrets: [(String, Data)] = ["me@example.com", "example.com", code, plainCode, "Film", "Test phone", item.id, "library.list", "media.read", "progress.set", "1234.5", "Everyone", "A spoken line", "A quiet summary", "access_key"].map { ($0, Data($0.utf8)) }
    let me = try Identity(edSeed: paired.edSeed, mldsaSeed: paired.mldsaSeed)
    for (n, k) in [("server id", paired.serverFingerprint), ("device id", me.fingerprint), ("device key", me.ed.publicKey.rawRepresentation), ("access key", paired.accessKey),
                   ("lookup", paired.keys.lookup), ("pairing key", paired.keys.pairing), ("email hash", Data(SHA256.hash(data: Data("me@example.com".utf8)))), ("video", film[1_500_000..<1_500_032])] {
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
