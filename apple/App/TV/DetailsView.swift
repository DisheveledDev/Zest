import SwiftUI
import ZestKit

struct EpisodeButton: View {
    @Environment(AppModel.self) private var model
    let episode: MediaItem
    var show = false  // says which series it is from
    var body: some View {
        let e = model.latest(episode)
        NavigationLink(value: e) {
            HStack(spacing: 28) {
                if !show, e.episode > 0 { Text(verbatim: e.episodes).monospacedDigit().frame(minWidth: 60, alignment: .leading) }
                VStack(alignment: .leading, spacing: 6) {
                    Text(verbatim: e.title).lineLimit(1)
                    if show { Group { if e.episode > 0 { Text("\(e.show), S\(e.season) E\(e.episodes)") } else { Text(verbatim: e.show) } }.font(.callout).lineLimit(1) }
                }
                Spacer(minLength: 0)
                if let f = e.fraction { ProgressBar(fraction: f).frame(width: 160) }
                if e.watched == true { Image(systemName: "checkmark").accessibilityLabel(Text("Watched")) }
            }
            .frame(maxWidth: .infinity)
        }
        .buttonStyle(ZestButton()).padding(.horizontal, 24).accessibilityIdentifier("episode")
    }
}

/// A series: its seasons along the top, and the episodes of the chosen one below.
struct SeriesView: View {
    @Environment(AppModel.self) private var model
    let title: Title
    @State private var details: MediaDetails?
    @State private var number: Int?
    var body: some View {
        let seasons = Dictionary(grouping: title.episodes, by: \.season).sorted { ($0.key == 0 ? Int.max : $0.key) < ($1.key == 0 ? Int.max : $1.key) }.map { Season(show: title.name, number: $0.key, episodes: $0.value) }
        let now = seasons.first { $0.number == number } ?? seasons.first { $0.episodes.contains { model.latest($0).watched != true } } ?? seasons[0]
        HStack(alignment: .top, spacing: 80) {
            VStack(alignment: .leading, spacing: 20) {
                Poster(item: title.first, name: title.name, show: true).frame(width: 340)
                if let d = details { Facts(year: title.first.year, details: d, rating: false).font(.callout) }
                if let d = details, d.credit { Credit(sources: d.sources) }
            }
            .frame(width: 400, alignment: .leading)
            ScrollView {
                VStack(alignment: .leading, spacing: 30) {
                    Text(verbatim: title.name).font(.zest(64, .largeTitle).weight(.medium)).accessibilityAddTraits(.isHeader)
                    if let s = details?.show_summary, !s.isEmpty { Text(verbatim: s).font(.callout).foregroundStyle(Color.zestDim).lineLimit(4) }
                    if seasons.count > 1 {
                        ScrollView(.horizontal) {
                            HStack(spacing: 24) {
                                ForEach(seasons) { s in
                                    Button { number = s.number } label: { HStack(spacing: 12) { if s.number == now.number { Image(systemName: "checkmark").accessibilityHidden(true) }; Text(s.name) } }
                                        .buttonStyle(ZestButton(wide: false)).accessibilityAddTraits(s.number == now.number ? .isSelected : []).accessibilityIdentifier("season")
                                }
                            }
                            .padding(16)
                        }
                        .scrollClipDisabled().scrollIndicators(.hidden).focusSection()
                    }
                    VStack(spacing: 16) { ForEach(now.episodes) { EpisodeButton(episode: $0) } }.focusSection()
                }
                .frame(maxWidth: .infinity, alignment: .leading)
            }
            .scrollClipDisabled()
        }
        .background(Color.zestNavy)
        .task { details = try? await model.client?.details(title.first.id) }
    }
}

struct DetailsView: View {
    @Environment(AppModel.self) private var model
    @AppStorage(Preferences.subtitles) private var language = ""
    let item: MediaItem
    @State private var details: MediaDetails?
    @State private var problem: LocalizedStringResource?
    @State private var chosen: Int?
    @State private var playing: Playing?
    @State private var marking = false
    @FocusState private var ready: Bool
    var body: some View {
        let now = model.latest(item)
        HStack(alignment: .top, spacing: 80) {
            Poster(item: now, name: now.title, show: !now.show.isEmpty && !now.artwork).frame(width: 440)
            ScrollView {
                VStack(alignment: .leading, spacing: 26) {
                    if !now.show.isEmpty { Text(verbatim: now.show).foregroundStyle(Color.zestDim) }
                    Text(verbatim: now.title).font(.zest(64, .largeTitle).weight(.medium)).accessibilityAddTraits(.isHeader)
                    if now.episode > 0 { Text(now.last ?? 0 > 0 ? "Season \(now.season), episodes \(now.episodes)" : "Season \(now.season), episode \(now.episode)").foregroundStyle(Color.zestDim) }
                    if let details { Facts(year: now.year, details: details).font(.callout) }
                    if now.watched == true { HStack(spacing: 12) { WatchedMark().accessibilityHidden(true); Text("Watched") }.foregroundStyle(Color.zestDim) }
                    if let problem { ProblemLabel(text: problem) }
                    if let f = now.fraction { ProgressBar(fraction: f).frame(width: 500) }
                    VStack(alignment: .leading, spacing: 24) {
                        Button { play(now.resume ?? 0) } label: {
                            Label { if let at = now.resume { Text("Resume from \(Duration.seconds(at).formatted(.time(pattern: at < 3600 ? .minuteSecond : .hourMinuteSecond)))") } else { Text("Play") } } icon: { Image(systemName: "play.fill") }
                        }
                        .focused($ready).accessibilityIdentifier("play")
                        if now.resume != nil { Button("Play from the start") { play(0) } }
                        if let subs = details?.subtitles, !subs.isEmpty {
                            Menu {
                                Picker("Subtitles", selection: $chosen) {
                                    Text("Off").tag(Int?.none)
                                    ForEach(subs.indices, id: \.self) { Text(verbatim: subs.name($0)).tag(Int?.some($0)) }
                                }
                            } label: {
                                Label { if let chosen, subs.indices.contains(chosen) { Text("Subtitles: \(subs.name(chosen))") } else { Text("Subtitles: Off") } } icon: { Image(systemName: "captions.bubble") }
                            }
                            .accessibilityIdentifier("subtitles")
                        }
                        if model.profile?.history == true {
                            let started = now.watched == true || now.resume != nil
                            Button(started ? "Mark as not started" : "Mark as watched", systemImage: started ? "arrow.counterclockwise" : "checkmark") { marking = true; Task { await model.setWatched(item, !started); marking = false } }.disabled(marking)
                        }
                    }
                    .buttonStyle(ZestButton()).frame(width: 640).padding(.leading, 16).padding(.vertical, 10).focusSection()
                    if let details {
                        if !details.summary.isEmpty { Text(verbatim: details.summary).lineSpacing(6) }
                        if let d = details.director, !d.isEmpty { Text("Director: \(d)").foregroundStyle(Color.zestDim) }
                        if !details.cast.isEmpty { Text("Cast: \(details.cast.prefix(8).joined(separator: ", "))").foregroundStyle(Color.zestDim) }
                        if details.credit { Credit(sources: details.sources) }
                    }
                }
                .frame(maxWidth: .infinity, alignment: .leading)
            }
            .scrollClipDisabled()
        }
        .background(Color.zestNavy).defaultFocus($ready, true)
        .task {
            guard details == nil, let c = model.client else { return }
            do {
                let d = try await c.details(item.id)
                chosen = language.isEmpty ? nil : d.subtitles.firstIndex { $0.language == language }
                details = d
            } catch is CancellationError {} catch { if !Task.isCancelled { problem = AppModel.describe(error) } }
        }
        .onChange(of: chosen) { if let subs = details?.subtitles { language = chosen.flatMap { subs.indices.contains($0) ? subs[$0].language : nil } ?? "" } }
        .fullScreenCover(item: $playing) { p in if let c = model.client { PlayerScreen(client: c, now: p).environment(model) } }
    }
    private func play(_ from: Double) { playing = Playing(item: item, from: from, subtitle: chosen.flatMap { i in details.flatMap { $0.subtitles.indices.contains(i) ? (i, $0.subtitles[i].format) : nil } }) }
}
