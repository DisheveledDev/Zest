import Foundation

/// Text prepared for searching: case, accents and punctuation do not matter, nor does “the” at the start.
public struct SearchText: Sendable {
    private let words: [String], joined: String, compact: String
    public init(_ text: String) {
        let plain = text.folding(options: [.caseInsensitive, .diacriticInsensitive, .widthInsensitive], locale: nil).replacing("&", with: " and ")
        var w = plain.filter { !"'’‘`".contains($0) }.split { !$0.isLetter && !$0.isNumber }.map(String.init)
        if w.count > 1, w[0] == "the" { w.removeFirst() }
        words = w; joined = w.joined(separator: " "); compact = w.joined()
    }
    public var isEmpty: Bool { words.isEmpty }
    /// How well this answers a search: 0 is best, nil is no match. Words may be unfinished and in any order.
    public func rank(_ query: SearchText) -> Int? {
        guard !query.isEmpty else { return nil }
        if joined == query.joined { return 0 }
        if joined.hasPrefix(query.joined) { return 1 }
        if query.words.allSatisfy({ q in words.contains { $0.hasPrefix(q) } }) { return 2 }
        return query.compact.count >= 3 && compact.contains(query.compact) ? 3 : nil  // “spiderman” finds “Spider-Man”
    }
}
