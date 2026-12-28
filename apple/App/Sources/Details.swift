import SwiftUI
import ZestKit

struct SeriesView: View {
    @Environment(AppModel.self) private var model
    let title: Title
    @State private var details: MediaDetails?
    var body: some View {
        let seasons = Dictionary(grouping: title.episodes, by: \.season).sorted { $0.key < $1.key }
        ScrollView {
            VStack(alignment: .leading, spacing: 28) {
                HStack(alignment: .top, spacing: 18) {
                    Poster(item: title.first, name: title.name, show: true).frame(width: 124)
                    VStack(alignment: .leading, spacing: 8) {
                        Text(verbatim: title.name).font(.zest(28).weight(.medium)).accessibilityAddTraits(.isHeader)
                        Text("\(title.episodes.count) episodes").foregroundStyle(Color.zestDim)
                        if let d = details { Facts(year: title.first.year, details: d, rating: false) }
                    }
                }
                if let s = details?.show_summary, !s.isEmpty { Text(verbatim: s).lineSpacing(3) }
                ForEach(seasons, id: \.key) { number, episodes in
                    VStack(alignment: .leading, spacing: 4) {
                        Group { if number > 0 { Text("Season \(number)") } else { Text("Specials") } }.font(.zest(22, .title2).weight(.medium)).accessibilityAddTraits(.isHeader)
                        ForEach(episodes) { e in
                            NavigationLink(value: e) {
                                HStack(alignment: .firstTextBaseline, spacing: 14) {
                                    Text(verbatim: e.episode > 0 ? e.episodes : "").monospacedDigit().foregroundStyle(Color.zestDim).frame(minWidth: 24, alignment: .leading)
                                    Text(verbatim: e.title).multilineTextAlignment(.leading)
                                    Spacer(minLength: 0)
                                    if model.latest(e).watched == true { WatchedMark() }
                                    Image(systemName: "chevron.right").font(.footnote.weight(.semibold)).foregroundStyle(Color.zestDim).accessibilityHidden(true)
                                }
                                .frame(minHeight: 48).contentShape(.rect)
                            }
                            .buttonStyle(.plain).accessibilityIdentifier("episode")
                            Divider().overlay(Color.zestDim.opacity(0.2))
                        }
                    }
                }
                if details?.credit == true { Credit() }
            }
            .padding(16).frame(maxWidth: 720, alignment: .leading).frame(maxWidth: .infinity)
        }
        .background(Color.zestNavy).navigationBarTitleDisplayMode(.inline)
        .task { details = try? await model.client?.details(title.first.id) }  // the page is still useful without it
    }
}

/// Year, age rating and score, in one line where it fits.
private struct Facts: View {
    let year: Int, details: MediaDetails
    var rating = true
    var body: some View {
        VStack(alignment: .leading, spacing: 4) {
            Text(verbatim: [year > 0 ? String(year) : "", details.certificate].filter { !$0.isEmpty }.joined(separator: ", "))
            if rating, details.rating > 0 {
                Label { Text(verbatim: details.rating.formatted(.number.precision(.fractionLength(1)))) } icon: { Image(systemName: "star.fill").foregroundStyle(Color.zestOrange) }
                    .accessibilityElement(children: .ignore).accessibilityLabel(Text("Rated \(details.rating.formatted(.number.precision(.fractionLength(1)))) out of 10"))
            }
            if !details.genres.isEmpty { Text(verbatim: details.genres.joined(separator: ", ")) }
        }
        .foregroundStyle(Color.zestDim)
    }
}
private struct Credit: View {
    var body: some View { Text("Film and TV details from OMDb (omdbapi.com), licensed CC BY-NC 4.0, reformatted by Zest.").font(.footnote).foregroundStyle(Color.zestDim) }
}

struct DetailsView: View {
    @Environment(AppModel.self) private var model
    @AppStorage("subtitleLanguage") private var language = ""  // remembered for the next video; empty means off
    let item: MediaItem
    @State private var details: MediaDetails?
    @State private var problem: LocalizedStringResource?
    @State private var chosen: Int?
    @State private var playing = false
    @State private var from = 0.0
    var body: some View {
        let now = model.latest(item)
        ScrollView {
            VStack(alignment: .leading, spacing: 24) {
                HStack(alignment: .top, spacing: 18) {
                    Poster(item: item, name: item.title).frame(width: 124)
                    VStack(alignment: .leading, spacing: 8) {
                        if !item.show.isEmpty { Text(verbatim: item.show).foregroundStyle(Color.zestDim) }
                        Text(verbatim: item.title).font(.zest(28).weight(.medium)).accessibilityAddTraits(.isHeader)
                        if item.episode > 0 { Text(item.last ?? 0 > 0 ? "Season \(item.season), episodes \(item.episodes)" : "Season \(item.season), episode \(item.episode)").foregroundStyle(Color.zestDim) }
                        if let details { Facts(year: item.year, details: details) }
                        if now.watched == true { HStack(spacing: 6) { WatchedMark().accessibilityHidden(true); Text("Watched") }.foregroundStyle(Color.zestDim) }
                    }
                }
                if let problem { ProblemLabel(text: problem) }
                VStack(spacing: 6) {
                    if let f = now.fraction { ProgressBar(fraction: f).padding(.bottom, 8) }
                    Button { from = now.resume ?? 0; playing = true } label: {
                        Label { if let at = now.resume { Text("Resume from \(Duration.seconds(at).formatted(.time(pattern: at < 3600 ? .minuteSecond : .hourMinuteSecond)))") } else { Text("Play") } } icon: { Image(systemName: "play.fill") }
                    }
                    .buttonStyle(ZestButton()).accessibilityIdentifier("play")
                    if now.resume != nil {
                        Button("Play from the start") { from = 0; playing = true }.foregroundStyle(Color.zestBright).frame(maxWidth: .infinity, minHeight: 44).contentShape(.rect)
                    }
                    if let subs = details?.subtitles, !subs.isEmpty {
                        Menu {
                            Picker("Subtitles", selection: $chosen) {
                                Text("Off").tag(Int?.none)
                                ForEach(subs.indices, id: \.self) { Text(verbatim: name(subs, $0)).tag(Int?.some($0)) }
                            }
                        } label: {
                            HStack(spacing: 8) {
                                Image(systemName: "captions.bubble")
                                if let chosen { Text("Subtitles: \(name(subs, chosen))") } else { Text("Subtitles: Off") }
                                Image(systemName: "chevron.up.chevron.down").font(.footnote)
                            }
                            .foregroundStyle(Color.zestBright).frame(maxWidth: .infinity, minHeight: 44).contentShape(.rect)
                        }
                        .accessibilityIdentifier("subtitles")
                    }
                }
                if let details {
                    if !details.summary.isEmpty { Text(verbatim: details.summary).lineSpacing(3) }
                    if !details.cast.isEmpty {
                        VStack(alignment: .leading, spacing: 4) {
                            Text("Cast").font(.zest(20, .title3).weight(.medium)).accessibilityAddTraits(.isHeader)
                            Text(verbatim: details.cast.prefix(12).joined(separator: ", ")).foregroundStyle(Color.zestDim)
                        }
                    }
                    if details.credit { Credit() }
                }
            }
            .padding(16).frame(maxWidth: 720, alignment: .leading).frame(maxWidth: .infinity)
        }
        .background(Color.zestNavy).navigationBarTitleDisplayMode(.inline)
        .toolbar {
            if model.profile?.history == true || model.profile?.unlimited == true {
                Menu("Video options", systemImage: "ellipsis") {
                    if model.profile?.history == true {
                    if now.watched != true { Button("Mark as watched", systemImage: "checkmark") { Task { await model.setWatched(item, true) } } }
                    if now.watched == true || now.resume != nil { Button("Mark as not started", systemImage: "arrow.counterclockwise") { Task { await model.setWatched(item, false) } } }
                    }
                    if model.profile?.unlimited == true { NavigationLink(value: Unidentified(item)) { Label("Fix identification", systemImage: "questionmark.folder") } }
                }
            }
        }
        .task {
            guard details == nil, let c = model.client else { return }
            do {
                let d = try await c.details(item.id)
                chosen = language.isEmpty ? nil : d.subtitles.firstIndex { $0.language == language }
                details = d
            } catch is CancellationError {} catch { if !Task.isCancelled { problem = AppModel.describe(error) } }
        }
        .onChange(of: chosen) { if let subs = details?.subtitles { language = chosen.map { subs[$0].language } ?? "" } }
        .fullScreenCover(isPresented: $playing) {
            if let c = model.client { PlayerScreen(client: c, item: item, from: from, subtitle: chosen.flatMap { i in details.map { (i, $0.subtitles[i].format) } }) }
        }
    }
    /// "English", or "English 2" when there are several.
    private func name(_ subs: [MediaDetails.Subtitle], _ i: Int) -> String {
        let l = subs[i].language, same = subs[..<i].filter { $0.language == l && $0.kind == subs[i].kind }.count
        let n = l == "und" ? String(localized: "Unknown language") : Locale.current.localizedString(forLanguageCode: l)?.capitalized(with: .current) ?? l
        let full = switch subs[i].kind { case "forced": String(localized: "\(n), foreign dialogue only"); case "sdh": String(localized: "\(n), with sounds described"); default: n }
        return same == 0 ? full : "\(full) \(same + 1)"
    }
}
