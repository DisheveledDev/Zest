import Foundation
import Network
import Synchronization

/// Hands decrypted media to AVPlayer over loopback HTTP. Reachable only from this device, and the
/// address includes a random token so other apps on the device cannot use it.
public final class PlaybackServer: Sendable {
    private let listener: NWListener
    private let read: Matroska.Read
    private let size: UInt64, type: String
    private let folder: String  // a random token, then the names of what is served
    private let film = Mutex<Matroska?>(nil)
    private var name: String { type == "mkv" ? Matroska.list : type == "mov" ? "video.mov" : "video.mp4" }

    public convenience init(client: ZestClient, item: MediaItem) throws {
        try self.init(size: item.size, type: item.type) { try await client.read(item.id, offset: $0, length: $1) }
    }
    init(size: UInt64, type: String, read: @escaping Matroska.Read) throws {
        self.size = size; self.type = type; self.read = read
        folder = "/" + randomData(24).map { String(format: "%02x", $0) }.joined() + "/"
        let p = NWParameters.tcp
        p.requiredLocalEndpoint = .hostPort(host: "127.0.0.1", port: .any)
        listener = try NWListener(using: p)
    }
    deinit { listener.cancel() }
    public func stop() { listener.cancel() }

    /// Makes the file ready and returns the address to play. Throws `unplayable` for a file Apple’s player would not manage.
    public func start() async throws -> URL {
        if type == "mkv" { let m = try await Matroska(size: size, read: read); film.withLock { $0 = m } }
        listener.newConnectionHandler = { [weak self] c in
            guard let self else { return c.cancel() }
            c.start(queue: .global(qos: .userInitiated))
            Task { await self.serve(c); c.cancel() }
        }
        let states = AsyncStream<NWListener.State> { s in listener.stateUpdateHandler = { s.yield($0) } }
        listener.start(queue: .global(qos: .userInitiated))
        for await s in states {
            if case .ready = s, let port = listener.port { return URL(string: "http://127.0.0.1:\(port.rawValue)\(folder)\(name)")! }
            if case .failed(let e) = s { throw e }
            if case .cancelled = s { break }
        }
        throw ZestError.closed
    }

    /// Whether the file tells the player to fetch some other address instead (`rmra` in `moov`), which would let whoever made it
    /// see this device and when it is used. The player follows it whatever restrictions it is given, so it has to be found first.
    /// The player only looks at the first `moov`. A compressed one (`cmov`) could hide it.
    public func leadsElsewhere() async throws -> Bool {
        if type == "mkv" { return false }  // the player only ever sees what is written here
        var reads = 0
        func atom(_ at: UInt64, _ end: UInt64) async throws -> (type: Data, body: UInt64, next: UInt64)? {
            guard at < end, end - at >= 8 else { return nil }
            reads += 1
            guard reads < 4000 else { throw ZestError.unsafeVideo }
            let h = try await read(at, Int(min(16, end - at)))
            guard h.count >= 8 else { return nil }
            var size = h.prefix(4).beValue, head: UInt64 = 8
            if size == 1 { guard h.count >= 16 else { return nil }; size = h.dropFirst(8).prefix(8).beValue; head = 16 } else if size == 0 { size = end - at }
            return size >= head ? (Data(h.dropFirst(4).prefix(4)), at + min(head, end - at), at + min(size, end - at)) : nil
        }
        var at: UInt64 = 0
        while let a = try await atom(at, size) {
            if a.type == Data("moov".utf8) {
                var i = a.body
                while let b = try await atom(i, a.next) { if b.type == Data("rmra".utf8) || b.type == Data("cmov".utf8) { return true }; i = b.next }
                return false
            }
            at = a.next
        }
        return true  // no index at all, so it could not be played anyway
    }

    private func serve(_ c: NWConnection) async {
        var head = Data()
        while head.range(of: Data("\r\n\r\n".utf8)) == nil {
            guard head.count < 16384, let d = try? await receive(c) else { return }
            head += d
        }
        let lines = String(decoding: head, as: UTF8.self).components(separatedBy: "\r\n")
        let req = lines[0].split(separator: " ")
        guard req.count == 3, req[0] == "GET" || req[0] == "HEAD", req[1].hasPrefix(folder) else { return await reply(c, "404 Not Found", []) }
        let asked = String(req[1].dropFirst(folder.count))
        if let film = film.withLock({ $0 }) {
            do {
                guard let r = try await film.resource(asked) else { return await reply(c, "404 Not Found", []) }
                try await send(c, header("200 OK", ["Content-Type: \(r.type)", "Content-Length: \(r.data.count)"]))
                if req[0] == "GET" { try await send(c, r.data) }
            } catch { await reply(c, "503 Service Unavailable", []) }  // the player asks again
            return
        }
        guard asked == name else { return await reply(c, "404 Not Found", []) }
        let range = lines.first { $0.lowercased().hasPrefix("range:") }.map { $0.dropFirst(6).trimmingCharacters(in: .whitespaces) }
        guard size > 0, size < 1 << 50, let r = Self.parse(range, size: size) else {
            return await reply(c, "416 Range Not Satisfiable", ["Content-Range: bytes */\(size)"])
        }
        let type = type == "mov" ? "video/quicktime" : "video/mp4"
        var h = ["Content-Type: \(type)", "Accept-Ranges: bytes", "Content-Length: \(r.upperBound - r.lowerBound)"]
        if range != nil { h.append("Content-Range: bytes \(r.lowerBound)-\(r.upperBound - 1)/\(size)") }
        do {
            try await send(c, header(range == nil ? "200 OK" : "206 Partial Content", h))
            guard req[0] == "GET" else { return }
            var at = r.lowerBound
            while at < r.upperBound {
                let want = Int(min(512 << 10, r.upperBound - at)), d = try await read(at, want)
                guard !d.isEmpty, d.count <= want else { throw ZestError.badMessage }
                try await send(c, d)  // waits for the player, so nothing piles up in memory
                at += UInt64(d.count)
            }
        } catch {}  // the player moved on, or the server went away
    }
    static func parse(_ s: String?, size: UInt64) -> Range<UInt64>? {
        guard let s else { return 0..<size }
        guard s.hasPrefix("bytes="), !s.contains(",") else { return nil }
        let p = s.dropFirst(6).split(separator: "-", maxSplits: 1, omittingEmptySubsequences: false)
        guard p.count == 2 else { return nil }
        if p[0].isEmpty { guard let n = UInt64(p[1]), n > 0 else { return nil }; return size - min(n, size)..<size }
        guard let a = UInt64(p[0]), a < size else { return nil }
        if p[1].isEmpty { return a..<size }
        guard let b = UInt64(p[1]), b >= a else { return nil }
        return a..<min(b, size - 1) + 1
    }
    private func header(_ status: String, _ h: [String]) -> Data {
        Data((["HTTP/1.1 \(status)"] + h + ["Cache-Control: no-store", "Connection: close", "", ""]).joined(separator: "\r\n").utf8)
    }
    private func reply(_ c: NWConnection, _ s: String, _ h: [String]) async { try? await send(c, header(s, h + ["Content-Length: 0"])) }
    private func receive(_ c: NWConnection) async throws -> Data {
        try await withCheckedThrowingContinuation { k in
            c.receive(minimumIncompleteLength: 1, maximumLength: 16384) { d, _, _, e in
                if let d, !d.isEmpty { k.resume(returning: d) } else { k.resume(throwing: e ?? ZestError.closed) }
            }
        }
    }
    private func send(_ c: NWConnection, _ d: Data) async throws {
        try await withCheckedThrowingContinuation { (k: CheckedContinuation<Void, Error>) in
            c.send(content: d, completion: .contentProcessed { e in if let e { k.resume(throwing: e) } else { k.resume() } })
        }
    }
}
