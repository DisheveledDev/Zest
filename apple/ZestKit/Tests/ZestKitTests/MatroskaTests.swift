import AVFoundation
import Foundation
import Testing
@testable import ZestKit

/// Reads a local file the way the app reads one from a server.
private func reader(_ d: Data) -> Matroska.Read { { from, n in from < UInt64(d.count) ? d.subdata(in: Int(from)..<min(d.count, Int(from) + n)) : Data() } }

struct MatroskaTests {
    /// Films to try from another folder: ZEST_FILMS=/path swift test. What Zest writes for each goes beside it, in a folder of its own.
    @Test(.enabled(if: ProcessInfo.processInfo.environment["ZEST_FILMS"] != nil)) func films() async throws {
        let dir = URL(filePath: ProcessInfo.processInfo.environment["ZEST_FILMS"]!)
        for f in try FileManager.default.contentsOfDirectory(at: dir, includingPropertiesForKeys: nil).filter({ $0.pathExtension == "mkv" }).sorted(by: { $0.path < $1.path }) {
            let d = try Data(contentsOf: f, options: .mappedIfSafe)
            do {
                let m = try await Matroska(size: UInt64(d.count), read: reader(d)), out = f.deletingPathExtension()
                try? FileManager.default.removeItem(at: out); try FileManager.default.createDirectory(at: out, withIntermediateDirectories: true)
                let main = String(decoding: try #require(try await m.resource(Matroska.list)).data, as: UTF8.self)
                try main.write(to: out.appending(path: "index.m3u8"), atomically: true, encoding: .utf8)
                for name in main.matches(of: /[vat][0-9]+\.m3u8/).map({ String($0.output.dropLast(5)) }) {
                    let list = String(decoding: try #require(try await m.resource(name + ".m3u8")).data, as: UTF8.self)
                    try list.write(to: out.appending(path: name + ".m3u8"), atomically: true, encoding: .utf8)
                    var all = Data()
                    for part in list.matches(of: /[vat][0-9]+(-[0-9]+)?\.(mp4|m4s|vtt)/).map({ String($0.output.0) }) { let r = try #require(try await m.resource(part)); all += r.data }
                    try all.write(to: out.appending(path: name + (name.hasPrefix("t") ? ".vtt" : ".mp4")))
                }
                print(f.lastPathComponent, try await inApplesPlayer(PlaybackServer(size: UInt64(d.count), type: "mkv", read: reader(d))))
            } catch { print(f.lastPathComponent, "refused:", error) }
        }
    }
}

/// Plays in Apple’s own player: starts, skips to the middle, and says how that went.
@MainActor func inApplesPlayer(_ s: PlaybackServer) async throws -> String {
    let item = AVPlayerItem(asset: AVURLAsset(url: try await s.start(), options: [AVURLAssetReferenceRestrictionsKey: AVAssetReferenceRestrictions.forbidAll.rawValue]))
    let p = AVPlayer(playerItem: item), sight = AVPlayerItemVideoOutput(pixelBufferAttributes: nil)
    item.add(sight); p.isMuted = true
    defer { p.replaceCurrentItem(with: nil); s.stop() }
    func wait(_ what: String, _ f: () -> Bool) async throws { for _ in 0..<120 { if f() { return }; if item.status == .failed { break }; try await Task.sleep(for: .milliseconds(50)) }; throw ZestError.remote("\(what): \(item.error.map { "\($0 as NSError)" } ?? "too slow") \(item.errorLog()?.events.map { $0.errorComment ?? "" } ?? [])") }
    try await wait("opening") { item.status == .readyToPlay }
    // Starting part-way through, as when resuming
    let part = item.duration.seconds / 4
    guard await p.seek(to: CMTime(seconds: part, preferredTimescale: 600), toleranceBefore: CMTime(value: 2, timescale: 1), toleranceAfter: .zero), p.currentTime().seconds > part - 2.1, p.currentTime().seconds > 0 else { throw ZestError.remote("resuming") }
    await p.seek(to: .zero, toleranceBefore: .zero, toleranceAfter: .zero)
    p.play()
    try await wait("starting") { p.currentTime().seconds > 0.6 && sight.hasNewPixelBuffer(forItemTime: p.currentTime()) }
    let to = item.duration.seconds / 2
    await p.seek(to: CMTime(seconds: to, preferredTimescale: 600), toleranceBefore: .zero, toleranceAfter: .zero)
    try await wait("skipping") { p.currentTime().seconds > to + 0.6 && sight.copyPixelBuffer(forItemTime: p.currentTime(), itemTimeForDisplay: nil) != nil }
    let sounds = try await item.asset.loadMediaSelectionGroup(for: .audible)?.options.map(\.displayName) ?? [], texts = try await item.asset.loadMediaSelectionGroup(for: .legible)?.options.map(\.displayName) ?? []
    return "plays, \(String(format: "%.2f", item.duration.seconds)) s, picture \(Int(item.presentationSize.width))x\(Int(item.presentationSize.height)), sound tracks here \(item.tracks.filter { $0.assetTrack?.mediaType == .audio }.count), choices \(sounds) \(texts), problems \(item.errorLog()?.events.map { "\($0.errorStatusCode) \($0.errorComment ?? "")" } ?? [])"
}

let small = try! Data(contentsOf: URL(filePath: #filePath).deletingLastPathComponent().appending(path: "../../../../tests/media/small.mkv"))
/// Everything the player could ask for.
private func all(_ m: Matroska) async throws -> [String: Data] {
    var out: [String: Data] = [:], names = [Matroska.list]
    while let n = names.popLast() {
        guard out[n] == nil, let r = try await m.resource(n) else { continue }
        out[n] = r.data
        if n.hasSuffix("m3u8") { names += String(decoding: r.data, as: UTF8.self).matches(of: /[vat][0-9]+(-[0-9]+)?\.(mp4|m4s|vtt|m3u8)/).map { String($0.output.0) } }
    }
    return out
}
extension MatroskaTests {
    @Test func rewraps() async throws {
        let m = try await Matroska(size: UInt64(small.count), read: reader(small)), got = try await all(m), list = String(decoding: got[Matroska.list]!, as: UTF8.self)
        #expect(list.contains("RESOLUTION=160x90") && list.contains("mp4a.40.2") && list.contains("ac-3") && list.contains("avc1.") && list.components(separatedBy: "TYPE=AUDIO").count == 3 && list.components(separatedBy: "TYPE=SUBTITLES").count == 3)
        #expect(list.contains("LANGUAGE=\"fre\"") && !list.contains("http"))
        let words = String(decoding: got.filter { $0.key.hasSuffix("vtt") }.sorted { $0.key < $1.key }.reduce(into: Data()) { $0 += $1.value }, as: UTF8.self)
        #expect(words.contains("00:00:01.000 --> 00:00:03.000\nHello there &amp; you\n") && words.contains("00:00:08.500 --> 00:00:10.000\nSecond\nline\n"))
        #expect(words.components(separatedBy: "Hello there").count == 3)  // once for each kind of subtitle
        for bad in ["", "v", "v1", "v9.m3u8", "v1-99.m4s", "v1--1.m4s", "../v1.m3u8", "v1.vtt", "t1.mp4", "v1-0-0.m4s", "x1.m3u8", "v99999999999999999999.mp4"] { #expect(try await m.resource(bad) == nil, "\(bad)") }
    }
    @Test func plays() async throws { #expect(try await inApplesPlayer(PlaybackServer(size: UInt64(small.count), type: "mkv", read: reader(small))).contains("plays, 14.")) }
    /// Names in a file cannot add anything to the list the player reads.
    @Test func names() async throws {
        var d = small
        let old = Data("ger".utf8), at = try #require(d.range(of: Data([0x22, 0xb5, 0x9c, 0x83]) + old)?.upperBound)
        d.replaceSubrange(at - 3..<at, with: Data("\"\n#".utf8))
        let list = String(decoding: try #require(try await Matroska(size: UInt64(d.count), read: reader(d)).resource(Matroska.list)).data, as: UTF8.self)
        #expect(list.split(separator: "\n").allSatisfy { $0.hasPrefix("#EXT") || $0 == "v1.m3u8" } && !list.contains("\"\"\n"))
    }
    /// Damaged files are refused or played in part. They never stop the app, which a single bad length could do.
    @Test func damaged() async throws {
        struct Dice: RandomNumberGenerator { var s: UInt64; mutating func next() -> UInt64 { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return s } }
        let tries = Int(ProcessInfo.processInfo.environment["ZEST_DAMAGE"] ?? "") ?? 80
        let opened = await withTaskGroup(of: Int.self) { g in
            for lane in 0..<4 { g.addTask {
                var dice = Dice(s: 0x9e3779b97f4a7c15 &+ UInt64(lane) &* 7919), n = 0
                for i in 0..<tries / 4 {
                    var d = small
                    let near = i % 3 == 0 ? d.count : i % 3 == 1 ? 1400 : 6000
                    for _ in 0..<Int.random(in: 1...12, using: &dice) { let at = i % 5 == 4 ? d.count - 1 - Int.random(in: 0..<600, using: &dice) : Int.random(in: 0..<near, using: &dice); d[at] = [0, 0xff, 0x80, 0x7f, 1, UInt8.random(in: 0...255, using: &dice)].randomElement(using: &dice)! }
                    if i % 7 == 0 { d = d.prefix(Int.random(in: 0..<d.count, using: &dice)) }
                    if let m = try? await Matroska(size: UInt64(d.count), read: reader(Data(d))) { n += 1; _ = try? await all(m) }
                }
                return n
            } }
            return await g.reduce(0, +)
        }
        #expect(opened > tries / 20)
    }
}
