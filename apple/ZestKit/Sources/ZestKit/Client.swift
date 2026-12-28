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
}

public enum Discovery {
    /// Zest servers seen on this network within `seconds`.
    static func find(seconds: Double = 3) async -> [NWEndpoint] {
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
    static func endpoints(_ address: String?) async -> [NWEndpoint] {
        guard let a = address?.trimmingCharacters(in: .whitespaces), !a.isEmpty else { return await find() }
        let p = a.split(separator: ":")
        if p.count == 2, let port = NWEndpoint.Port(String(p[1])) { return [.hostPort(host: .init(String(p[0])), port: port)] }
        return [.hostPort(host: .init(a), port: 42420)]
    }
}

/// A paired server. Reconnects when needed.
public actor ZestClient {
    private let server: PairedServer
    private var connection: Connection?
    private var connecting: Task<Connection, Error>?
    private var profile: (id: Int, pin: String)?  // in memory only, for when the connection drops
    public init(_ server: PairedServer) { self.server = server }

    /// Pairs with a server. `onNumber` gives the number to compare; the call returns once the device is approved.
    public static func pair(email: String, code: String, address: String?, deviceName: String,
                            onNumber: @escaping @Sendable (String) -> Void) async throws -> PairedServer {
        let keys = try await Task.detached { try AccountKeys(email: email, code: code) }.value
        let id = try Identity()
        var last: Error = ZestError.notFound
        for e in await Discovery.endpoints(address) {
            let c: Connection
            do { c = try await Connection.open(e, handshake: .init(identity: id, mode: .pair, psk: keys.pairing, name: deviceName), expecting: nil) }
            catch { try Task.checkCancellation(); last = error; continue }  // perhaps someone else's server
            defer { c.close() }
            while true {
                switch try await c.status() {
                case .pending: onNumber(c.number)
                case .denied: throw ZestError.denied
                case .approved(let access):
                    guard let access else { throw ZestError.badMessage }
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
            for e in await Discovery.endpoints(s.address) {
                do {
                    let c = try await Connection.open(e, handshake: .init(identity: id, mode: .device, psk: s.accessKey, name: ""), expecting: s.serverFingerprint)
                    guard case .approved = try await c.status() else { c.close(); throw ZestError.denied }
                    await c.start()
                    // If the PIN has changed since, the next request says to choose a profile again.
                    if let who { do { try await c.use(who.id, pin: who.pin) } catch ZestError.wrongPin {} catch ZestError.tooManyPins {} catch ZestError.notFound {} }
                    return c
                } catch ZestError.denied { throw ZestError.denied } catch { last = error }
            }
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
    /// Accepts the names of all films that only lack a year.
    public func keepNames() async throws { try await retrying { try await $0.keepNames() } }
    /// Goes back to what the file name says, at the server’s next scan.
    public func forgetIdentity(_ item: String) async throws { try await retrying { try await $0.forgetIdentity(item) } }
    public func list() async throws -> Listing { try await retrying { try await $0.list() } }
    public func details(_ item: String) async throws -> MediaDetails { try await retrying { try await $0.details(item) } }
    /// The original image file. `show` asks for the whole series' poster.
    public func artwork(_ item: String, show: Bool = false) async throws -> Data { try await retrying { try await $0.artwork(item, show: show) } }
    public func subtitles(_ item: String, index: Int, format: String) async throws -> Subtitles {
        Subtitles(try await retrying { try await $0.subtitle(item, index: index) }, format: format)
    }
    public func read(_ item: String, offset: UInt64, length: Int) async throws -> Data {
        try await retrying { try await $0.read(item, offset: offset, length: length) }
    }
}
