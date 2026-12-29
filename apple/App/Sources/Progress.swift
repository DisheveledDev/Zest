import SwiftUI
import ZestKit

struct ProgressBar: View {
    let fraction: Double
    var body: some View {
        GeometryReader { g in
            Capsule().fill(Color.zestNavy.opacity(0.8)).overlay(alignment: .leading) { Capsule().fill(Color.zestBright).frame(width: max(5, g.size.width * fraction)) }
        }
        .frame(height: 5).accessibilityHidden(true)
    }
}
struct WatchedMark: View {
    var body: some View { Image(systemName: "checkmark").font(.footnote.weight(.semibold)).foregroundStyle(Color.zestBright).accessibilityLabel(Text("Watched")) }
}
extension MediaItem {
    /// "3", or "3–4" for a file that holds both.
    var episodes: String { if let last, last > episode { "\(episode)–\(last)" } else { String(episode) } }
    /// Where to resume, if it was started and not finished.
    var resume: Double? { position.flatMap { $0 > 0 && $0 < 604_800 ? $0 : nil } }  // a week, as no video is longer
    var fraction: Double? { if let resume, let duration, duration > 0 { min(1, resume / duration) } else { nil } }
    var minutesLeft: Int? { if let resume, let duration, duration > resume, duration < 604_800 { max(1, Int(((duration - resume) / 60).rounded())) } else { nil } }
}
