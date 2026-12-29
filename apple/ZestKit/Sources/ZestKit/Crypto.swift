import CArgon2
import CryptoKit
import Foundation

public enum ZestError: Error, Equatable {
    case badMessage, wrongDetails, wrongServer, denied, closed, timedOut, notFound, missing, chooseProfile, wrongPin, tooManyPins, notAllowed, notConfirmed, unsafeVideo, unplayable
    case remote(String)
}

extension Data {
    init(be32 v: UInt32) { self = Swift.withUnsafeBytes(of: v.bigEndian) { Data($0) } }
    init(be64 v: UInt64) { self = Swift.withUnsafeBytes(of: v.bigEndian) { Data($0) } }
    var beValue: UInt64 { reduce(0) { $0 << 8 | UInt64($1) } }
}

func label(_ s: String) -> Data { Data("zest/1 \(s)".utf8) }
func lpJoin(_ parts: Data...) -> Data { lpJoin(parts) }
func lpJoin(_ parts: [Data]) -> Data { parts.reduce(into: Data()) { $0 += Data(be32: UInt32($1.count)) + $1 } }
func H(_ parts: Data...) -> Data { Data(SHA256.hash(data: lpJoin(parts))) }
func hkdfExtract(salt: Data, _ ikm: Data) -> Data { Data(HKDF<SHA256>.extract(inputKeyMaterial: SymmetricKey(data: ikm), salt: salt)) }
func hkdfExpand(_ prk: Data, _ info: Data) -> Data {
    HKDF<SHA256>.expand(pseudoRandomKey: prk, info: info, outputByteCount: 32).withUnsafeBytes { Data($0) }
}
func randomData(_ n: Int) -> Data {
    var g = SystemRandomNumberGenerator()
    return Data((0..<n).map { _ in UInt8.random(in: 0...255, using: &g) })
}
private func nonce(_ seq: UInt64) throws -> AES.GCM.Nonce { try AES.GCM.Nonce(data: Data(count: 4) + Data(be64: seq)) }
func seal(_ key: Data, _ seq: UInt64, aad: Data, _ plain: Data) throws -> Data {
    let b = try AES.GCM.seal(plain, using: SymmetricKey(data: key), nonce: nonce(seq), authenticating: aad)
    return b.ciphertext + b.tag
}
func open(_ key: Data, _ seq: UInt64, aad: Data, _ c: Data) throws -> Data {
    guard c.count >= 16 else { throw ZestError.badMessage }
    let box = try AES.GCM.SealedBox(nonce: nonce(seq), ciphertext: c.dropLast(16), tag: c.suffix(16))
    return try AES.GCM.open(box, using: SymmetricKey(data: key), authenticating: aad)
}

/// Keys made from the email and private code. The email and code themselves are never stored.
public struct AccountKeys: Codable, Sendable, Equatable {
    public let lookup, record, pairing: Data

    /// Slow by design: call it off the main thread.
    public init(email: String, code: String) throws {
        let pass = Array(Self.normalise(code: code).utf8)
        let salt = Array(SHA256.hash(data: Data(("zest-v1" + Self.normalise(email: email)).utf8)))
        var root = [UInt8](repeating: 0, count: 32)
        guard argon2id_hash_raw(3, 65536, 1, pass, pass.count, salt, salt.count, &root, root.count) == ARGON2_OK.rawValue else { throw ZestError.badMessage }
        let prk = hkdfExtract(salt: label("root"), Data(root))
        lookup = hkdfExpand(prk, label("lookup")); record = hkdfExpand(prk, label("record")); pairing = hkdfExpand(prk, label("pairing"))
    }
    init(lookup: Data, record: Data, pairing: Data) { self.lookup = lookup; self.record = record; self.pairing = pairing }
    private static let space: Set<Character> = [" ", "\t", "\n", "\r", "\r\n"]
    static func normalise(email: String) -> String {
        let t = String(email.drop { space.contains($0) }.reversed().drop { space.contains($0) }.reversed())
        return String(String.UnicodeScalarView(t.unicodeScalars.map { ("A"..."Z").contains($0) ? Unicode.Scalar($0.value + 32)! : $0 }))
    }
    static func normalise(code: String) -> String {
        if code.allSatisfy({ space.contains($0) || $0 == "-" || ("0"..."9").contains($0) }) { return code.filter { ("0"..."9").contains($0) } }
        return code.split { space.contains($0) }.joined(separator: " ")
    }
}

public struct Identity: Sendable {
    let ed: Curve25519.Signing.PrivateKey
    let mldsa: MLDSA65.PrivateKey
    public init() throws { ed = .init(); mldsa = try .init() }
    init(edSeed: Data, mldsaSeed: Data) throws {
        ed = try .init(rawRepresentation: edSeed); mldsa = try .init(seedRepresentation: mldsaSeed, publicKey: nil)
    }
    var fingerprint: Data { Self.fingerprint(ed.publicKey.rawRepresentation, mldsa.publicKey.rawRepresentation) }
    static func fingerprint(_ e: Data, _ m: Data) -> Data { H(label("identity"), e, m) }
}
