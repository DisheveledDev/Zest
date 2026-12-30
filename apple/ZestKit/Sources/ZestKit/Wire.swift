import Foundation
import Network
import Synchronization

/// One HTTP connection to a server at home, used for one request at a time. It is plain HTTP because every message is encrypted already,
/// and Apple’s Network framework because only that can keep to Wi-Fi and follow a network that comes and goes.
final class Wire: Sendable {
    struct Reply { let status: Int; let type: String; let body: Data; let last: Bool }  // last: the server is closing the connection
    private let nw: NWConnection
    private let lost = Mutex<Task<Void, Error>?>(nil)

    /// Nothing is sent, and no error comes, before the first request.
    init(_ endpoint: NWEndpoint, mobile: Bool) {
        let tcp = NWProtocolTCP.Options()
        tcp.noDelay = true; tcp.connectionTimeout = 5
        tcp.enableKeepalive = true; tcp.keepaliveIdle = 20; tcp.keepaliveInterval = 5; tcp.keepaliveCount = 3  // notices a connection that has quietly gone
        let how = NWParameters(tls: nil, tcp: tcp)
        if !mobile { how.prohibitedInterfaceTypes = [.cellular]; how.prohibitExpensivePaths = true }  // the second covers hotspots, and VPNs over mobile data
        nw = NWConnection(to: endpoint, using: how)
        // The system would go on waiting for an address that refuses or never answers. Other reasons are left alone: someone may
        // just be answering the question about the local network.
        nw.stateUpdateHandler = { [weak nw] in if case .waiting(.posix(let e)) = $0, e == .ECONNREFUSED || e == .ETIMEDOUT { nw?.cancel() } }
        nw.start(queue: .global(qos: .userInitiated))
    }
    deinit { close() }
    func close() { lost.withLock { $0?.cancel(); $0 = nil }; nw.cancel() }

    /// Leaving the house, or coming home, takes this connection’s network away. Better to give up soon and connect again than to wait.
    func watch(_ gone: @escaping @Sendable () -> Void) {
        nw.viabilityUpdateHandler = { [weak self] good in
            self?.lost.withLock {
                $0?.cancel()
                $0 = good ? nil : Task { try await Task.sleep(for: .seconds(3)); gone() }
            }
        }
    }

    func post(_ path: String, _ body: Data, within seconds: Double = 60) async throws -> Reply {
        let late = Mutex(false), nw = nw
        let timer = Task { try await Task.sleep(for: .seconds(seconds)); late.withLock { $0 = true }; nw.cancel() }
        defer { timer.cancel() }
        do {
            return try await withTaskCancellationHandler {
                try await send(Data("POST \(path) HTTP/1.1\r\nHost: zest\r\nContent-Type: application/json\r\nContent-Length: \(body.count)\r\n\r\n".utf8) + body)
                return try await reply()
            } onCancel: { nw.cancel() }
        } catch {
            nw.cancel()
            if late.withLock({ $0 }) { throw ZestError.timedOut }
            throw error
        }
    }
    private func reply() async throws -> Reply {
        var got = Data()
        let end = Data("\r\n\r\n".utf8)
        while got.range(of: end) == nil {
            guard got.count < 16 << 10 else { throw ZestError.badMessage }
            got += try await receive(1, 64 << 10)
        }
        let split = got.range(of: end)!
        let (status, fields) = try Self.head(got[..<split.lowerBound])
        guard let length = fields["content-length"].flatMap({ Int($0) }), (0...(4 << 20)).contains(length), fields["transfer-encoding"] == nil else { throw ZestError.badMessage }
        var body = Data(got[split.upperBound...])
        while body.count < length { body += try await receive(length - body.count, length - body.count) }
        guard body.count == length else { throw ZestError.badMessage }  // nothing else was asked for
        return Reply(status: status, type: fields["content-type"] ?? "", body: body, last: fields["connection"]?.lowercased() == "close")
    }
    static func head(_ d: Data) throws -> (Int, [String: String]) {
        let lines = String(decoding: d, as: UTF8.self).components(separatedBy: "\r\n"), first = lines[0].split(separator: " ")
        guard first.count >= 2, first[0] == "HTTP/1.1", let status = Int(first[1]), (200...599).contains(status) else { throw ZestError.badMessage }
        var fields: [String: String] = [:]
        for l in lines.dropFirst() {
            guard let c = l.firstIndex(of: ":"), fields.updateValue(l[l.index(after: c)...].trimmingCharacters(in: .whitespaces), forKey: l[..<c].lowercased()) == nil else { throw ZestError.badMessage }
        }
        return (status, fields)
    }
    private func send(_ d: Data) async throws {
        try await withCheckedThrowingContinuation { (c: CheckedContinuation<Void, Error>) in
            nw.send(content: d, completion: .contentProcessed { e in if let e { c.resume(throwing: e) } else { c.resume() } })
        }
    }
    private func receive(_ least: Int, _ most: Int) async throws -> Data {
        try await withCheckedThrowingContinuation { c in
            nw.receive(minimumIncompleteLength: least, maximumLength: most) { d, _, _, e in
                if let d, d.count >= least { c.resume(returning: d) } else { c.resume(throwing: e ?? ZestError.closed) }
            }
        }
    }
}
