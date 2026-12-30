import CryptoKit
import Foundation

// See docs/PROTOCOL-2.md. Changes here need matching changes there and in core/.
let zestAlg = "X25519-MLKEM768/AES-256-GCM"
private let alg = Data(zestAlg.utf8)
private func label2(_ s: String) -> Data { Data("zest/2 \(s)".utf8) }

func encoded<T: Encodable>(_ v: T) throws -> Data {
    let e = JSONEncoder()
    e.outputFormatting = .withoutEscapingSlashes
    return try e.encode(v)
}
func padded<T: Encodable>(_ v: T, least: Int = 256) throws -> Data {
    var d = try encoded(v), size = least
    while size < d.count { size *= 2 }
    d.append(Data(repeating: 0x20, count: size - d.count))
    return d
}
/// A part of a picture or subtitles, without what hid its size. The most in one part is `filePart`, and a shorter one is the last.
let filePart = (1 << 20) - 4
func unpadFile(_ d: Data) throws -> Data {
    guard d.count >= 4 else { throw ZestError.badMessage }
    let size = Int(d.prefix(4).beValue)
    guard size <= d.count - 4 else { throw ZestError.badMessage }
    return Data(d.dropFirst(4).prefix(size))
}
/// The keys one exchange is made with. New ones each time.
struct Exchange {
    let x: Curve25519.KeyAgreement.PrivateKey, kem: MLKEM768.PrivateKey
    init() throws { x = .init(); kem = try .init() }
    init(x: Data, kem: Data) throws { self.x = try .init(rawRepresentation: x); self.kem = try .init(seedRepresentation: kem, publicKey: nil) }
    var publicX: Data { x.publicKey.rawRepresentation }
    var publicKem: Data { kem.publicKey.rawRepresentation }
    func secrets(x theirs: Data, ct: Data) throws -> Data {
        let s = try x.sharedSecretFromKeyAgreement(with: .init(rawRepresentation: theirs)).withUnsafeBytes { Data($0) }
        guard s.contains(where: { $0 != 0 }) else { throw ZestError.badMessage }
        return try kem.decapsulate(ct).withUnsafeBytes { Data($0) } + s
    }
}

/// Pairing, up to where both sides can show the number.
struct PairingStart {
    let mine: Exchange, nonce: Data
    init(mine: Exchange, nonce: Data = randomData(32)) { self.mine = mine; self.nonce = nonce }
    private var commit: Data { H(label2("commit"), nonce) }
    func message() throws -> Data {
        struct M: Encodable { let v = 2, alg = zestAlg; let x, ek, commit: Data }
        return try encoded(M(x: mine.publicX, ek: mine.publicKem, commit: commit))
    }
    /// `key` is made from the email and code. Nothing here shows whether the server has the same one.
    func finish(_ reply: Data, key: Data) throws -> PairingKeys {
        struct M: Decodable { let v: Int; let pair, x, ct, nonce: Data }
        let m = try JSONDecoder().decode(M.self, from: reply)
        guard m.v == 2, m.pair.count == 16, m.x.count == 32, m.nonce.count == 32 else { throw ZestError.badMessage }
        let th = H(label2("pair transcript"), alg, mine.publicX, mine.publicKem, commit, m.pair, m.x, m.ct, m.nonce)
        let prk = hkdfExtract(salt: key, try mine.secrets(x: m.x, ct: m.ct))
        let n = String(H(label2("number"), th, nonce).prefix(8).beValue % 1_000_000)
        return PairingKeys(pair: m.pair, client: hkdfExpand(prk, label2("pair client") + th), server: hkdfExpand(prk, label2("pair server") + th), number: String(repeating: "0", count: 6 - n.count) + n)
    }
    static func key(_ k: AccountKeys) -> Data { hkdfExpand(k.pairing, label2("pair")) }
}
struct PairingKeys {
    let pair, client, server: Data
    let number: String
    func seal<T: Encodable>(_ seq: UInt64, _ v: T) throws -> Data {
        return try encoded(NumberedRequest(pair: pair, seq: seq, payload: ZestKit.seal(client, seq, aad: lpJoin(label2("pair"), pair, Data(be64: seq)), padded(v))))
    }
    func open(_ seq: UInt64, _ reply: Data) throws -> Data {
        let m = try JSONDecoder().decode(NumberedReply.self, from: reply)
        guard m.v == 2, m.seq == seq else { throw ZestError.badMessage }
        return try ZestKit.open(server, m.n, aad: lpJoin(label2("pair reply"), pair, Data(be64: seq), Data(be64: m.n)), m.payload)
    }
}
private struct NumberedRequest: Encodable { let v = 2; var pair: Data?, sid: Data?; let seq: UInt64; let payload: Data }
private struct NumberedReply: Decodable { let v: Int; let seq, n: UInt64; let payload: Data }

/// Starts a session with the secret this device was given when it was paired.
struct SessionStart {
    let mine: Exchange, secret: Data
    /// Says which device this is, to the server alone. It is different for every session, so nobody can follow a device from one network to another.
    var tag: Data { hkdfExpand(secret, lpJoin(label2("device tag"), mine.publicX)).prefix(16) }
    var hash: Data { H(label2("start"), alg, tag, mine.publicX, mine.publicKem) }
    func message() throws -> Data {
        struct Nothing: Encodable {}
        struct M: Encodable { let v = 2, alg = zestAlg; let tag, x, ek, payload: Data }
        let start = hash, key = hkdfExpand(hkdfExtract(salt: label2("start"), secret), label2("start") + start)
        return try encoded(M(tag: tag, x: mine.publicX, ek: mine.publicKem, payload: seal(key, 0, aad: lpJoin(label2("start"), start), padded(Nothing()))))
    }
    /// The session’s keys, and what the server says about itself. Only the right server can write that.
    func finish(_ reply: Data) throws -> (SessionKeys, Data) {
        struct M: Decodable { let v: Int; let sid, x, ct, payload: Data }
        let m = try JSONDecoder().decode(M.self, from: reply)
        guard m.v == 2, m.sid.count == 16, m.x.count == 32 else { throw ZestError.badMessage }
        let th = H(label2("session transcript"), hash, m.sid, m.x, m.ct), prk = hkdfExtract(salt: secret, try mine.secrets(x: m.x, ct: m.ct))
        func key(_ s: String) -> Data { hkdfExpand(prk, label2("session " + s) + th) }
        guard let about = try? open(key("reply"), 0, aad: lpJoin(label2("start reply"), th), m.payload) else { throw ZestError.wrongServer }
        return (SessionKeys(sid: m.sid, client: key("client"), server: key("server")), about)
    }
}
struct SessionKeys {
    let sid, client, server: Data
    private func aad(_ what: String, _ numbers: UInt64...) -> Data { lpJoin([label2(what), alg, sid] + numbers.map { Data(be64: $0) }) }
    /// Each `seq` may be used once.
    func seal<T: Encodable>(_ seq: UInt64, media: Bool, _ v: T) throws -> Data {
        return try encoded(NumberedRequest(sid: sid, seq: seq, payload: ZestKit.seal(client, seq, aad: aad(media ? "media" : "message", seq), padded(v))))
    }
    func open(_ seq: UInt64, _ reply: Data) throws -> Data {
        let m = try JSONDecoder().decode(NumberedReply.self, from: reply)
        guard m.v == 2, m.seq == seq else { throw ZestError.badMessage }
        return try ZestKit.open(server, m.n, aad: aad("message reply", seq, m.n), m.payload)
    }
    func openMedia(_ seq: UInt64, _ reply: Data) throws -> Data {
        guard reply.count >= 24 else { throw ZestError.badMessage }
        let n = reply.prefix(8).beValue
        return try ZestKit.open(server, n, aad: aad("media reply", seq, n), Data(reply.dropFirst(8)))
    }
}
