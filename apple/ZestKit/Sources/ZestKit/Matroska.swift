import Foundation

/// Lets Apple’s player play a Matroska (.mkv) file, which it cannot open itself. The picture and sound are not changed, only
/// what they are wrapped in: each stretch of the file is handed over as a piece of an HLS stream when the player asks for it.
/// Files can come from anywhere, so every length is checked and nothing in one is trusted to be sensible.
actor Matroska {
    typealias Read = @Sendable (_ offset: UInt64, _ length: Int) async throws -> Data
    enum Kind: Sendable { case video, audio, text }
    struct Track: Sendable {
        var number: UInt64 = 0, type = 0, codec = "", setup: [UInt8] = [], language = "eng", tag = "", name = ""
        var usual = true, forced = false, packed = false, prefix: [UInt8] = []
        var width = 0, height = 0, showWidth = 0, showHeight = 0, showUnit = 0, primaries = 2, transfer = 2, matrix = 2, full = false
        var rate = 8000.0, channels = 1, bits = 16, frameTime = 0.0, delay = 0.0
    }
    struct Frame: Sendable { let time: Int64, length: Int64?, key: Bool, data: Range<Int> }
    struct Piece: Sendable { let bytes: [UInt8]; var frames: [UInt64: [Frame]] = [:] }
    private struct Start { let time: Int64, cluster: UInt64, inside: UInt64 }
    private struct Sound { let entry: [UInt8], codec: String, rate: Int, samples: Int, first: Int64 }

    private let size: UInt64, read: Read
    private var head: [UInt8] = []
    private var unit = 1_000_000.0  // nanoseconds in each step of the file’s clock
    private var length = 0.0        // of the film, in seconds
    private var body: UInt64 = 0, end: UInt64 = 0
    private var starts: [Start] = []
    private(set) var video = Track()
    private(set) var audio: [Track] = [], text: [Track] = []
    private var sounds: [UInt64: Sound] = [:]
    private var pieces: [Int: Task<Piece, Error>] = [:], recent: [Int] = []

    init(size: UInt64, read: @escaping Read) async throws {
        self.size = size; self.read = read
        guard size > 64, size < 1 << 50 else { throw ZestError.unplayable }
        head = try await fetch(0, Int(min(size, 256 << 10)))
        try await open()
    }

    // MARK: Reading

    private func fetch(_ from: UInt64, _ n: Int) async throws -> [UInt8] {
        guard n >= 0, from <= size, UInt64(n) <= size - from else { throw ZestError.unplayable }
        if from + UInt64(n) <= UInt64(head.count) { return Array(head[Int(from)..<Int(from) + n]) }
        var out: [UInt8] = []
        out.reserveCapacity(n)
        while out.count < n {
            try Task.checkCancellation()
            let want = min(512 << 10, n - out.count), d = try await read(from + UInt64(out.count), want)
            guard !d.isEmpty, d.count <= want else { throw ZestError.badMessage }
            out += d
        }
        return out
    }
    /// One element’s name, where its contents start and how long they are. A nil length runs to the next element of the same kind.
    static func element(_ b: [UInt8], _ i: Int, _ end: Int) -> (id: UInt32, body: Int, size: UInt64?)? {
        guard i < end, b[i] != 0 else { return nil }
        let a = b[i].leadingZeroBitCount + 1
        guard a <= 4, i + a < end, b[i + a] != 0 else { return nil }
        var id: UInt32 = 0
        for k in 0..<a { id = id << 8 | UInt32(b[i + k]) }
        guard let (n, w) = number(b, i + a, end) else { return nil }
        return (id, i + a + w, n == (1 << (7 * UInt64(w))) - 1 ? nil : n)
    }
    static func number(_ b: [UInt8], _ i: Int, _ end: Int) -> (UInt64, Int)? {
        guard i < end, b[i] != 0 else { return nil }
        let w = b[i].leadingZeroBitCount + 1
        guard i + w <= end else { return nil }
        var v = UInt64(b[i]) & (0xff >> UInt64(w))
        for k in 1..<max(w, 1) { v = v << 8 | UInt64(b[i + k]) }
        return (v, w)
    }
    /// Every element in a range that is wholly there.
    private static func each(_ b: [UInt8], _ r: Range<Int>, _ f: (UInt32, Range<Int>) throws -> Void) rethrows {
        var i = r.lowerBound, count = 0
        while let e = element(b, i, r.upperBound), let n = e.size, n <= UInt64(r.upperBound - e.body), count < 2_000_000 {
            try f(e.id, e.body..<e.body + Int(n))
            i = e.body + Int(n); count += 1
        }
    }
    private static func whole(_ b: [UInt8], _ r: Range<Int>) -> UInt64 { r.count > 8 ? 0 : r.reduce(0) { $0 << 8 | UInt64(b[$1]) } }
    private static func real(_ b: [UInt8], _ r: Range<Int>) -> Double {
        let v = r.count == 4 ? Double(Float(bitPattern: UInt32(whole(b, r)))) : r.count == 8 ? Double(bitPattern: whole(b, r)) : 0
        return v.isFinite ? v : 0
    }
    private static func words(_ b: [UInt8], _ r: Range<Int>) -> String { String(decoding: b[r].prefix(400).prefix { $0 != 0 }, as: UTF8.self) }

    private func at(_ i: UInt64) async throws -> (id: UInt32, body: UInt64, size: UInt64?) {
        let b = try await fetch(i, Int(min(12, size - min(i, size))))
        guard let e = Self.element(b, 0, b.count) else { throw ZestError.unplayable }
        return (e.id, i + UInt64(e.body), e.size)
    }
    private func contents(_ from: UInt64, _ n: UInt64?, most: UInt64) async throws -> [UInt8] {
        guard let n, n <= most else { throw ZestError.unplayable }
        return try await fetch(from, Int(n))
    }

    private func open() async throws {
        let top = try await at(0)
        guard top.id == 0x1A45DFA3, let n = top.size, n < 4096 else { throw ZestError.unplayable }
        let segment = try await at(top.body + n)
        guard segment.id == 0x18538067 else { throw ZestError.unplayable }
        body = segment.body
        end = segment.size.map { min(size, body + min($0, size)) } ?? size
        var places: [UInt32: UInt64] = [:], first: UInt64?, tracks: [Track] = [], cues: [UInt8] = []
        let parts: [UInt32: UInt64] = [0x114D9B74: 1 << 20, 0x1549A966: 1 << 20, 0x1654AE6B: 16 << 20, 0x1C53BB6B: 32 << 20]  // what matters here, and the most each may hold
        func take(_ id: UInt32, _ b: [UInt8]) throws {
            switch id {
            case 0x114D9B74:  // where everything is
                Self.each(b, 0..<b.count) { id, r in
                    guard id == 0x4DBB else { return }
                    var what: UInt64 = 0, place: UInt64 = 0
                    Self.each(b, r) { if $0 == 0x53AB { what = Self.whole(b, $1) } else if $0 == 0x53AC { place = Self.whole(b, $1) } }
                    if place > 0, place < end - body, what < 1 << 32, places[UInt32(what)] == nil { places[UInt32(what)] = body + place }
                }
            case 0x1549A966:
                var ticks = 0.0
                Self.each(b, 0..<b.count) { if $0 == 0x2AD7B1 { unit = Double(Self.whole(b, $1)) } else if $0 == 0x4489 { ticks = Self.real(b, $1) } }
                guard unit >= 1000, unit <= 1e9 else { throw ZestError.unplayable }
                length = ticks * unit / 1e9
            case 0x1654AE6B:
                Self.each(b, 0..<b.count) { if $0 == 0xAE, tracks.count < 200 { tracks.append(Self.track(b, $1)) } }
            case 0x1C53BB6B: cues = b
            default: break
            }
        }
        var i = body, seen = 0
        while i < end, first == nil, seen < 500 {
            let e = try await at(i)
            if e.id == 0x1F43B675 { first = i; break }
            if let most = parts[e.id] { try take(e.id, try await contents(e.body, e.size, most: most)) }
            guard let n = e.size, n <= end - e.body else { throw ZestError.unplayable }
            i = e.body + n; seen += 1
        }
        guard let first else { throw ZestError.unplayable }
        for (id, missing) in [(UInt32(0x1549A966), length == 0), (0x1654AE6B, tracks.isEmpty), (0x1C53BB6B, cues.isEmpty)] where missing {
            guard let p = places[id], let e = try? await at(p), e.id == id else { continue }
            try take(id, try await contents(e.body, e.size, most: parts[id] ?? 0))
        }
        guard let v = tracks.first(where: { $0.type == 1 && !$0.packed && Self.pictureEntry($0) != nil }) else { throw ZestError.unplayable }
        video = v
        text = tracks.filter { $0.type == 17 && !$0.packed && Self.isText($0.codec) }
        try await index(cues, first)
        // The first stretch says when the sound starts, and for some kinds what it is.
        let start = try await piece(0)
        for t in tracks where t.type == 2 && !t.packed {
            if let s = sound(t, start) { sounds[t.number] = s; audio.append(t) }
        }
        guard !audio.isEmpty || !tracks.contains(where: { $0.type == 2 }) else { throw ZestError.unplayable }
    }

    private static func track(_ b: [UInt8], _ r: Range<Int>) -> Track {
        var t = Track()
        each(b, r) { id, r in
            switch id {
            case 0xD7: t.number = whole(b, r)
            case 0x83: t.type = Int(clamping: whole(b, r))
            case 0x86: t.codec = words(b, r)
            case 0x63A2: if r.count <= 1 << 20 { t.setup = Array(b[r]) }
            case 0x22B59C: t.language = words(b, r)
            case 0x22B59D: t.tag = words(b, r)
            case 0x536E: t.name = words(b, r)
            case 0x88: t.usual = whole(b, r) != 0
            case 0x55AA: t.forced = whole(b, r) != 0
            case 0x56AA: t.delay = min(1, Double(whole(b, r)) / 1e9)  // how early the sound starts, to be taken off each time
            case 0x23E383: t.frameTime = Double(whole(b, r)) / 1e9
            case 0xE0: each(b, r) { id, r in
                switch id {
                case 0xB0: t.width = Int(clamping: whole(b, r))
                case 0xBA: t.height = Int(clamping: whole(b, r))
                case 0x54B0: t.showWidth = Int(clamping: whole(b, r))
                case 0x54BA: t.showHeight = Int(clamping: whole(b, r))
                case 0x54B2: t.showUnit = Int(clamping: whole(b, r))
                case 0x55B0: each(b, r) { id, r in
                    let n = Int(min(whole(b, r), 255))
                    if id == 0x55BB { t.primaries = n } else if id == 0x55BA { t.transfer = n } else if id == 0x55B1 { t.matrix = n } else if id == 0x55B9 { t.full = n == 2 }
                }
                default: break
                }
            }
            case 0xE1: each(b, r) { id, r in
                if id == 0xB5 { t.rate = real(b, r) } else if id == 0x9F { t.channels = Int(min(whole(b, r), 255)) } else if id == 0x6264 { t.bits = Int(min(whole(b, r), 64)) }
            }
            case 0x6D80:  // bytes that every frame starts with can be left out of the file. Anything cleverer is refused.
                each(b, r) { id, r in
                    guard id == 0x6240 else { return }
                    var how: UInt64 = 0, prefix: [UInt8] = [], scope: UInt64 = 1, kind: UInt64 = 0
                    each(b, r) { id, r in
                        if id == 0x5032 { scope = whole(b, r) } else if id == 0x5033 { kind = whole(b, r) } else if id == 0x5034 {
                            each(b, r) { if $0 == 0x4254 { how = whole(b, $1) } else if $0 == 0x4255 { prefix = Array(b[$1].prefix(64)) } }
                        }
                    }
                    if kind == 0, how == 3, scope == 1, t.prefix.isEmpty { t.prefix = prefix } else { t.packed = true }
                }
            default: break
            }
        }
        return t
    }

    /// Where playing can start: at whole pictures, about six seconds or more apart.
    private func index(_ cues: [UInt8], _ first: UInt64) async throws {
        var found: [Start] = []
        Self.each(cues, 0..<cues.count) { id, r in
            guard id == 0xBB, found.count < 500_000 else { return }
            var time: UInt64 = 0, places: [(UInt64, UInt64)] = []
            Self.each(cues, r) { id, r in
                if id == 0xB3 { time = Self.whole(cues, r) } else if id == 0xB7 {
                    var track: UInt64 = 0, cluster: UInt64?, inside: UInt64 = 0
                    Self.each(cues, r) { if $0 == 0xF7 { track = Self.whole(cues, $1) } else if $0 == 0xF1 { cluster = Self.whole(cues, $1) } else if $0 == 0xF0 { inside = Self.whole(cues, $1) } }
                    if track == video.number, let cluster, cluster < end - body, inside < 1 << 32 { places.append((body + cluster, inside)) }
                }
            }
            if let p = places.first, time < 1 << 50 { found.append(Start(time: Int64(time), cluster: p.0, inside: p.1)) }
        }
        if found.count < 2 { found = try await look(from: first) }  // no index, so look at each cluster
        var last = 0.0
        for s in found.sorted(by: { ($0.cluster, $0.inside) < ($1.cluster, $1.inside) }) {
            guard let p = starts.last else { starts.append(Start(time: min(s.time, 0), cluster: first, inside: 0)); if s.cluster == first { continue } else if seconds(s.time) < 6 { continue }; starts.append(s); last = seconds(s.time); continue }
            guard s.time > p.time, s.cluster >= p.cluster, seconds(s.time) - last >= 6 else { continue }
            starts.append(s); last = seconds(s.time)
        }
        if starts.isEmpty { starts = [Start(time: 0, cluster: first, inside: 0)] }
        length = max(length, last + 0.1)
        guard length < 200 * 3600 else { throw ZestError.unplayable }
    }
    private func look(from first: UInt64) async throws -> [Start] {
        var out: [Start] = [], i = first, count = 0
        while i < end, count < 20_000 {
            guard let e = try? await at(i) else { break }  // the end of a file that was cut short
            if e.id == 0x1F43B675 {
                let n = Int(min(64 << 10, size - e.body, e.size ?? .max)), b = try await fetch(e.body, n)
                var time: UInt64 = 0, j = 0
                while let x = Self.element(b, j, n) {
                    let to = x.size.map { $0 <= UInt64(n - x.body) ? x.body + Int($0) : n } ?? n
                    if x.id == 0xE7 { time = Self.whole(b, x.body..<to) }
                    if x.id == 0xA3 || x.id == 0xA0 {
                        var at = x.body, key = false
                        if x.id == 0xA0 { guard let y = Self.element(b, at, to), y.id == 0xA1 else { break }; at = y.body; key = true }
                        guard let (track, w) = Self.number(b, at, n), at + w + 3 <= n else { break }
                        if x.id == 0xA3 { key = b[at + w + 2] & 0x80 != 0 }
                        if track == video.number { if key { out.append(Start(time: Int64(clamping: time) + Int64(Int16(truncatingIfNeeded: Int(b[at + w]) << 8 | Int(b[at + w + 1]))), cluster: i, inside: UInt64(j))) }; break }
                    }
                    guard to < n else { break }
                    j = to
                }
            }
            guard let n = e.size, n <= end - e.body else { break }
            i = e.body + n; count += 1
        }
        return out
    }
    private func seconds(_ t: Int64) -> Double { Double(t) * unit / 1e9 }

    // MARK: Pieces

    /// One stretch of the file with its frames found. The last few are kept, as the picture, sound and subtitles are asked for separately.
    private func piece(_ n: Int) async throws -> Piece {
        guard starts.indices.contains(n) else { throw ZestError.unplayable }
        recent.removeAll { $0 == n }; recent.append(n)
        if let t = pieces[n] { do { return try await t.value } catch { if pieces[n] == t { pieces[n] = nil }; throw error } }
        while recent.count > 3 { let old = recent.removeFirst(); pieces.removeValue(forKey: old)?.cancel() }
        let t = Task { try await load(n) }
        pieces[n] = t
        do { return try await t.value } catch { if pieces[n] == t { pieces[n] = nil }; throw error }
    }
    private func load(_ n: Int) async throws -> Piece {
        let from = starts[n], next = n + 1 < starts.count ? starts[n + 1] : nil
        // The next whole picture is usually at the start of its cluster. When it is not, what comes before it belongs here.
        let to = min(end, next.map { $0.cluster + ($0.inside > 0 ? $0.inside + 12 : 0) } ?? end)
        guard to > from.cluster, to - from.cluster <= 512 << 20 else { throw ZestError.unplayable }
        let b = try await fetch(from.cluster, Int(to - from.cluster))
        return Self.frames(b, skip: from.inside, last: next.flatMap { $0.inside > 0 ? (Int($0.cluster - from.cluster), $0.inside) : nil })
    }
    static func frames(_ b: [UInt8], skip: UInt64, last: (at: Int, inside: UInt64)?) -> Piece {
        var p = Piece(bytes: b), i = 0
        while i < b.count, let e = element(b, i, b.count) {
            let to = e.size.map { $0 <= UInt64(b.count - e.body) ? e.body + Int($0) : b.count } ?? b.count
            guard e.id == 0x1F43B675 else { i = to; continue }
            let open = e.size == nil
            let from = i == 0 ? e.body + Int(min(skip, UInt64(to - e.body))) : e.body, stop = last.flatMap { $0.at == i ? e.body + Int(min($0.inside, UInt64(to - e.body))) : nil } ?? to
            var time: Int64 = 0, j = e.body
            while j < stop, let x = element(b, j, to), let n = x.size, n <= UInt64(to - x.body) {
                if open, [0x1F43B675, 0x1C53BB6B, 0x1254C367, 0x1941A469, 0x1043A770, 0x114D9B74].contains(x.id) { break }
                let r = x.body..<x.body + Int(n)
                if x.id == 0xE7 { time = Int64(clamping: whole(b, r)) } else if j >= from {
                    if x.id == 0xA3 { block(b, r, time, nil, nil, &p) } else if x.id == 0xA0 {
                        var inner: Range<Int>?, length: Int64?, key = true
                        each(b, r) { id, r in if id == 0xA1 { inner = r } else if id == 0x9B { length = Int64(clamping: whole(b, r)) } else if id == 0xFB { key = false } }
                        if let inner { block(b, inner, time, length, key, &p) }
                    }
                }
                j = r.upperBound
            }
            i = open ? max(j, e.body) : to
            if open, i == b.count || j == e.body { break }
        }
        return p
    }
    private static func block(_ b: [UInt8], _ r: Range<Int>, _ cluster: Int64, _ length: Int64?, _ key: Bool?, _ p: inout Piece) {
        guard let (track, w) = number(b, r.lowerBound, r.upperBound), r.lowerBound + w + 3 <= r.upperBound else { return }
        var i = r.lowerBound + w
        let time = cluster &+ Int64(Int16(truncatingIfNeeded: Int(b[i]) << 8 | Int(b[i + 1]))), flags = b[i + 2]
        i += 3
        let whole = key ?? (flags & 0x80 != 0)
        func add(_ n: Int, _ first: Bool) { p.frames[track, default: []].append(Frame(time: first ? time : .min, length: length, key: whole, data: i..<i + n)); i += n }
        let lacing = flags >> 1 & 3
        if lacing == 0 { return add(r.upperBound - i, true) }
        guard i < r.upperBound else { return }
        let count = Int(b[i]) + 1; i += 1
        var sizes: [Int] = []
        if lacing == 2 { guard (r.upperBound - i) % count == 0 else { return }; sizes = Array(repeating: (r.upperBound - i) / count, count: count) } else {
            for k in 0..<count - 1 {
                if lacing == 1 {
                    var n = 0
                    while i < r.upperBound { let x = Int(b[i]); i += 1; n += x; if x < 255 { break } }
                    sizes.append(n)
                } else {
                    guard let (v, w) = number(b, i, r.upperBound), v < 1 << 40 else { return }
                    i += w
                    let n = k == 0 ? Int(v) : (sizes.last ?? 0) + Int(v) - ((1 << (7 * w - 1)) - 1)
                    guard n >= 0 else { return }
                    sizes.append(n)
                }
            }
            let used = sizes.reduce(0) { $0 &+ $1 }
            guard used >= 0, used <= r.upperBound - i else { return }
            sizes.append(r.upperBound - i - used)
        }
        for (k, n) in sizes.enumerated() { add(n, k == 0) }
    }

    // MARK: What the player asks for

    static let list = "index.m3u8"
    func resource(_ name: String) async throws -> (type: String, data: Data)? {
        if name == Self.list { return ("application/vnd.apple.mpegurl", Data(main().utf8)) }
        guard let kind = name.first, let dot = name.lastIndex(of: ".") else { return nil }
        let parts = name[name.index(after: name.startIndex)..<dot].split(separator: "-", omittingEmptySubsequences: false), type = name[name.index(after: dot)...]
        guard let number = parts.first.flatMap({ UInt64($0) }), parts.count <= 2, let t = kind == "v" ? (video.number == number ? video : nil) : (kind == "a" ? audio : kind == "t" ? text : []).first(where: { $0.number == number }) else { return nil }
        if parts.count == 1 {
            if type == "m3u8" { return ("application/vnd.apple.mpegurl", Data(pieces(of: "\(kind)\(number)", text: kind == "t").utf8)) }
            guard type == "mp4", kind != "t" else { return nil }
            return ("video/mp4", Data(kind == "v" ? MP4.start(picture: Self.pictureEntry(video)?.entry ?? [], width: shown.0, height: shown.1) : MP4.start(sound: sounds[number]?.entry ?? [], rate: sounds[number]?.rate ?? 48000)))
        }
        guard let n = Int(parts[1]), starts.indices.contains(n), type == (kind == "t" ? "vtt" : "m4s") else { return nil }
        let p = try await piece(n), frames = p.frames[number] ?? []
        switch kind {
        case "v": return ("video/mp4", pictures(p, frames, n))
        case "a": return ("video/mp4", sound(p, frames, t, n))
        default: return ("text/vtt", Data(lines(p, frames, t).utf8))
        }
    }
    private var shown: (Int, Int) {
        let w = max(1, min(video.width, 16384)), h = max(1, min(video.height, 16384))
        guard video.showUnit == 0 || video.showUnit == 3, video.showWidth > 0, video.showHeight > 0, video.showWidth <= 1 << 20, video.showHeight <= 1 << 20 else { return (w, h) }
        return (min(16384, max(1, Int((Double(h) * Double(video.showWidth) / Double(video.showHeight)).rounded()))), h)
    }
    private func pieces(of name: String, text: Bool) -> String {
        var out = "", longest = 1.0
        for i in starts.indices {
            let long = max(0.001, (i + 1 < starts.count ? seconds(starts[i + 1].time) : length) - seconds(starts[i].time))
            longest = max(longest, long)
            out += "#EXTINF:\(String(format: "%.3f", long)),\n\(name)-\(i).\(text ? "vtt" : "m4s")\n"
        }
        return "#EXTM3U\n#EXT-X-VERSION:7\n#EXT-X-TARGETDURATION:\(Int(longest.rounded(.up)))\n#EXT-X-MEDIA-SEQUENCE:0\n#EXT-X-PLAYLIST-TYPE:VOD\n" + (text ? "" : "#EXT-X-MAP:URI=\"\(name).mp4\"\n") + out + "#EXT-X-ENDLIST\n"
    }
    private func main() -> String {
        var out = "#EXTM3U\n#EXT-X-VERSION:7\n"
        // Names come from whoever made the file, so nothing in one may end the line or the quotes it is in.
        func add(_ tracks: [Track], _ type: String, _ group: String, _ letter: String) {
            var used = Set<String>()
            let first = tracks.first { $0.usual && !$0.forced } ?? tracks.first
            for t in tracks {
                let code = (t.tag.isEmpty ? t.language : t.tag).prefix(35), sound = code.allSatisfy({ $0.isASCII && ($0.isLetter || $0.isNumber || $0 == "-") }) && !code.isEmpty && code != "und"
                let language = sound ? Locale.current.localizedString(forIdentifier: String(code)) ?? String(code) : ""
                let given = String(t.name.unicodeScalars.filter { $0.value >= 32 && $0 != "\"" && $0.value != 127 && !(0x80...0x9f).contains($0.value) && $0.value != 0x2028 && $0.value != 0x2029 }.prefix(80).map(Character.init)).trimmingCharacters(in: .whitespaces)
                var name = given.isEmpty ? language.isEmpty ? "\(t.number)" : language : given.localizedCaseInsensitiveContains(language) || language.isEmpty ? given : "\(language) – \(given)"
                if used.contains(name) { name += " (\(t.number))" }
                used.insert(name)
                let main = t.number == first?.number
                out += "#EXT-X-MEDIA:TYPE=\(type),GROUP-ID=\"\(group)\",NAME=\"\(name)\"" + (sound ? ",LANGUAGE=\"\(code)\"" : "")
                out += type == "AUDIO" ? ",DEFAULT=\(main ? "YES" : "NO"),AUTOSELECT=YES,CHANNELS=\"\(max(1, t.channels))\"" : ",DEFAULT=NO,AUTOSELECT=YES,FORCED=\(t.forced ? "YES" : "NO")"
                out += ",URI=\"\(letter)\(t.number).m3u8\"\n"
            }
        }
        add(audio, "AUDIO", "a", "a"); add(text, "SUBTITLES", "s", "t")
        let codecs = ([Self.pictureEntry(video)?.codec ?? ""] + Set(audio.compactMap { sounds[$0.number]?.codec }).sorted()).joined(separator: ",")
        let rate = min(Double(size) * 8 / max(length, 1), 2e9), range = video.transfer == 16 ? "PQ" : video.transfer == 18 ? "HLG" : "SDR"
        out += "#EXT-X-STREAM-INF:BANDWIDTH=\(Int(rate * 1.6) + 1),AVERAGE-BANDWIDTH=\(Int(rate) + 1),CODECS=\"\(codecs)\",RESOLUTION=\(shown.0)x\(shown.1),VIDEO-RANGE=\(range)"
        if video.frameTime > 0.004, video.frameTime < 1 { out += ",FRAME-RATE=\(String(format: "%.3f", 1 / video.frameTime))" }
        return out + (audio.isEmpty ? "" : ",AUDIO=\"a\"") + (text.isEmpty ? "" : ",SUBTITLES=\"s\"") + ",CLOSED-CAPTIONS=NONE\nv\(video.number).m3u8\n"
    }

    /// Matroska says when each picture is shown, but not when it is decoded, which can be in another order. Counting the pictures off
    /// against the times in order gives that, because everything in one stretch is shown before anything in the next.
    private func pictures(_ p: Piece, _ all: [Frame], _ n: Int) -> Data {
        let frames = Array(all.drop { !$0.key }), clock = 90000.0
        let times = frames.map { Int64((seconds($0.time) * clock).rounded()) }, order = times.sorted()
        let usual = video.frameTime > 0.004 && video.frameTime < 1 ? Int64((video.frameTime * clock).rounded()) : order.count > 1 ? max(1, (order[order.count - 1] - order[0]) / Int64(order.count - 1)) : 3750
        var samples: [MP4.Sample] = []
        samples.reserveCapacity(frames.count)
        for i in frames.indices {
            let long = i + 1 < order.count ? order[i + 1] - order[i] : usual
            samples.append(.init(data: frames[i].data, duration: UInt32(clamping: long), key: frames[i].key, shift: Int32(clamping: times[i] - order[i])))
        }
        return MP4.piece(n, at: order.first ?? Int64(seconds(starts[n].time) * clock), samples, p.bytes, prefix: video.prefix)
    }
    private func sound(_ p: Piece, _ frames: [Frame], _ t: Track, _ n: Int) -> Data {
        guard let s = sounds[t.number] else { return Data() }
        let each = Int64(s.samples), rate = Double(s.rate)
        // Times are rounded to a thousandth of a second. The frames follow each other exactly, so count them instead where the two agree.
        func place(_ f: Frame) -> Int64 {
            let raw = Int64(((seconds(f.time) - t.delay) * rate).rounded()), k = (Double(raw - s.first) / Double(each)).rounded(), near = s.first + Int64(k) * each
            return abs(near - raw) <= Int64(rate * 0.003) ? near : raw
        }
        var samples: [MP4.Sample] = [], start: Int64?, now: Int64 = 0
        for f in frames {
            if f.time != .min {
                let at = place(f)
                if start == nil { start = at; now = at } else if at - now > each / 2, let last = samples.indices.last { samples[last].duration = UInt32(clamping: Int64(samples[last].duration) + at - now); now = at }  // some is missing
            }
            guard start != nil else { continue }
            defer { now += each }
            if now + each <= 0 { start = now + each; continue }  // before the film begins
            if now < 0 { start = 0 }
            samples.append(.init(data: f.data, duration: UInt32(min(each, now + each)), key: true, shift: 0))
        }
        return MP4.piece(n, at: start ?? Int64(seconds(starts[n].time) * rate), samples, p.bytes, prefix: t.prefix)
    }
    private func lines(_ p: Piece, _ frames: [Frame], _ t: Track) -> String {
        var out = "WEBVTT\nX-TIMESTAMP-MAP=MPEGTS:0,LOCAL:00:00:00.000\n\n"
        func stamp(_ s: Double) -> String { let ms = Int((max(0, min(s, 3e6)) * 1000).rounded()); return String(format: "%02d:%02d:%02d.%03d", ms / 3_600_000, ms / 60000 % 60, ms / 1000 % 60, ms % 1000) }
        for f in frames where f.time != .min && f.data.count < 1 << 16 {
            var s = String(decoding: t.prefix + p.bytes[f.data], as: UTF8.self)
            if t.codec.hasSuffix("ASS") || t.codec.hasSuffix("SSA") {
                let v = s.split(separator: ",", maxSplits: 8, omittingEmptySubsequences: false)
                guard v.count == 9, !v[8].contains(#"\p1"#) else { continue }  // a drawing, not words
                s = v[8].replacingOccurrences(of: #"\N"#, with: "\n").replacingOccurrences(of: #"\n"#, with: "\n").replacingOccurrences(of: #"\h"#, with: " ")
            }
            s = Subtitles.clean(s).replacingOccurrences(of: "&", with: "&amp;").replacingOccurrences(of: "<", with: "&lt;").replacingOccurrences(of: ">", with: "&gt;")
            s = s.components(separatedBy: .newlines).map { $0.trimmingCharacters(in: .whitespaces) }.filter { !$0.isEmpty }.joined(separator: "\n")
            let from = seconds(f.time), long = f.length.map(seconds) ?? 4
            if !s.isEmpty, long > 0 { out += "\(stamp(from)) --> \(stamp(from + min(long, 3600)))\n\(s)\n\n" }
        }
        return out
    }

    // MARK: What is inside

    static func isText(_ c: String) -> Bool { ["S_TEXT/UTF8", "S_TEXT/ASCII", "S_TEXT/ASS", "S_TEXT/SSA", "S_ASS", "S_SSA", "S_TEXT/WEBVTT"].contains(c) }
    static func pictureEntry(_ t: Track) -> (entry: [UInt8], codec: String)? {
        var s = t.setup
        guard t.width > 0, t.height > 0, t.width <= 16384, t.height <= 16384 else { return nil }
        let hex = { (v: UInt8) in String(format: "%02X", v) }
        var name: String, codec: String, config: String
        switch t.codec {
        case "V_MPEG4/ISO/AVC":
            guard s.count > 6, s[0] == 1, ![110, 122, 244].contains(s[1]) else { return nil }  // Apple’s chips do not play the 10-bit kinds
            (name, config, codec) = ("avc1", "avcC", "avc1." + hex(s[1]) + hex(s[2]) + hex(s[3]))
        case "V_MPEGH/ISO/HEVC":
            guard s.count > 22, s[0] == 1 else { return nil }
            let compat = s[2..<6].reduce(UInt32(0)) { $0 << 8 | UInt32($1) }
            var back: UInt32 = 0
            for i in 0..<32 where compat & (1 << UInt32(i)) != 0 { back |= 1 << UInt32(31 - i) }
            var limits = Array(s[6..<12]); while limits.last == 0 { limits.removeLast() }
            codec = "hvc1." + ["", "A", "B", "C"][Int(s[1] >> 6)] + "\(s[1] & 31).\(String(back, radix: 16, uppercase: true)).\(s[1] & 32 != 0 ? "H" : "L")\(s[12])" + limits.map { "." + String($0, radix: 16, uppercase: true) }.joined()
            var i = 23  // says that everything needed to decode it is here, which “hvc1” promises
            for _ in 0..<s[22] {
                guard i + 3 <= s.count else { return nil }
                s[i] |= 0x80
                let n = Int(s[i + 1]) << 8 | Int(s[i + 2]); i += 3
                for _ in 0..<n { guard i + 2 <= s.count else { return nil }; i += 2 + (Int(s[i]) << 8 | Int(s[i + 1])) }
                guard i <= s.count else { return nil }
            }
            (name, config) = ("hvc1", "hvcC")
        default: return nil
        }
        var more = MP4.box(config, s)
        if t.showUnit == 0 || t.showUnit == 3, t.showWidth > 0, t.showHeight > 0, t.showWidth <= 1 << 20, t.showHeight <= 1 << 20 {
            var a = t.showWidth * t.height, b = t.showHeight * t.width
            var x = a, y = b; while y != 0 { (x, y) = (y, x % y) }
            a /= x; b /= x
            while a > Int(UInt32.max) || b > Int(UInt32.max) { a /= 2; b /= 2 }
            if a != b, a > 0, b > 0 { more += MP4.box("pasp", MP4.four(a), MP4.four(b)) }
        }
        if t.primaries != 2 || t.transfer != 2 || t.matrix != 2 { more += MP4.box("colr", Array("nclx".utf8), MP4.two(t.primaries), MP4.two(t.transfer), MP4.two(t.matrix), [t.full ? 0x80 : 0]) }
        return (MP4.box(name, [0, 0, 0, 0, 0, 0, 0, 1] + [UInt8](repeating: 0, count: 16), MP4.two(t.width), MP4.two(t.height), [0, 0x48, 0, 0, 0, 0x48, 0, 0, 0, 0, 0, 0, 0, 1] + [UInt8](repeating: 0, count: 32) + [0, 24, 0xff, 0xff], more), codec)
    }
    private func sound(_ t: Track, _ p: Piece) -> Sound? {
        guard let f = p.frames[t.number]?.first(where: { $0.time != .min }) else { return nil }
        let frame = t.prefix + p.bytes[f.data]
        guard let s = Self.soundEntry(t, frame) else { return nil }
        return Sound(entry: s.entry, codec: s.codec, rate: s.rate, samples: s.samples, first: Int64(((seconds(f.time) - t.delay) * Double(s.rate)).rounded()))
    }
    private struct Bits {
        let b: [UInt8]; var i = 0
        mutating func take(_ n: Int) -> Int { var v = 0; for _ in 0..<n { v = v << 1 | (i / 8 < b.count ? Int(b[i / 8] >> UInt8(7 - i % 8)) & 1 : 0); i += 1 }; return v }
    }
    static func soundEntry(_ t: Track, _ frame: [UInt8]) -> (entry: [UInt8], codec: String, rate: Int, samples: Int)? {
        let rates = [96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050, 16000, 12000, 11025, 8000, 7350]
        func entry(_ name: String, _ rate: Int, _ more: [UInt8], bits: Int = 16) -> [UInt8] {
            MP4.box(name, [0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0], MP4.two(max(1, t.channels)), MP4.two(bits), [0, 0, 0, 0], MP4.four(rate < 65536 ? rate << 16 : 0), more)
        }
        func esds(_ type: UInt8, _ setup: [UInt8]) -> [UInt8] {
            func part(_ tag: UInt8, _ d: [UInt8]) -> [UInt8] { [tag, 0x80, 0x80, 0x80 | UInt8(d.count >> 7 & 127), UInt8(d.count & 127)] + d }
            return MP4.box("esds", [0, 0, 0, 0], part(3, [0, 0, 0] + part(4, [type, 0x15, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0] + (setup.isEmpty ? [] : part(5, setup))) + part(6, [2])))
        }
        switch t.codec {
        case let c where c.hasPrefix("A_AAC"):
            var setup = t.setup
            if setup.count < 2 {
                guard let i = rates.firstIndex(of: Int(t.rate)), t.channels < 8 else { return nil }
                setup = [UInt8(2 << 3 | i >> 1), UInt8((i & 1) << 7 | t.channels << 3)]
            }
            guard setup.count <= 64 else { return nil }
            var b = Bits(b: setup), kind = b.take(5)
            if kind == 31 { kind = 32 + b.take(6) }
            let i = b.take(4), rate = i == 15 ? b.take(24) : i < rates.count ? rates[i] : 0
            guard [2, 5, 29].contains(kind), rate >= 7350, rate <= 96000 else { return nil }
            return (entry("mp4a", rate, esds(0x40, setup)), "mp4a.40.\(kind)", rate, 1024)
        case "A_AC3", "A_AC3/BSID9", "A_AC3/BSID10":
            var b = Bits(b: frame)
            guard b.take(16) == 0x0b77 else { return nil }
            _ = b.take(16)
            let speed = b.take(2), size = b.take(6), id = b.take(5), mode = b.take(3), ways = b.take(3)
            guard speed < 3, id <= 8 else { return nil }
            if ways & 1 != 0, ways != 1 { _ = b.take(2) }; if ways & 4 != 0 { _ = b.take(2) }; if ways == 2 { _ = b.take(2) }
            let v = speed << 22 | id << 17 | mode << 14 | ways << 11 | b.take(1) << 10 | (size >> 1) << 5, rate = [48000, 44100, 32000][speed]
            return (entry("ac-3", rate, MP4.box("dac3", [UInt8(v >> 16 & 255), UInt8(v >> 8 & 255), UInt8(v & 255)])), "ac-3", rate, 1536)
        case "A_EAC3":
            var i = 0, samples = 0, rate = 0, head = (speed: 0, id: 0, ways: 0, low: 0), more = 0, places = 0, total = 0
            while i + 6 <= frame.count {
                var b = Bits(b: Array(frame[i..<min(frame.count, i + 64)]))
                guard b.take(16) == 0x0b77 else { break }
                let kind = b.take(2), which = b.take(3), size = (b.take(11) + 1) * 2, speed = b.take(2), blocks = speed == 3 ? 6 : [1, 2, 3, 6][b.take(2)]
                if speed == 3 { return nil }
                let ways = b.take(3), low = b.take(1), id = b.take(5)
                if kind == 0, which == 0 { if samples == 0 { head = (speed, id, ways, low); rate = [48000, 44100, 32000][speed] }; samples += blocks * 256; total += size } else if kind == 1 {
                    more += 1; total += size
                    _ = b.take(5); if b.take(1) == 1 { _ = b.take(8) }
                    if ways == 0 { _ = b.take(5); if b.take(1) == 1 { _ = b.take(8) } }
                    if b.take(1) == 1 { places |= b.take(16) >> 5 & 0x1f }
                }
                i += size
            }
            guard samples > 0, head.id > 10, head.id <= 16 else { return nil }
            var v: [Int] = [], bits = 0, n = 0
            func put(_ x: Int, _ w: Int) { for k in stride(from: w - 1, through: 0, by: -1) { n = n << 1 | (x >> k & 1); bits += 1; if bits == 8 { v.append(n); n = 0; bits = 0 } } }
            put(min(8191, total * 8 * rate / samples / 1000), 13); put(0, 3)
            put(head.speed, 2); put(head.id, 5); put(0, 2); put(0, 3); put(head.ways, 3); put(head.low, 1); put(0, 3); put(min(more, 15), 4)
            if more > 0 { put(places, 9) } else { put(0, 1) }
            if bits > 0 { put(0, 8 - bits) }
            return (entry("ec-3", rate, MP4.box("dec3", v.map { UInt8($0) })), "ec-3", rate, samples)
        case "A_FLAC":
            guard t.setup.count >= 42, t.setup.starts(with: Array("fLaC".utf8)), t.setup[4] & 127 == 0, t.setup[7] == 34 else { return nil }
            let about = Array(t.setup[8..<42]), block = Int(about[2]) << 8 | Int(about[3]), rate = Int(about[10]) << 12 | Int(about[11]) << 4 | Int(about[12] >> 4), bits = (Int(about[12] & 1) << 4 | Int(about[13] >> 4)) + 1
            guard block >= 16, about[0] == about[2], about[1] == about[3], rate > 0, rate <= 192000 else { return nil }
            return (entry("fLaC", rate, MP4.box("dfLa", [0, 0, 0, 0, 0x80, 0, 0, 34], about), bits: bits), "fLaC", rate, block)
        case "A_ALAC":
            guard t.setup.count == 24 else { return nil }
            let block = MP4.number(t.setup, 0), rate = MP4.number(t.setup, 20)
            guard block > 0, block <= 65536, rate > 0, rate <= 192000 else { return nil }
            return (entry("alac", rate, MP4.box("alac", [0, 0, 0, 0], t.setup), bits: Int(t.setup[5])), "alac", rate, block)
        default: return nil
        }
    }
}

/// Writes the few parts of MP4 that a stream needs.
enum MP4 {
    struct Sample { let data: Range<Int>; var duration: UInt32; let key: Bool, shift: Int32 }
    static func two(_ v: Int) -> [UInt8] { [UInt8(v >> 8 & 255), UInt8(v & 255)] }
    static func four(_ v: Int) -> [UInt8] { two(v >> 16) + two(v) }
    static func number(_ b: [UInt8], _ i: Int) -> Int { b[i..<i + 4].reduce(0) { $0 << 8 | Int($1) } }
    static func box(_ name: String, _ parts: [UInt8]...) -> [UInt8] { four(8 + parts.reduce(0) { $0 + $1.count }) + Array(name.utf8) + parts.joined() }
    static func start(picture: [UInt8], width: Int, height: Int) -> [UInt8] { start(picture, "vide", 90000, box("vmhd", [0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0]), width, height) }
    static func start(sound: [UInt8], rate: Int) -> [UInt8] { start(sound, "soun", rate, box("smhd", [0, 0, 0, 0, 0, 0, 0, 0]), 0, 0) }
    private static func start(_ entry: [UInt8], _ kind: String, _ clock: Int, _ about: [UInt8], _ width: Int, _ height: Int) -> [UInt8] {
        let plain: [UInt8] = four(0x10000) + [UInt8](repeating: 0, count: 12) + four(0x10000) + [UInt8](repeating: 0, count: 12) + four(0x40000000), none: [UInt8] = [0, 0, 0, 0]
        let table = box("stbl", box("stsd", none, four(1), entry), box("stts", none, none), box("stsc", none, none), box("stsz", none, none, none), box("stco", none, none))
        let media = box("mdia", box("mdhd", none, none, none, four(clock), none, [0x55, 0xc4, 0, 0]), box("hdlr", none, none, Array(kind.utf8), none, none, none, [0]),
                        box("minf", about, box("dinf", box("dref", none, four(1), box("url ", [0, 0, 0, 1]))), table))
        let track = box("trak", box("tkhd", [0, 0, 0, 7], none, none, four(1), none, none, none, none, none, kind == "soun" ? [1, 0, 0, 0] : none, plain, four(width << 16), four(height << 16)), media)
        return box("ftyp", Array("iso6".utf8), four(1), Array("iso6mp41dash".utf8)) +
            box("moov", box("mvhd", none, none, none, four(1000), none, four(0x10000), [1, 0], none, none, two(0), plain, [UInt8](repeating: 0, count: 24), four(2)), track, box("mvex", box("trex", none, four(1), four(1), none, none, none)))
    }
    static func piece(_ n: Int, at: Int64, _ samples: [Sample], _ bytes: [UInt8], prefix: [UInt8]) -> Data {
        let time = max(0, at)
        func wrap(_ offset: Int) -> [UInt8] {
            var run = [1, 0, 0x0f, 1] + four(samples.count) + four(offset)
            run.reserveCapacity(12 + samples.count * 16)
            for s in samples { run += four(Int(s.duration)); run += four(s.data.count + prefix.count); run += four(s.key ? 0x02000000 : 0x01010000); run += four(Int(UInt32(bitPattern: s.shift))) }
            return box("moof", box("mfhd", [0, 0, 0, 0], four(n + 1)), box("traf", box("tfhd", [0, 2, 0, 0], four(1)), box("tfdt", [1, 0, 0, 0], four(Int(time >> 32)), four(Int(time & 0xffffffff))), box("trun", run)))
        }
        let about = wrap(wrap(0).count + 8), total = samples.reduce(0) { $0 + $1.data.count + prefix.count }
        var out = Data(capacity: about.count + 8 + total)
        out.append(contentsOf: about); out.append(contentsOf: four(total + 8)); out.append(contentsOf: Array("mdat".utf8))
        bytes.withUnsafeBytes { b in for s in samples { if !prefix.isEmpty { out.append(contentsOf: prefix) }; out.append(contentsOf: b[s.data]) } }
        return out
    }
}
