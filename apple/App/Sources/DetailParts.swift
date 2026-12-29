import SwiftUI
import ZestKit

/// Year, age rating and score, in one line where it fits.
struct Facts: View {
    let year: Int, details: MediaDetails
    var rating = true
    var body: some View {
        VStack(alignment: .leading, spacing: 4) {
            let length = rating && (1..<10_000).contains(details.runtime ?? 0) ? Duration.seconds(details.runtime! * 60).formatted(.units(allowed: [.hours, .minutes], width: .abbreviated)) : ""
            Text(verbatim: [year > 0 ? String(year) : "", details.certificate, length].filter { !$0.isEmpty }.joined(separator: ", "))
            if rating, details.rating > 0 {
                Label { Text(verbatim: details.rating.formatted(.number.precision(.fractionLength(1)))) } icon: { Image(systemName: "star.fill").foregroundStyle(Color.zestOrange) }
                    .accessibilityElement(children: .ignore).accessibilityLabel(Text("Rated \(details.rating.formatted(.number.precision(.fractionLength(1)))) out of 10"))
            }
            if !details.genres.isEmpty { Text(verbatim: details.genres.joined(separator: ", ")) }
        }
        .foregroundStyle(Color.zestDim)
    }
}
/// What the server is still waiting for, if anything.
struct ToCome: View {
    let steps: [String: String]
    var body: some View {
        let names: [(String, String)] = [("file", String(localized: "details in the file")), ("online", String(localized: "online details")), ("OMDb", "OMDb"), ("TVmaze", "TVmaze"), ("Wikipedia", "Wikipedia"), ("AI", String(localized: "a description from AI")), ("episode", String(localized: "episode details")), ("poster", String(localized: "a poster"))]
        let waiting = names.filter { steps[$0.0] == "waiting" }.map(\.1)
        if !waiting.isEmpty { Text("Still to come: \(waiting.formatted(.list(type: .and))).").font(.footnote).foregroundStyle(Color.zestDim) }
    }
}
/// The licences ask for this wherever the details are shown.
struct Credit: View {
    let sources: [String]?
    var body: some View {
        let known = ["OMDb": "[OMDb](https://www.omdbapi.com) (CC BY-NC 4.0)", "TVmaze": "[TVmaze](https://www.tvmaze.com) (CC BY-SA 4.0)", "Wikipedia": "[Wikipedia](https://www.wikipedia.org) (CC BY-SA 4.0)", "Wikidata": "[Wikidata](https://www.wikidata.org)"]
        let names = (sources ?? ["OMDb"]).compactMap { known[$0] }.formatted(.list(type: .and))
        VStack(alignment: .leading, spacing: 4) {
            if !names.isEmpty { Text((try? AttributedString(markdown: String(localized: "Details from \(names), reformatted by Zest."))) ?? "") }
            if sources?.contains("AI") == true { Text("AI helped to identify or summarise this, so check it if something looks wrong.") }
        }
        .font(.footnote).foregroundStyle(Color.zestDim).tint(Color.zestDim)
    }
}
extension [MediaDetails.Subtitle] {
    /// "English", or "English 2" when there are several.
    func name(_ i: Int) -> String {
        let l = self[i].language, same = self[..<i].filter { $0.language == l && $0.kind == self[i].kind }.count
        let n = l == "und" ? String(localized: "Unknown language") : Locale.current.localizedString(forLanguageCode: l)?.capitalized(with: .current) ?? l
        let full = switch self[i].kind { case "forced": String(localized: "\(n), foreign dialogue only"); case "sdh": String(localized: "\(n), with sounds described"); default: n }
        return same == 0 ? full : "\(full) \(same + 1)"
    }
}
