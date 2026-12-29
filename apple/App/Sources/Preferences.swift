import SwiftUI
import ZestKit

/// What this device remembers about how Zest should behave. The server is never told.
enum Preferences {
    static let subtitles = "subtitleLanguage", size = "subtitleSize", mobile = "mobileData", next = "nextEpisode"
    static var mobileData: Bool { UserDefaults.standard.object(forKey: mobile) as? Bool ?? true }
    static var nextEpisode: Bool { UserDefaults.standard.object(forKey: next) as? Bool ?? true }
    /// How much bigger or smaller than usual subtitles are.
    static var subtitleScale: Double { SubtitleSize(rawValue: UserDefaults.standard.string(forKey: size) ?? "")?.scale ?? 1 }
    /// Subtitle files use these codes. One chosen on a video’s page is added if it isn’t here.
    static func languages(with language: String) -> [(code: String, name: String)] {
        var codes = ["ar", "bg", "cs", "da", "de", "el", "en", "es", "et", "fa", "fi", "fr", "he", "hi", "hr", "hu", "id", "it", "ja", "ko", "lt", "lv", "ms", "nl", "no", "pl", "pt", "ro", "ru", "sk", "sl", "sr", "sv", "ta", "te", "th", "tr", "uk", "vi", "zh"]
        if !language.isEmpty, !codes.contains(language) { codes.append(language) }
        return codes.map { ($0, $0 == "und" ? String(localized: "Unknown language") : Locale.current.localizedString(forLanguageCode: $0)?.capitalized(with: .current) ?? $0) }.sorted { $0.1.localizedStandardCompare($1.1) == .orderedAscending }
    }
}
enum SubtitleSize: String, CaseIterable {
    case small, medium, large, largest
    var scale: Double { switch self { case .small: 0.8; case .medium: 1; case .large: 1.3; case .largest: 1.7 } }
    var name: LocalizedStringResource { switch self { case .small: "Small"; case .medium: "Medium"; case .large: "Large"; case .largest: "Largest" } }
}
extension PairedServer {
    static var usualName: String { String(localized: "My server") }
    var label: String { name ?? Self.usualName }
}
