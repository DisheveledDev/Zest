import Foundation
import Network

public struct MediaItem: Codable, Sendable, Identifiable, Hashable {
    public let id, title, show, folder, type: String
    public let library, year, season, episode: Int
    public let size: UInt64
    public let artwork: Bool
    /// What it is, which can differ from its library’s kind once someone has said so.
    public let kind: Library.Kind?
    /// The last episode, when one file holds several.
    public let last: Int?
    /// Where this profile stopped, in seconds. Missing if it hasn’t started.
    public let position, duration: Double?
    public let watched: Bool?
}
extension [MediaItem] {
    /// The episode after this one, into the next season if need be. Another copy of this one is passed over, and so are specials unless this is one.
    public func next(after i: MediaItem) -> MediaItem? {
        guard i.episode > 0 else { return nil }
        let end = (i.season, Swift.max(i.episode, i.last ?? 0))
        return filter { $0.episode > 0 && ($0.season, $0.episode) > end && ($0.season == i.season || i.season > 0) }.min { ($0.season, $0.episode) < ($1.season, $1.episode) }
    }
}
/// Someone in the household. Limits are set and enforced on the server.
public struct Profile: Codable, Sendable, Identifiable, Hashable {
    public let id: Int
    public let name: String
    /// A PIN is needed.
    public let pin: Bool
    /// The server keeps watched marks and resume points for this profile.
    public let history: Bool
    /// Has no age limit and sees every library, so it may change what videos are.
    public let unlimited: Bool
    /// When an episode ends, the next one may start by itself. Missing from servers up to 0.1.2.
    public let next_episode: Bool?
    /// What it starts with, wherever it is used: a language code, `off` for no subtitles, or empty if nobody has chosen. Missing from servers up to 0.1.2.
    public var audio: String?, subtitles: String?
    /// `library`, `categories`, or empty for the server’s own choice.
    public var layout: String?
}
public struct Profiles: Codable, Sendable {
    public let profiles: [Profile]
    /// For profiles that have not chosen. Missing from servers up to 0.1.2.
    public let layout: String?
}
/// The groups titles can be browsed by.
public struct Categories: Codable, Sendable {
    public enum Kind: String, Sendable { case genre, actor, age, best }
    /// `item` is one of its titles, for a picture.
    public struct Group: Codable, Sendable, Identifiable, Hashable { public let name: String; public let count: Int; public let item: String; public var id: String { name } }
    public let genre, actor, age: [Group]
    /// How many titles are among the highest rated.
    public let best: Int
    public func list(_ k: Kind) -> [Group] { switch k { case .genre: genre; case .actor: actor; case .age: age; case .best: [] } }
}
public struct Listing: Sendable {
    public let libraries: [Library], items: [MediaItem]
    /// Items to carry on with, latest first.
    public let `continue`: [String]
    /// How many videos need someone to say what they are. Zero for a profile with limits.
    public let unidentified: Int
}
/// A video Zest is unsure about.
public struct Unidentified: Codable, Sendable, Identifiable, Hashable {
    public let item, file, folder, title, show: String
    public let library, year, season, episode: Int
    public let kind: Library.Kind
    /// `no_match`, `no_year`, `no_series`, `no_episode` or `wrong_kind`
    public let reason: String
    /// Episodes of the series this question is about, and unsure videos in the same folder.
    public let together, nearby: Int
    public var id: String { item }
    public init(_ i: MediaItem, file: String = "") {
        item = i.id; self.file = file; folder = i.folder; title = i.title; show = i.show; library = i.library; year = i.year; season = i.season; episode = i.episode
        kind = i.kind ?? .films; reason = ""; together = 1; nearby = 1
    }
}
public struct Suggestions: Codable, Sendable {
    public struct Guess: Codable, Sendable { public let kind: Library.Kind; public let title: String; public let year, season, episode, last: Int }
    /// `source` is `library`, `omdb` for anything found online, `ai` for a title worked out from the name and confirmed online, or `shared` for what `servers` other people said.
    public struct Choice: Codable, Sendable, Hashable {
        public let title: String
        public let year: Int
        public let imdb, source: String
        public var season: Int?, episode: Int?, last: Int?, servers: Int?
        public var certificate: String?, genres: [String]?, image: String?
        public init(title: String, year: Int, imdb: String, source: String) { self.title = title; self.year = year; self.imdb = imdb; self.source = source }
    }
    public let guess: Guess
    /// The search as it was understood, such as “Heat” and 1995.
    public let title: String
    public let year: Int
    public let file: String
    public let online: Bool
    /// The library shares corrections.
    public let sharing: Bool?
    public let trouble: Bool?
    /// The server takes the person’s own posters. Missing from older ones.
    public let upload: Bool?
    public let suggestions: [Choice]
}
/// What someone said a video is. A nil kind keeps the name as it is.
public struct Identification: Sendable {
    public var kind: Library.Kind?, title = "", year = 0, imdb = "", season = 0, episode = 0, last = 0
    /// Every episode of the series, or every unsure video in the folder.
    public var whole = false, folder = false
    /// A poster from `ZestClient.pictures`. Empty leaves it as it is.
    public var image = ""
    /// The person’s own poster, as a JPEG or PNG of up to 700 KiB. It stays on their server.
    public var picture: Data?
    /// Details that win over everything else. Blank ones go back to what Zest finds.
    public struct Edits: Encodable, Sendable {
        public var name = "", certificate = "", genres: [String] = []
        private let rating = 0  // servers up to 0.1.1 refuse edits without one
        /// Keeps this correction on the server, even if its library shares them.
        public var `private` = false
        public init() {}
    }
    public var edits: Edits?
    public init(kind: Library.Kind?) { self.kind = kind }
}
/// What is known online about a title, and the values to choose from.
public struct TitleLookup: Codable, Sendable {
    public struct Details: Codable, Sendable { public let title, imdb, certificate: String; public let year: Int; public let rating: Double; public let genres: [String] }
    public struct Episode: Codable, Sendable, Hashable { public let season, episode: Int; public let title: String; public let rating: Double }
    public let details: Details?
    public let episodes: [Episode]
    public let certificates, genres: [String]
    public let trouble: Bool
}
/// Posters found online for a title.
public struct Pictures: Codable, Sendable {
    public struct Picture: Codable, Sendable, Hashable, Identifiable { public let image, from: String; public var id: String { image } }
    public let pictures: [Picture]
    /// The search could not be done just now.
    public let trouble: Bool
    /// What to show when even the server could not be asked.
    public static let unreachable = Pictures(pictures: [], trouble: true)
}
public struct Library: Codable, Sendable, Identifiable, Hashable {
    public enum Kind: String, Codable, Sendable { case films, tv, home }
    public let id: Int
    public let name: String
    public let type: Kind
}
/// What the list of a season shows about an episode.
public struct EpisodeFacts: Codable, Sendable, Identifiable, Hashable {
    public let id, summary: String
    /// How long it is, or 0 if that isn’t known yet.
    public let seconds: Double
    /// Empty without a picture. It changes when the picture does.
    public let picture: String
}
public struct MediaDetails: Codable, Sendable, Hashable {
    public struct Subtitle: Codable, Sendable, Hashable { public let language, format: String
        /// “forced” for foreign dialogue only, “sdh” with sounds described, or empty.
        public let kind: String? }
    public let summary, show_summary, certificate: String
    public let rating: Double
    public let genres, cast: [String]
    public let subtitles: [Subtitle]
    /// Online details are included, and `sources` must be credited.
    public let credit: Bool
    public let sources: [String]?
    /// How far each source has got: “added”, “none” for nothing found, or “waiting”.
    public let steps: [String: String]?
    public let imdb: String?
    /// Minutes, or 0.
    public let runtime: Int?
    public let director: String?
    /// Someone has changed these by hand.
    public let edited: Bool?
    /// They asked for it not to be shared.
    public let `private`: Bool?
}

/// One encrypted connection to a server.
actor Connection {
    enum Status: Equatable { case pending, approved(Approval), denied }
    /// `places` are where the server can be found later. `lookup` and `record` find it if those change, and are new if its private code is.
    /// `alone`: the server let this device in by itself, without asking anyone.
    struct Approval: Equatable { let accessKey: Data?, lookup: Data?, record: Data?, places: [Place]?, alone: Bool }
    private enum Reply: Sendable { case api(Data), media(Data) }
    nonisolated let number: String
    nonisolated let serverFp: Data
    private nonisolated let nw: NWConnection
    private var channel: Channel
    private var nextID: UInt32 = 0
    private var waiting: [UInt32: CheckedContinuation<Reply, Error>] = [:]
    private(set) var failed = false

    private init(nw: NWConnection, channel: Channel, number: String, serverFp: Data) {
        self.nw = nw; self.channel = channel; self.number = number; self.serverFp = serverFp
    }
    deinit { nw.cancel() }
    nonisolated func close() { nw.cancel() }

    static func open(_ endpoint: NWEndpoint, handshake: ClientHandshake, expecting fp: Data?, mobile: Bool = true) async throws -> Connection {
        let tcp = NWProtocolTCP.Options()
        tcp.noDelay = true; tcp.connectionTimeout = 5
        tcp.enableKeepalive = true; tcp.keepaliveIdle = 20; tcp.keepaliveInterval = 5; tcp.keepaliveCount = 3  // notices a connection that has quietly gone
        let how = NWParameters(tls: nil, tcp: tcp)
        if !mobile { how.prohibitedInterfaceTypes = [.cellular]; how.prohibitExpensivePaths = true }  // the second covers hotspots, and VPNs over mobile data
        let nw = NWConnection(to: endpoint, using: how)
        // The system would go on waiting for an address that refuses or never answers. Other reasons are left alone: someone may
        // just be answering the question about the local network.
        nw.stateUpdateHandler = { [weak nw] in if case .waiting(.posix(let e)) = $0, e == .ECONNREFUSED || e == .ETIMEDOUT { nw?.cancel() } }
        let timer = Task { try await Task.sleep(for: .seconds(10)); nw.cancel() }
        defer { timer.cancel(); nw.stateUpdateHandler = nil }
        do {
            return try await withTaskCancellationHandler {
                nw.start(queue: .global(qos: .userInitiated))
                try await send(nw, 1, handshake.hello())
                let (t, reply) = try await receive(nw, limit: 64 << 10)
                guard t == 1 else { throw ZestError.badMessage }
                let r = try handshake.finish(reply)
                guard fp == nil || fp == r.serverFp else { throw ZestError.wrongServer }
                try await send(nw, 1, r.message)
                return Connection(nw: nw, channel: r.channel, number: r.number, serverFp: r.serverFp)
            } onCancel: { nw.cancel() }
        } catch { nw.cancel(); throw error }
    }

    /// Next session status. Only valid before `start()`.
    func status() async throws -> Status {
        let nw = self.nw
        let (t, body) = try await withTaskCancellationHandler { try await Self.receive(nw) } onCancel: { nw.cancel() }
        guard t == 2 else { throw ZestError.badMessage }
        struct S: Decodable { let event, status: String; let access_key, lookup, record: Data?; let places: [Place]?; let alone: Bool? }
        let s = try JSONDecoder().decode(S.self, from: channel.openApi(body))
        switch s.status {
        case "pending": return .pending
        case "approved": return .approved(.init(accessKey: s.access_key, lookup: s.lookup, record: s.record, places: s.places, alone: s.alone ?? false))
        default: return .denied
        }
    }

    func start() {
        let nw = self.nw
        // Leaving the house, or coming home, takes this connection's network away. Better to give up soon and connect again than to wait.
        nw.viabilityUpdateHandler = { [weak self] good in Task { await self?.viable(good) } }
        Task { [weak self] in
            do {
                while true {
                    let (t, body) = try await Self.receive(nw)
                    guard let self else { return }
                    try await self.handle(t, body)
                }
            } catch { await self?.fail(error) }
        }
    }
    private var lost: Task<Void, Error>?
    private func viable(_ good: Bool) {
        lost?.cancel()
        lost = good ? nil : Task { [weak self] in try await Task.sleep(for: .seconds(3)); await self?.fail(ZestError.closed) }
    }
    private func handle(_ type: UInt8, _ body: Data) throws {
        if type == 3 {
            let m = try channel.openMedia(body)
            waiting.removeValue(forKey: m.id)?.resume(returning: .media(m.data))
        } else if type == 2 {
            let d = try channel.openApi(body)
            struct Head: Decodable { let id: UInt32?; let event: String?; let status: String? }
            let h = try JSONDecoder().decode(Head.self, from: d)
            if h.event == "session", h.status == "denied" { throw ZestError.denied }
            if let id = h.id { waiting.removeValue(forKey: id)?.resume(returning: .api(d)) }
        } else { throw ZestError.badMessage }
    }
    private func fail(_ e: Error) {
        failed = true
        nw.cancel()
        waiting.values.forEach { $0.resume(throwing: e) }
        waiting = [:]
    }

    private struct Request<P: Encodable>: Encodable { let id: UInt32; let method: String; let params: P }
    private func call<P: Encodable>(_ method: String, _ params: P) async throws -> Reply {
        guard !failed else { throw ZestError.closed }
        nextID += 1
        let id = nextID
        let frame = try channel.sealApi(Request(id: id, method: method, params: params))
        let timer = Task { try await Task.sleep(for: .seconds(60)); self.fail(ZestError.timedOut) }
        defer { timer.cancel() }
        return try await withCheckedThrowingContinuation { c in
            waiting[id] = c
            // Queued here, before any other call can seal, so frames leave in sequence.
            Self.enqueue(nw, 2, frame) { e in if let e { Task { await self.fail(e) } } }
        }
    }
    private struct Answer<R: Decodable>: Decodable { struct E: Decodable { let code, message: String }; let result: R?; let error: E? }
    private struct None: Codable {}
    private func check<R: Decodable>(_ d: Data, _: R.Type) throws -> R {
        let a = try JSONDecoder().decode(Answer<R>.self, from: d)
        if let e = a.error { throw ["not_found": .missing, "choose_profile": .chooseProfile, "wrong_pin": .wrongPin, "too_many": .tooManyPins, "not_allowed": .notAllowed][e.code] ?? ZestError.remote(e.message) }
        guard let r = a.result else { throw ZestError.badMessage }
        return r
    }
    func list() async throws -> Listing {
        struct P: Encodable { let offset: Int }
        struct R: Decodable { let libraries: [Library]; let items: [MediaItem]; let next: Int?; let `continue`: [String]?; let unidentified: Int? }
        var items: [MediaItem] = [], going: [String] = [], unsure = 0, seen = Set<String>(), offset = 0, pages = 0
        while true {
            guard case .api(let d) = try await call("library.list", P(offset: offset)) else { throw ZestError.badMessage }
            let r = try check(d, R.self)
            going += r.continue ?? []
            unsure += r.unidentified ?? 0
            items += r.items.filter { seen.insert($0.id).inserted }  // a scan between pages can move things along
            guard let next = r.next else { return Listing(libraries: r.libraries, items: items, continue: going, unidentified: unsure) }
            pages += 1
            guard next > offset, pages < 2000 else { throw ZestError.badMessage }
            offset = next
        }
    }
    private func ask<P: Encodable, R: Decodable>(_ method: String, _ params: P, _: R.Type) async throws -> R {
        guard case .api(let d) = try await call(method, params) else { throw ZestError.badMessage }
        return try check(d, R.self)
    }
    func profiles() async throws -> Profiles { try await ask("profile.list", None(), Profiles.self) }
    func choose(audio: String?, subtitles: String?, layout: String?) async throws {
        struct P: Encodable { let audio, subtitles, layout: String? }
        _ = try await ask("profile.set", P(audio: audio, subtitles: subtitles, layout: layout), None.self)
    }
    func categories() async throws -> Categories { try await ask("category.list", None(), Categories.self) }
    func category(_ kind: Categories.Kind, _ name: String) async throws -> [String] {
        struct P: Encodable { let kind, name: String }
        struct R: Decodable { let items: [String] }
        return try await ask("category.get", P(kind: kind.rawValue, name: name), R.self).items
    }
    func use(_ profile: Int, pin: String) async throws {
        struct P: Encodable { let profile: Int; let pin: String }
        _ = try await ask("profile.use", P(profile: profile, pin: pin), None.self)
    }
    func progress(_ item: String, position: Double, duration: Double) async throws {
        struct P: Encodable { let item: String; let position, duration: Double }
        _ = try await ask("progress.set", P(item: item, position: position, duration: duration), None.self)
    }
    func watched(_ item: String, _ watched: Bool) async throws {
        struct P: Encodable { let item: String; let watched: Bool }
        _ = try await ask("progress.set", P(item: item, watched: watched), None.self)
    }
    func unidentified() async throws -> [Unidentified] {
        struct R: Decodable { let videos: [Unidentified] }
        return try await ask("identify.list", None(), R.self).videos
    }
    func suggestions(_ item: String, kind: Library.Kind?, query: String) async throws -> Suggestions {
        struct P: Encodable { let item, kind, query: String }
        return try await ask("identify.suggest", P(item: item, kind: kind?.rawValue ?? "", query: query), Suggestions.self)
    }
    func identify(_ item: String, _ d: Identification) async throws {
        struct P: Encodable { let item, kind, title, imdb, image: String; let picture: Data?; let year, season, episode, last: Int; let whole, folder: Bool; let edits: Identification.Edits? }
        _ = try await ask("identify.set", P(item: item, kind: d.kind?.rawValue ?? "", title: d.title, imdb: d.imdb, image: d.image, picture: d.picture, year: d.year, season: d.season, episode: d.episode, last: d.last, whole: d.whole, folder: d.folder, edits: d.edits), None.self)
    }
    func pictures(_ item: String, kind: Library.Kind, title: String, year: Int, imdb: String) async throws -> Pictures {
        struct P: Encodable { let item, kind, title, imdb: String; let year: Int }
        return try await ask("identify.pictures", P(item: item, kind: kind.rawValue, title: title, imdb: imdb, year: year), Pictures.self)
    }
    func lookup(_ item: String, kind: Library.Kind, title: String, year: Int, imdb: String) async throws -> TitleLookup {
        struct P: Encodable { let item, kind, title, imdb: String; let year: Int }
        return try await ask("identify.lookup", P(item: item, kind: kind.rawValue, title: title, imdb: imdb, year: year), TitleLookup.self)
    }
    func picture(_ image: String) async throws -> Data {
        struct P: Encodable { let image: String; let offset: Int }
        return try await whole("picture.read", limit: 4 << 20) { P(image: image, offset: $0) }
    }
    func keepNames() async throws { _ = try await ask("identify.keep_all", None(), None.self) }
    func forgetIdentity(_ item: String) async throws {
        struct P: Encodable { let item: String }
        _ = try await ask("identify.forget", P(item: item), None.self)
    }
    func details(_ item: String) async throws -> MediaDetails {
        struct P: Encodable { let item: String }
        guard case .api(let d) = try await call("item.get", P(item: item)) else { throw ZestError.badMessage }
        return try check(d, MediaDetails.self)
    }
    func season(_ item: String) async throws -> [EpisodeFacts] {
        struct P: Encodable { let item: String }
        struct R: Decodable { let episodes: [EpisodeFacts] }
        return try await ask("season.get", P(item: item), R.self).episodes
    }
    func artwork(_ item: String, show: Bool) async throws -> Data {
        struct P: Encodable { let item: String; let show: Bool; let offset: Int }
        return try await whole("artwork.read", limit: 10 << 20) { P(item: item, show: show, offset: $0) }
    }
    func subtitle(_ item: String, index: Int) async throws -> Data {
        struct P: Encodable { let item: String; let index, offset: Int }
        return try await whole("subtitle.read", limit: 4 << 20) { P(item: item, index: index, offset: $0) }
    }
    private func whole<P: Encodable>(_ method: String, limit: Int, _ params: (Int) -> P) async throws -> Data {
        var out = Data()
        while true {
            switch try await call(method, params(out.count)) {
            case .api(let d): _ = try check(d, None.self); throw ZestError.badMessage
            case .media(let d):
                out += d
                guard out.count <= limit else { throw ZestError.badMessage }
                if d.count < 1 << 20 { return out }
            }
        }
    }
    func read(_ item: String, offset: UInt64, length: Int) async throws -> Data {
        struct P: Encodable { let item: String; let offset: UInt64; let length: Int }
        switch try await call("media.read", P(item: item, offset: offset, length: length)) {
        case .media(let d): return d
        case .api(let d): _ = try check(d, None.self); throw ZestError.badMessage
        }
    }

    // MARK: Frames
    private static func enqueue(_ nw: NWConnection, _ type: UInt8, _ body: Data, _ done: @escaping @Sendable (Error?) -> Void) {
        nw.send(content: Data(be32: UInt32(body.count + 1)) + [type] + body, completion: .contentProcessed { done($0) })
    }
    private static func send(_ nw: NWConnection, _ type: UInt8, _ body: Data) async throws {
        try await withCheckedThrowingContinuation { (c: CheckedContinuation<Void, Error>) in
            enqueue(nw, type, body) { e in if let e { c.resume(throwing: e) } else { c.resume() } }
        }
    }
    private static func receive(_ nw: NWConnection, limit: Int = 2 << 20) async throws -> (UInt8, Data) {
        let n = Int(try await exactly(nw, 4).beValue)
        guard n >= 1, n <= limit else { throw ZestError.badMessage }
        let b = try await exactly(nw, n)
        return (b[b.startIndex], Data(b.dropFirst()))
    }
    private static func exactly(_ nw: NWConnection, _ n: Int) async throws -> Data {
        try await withCheckedThrowingContinuation { c in
            nw.receive(minimumIncompleteLength: n, maximumLength: n) { d, _, _, e in
                if let d, d.count == n { c.resume(returning: d) } else { c.resume(throwing: e ?? ZestError.closed) }
            }
        }
    }
}
