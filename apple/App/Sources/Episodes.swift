import SwiftUI
import ZestKit

/// A wide picture for an episode: its own if it has one, or else a frame the server took from half way through.
struct EpisodePicture: View {
    @Environment(AppModel.self) private var model
    let episode: MediaItem, version: String
    @State private var image: UIImage?
    var body: some View {
        Color.zestRaised.aspectRatio(16 / 9, contentMode: .fit)
            .overlay {
                if let i = image ?? model.posters.cached(episode.id, show: false, version: version) { Image(uiImage: i).resizable().scaledToFill() }
                else { Image(systemName: "play.rectangle").font(.title2).foregroundStyle(Color.zestDim) }
            }
            .overlay(alignment: .bottom) { if let f = episode.fraction { ProgressBar(fraction: f).padding(8) } }
            .clipShape(.rect(cornerRadius: 10)).accessibilityHidden(true)
            .task(id: version) {
                guard !version.isEmpty, let c = model.client else { return }
                if let i = await model.posters.image(episode.id, show: false, version: version, from: c) { image = i }
            }
    }
}

/// "42 min", or "12 min left of 42 min" once it has been started.
struct EpisodeLength: View {
    let episode: MediaItem, facts: EpisodeFacts?
    var body: some View {
        let whole = [facts?.seconds ?? 0, episode.duration ?? 0].first { $0 >= 1 && $0 < 604_800 }
        let length = whole.map { Duration.seconds(max(60, $0)).formatted(.units(allowed: [.hours, .minutes], width: .abbreviated)) }
        HStack(spacing: 6) {
            if let left = episode.minutesLeft { if let length { Text("\(left) min left of \(length)") } else { Text("\(left) min left") } }
            else if let length { Text(verbatim: length) }
            if episode.watched == true { WatchedMark() }
        }
    }
}

extension View {
    /// Keeps what a season's cards show up to date while they are on the screen. A server from before this existed has nothing to say.
    func episodeFacts(_ facts: Binding<[String: EpisodeFacts]>, for season: Season) -> some View { modifier(FactsLoader(facts: facts, season: season)) }
}
private struct FactsLoader: ViewModifier {
    @Environment(AppModel.self) private var model
    @Binding var facts: [String: EpisodeFacts]
    let season: Season
    func body(content: Content) -> some View {
        content.task(id: "\(season.episodes[0].id) \(model.posterRound)") {
            // The server may still be working through its pictures.
            for _ in 0..<40 {
                guard let c = model.client, let all = try? await c.season(season.episodes[0].id), !Task.isCancelled else { return }
                for f in all { facts[f.id] = f }
                if all.allSatisfy({ !$0.picture.isEmpty }) { return }
                try? await Task.sleep(for: .seconds(15))
                if Task.isCancelled { return }
            }
        }
    }
}
