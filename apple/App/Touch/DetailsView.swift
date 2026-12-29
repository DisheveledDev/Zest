import SwiftUI
import ZestKit

struct SeriesView: View {
    @Environment(AppModel.self) private var model
    let title: Title
    @State private var details: MediaDetails?
    @State private var loading = true
    var body: some View {
        let seasons = Dictionary(grouping: title.episodes, by: \.season).sorted { ($0.key == 0 ? Int.max : $0.key) < ($1.key == 0 ? Int.max : $1.key) }.map { Season(show: title.name, number: $0.key, episodes: $0.value) }
        ScrollView {
            VStack(alignment: .leading, spacing: 28) {
                HStack(alignment: .top, spacing: 18) {
                    Poster(item: title.first, name: title.name, show: true).frame(width: 124)
                    VStack(alignment: .leading, spacing: 8) {
                        Text(verbatim: title.name).font(.zest(28).weight(.medium)).accessibilityAddTraits(.isHeader)
                        Text("^[\(title.episodes.count) episode](inflect: true)").foregroundStyle(Color.zestDim)
                        if let d = details { Facts(year: title.first.year, details: d, rating: false) } else if loading { ProgressView().accessibilityLabel(Text("Loading details")) }
                    }
                }
                if let s = details?.show_summary, !s.isEmpty { Text(verbatim: s).lineSpacing(3) }
                CardGrid { ForEach(seasons) { SeasonTile(season: $0) } }
                if let d = details, d.credit { Credit(sources: d.sources) }
                if let s = details?.steps { ToCome(steps: s) }
            }
            .padding(16).frame(maxWidth: 720, alignment: .leading).frame(maxWidth: .infinity)
        }
        .background(Color.zestNavy).navigationBarTitleDisplayMode(.inline)
        .task { details = try? await model.client?.details(title.first.id); loading = false }  // the page is still useful without it
    }
}
struct SeasonTile: View {
    @Environment(AppModel.self) private var model
    let season: Season
    var body: some View {
        let left = season.episodes.filter { model.latest($0).watched != true }.count
        NavigationLink(value: season) {
            VStack(alignment: .leading, spacing: 3) {
                Poster(item: season.episodes[0], name: season.show, show: true).fixedSize(horizontal: false, vertical: true).padding(.bottom, 5)
                Text(season.name).font(.subheadline.weight(.semibold)).lineLimit(1).frame(maxWidth: .infinity, alignment: .leading)
                HStack(spacing: 6) { Text("^[\(season.episodes.count) episode](inflect: true)").lineLimit(1); if left == 0 { WatchedMark() } }.font(.footnote).foregroundStyle(Color.zestDim)
            }
            .contentShape(.rect)
        }
        .buttonStyle(.plain).accessibilityElement(children: .combine).accessibilityIdentifier("season")
    }
}
struct SeasonView: View {
    let season: Season
    var body: some View {
        ScrollView {
            LazyVStack(alignment: .leading, spacing: 4) {
                Text(verbatim: season.show).foregroundStyle(Color.zestDim)
                Text(season.name).font(.zest(28).weight(.medium)).accessibilityAddTraits(.isHeader).padding(.bottom, 12)
                ForEach(season.episodes) { e in EpisodeRow(episode: e); Divider().overlay(Color.zestDim.opacity(0.2)) }
            }
            .padding(16).frame(maxWidth: 720, alignment: .leading).frame(maxWidth: .infinity)
        }
        .background(Color.zestNavy).navigationBarTitleDisplayMode(.inline)
    }
}
struct EpisodeRow: View {
    @Environment(AppModel.self) private var model
    let episode: MediaItem
    var show = false  // says which series it is from
    var body: some View {
        let e = model.latest(episode)
        NavigationLink(value: episode) {
            HStack(alignment: .firstTextBaseline, spacing: 14) {
                if !show, e.episode > 0 { Text(verbatim: e.episodes).monospacedDigit().foregroundStyle(Color.zestDim).frame(minWidth: 24, alignment: .leading) }
                VStack(alignment: .leading, spacing: 2) {
                    Text(verbatim: e.title).multilineTextAlignment(.leading)
                    if show { Group { if e.episode > 0 { Text("\(e.show), S\(e.season) E\(e.episodes)") } else { Text(verbatim: e.show) } }.font(.subheadline).foregroundStyle(Color.zestDim).multilineTextAlignment(.leading) }
                    if let f = e.fraction { ProgressBar(fraction: f).frame(maxWidth: 160).padding(.top, 4) }
                }
                Spacer(minLength: 0)
                if e.watched == true { WatchedMark() }
                Image(systemName: "chevron.right").font(.footnote.weight(.semibold)).foregroundStyle(Color.zestDim).accessibilityHidden(true)
            }
            .padding(.vertical, 8).frame(minHeight: 48).contentShape(.rect)
        }
        .buttonStyle(.plain).accessibilityIdentifier("episode")
    }
}

struct DetailsView: View {
    @Environment(AppModel.self) private var model
    @AppStorage(Preferences.subtitles) private var language = ""  // remembered for the next video; empty means off
    let item: MediaItem
    @State private var details: MediaDetails?
    @State private var problem: LocalizedStringResource?
    @State private var chosen: Int?
    @State private var playing: Playing?
    @State private var editing = false
    @State private var loading = true
    @State private var marking = false  // telling the server it was watched, or not
    var body: some View {
        let now = model.latest(item)
        ScrollView {
            VStack(alignment: .leading, spacing: 24) {
                HStack(alignment: .top, spacing: 18) {
                    Poster(item: now, name: now.title, show: !now.show.isEmpty && !now.artwork).frame(width: 124)
                    VStack(alignment: .leading, spacing: 8) {
                        if !now.show.isEmpty { Text(verbatim: now.show).foregroundStyle(Color.zestDim) }
                        Text(verbatim: now.title).font(.zest(28).weight(.medium)).accessibilityAddTraits(.isHeader)
                        if now.episode > 0 { Text(now.last ?? 0 > 0 ? "Season \(now.season), episodes \(now.episodes)" : "Season \(now.season), episode \(now.episode)").foregroundStyle(Color.zestDim) }
                        if let details { Facts(year: now.year, details: details) }
                        if loading { ProgressView().accessibilityLabel(Text("Loading details")) }
                        if now.watched == true { HStack(spacing: 6) { WatchedMark().accessibilityHidden(true); Text("Watched") }.foregroundStyle(Color.zestDim) }
                    }
                }
                if let problem { ProblemLabel(text: problem) }
                VStack(spacing: 6) {
                    if let f = now.fraction { ProgressBar(fraction: f).padding(.bottom, 8) }
                    Button { play(now.resume ?? 0) } label: {
                        Label { if let at = now.resume { Text("Resume from \(Duration.seconds(at).formatted(.time(pattern: at < 3600 ? .minuteSecond : .hourMinuteSecond)))") } else { Text("Play") } } icon: { Image(systemName: "play.fill") }
                    }
                    .buttonStyle(ZestButton()).accessibilityIdentifier("play")
                    if now.resume != nil {
                        Button("Play from the start") { play(0) }.foregroundStyle(Color.zestBright).frame(maxWidth: .infinity, minHeight: 44).contentShape(.rect)
                    }
                    if let subs = details?.subtitles, !subs.isEmpty {
                        Menu {
                            Picker("Subtitles", selection: $chosen) {
                                Text("Off").tag(Int?.none)
                                ForEach(subs.indices, id: \.self) { Text(verbatim: subs.name($0)).tag(Int?.some($0)) }
                            }
                        } label: {
                            HStack(spacing: 8) {
                                Image(systemName: "captions.bubble")
                                if let chosen, subs.indices.contains(chosen) { Text("Subtitles: \(subs.name(chosen))") } else { Text("Subtitles: Off") }
                                Image(systemName: "chevron.up.chevron.down").font(.footnote)
                            }
                            .foregroundStyle(Color.zestBright).frame(maxWidth: .infinity, minHeight: 44).contentShape(.rect)
                        }
                        .accessibilityIdentifier("subtitles")
                    }
                }
                if let details {
                    if !details.summary.isEmpty { Text(verbatim: details.summary).lineSpacing(3) }
                    if let d = details.director, !d.isEmpty {
                        VStack(alignment: .leading, spacing: 4) {
                            Text("Director").font(.zest(20, .title3).weight(.medium)).accessibilityAddTraits(.isHeader)
                            Text(verbatim: d).foregroundStyle(Color.zestDim)
                        }
                    }
                    if !details.cast.isEmpty {
                        VStack(alignment: .leading, spacing: 4) {
                            Text("Cast").font(.zest(20, .title3).weight(.medium)).accessibilityAddTraits(.isHeader)
                            Text(verbatim: details.cast.prefix(12).joined(separator: ", ")).foregroundStyle(Color.zestDim)
                        }
                    }
                    if details.credit { Credit(sources: details.sources) }
                    if let s = details.steps { ToCome(steps: s) }
                }
            }
            .padding(16).frame(maxWidth: 720, alignment: .leading).frame(maxWidth: .infinity)
        }
        .background(Color.zestNavy).navigationBarTitleDisplayMode(.inline)
        .toolbar {
            if marking { ProgressView().accessibilityLabel(Text("Saving")) }
            else if model.profile?.history == true || model.profile?.unlimited == true {
                Menu("Video options", systemImage: "ellipsis") {
                    if model.profile?.history == true {
                    if now.watched != true { Button("Mark as watched", systemImage: "checkmark") { mark(true) } }
                    if now.watched == true || now.resume != nil { Button("Mark as not started", systemImage: "arrow.counterclockwise") { mark(false) } }
                    }
                    if model.profile?.unlimited == true { Button("Edit details", systemImage: "pencil") { editing = true } }
                }
            }
        }
        .task {
            guard details == nil, let c = model.client else { return }
            defer { loading = false }
            do {
                let d = try await c.details(item.id)
                chosen = language.isEmpty ? nil : d.subtitles.firstIndex { $0.language == language }
                details = d
            } catch is CancellationError {} catch { if !Task.isCancelled { problem = AppModel.describe(error) } }
        }
        .onChange(of: chosen) { if let subs = details?.subtitles { language = chosen.flatMap { subs.indices.contains($0) ? subs[$0].language : nil } ?? "" } }
        .sheet(isPresented: $editing, onDismiss: { Task {
            loading = true
            defer { loading = false }
            guard let d = try? await model.client?.details(item.id) else { return }
            if d.subtitles != details?.subtitles { chosen = language.isEmpty ? nil : d.subtitles.firstIndex { $0.language == language } }  // the list has changed
            details = d
        } }) {
            NavigationStack { IdentifyView(video: Unidentified(model.latest(item)), item: model.latest(item)) }.environment(model).tint(.zestBright).foregroundStyle(Color.zestInk).interactiveDismissDisabled()
        }
        .fullScreenCover(item: $playing) { p in
            if let c = model.client { PlayerScreen(client: c, now: p).environment(model) }
        }
    }
    private func play(_ from: Double) { playing = Playing(item: item, from: from, subtitle: chosen.flatMap { i in details.flatMap { $0.subtitles.indices.contains(i) ? (i, $0.subtitles[i].format) : nil } }) }
    private func mark(_ watched: Bool) { marking = true; Task { await model.setWatched(item, watched); marking = false } }
}
