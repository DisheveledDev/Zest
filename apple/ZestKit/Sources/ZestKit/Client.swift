import Foundation
import Network
import Security

/// What a paired device keeps. Stored only in this device's Keychain.
public struct PairedServer: Codable, Sendable, Equatable {
    public let serverFingerprint: Data
    let keys: AccountKeys
    let accessKey, edSeed, mldsaSeed: Data
    var address: String?
}

public enum SecretStore {
    private static var base: [CFString: Any] { [kSecClass: kSecClassGenericPassword, kSecAttrService: "zest.server", kSecUseDataProtectionKeychain: true] }
    public static func load() -> PairedServer? {
        var out: CFTypeRef?
        guard SecItemCopyMatching(base.merging([kSecReturnData: true]) { $1 } as CFDictionary, &out) == errSecSuccess, let d = out as? Data else { return nil }
        return try? JSONDecoder().decode(PairedServer.self, from: d)
    }
    public static func save(_ s: PairedServer) throws {
        clear()
        let add: [CFString: Any] = [kSecAttrAccount: s.serverFingerprint.base64EncodedString(), kSecValueData: try JSONEncoder().encode(s),
                                    kSecAttrAccessible: kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly, kSecAttrSynchronizable: false]
        let r = SecItemAdd(base.merging(add) { $1 } as CFDictionary, nil)
        guard r == errSecSuccess else { throw ZestError.remote("Keychain error \(r)") }
    }
    public static func clear() { SecItemDelete(base as CFDictionary) }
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
    static func endpoints(_ address: String?, seconds: Double = 4) async -> [NWEndpoint] {
        guard let a = address?.trimmingCharacters(in: .whitespaces), !a.isEmpty else { return await find(seconds: seconds) }
        let (host, port) = split(a)
        return [.hostPort(host: .init(host), port: .init(rawValue: port) ?? 42420)]
    }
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
    private let server: PairedServer
    private var connection: Connection?
    private var connecting: Task<Connection, Error>?
    private var profile: (id: Int, pin: String)?  // in memory only, for when the connection drops
    public init(_ server: PairedServer) { self.server = server }

    /// Pairs with a server. `onNumber` gives the number to compare. Once the server has approved the device, `confirm` asks whether
    /// it showed the same number: someone who knows the code could otherwise answer in the server's place.
    public static func pair(email: String, code: String, address: String?, deviceName: String,
                            onNumber: @escaping @Sendable (String) -> Void, confirm: @escaping @Sendable (String) async -> Bool) async throws -> PairedServer {
        let keys = try await Task.detached { try AccountKeys(email: email, code: code) }.value
        let id = try Identity()
        var last: Error = ZestError.notFound
        for e in await Discovery.endpoints(address, seconds: 20) {  // long enough to answer the question about the local network
            let c: Connection
            do { c = try await Connection.open(e, handshake: .init(identity: id, mode: .pair, psk: keys.pairing, name: deviceName), expecting: nil) }
            catch { try Task.checkCancellation(); last = error; continue }  // perhaps someone else's server
            defer { c.close() }
            var shown = false
            while true {
                switch try await c.status() {
                case .pending: shown = true; onNumber(c.number)
                case .denied: throw ZestError.denied
                case .approved(let access):
                    // Every pairing uses a new identity, so no real server can know it already.
                    guard let access, shown else { throw ZestError.badMessage }
                    guard await confirm(c.number) else { throw ZestError.notConfirmed }
                    try Task.checkCancellation()
                    return PairedServer(serverFingerprint: c.serverFp, keys: keys, accessKey: access, edSeed: id.ed.rawRepresentation, mldsaSeed: id.mldsa.seedRepresentation, address: address)
                }
            }
        }
        throw last
    }

    private func connect() async throws -> Connection {
        if let c = connection, await !c.failed { return c }
        if let t = connecting { return try await t.value }
        let s = server, who = profile
        let t = Task {
            let id = try Identity(edSeed: s.edSeed, mldsaSeed: s.mldsaSeed)
            var last: Error = ZestError.notFound
            // An address typed in long ago may have changed, so then look for the server as well.
            func attempt(_ places: [NWEndpoint]) async throws -> Connection? {
              for e in places {
                do {
                    let c = try await Connection.open(e, handshake: .init(identity: id, mode: .device, psk: s.accessKey, name: ""), expecting: s.serverFingerprint)
                    guard case .approved = try await c.status() else { c.close(); throw ZestError.denied }
                    await c.start()
                    // If the PIN has changed since, the next request says to choose a profile again.
                    if let who { do { try await c.use(who.id, pin: who.pin) } catch ZestError.wrongPin {} catch ZestError.tooManyPins {} catch ZestError.missing {} }
                    return c
                } catch ZestError.denied { throw ZestError.denied } catch ZestError.wrongDetails { last = ZestError.wrongServer } catch { last = error }  // another server on this network, or this one set up again
              }
              return nil
            }
            if let c = try await attempt(Discovery.endpoints(s.address)) { return c }
            if s.address?.isEmpty == false, let c = try await attempt(Discovery.find()) { return c }
            throw last
        }
        connecting = t
        defer { connecting = nil }
        let c = try await t.value
        connection = c
        return c
    }
    private func retrying<T: Sendable>(_ f: @Sendable (Connection) async throws -> T) async throws -> T {
        do { return try await f(connect()) } catch let e as ZestError where e != .closed { throw e } catch {
            try Task.checkCancellation()
            return try await f(connect())  // the connection dropped: try once more
        }
    }
    public func profiles() async throws -> [Profile] { try await retrying { try await $0.profiles() } }
    /// Chooses who is watching. Everything after this is limited to what that profile may see.
    public func use(_ p: Profile, pin: String = "") async throws {
        try await retrying { try await $0.use(p.id, pin: pin) }
        profile = (p.id, pin)
    }
    public func leaveProfile() { profile = nil; connection?.close(); connection = nil }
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
