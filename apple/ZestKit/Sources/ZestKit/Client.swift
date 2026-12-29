import Foundation
import Network
import Security

/// What a paired device keeps. Stored only in this device's Keychain.
public struct PairedServer: Codable, Sendable, Equatable, Identifiable {
    public var id: Data { serverFingerprint }
    public let serverFingerprint: Data
    var keys: AccountKeys
    let accessKey, edSeed, mldsaSeed: Data
    var address: String?
    /// Where it said it could be found, the last time it was reached. Optional, as older pairings have none.
    var places: [Place]?
    /// What the person calls it. The server is never told.
    public var name: String?
    /// When it was last chosen on this device.
    var used: Date?
}

/// Every server this device is paired with, one Keychain entry for each.
public enum SecretStore {
    private static var base: [CFString: Any] { [kSecClass: kSecClassGenericPassword, kSecAttrService: "zest.server", kSecUseDataProtectionKeychain: true] }
    private static func one(_ id: Data) -> [CFString: Any] { base.merging([kSecAttrAccount: id.base64EncodedString()]) { $1 } }
    /// The one used last comes first.
    public static func all() -> [PairedServer] {
        var out: CFTypeRef?
        guard SecItemCopyMatching(base.merging([kSecReturnData: true, kSecMatchLimit: kSecMatchLimitAll]) { $1 } as CFDictionary, &out) == errSecSuccess, let found = out as? [Data] else { return [] }
        return newestFirst(found.compactMap { try? JSONDecoder().decode(PairedServer.self, from: $0) })
    }
    static func newestFirst(_ s: [PairedServer]) -> [PairedServer] { s.sorted { ($0.used ?? .distantPast, $0.id.base64EncodedString()) > ($1.used ?? .distantPast, $1.id.base64EncodedString()) } }
    private static func load(_ id: Data) -> PairedServer? {
        var out: CFTypeRef?
        guard SecItemCopyMatching(one(id).merging([kSecReturnData: true]) { $1 } as CFDictionary, &out) == errSecSuccess, let d = out as? Data else { return nil }
        return try? JSONDecoder().decode(PairedServer.self, from: d)
    }
    /// Adds it, or replaces an earlier pairing with the same server.
    public static func save(_ s: PairedServer) throws {
        remove(s.id)
        let add: [CFString: Any] = [kSecAttrAccount: s.serverFingerprint.base64EncodedString(), kSecValueData: try JSONEncoder().encode(s),
                                    kSecAttrAccessible: kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly, kSecAttrSynchronizable: false]
        let r = SecItemAdd(base.merging(add) { $1 } as CFDictionary, nil)
        guard r == errSecSuccess else { throw ZestError.remote("Keychain error \(r)") }
    }
    /// Updates how this server can be found. Does nothing if it has been forgotten or paired again meanwhile.
    public static func update(_ s: PairedServer) {
        guard let now = load(s.id), now.edSeed == s.edSeed else { return }
        write(s.keeping(now), over: now)
    }
    public static func rename(_ id: Data, _ name: String) { if let now = load(id) { var s = now; s.name = name; write(s, over: now) } }
    public static func use(_ id: Data) { if let now = load(id) { var s = now; s.used = .now; write(s, over: now) } }
    private static func write(_ s: PairedServer, over now: PairedServer) {
        guard s != now, let d = try? JSONEncoder().encode(s) else { return }
        SecItemUpdate(one(s.id) as CFDictionary, [kSecValueData: d] as CFDictionary)
    }
    public static func remove(_ id: Data) { SecItemDelete(one(id) as CFDictionary) }
    static func clear() { SecItemDelete(base as CFDictionary) }
    /// Deleting an app leaves its Keychain behind. A pairing older than the app's own folder is from before it was installed again.
    public static func clearIfReinstalled() {
        guard !UserDefaults.standard.bool(forKey: "installed") else { return }
        UserDefaults.standard.set(true, forKey: "installed")
        var out: CFTypeRef?
        guard SecItemCopyMatching(base.merging([kSecReturnAttributes: true]) { $1 } as CFDictionary, &out) == errSecSuccess, let saved = (out as? [CFString: Any])?[kSecAttrCreationDate] as? Date,
              let library = FileManager.default.urls(for: .libraryDirectory, in: .userDomainMask).first, let made = try? library.resourceValues(forKeys: [.creationDateKey]).creationDate, saved < made else { return }
        clear()
    }
}

extension PairedServer {
    /// A connection knows nothing of what was changed on this device since it opened.
    func keeping(_ now: PairedServer) -> PairedServer { var s = self; s.name = now.name; s.used = now.used; return s }
}

public enum Discovery {
    /// Zest servers seen on this network within `seconds`.
    static func find(seconds: Double = 4) async -> [NWEndpoint] {
        let b = NWBrowser(for: .bonjour(type: "_zest._tcp", domain: nil), using: .tcp)
        b.start(queue: .global())
        defer { b.cancel() }
        let end = ContinuousClock.now + .seconds(seconds)
        var settled = false
        while ContinuousClock.now < end, !Task.isCancelled {
            try? await Task.sleep(for: .milliseconds(300))
            if !b.browseResults.isEmpty { if settled { break }; settled = true }  // allow one more round for others
        }
        return b.browseResults.map(\.endpoint)
    }
    static func typed(_ address: String?) -> [NWEndpoint] {
        guard let a = address?.trimmingCharacters(in: .whitespaces), !a.isEmpty else { return [] }
        let (host, port) = split(a)
        return endpoints([Place(host: host, port: port)])
    }
    static func endpoints(_ places: [Place]) -> [NWEndpoint] { places.map { .hostPort(host: .init($0.host), port: .init(rawValue: $0.port) ?? 42420) } }
    /// “192.168.1.20”, “nas.local:42420”, “fd00::5” or “[fd00::5]:42420”
    static func split(_ a: String) -> (host: String, port: UInt16) {
        if a.hasPrefix("["), let end = a.firstIndex(of: "]") {
            let rest = a[a.index(after: end)...]
            return (String(a[a.index(after: a.startIndex)..<end]), rest.hasPrefix(":") ? UInt16(rest.dropFirst()) ?? 42420 : 42420)
        }
        let p = a.split(separator: ":", omittingEmptySubsequences: false)
        if p.count == 2, let port = UInt16(p[1]) { return (String(p[0]), port) }
        return (a, 42420)
    }
}

/// A paired server. Reconnects when needed.
public actor ZestClient {
    private var server: PairedServer
    private let directory: Directory?
    private let remember: @Sendable (PairedServer) -> Void
    private let mobile: @Sendable () -> Bool
    private var connection: Connection?
    private var connecting: Task<(Connection, Connection.Approval), Error>?
    private var profile: (id: Int, pin: String)?  // in memory only, for when the connection drops
    /// `remember` is given what to keep when the server can be found in a new way.
    /// `mobile` says whether mobile data and personal hotspots may be used, and is asked before each connection.
    public init(_ server: PairedServer, directory: Directory? = .standard, remember: @escaping @Sendable (PairedServer) -> Void = { _ in }, mobile: @escaping @Sendable () -> Bool = { true }) {
        self.server = server; self.directory = directory; self.mobile = mobile; self.remember = remember
    }

    /// Pairs with a server. `onNumber` gives the number to compare. Once the server has approved the device, `confirm` asks whether
    /// it showed the same number: someone who knows the code could otherwise answer in the server's place.
    /// If the server approves devices by itself, `alone` is true, and the question is whether that was expected.
    public static func pair(email: String, code: String, address: String?, deviceName: String, directory: Directory? = .standard, mobile: Bool = true,
                            onNumber: @escaping @Sendable (String) -> Void, confirm: @escaping @Sendable (_ number: String, _ alone: Bool) async -> Bool) async throws -> PairedServer {
        let keys = try await Task.detached { try AccountKeys(email: email, code: code) }.value
        let id = try Identity()
        var last: Error = ZestError.notFound
        // One at a time, as each asks the server for approval. Without an address: this network, then where the server registered itself,
        // then this network again, for long enough to answer the question about the local network.
        let typed = Discovery.typed(address)
        let sources: [@Sendable () async -> [NWEndpoint]] = !typed.isEmpty ? [{ typed }] : [
            { await Discovery.find(seconds: 3) },
            { Discovery.endpoints((try? await directory?.places(keys, mobile: mobile)) ?? []) },
            { await Discovery.find(seconds: 15) },
        ]
        for places in sources {
            for e in await places() {
                let c: Connection
                do { c = try await Connection.open(e, handshake: .init(identity: id, mode: .pair, psk: keys.pairing, name: deviceName), expecting: nil, mobile: mobile) }
                catch { try Task.checkCancellation(); last = error; continue }  // perhaps someone else's server
                defer { c.close() }
                var shown = false
                while true {
                    switch try await c.status() {
                    case .pending: shown = true; onNumber(c.number)
                    case .denied: throw ZestError.denied
                    case .approved(let a):
                        // Every pairing uses a new identity, so no real server can know it already.
                        guard let access = a.accessKey, shown else { throw ZestError.badMessage }
                        guard await confirm(c.number, a.alone) else { throw ZestError.notConfirmed }
                        try Task.checkCancellation()
                        return PairedServer(serverFingerprint: c.serverFp, keys: keys, accessKey: access, edSeed: id.ed.rawRepresentation, mldsaSeed: id.mldsa.seedRepresentation, address: address, places: a.places)
                    }
                }
            }
            try Task.checkCancellation()
        }
        throw last
    }

    private func connect() async throws -> Connection {
        if let c = connection, await !c.failed { return c }
        if let t = connecting { return try await t.value.0 }
        let s = server, who = profile, directory = directory, mobile = mobile()
        let t = Task { () -> (Connection, Connection.Approval) in
            let id = try Identity(edSeed: s.edSeed, mldsaSeed: s.mldsaSeed)
            let found = try await Self.first([
                { Discovery.typed(s.address) + Discovery.endpoints(s.places ?? []) },  // where it was last time
                { await Discovery.find() },                                            // this network
                {  // where it is registered, if neither of those works soon
                    try? await Task.sleep(for: .seconds(1.5))
                    guard !Task.isCancelled, let directory, let places = try? await directory.places(s.keys, mobile: mobile) else { return [] }
                    return Discovery.endpoints(places)
                },
            ], s, id, mobile)
            await found.0.start()
            // If the PIN has changed since, the next request says to choose a profile again.
            if let who { do { try await found.0.use(who.id, pin: who.pin) } catch ZestError.wrongPin {} catch ZestError.tooManyPins {} catch ZestError.missing {} }
            return found
        }
        connecting = t
        defer { connecting = nil }
        let (c, now) = try await t.value
        connection = c
        // The server may have moved, or have a new private code. This way it can still be found the next time.
        var kept = server
        if let places = now.places, !places.isEmpty { kept.places = places }
        if let l = now.lookup, let r = now.record, l.count == 32, r.count == 32 { kept.keys = AccountKeys(lookup: l, record: r, pairing: kept.keys.pairing) }
        if kept != server { server = kept; remember(kept) }
        return c
    }
    /// Tries every place from every source at the same time, and keeps the first connection to the right server.
    private static func first(_ sources: [@Sendable () async -> [NWEndpoint]], _ s: PairedServer, _ id: Identity, _ mobile: Bool) async throws -> (Connection, Connection.Approval) {
        typealias Found = (Connection, Connection.Approval)
        @Sendable func one(_ e: NWEndpoint) async -> Result<Found, Error> {
            do {
                let c = try await Connection.open(e, handshake: .init(identity: id, mode: .device, psk: s.accessKey, name: ""), expecting: s.serverFingerprint, mobile: mobile)
                guard case .approved(let a) = try await c.status() else { c.close(); throw ZestError.denied }
                return .success((c, a))
            } catch { return .failure(error) }
        }
        @Sendable func best(_ jobs: [@Sendable () async -> Result<Found, Error>]) async -> Result<Found, Error> {
            await withTaskGroup(of: Result<Found, Error>.self) { g in
                for j in jobs { g.addTask { await j() } }
                var won: Found?, last: Error = ZestError.notFound
                for await r in g {
                    switch r {
                    case .success(let f): if won == nil { won = f; g.cancelAll() } else { f.0.close() }
                    case .failure(ZestError.denied): if won == nil { last = ZestError.denied; g.cancelAll() }  // from the right server, so nowhere else will do
                    case .failure(ZestError.wrongDetails), .failure(ZestError.wrongServer): if last as? ZestError != .denied { last = ZestError.wrongServer }  // another server on this network, or this one set up again
                    case .failure(let e): if last as? ZestError == .notFound { last = e }
                    }
                }
                return won.map { .success($0) } ?? .failure(last)
            }
        }
        return try await best(sources.map { places in { await best(Set(await places()).map { e in { await one(e) } }) } }).get()
    }
    private func retrying<T: Sendable>(_ f: @Sendable (Connection) async throws -> T) async throws -> T {
        do { return try await f(connect()) } catch let e as ZestError where e != .closed { throw e } catch {
            try Task.checkCancellation()
            return try await f(connect())  // the connection dropped: try once more
        }
    }
    public func profiles() async throws -> Profiles { try await retrying { try await $0.profiles() } }
    /// Changes how things look and sound for this profile, on every device. Nil leaves one as it is.
    public func choose(audio: String? = nil, subtitles: String? = nil, layout: String? = nil) async throws { try await retrying { try await $0.choose(audio: audio, subtitles: subtitles, layout: layout) } }
    public func categories() async throws -> Categories { try await retrying { try await $0.categories() } }
    /// The items in one. The first episode found stands for a series.
    public func category(_ kind: Categories.Kind, _ name: String) async throws -> [String] { try await retrying { try await $0.category(kind, name) } }
    /// Chooses who is watching. Everything after this is limited to what that profile may see.
    public func use(_ p: Profile, pin: String = "") async throws {
        try await retrying { try await $0.use(p.id, pin: pin) }
        profile = (p.id, pin)
    }
    public func leaveProfile() { profile = nil; reconnect() }
    /// Closes the connection. The next request opens another, with the same profile.
    public func reconnect() { connection?.close(); connection = nil }
    /// Remembers where this profile stopped.
    public func progress(_ item: String, position: Double, duration: Double) async throws { try await retrying { try await $0.progress(item, position: position, duration: duration) } }
    /// Marks an item as watched, or forgets that it was started.
    public func setWatched(_ item: String, _ watched: Bool) async throws { try await retrying { try await $0.watched(item, watched) } }
    /// Videos that need someone to say what they are, clearest problems first.
    public func unidentified() async throws -> [Unidentified] { try await retrying { try await $0.unidentified() } }
    /// Titles it could be. Searches online only if the library has that turned on.
    public func suggestions(_ item: String, kind: Library.Kind? = nil, query: String = "") async throws -> Suggestions { try await retrying { try await $0.suggestions(item, kind: kind, query: query) } }
    public func identify(_ item: String, as d: Identification) async throws { try await retrying { try await $0.identify(item, d) } }
    /// Posters to choose from. Empty unless the library looks things up online.
    public func pictures(_ item: String, kind: Library.Kind, title: String, year: Int = 0, imdb: String = "") async throws -> Pictures { try await retrying { try await $0.pictures(item, kind: kind, title: title, year: year, imdb: imdb) } }
    /// Details and episodes for one title, found by its IMDb ID if there is one.
    public func lookup(_ item: String, kind: Library.Kind, title: String, year: Int = 0, imdb: String = "") async throws -> TitleLookup { try await retrying { try await $0.lookup(item, kind: kind, title: title, year: year, imdb: imdb) } }
    public func picture(_ image: String) async throws -> Data { try await retrying { try await $0.picture(image) } }
    /// Accepts the names of all films that only lack a year.
    public func keepNames() async throws { try await retrying { try await $0.keepNames() } }
    /// Goes back to what the file name says, at the server’s next scan.
    public func forgetIdentity(_ item: String) async throws { try await retrying { try await $0.forgetIdentity(item) } }
    public func list() async throws -> Listing { try await retrying { try await $0.list() } }
    public func details(_ item: String) async throws -> MediaDetails { try await retrying { try await $0.details(item) } }
    /// Every episode of the season this one is in.
    public func season(_ item: String) async throws -> [EpisodeFacts] { try await retrying { try await $0.season(item) } }
    /// The original image file. `show` asks for the whole series' poster.
    public func artwork(_ item: String, show: Bool = false) async throws -> Data { try await retrying { try await $0.artwork(item, show: show) } }
    public func subtitles(_ item: String, index: Int, format: String) async throws -> Subtitles {
        let d = try await retrying { try await $0.subtitle(item, index: index) }
        return await Task.detached { Subtitles(d, format: format) }.value  // away from here, so that playing goes on meanwhile
    }
    public func read(_ item: String, offset: UInt64, length: Int) async throws -> Data {
        try await retrying { try await $0.read(item, offset: offset, length: length) }
    }
}
