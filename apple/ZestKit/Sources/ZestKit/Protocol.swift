import CryptoKit
import Foundation

// See docs/PROTOCOL.md. Changes here need matching changes there and in core/.
let zestAlg = "X25519-MLKEM768/AES-256-GCM"

struct Hello { var mode: String; var x, ek, commit, sid, sx, ct: Data
    var transcript: Data { H(label("transcript"), Data(zestAlg.utf8), Data(mode.utf8), x, ek, commit, sid, sx, ct) }
}
func commitment(_ nonce: Data, _ fp: Data) -> Data { H(label("commit"), nonce, fp) }
struct Schedule {
    let prk, hsServer, hsClient: Data
    init(psk: Data, kem: Data, x: Data, th: Data) {
        prk = hkdfExtract(salt: psk, kem + x)
        hsServer = hkdfExpand(prk, label("hs server") + th); hsClient = hkdfExpand(prk, label("hs client") + th)
    }
}
func sessionHash(_ th: Data, _ fpS: Data, _ nS: Data, _ fpC: Data, _ nC: Data) -> Data { H(label("session"), th, fpS, nS, fpC, nC) }
func verificationNumber(_ th2: Data) -> String {
    let n = String(H(label("sas"), th2).prefix(8).beValue % 1_000_000)
    return String(repeating: "0", count: 6 - n.count) + n
}
func padded<T: Encodable>(_ v: T, least: Int = 256) throws -> Data {
    var d = try JSONEncoder().encode(v), size = least
    while size < d.count { size *= 2 }
    d.append(Data(repeating: 0x20, count: size - d.count))
    return d
}
private struct Auth: Codable { var ed, mldsa, nonce, sig_ed, sig_mldsa: Data; var name: String? }

/// Encrypted channel once the handshake is complete.
struct Channel {
    let sendKey, recvKey, sid: Data
    private var sendSeq: UInt64 = 0, recvSeq: UInt64 = 0
    init(sendKey: Data, recvKey: Data, sid: Data) { self.sendKey = sendKey; self.recvKey = recvKey; self.sid = sid }
    private struct Envelope: Codable { var v: Int; var alg: String; var sid: Data; var seq: UInt64; var payload: Data }
    private func apiAad(_ s: UInt64) -> Data { lpJoin(label("api"), Data(zestAlg.utf8), sid, Data(be64: s)) }

    mutating func sealApi<T: Encodable>(_ v: T) throws -> Data {
        let s = sendSeq; sendSeq += 1
        return try JSONEncoder().encode(Envelope(v: 1, alg: zestAlg, sid: sid, seq: s, payload: seal(sendKey, s, aad: apiAad(s), padded(v))))
    }
    mutating func openApi(_ body: Data) throws -> Data {
        let e = try JSONDecoder().decode(Envelope.self, from: body)
        guard e.v == 1, e.alg == zestAlg, e.sid == sid, e.seq == recvSeq else { throw ZestError.badMessage }
        let p = try open(recvKey, recvSeq, aad: apiAad(recvSeq), e.payload)
        recvSeq += 1
        return p
    }
    mutating func openMedia(_ body: Data) throws -> (id: UInt32, offset: UInt64, data: Data) {
        guard body.count >= 8, body.prefix(8).beValue == recvSeq else { throw ZestError.badMessage }
        let p = try open(recvKey, recvSeq, aad: lpJoin(label("media"), sid, Data(be64: recvSeq)), body.dropFirst(8))
        recvSeq += 1
        guard p.count >= 12 else { throw ZestError.badMessage }
        return (UInt32(p.prefix(4).beValue), p.dropFirst(4).prefix(8).beValue, Data(p.dropFirst(12)))
    }
}

struct ClientHandshake {
    enum Mode: String { case pair, device }
    let identity: Identity, mode: Mode, psk: Data, name: String
    private let x = Curve25519.KeyAgreement.PrivateKey(), kem: MLKEM768.PrivateKey, nonceC = randomData(32)

    init(identity: Identity, mode: Mode, psk: Data, name: String) throws {
        self.identity = identity; self.mode = mode; self.psk = psk; self.name = name
        kem = try .init()
    }
    private var commit: Data { commitment(nonceC, identity.fingerprint) }
    func hello() throws -> Data {
        struct M: Encodable { let v = 1, alg = zestAlg; let mode: String; let x, ek, commit: Data }
        return try JSONEncoder().encode(M(mode: mode.rawValue, x: x.publicKey.rawRepresentation, ek: kem.publicKey.rawRepresentation, commit: commit))
    }
    func finish(_ reply: Data) throws -> (message: Data, channel: Channel, number: String, serverFp: Data) {
        struct M: Decodable { let v: Int; let alg: String; let sid, x, ct, payload: Data }
        let m = try JSONDecoder().decode(M.self, from: reply)
        guard m.v == 1, m.alg == zestAlg, m.sid.count == 16, m.x.count == 32 else { throw ZestError.badMessage }
        let h = Hello(mode: mode.rawValue, x: x.publicKey.rawRepresentation, ek: kem.publicKey.rawRepresentation, commit: commit, sid: m.sid, sx: m.x, ct: m.ct)
        let th = h.transcript
        let xs = try x.sharedSecretFromKeyAgreement(with: .init(rawRepresentation: m.x)).withUnsafeBytes { Data($0) }
        guard xs.contains(where: { $0 != 0 }) else { throw ZestError.badMessage }
        let ks = try kem.decapsulate(m.ct).withUnsafeBytes { Data($0) }
        let keys = Schedule(psk: psk, kem: ks, x: xs, th: th)
        // Failing here means the server does not hold the same code.
        guard let plain = try? open(keys.hsServer, 0, aad: lpJoin(label("hs server"), m.sid), m.payload) else { throw ZestError.wrongDetails }
        let a = try JSONDecoder().decode(Auth.self, from: plain)
        let fpS = Identity.fingerprint(a.ed, a.mldsa), fpC = identity.fingerprint
        let signed = lpJoin(label("server auth"), th, fpS, a.nonce)
        guard a.nonce.count == 32, try Curve25519.Signing.PublicKey(rawRepresentation: a.ed).isValidSignature(a.sig_ed, for: signed),
              try MLDSA65.PublicKey(rawRepresentation: a.mldsa).isValidSignature(a.sig_mldsa, for: signed) else { throw ZestError.badMessage }
        let mine = lpJoin(label("client auth"), th, fpS, a.nonce, fpC, nonceC)
        let auth = try Auth(ed: identity.ed.publicKey.rawRepresentation, mldsa: identity.mldsa.publicKey.rawRepresentation, nonce: nonceC,
                            sig_ed: identity.ed.signature(for: mine), sig_mldsa: identity.mldsa.signature(for: mine), name: name)
        struct R: Encodable { let v = 1; let sid, payload: Data }
        let msg = try JSONEncoder().encode(R(sid: m.sid, payload: seal(keys.hsClient, 0, aad: lpJoin(label("hs client"), m.sid), padded(auth))))
        let th2 = sessionHash(th, fpS, a.nonce, fpC, nonceC)
        let ch = Channel(sendKey: hkdfExpand(keys.prk, label("app client") + th2), recvKey: hkdfExpand(keys.prk, label("app server") + th2), sid: m.sid)
        return (msg, ch, verificationNumber(th2), fpS)
    }
}
