import Foundation

/// Timed text from an SRT, WebVTT or ASS file. Styling is dropped, and lines it cannot read are skipped.
public struct Subtitles: Sendable, Equatable {
    public struct Cue: Sendable, Equatable { public let start, end: Double; public let text: String }
    public let cues: [Cue]  // by start time
    private let longest: Double

    public init(_ data: Data, format: String) {
        let lines = Self.decode(data).replacingOccurrences(of: "\r\n", with: "\n").replacingOccurrences(of: "\r", with: "\n").components(separatedBy: "\n")
        let all = format == "ass" ? Self.ass(lines) : Self.blocks(lines)
        cues = all.filter { $0.end > $0.start && !$0.text.isEmpty }.enumerated().sorted { ($0.element.start, $0.offset) < ($1.element.start, $1.offset) }.map(\.element)
        longest = cues.map { $0.end - $0.start }.max() ?? 0
    }
    /// What to show at a moment. Overlapping lines are shown together.
    public func text(at t: Double) -> String? {
        var lo = 0, hi = cues.count
        while lo < hi { let m = (lo + hi) / 2; if cues[m].start <= t { lo = m + 1 } else { hi = m } }
        var found: [String] = []
        while lo > 0, found.count < 8, cues[lo - 1].start >= t - longest { lo -= 1; if cues[lo].end > t { found.insert(cues[lo].text, at: 0) } }
        return found.isEmpty ? nil : found.joined(separator: "\n")
    }

    static func decode(_ d: Data) -> String {
        if d.starts(with: [0xff, 0xfe]) || d.starts(with: [0xfe, 0xff]) { return String(data: d, encoding: .utf16) ?? "" }
        let s = String(data: d, encoding: .utf8) ?? String(data: d, encoding: .windowsCP1252) ?? String(decoding: d, as: UTF8.self)  // older files are often Windows text
        return s.hasPrefix("\u{feff}") ? String(s.dropFirst()) : s
    }
    /// 1:02:03,456 or 02:03.456
    static func time(_ s: some StringProtocol) -> Double? {
        let p = s.trimmingCharacters(in: .whitespaces).replacingOccurrences(of: ",", with: ".").split(separator: ":", omittingEmptySubsequences: false)
        guard p.count == 2 || p.count == 3 else { return nil }
        var t = 0.0
        for x in p { guard let v = Double(x), v >= 0, v.isFinite else { return nil }; t = t * 60 + v }
        return t
    }
    private static func blocks(_ lines: [String]) -> [Cue] {
        var out: [Cue] = [], i = 0
        while i < lines.count, out.count < most {
            defer { i += 1 }
            guard let arrow = lines[i].range(of: "-->"), let a = time(lines[i][..<arrow.lowerBound]),
                  let b = lines[i][arrow.upperBound...].split(whereSeparator: \.isWhitespace).first.flatMap({ time($0) }) else { continue }
            var text: [String] = []
            while i + 1 < lines.count, !lines[i + 1].trimmingCharacters(in: .whitespaces).isEmpty { i += 1; text.append(lines[i]) }
            out.append(Cue(start: a, end: b, text: clean(text.joined(separator: "\n"))))
        }
        return out
    }
    private static func ass(_ lines: [String]) -> [Cue] {
        var fields = ["layer", "start", "end", "style", "name", "marginl", "marginr", "marginv", "effect", "text"], events = false, out: [Cue] = []
        for l in lines where out.count < most {
            if l.hasPrefix("[") { events = l.lowercased().hasPrefix("[events]"); continue }
            guard events, let colon = l.firstIndex(of: ":") else { continue }
            let rest = l[l.index(after: colon)...]
            if l.hasPrefix("Format:") { fields = rest.split(separator: ",").map { $0.trimmingCharacters(in: .whitespaces).lowercased() }; continue }
            guard l.hasPrefix("Dialogue:"), !fields.isEmpty else { continue }
            let v = rest.split(separator: ",", maxSplits: fields.count - 1, omittingEmptySubsequences: false)  // the text comes last and may contain commas
            guard v.count == fields.count, let s = fields.firstIndex(of: "start"), let e = fields.firstIndex(of: "end"), let a = time(v[s]), let b = time(v[e]), fields.last == "text",
                  !v[v.count - 1].contains(#"\p1"#) else { continue }  // a drawing, not words
            out.append(Cue(start: a, end: b, text: clean(v[v.count - 1].replacingOccurrences(of: #"\N"#, with: "\n").replacingOccurrences(of: #"\n"#, with: "\n").replacingOccurrences(of: #"\h"#, with: " "))))
        }
        return out
    }
    private static let most = 20_000  // more lines than any film has
    private static func clean(_ long: some StringProtocol) -> String {
        let s = String(long.prefix(1000))
        // Each part stops at the next bracket, so text full of unfinished tags takes no longer than any other.
        var t = s.replacingOccurrences(of: #"\{\\[^{}]*\}|</?[a-zA-Z][^<>]*>|<[0-9:.]+>"#, with: "", options: .regularExpression)
        for (a, b) in [("&lt;", "<"), ("&gt;", ">"), ("&nbsp;", " "), ("&lrm;", ""), ("&rlm;", ""), ("&amp;", "&")] { t = t.replacingOccurrences(of: a, with: b) }
        return t.trimmingCharacters(in: .whitespacesAndNewlines)
    }
}
