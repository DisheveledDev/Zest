import CryptoKit
import Foundation

/// Somewhere the server can be reached.
public struct Place: Codable, Sendable, Hashable {
    let host: String
    let port: UInt16
}

/// Finds a server’s current addresses through the registration service. It is sent an ID made from the email and private code,
/// never either of them, and it can’t read the addresses it keeps. See docs/PROTOCOL.md.
public struct Directory: Sendable {
    public static let standard = Directory(service: URL(string: "https://registration.zestdeck.com")!)
    let service: URL
    init(service: URL) { self.service = service }

    /// Nil if no server is registered with this email and code.
    func places(_ keys: AccountKeys, mobile: Bool = true) async throws -> [Place]? {
        struct Ask: Encodable { struct Body: Encodable { let lookup_id: Data }; let `do` = "locate"; let body: Body }
        struct Answer: Decodable { struct Body: Decodable { let record: Data? }; let status: Int; let body: Body }
        let key = try JSONDecoder().decode(ServiceKey.self, from: await fetch("v1/key", nil, mobile))
        let (message, reply) = try key.seal(Ask(body: .init(lookup_id: keys.lookup)))
        let a = try JSONDecoder().decode(Answer.self, from: ServiceKey.open(await fetch("v1/message", message, mobile), reply))
        guard a.status == 200, let record = a.body.record else { throw ZestError.badMessage }
        return Self.read(record, keys.record)
    }
    /// An ID nobody has registered gets something that looks like a record, but does not open.
    static func read(_ record: Data, _ key: Data) -> [Place]? {
        guard record.count == 1072 else { return nil }
        let r = Data(record)
        guard let plain = try? open(hkdfExpand(key, label("address") + r.prefix(32)), 0, aad: label("address"), Data(r.dropFirst(32))) else { return nil }
        return (try? JSONDecoder().decode([Place].self, from: plain)).map { Array($0.prefix(8)) }
    }

    private func fetch(_ path: String, _ body: Data?, _ mobile: Bool) async throws -> Data {
        var r = URLRequest(url: service.appending(path: path), timeoutInterval: 10)
        if let body { r.httpMethod = "POST"; r.httpBody = body; r.setValue("application/json", forHTTPHeaderField: "Content-Type") }
        // Otherwise the system adds its version, the app's name and the person's languages.
        r.setValue("Zest", forHTTPHeaderField: "User-Agent"); r.setValue("*", forHTTPHeaderField: "Accept-Language")
        let c = URLSessionConfiguration.ephemeral
        c.httpShouldSetCookies = false; c.waitsForConnectivity = false
        c.allowsCellularAccess = mobile; c.allowsExpensiveNetworkAccess = mobile
        let s = URLSession(configuration: c, delegate: NoRedirects(), delegateQueue: nil)
        defer { s.finishTasksAndInvalidate() }
        let (d, response) = try await s.data(for: r)
        guard (response as? HTTPURLResponse)?.statusCode == 200, d.count <= 64 << 10 else { throw ZestError.badMessage }
        return d
    }
    private final class NoRedirects: NSObject, URLSessionTaskDelegate {
        func urlSession(_: URLSession, task: URLSessionTask, willPerformHTTPRedirection: HTTPURLResponse, newRequest: URLRequest) async -> URLRequest? { nil }
    }
}

/// The registration service’s key. Each message to it is encrypted again inside HTTPS, so that web servers in between can’t read it.
struct ServiceKey: Decodable {
    let v: Int
    let alg, key: String
    let x, ek: Data

    private struct Message: Encodable { let v = 1, alg = zestAlg; let key: String; let x, ct, payload: Data }
    func seal<T: Encodable>(_ request: T) throws -> (message: Data, reply: Data) {
        guard v == 1, alg == zestAlg else { throw ZestError.badMessage }
        let mine = Curve25519.KeyAgreement.PrivateKey(), kem = try MLKEM768.PublicKey(rawRepresentation: ek).encapsulate()
        let shared = try mine.sharedSecretFromKeyAgreement(with: .init(rawRepresentation: x)).withUnsafeBytes { Data($0) }
        guard shared.contains(where: { $0 != 0 }) else { throw ZestError.badMessage }
        let k = keys(kem: kem.sharedSecret.withUnsafeBytes { Data($0) }, shared: shared, mine: mine.publicKey.rawRepresentation, ct: kem.encapsulated)
        let payload = try ZestKit.seal(k.request, 0, aad: label("central request"), padded(request, least: 1024))
        return (try JSONEncoder().encode(Message(key: key, x: mine.publicKey.rawRepresentation, ct: kem.encapsulated, payload: payload)), k.reply)
    }
    func keys(kem: Data, shared: Data, mine: Data, ct: Data) -> (request: Data, reply: Data) {
        let th = H(label("central"), Data(alg.utf8), Data(key.utf8), x, ek, mine, ct), prk = hkdfExtract(salt: label("central"), kem + shared)
        return (hkdfExpand(prk, label("central request") + th), hkdfExpand(prk, label("central reply") + th))
    }
    static func open(_ message: Data, _ reply: Data) throws -> Data {
        struct M: Decodable { let v: Int; let payload: Data }
        let m = try JSONDecoder().decode(M.self, from: message)
        guard m.v == 1 else { throw ZestError.badMessage }
        return try ZestKit.open(reply, 0, aad: label("central reply"), m.payload)
    }
}
