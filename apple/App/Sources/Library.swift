import ImageIO
import SwiftUI
import ZestKit

/// One tile: a film or video, or a whole series.
struct Title: Identifiable, Hashable {
    let name: String
    let episodes: [MediaItem]  // one item unless it is a series
    let series: Bool
    var id: String { (series ? "show-" : "") + first.id }
    var first: MediaItem { episodes[0] }
}
/// A library and its titles.
struct Shelf: Identifiable, Hashable {
    let library: Library
    let titles: [Title]
    var id: Int { library.id }

    static func make(_ libraries: [Library], _ items: [MediaItem]) -> [Shelf] {
        let byLibrary = Dictionary(grouping: items, by: \.library)
        return libraries.compactMap { l in
            guard let mine = byLibrary[l.id] else { return nil }
            var order: [String] = [], groups: [String: [MediaItem]] = [:]
            for i in mine {  // already sorted by the server
                let key = !i.show.isEmpty ? "s" + i.show.lowercased() : "i" + i.id
                if groups[key] == nil { order.append(key) }
                groups[key, default: []].append(i)
            }
            return Shelf(library: l, titles: order.map { k in
                let e = groups[k]!, series = k.hasPrefix("s")
                return Title(name: series ? e[0].show : e[0].title, episodes: e, series: series)
            })
        }
    }
}

/// One season of a series.
struct Season: Identifiable, Hashable {
    let show: String, number: Int
    let episodes: [MediaItem]
    var id: Int { number }
    /// Season 0 holds specials, or videos whose number is not known.
    var name: LocalizedStringResource { number > 0 ? "Season \(number)" : episodes.contains { $0.episode > 0 } ? "Specials" : "Not numbered" }
}

/// Everything that can be searched for, prepared once each time the library loads.
struct SearchIndex {
    private let titles: [(Title, SearchText)], episodes: [(MediaItem, SearchText, SearchText)]
    init(_ shelves: [Shelf]) {
        let all = shelves.flatMap(\.titles)
        titles = all.map { ($0, SearchText($0.name)) }
        episodes = all.filter(\.series).flatMap { t in t.episodes.map { ($0, SearchText($0.title), SearchText(t.name + " " + $0.title)) } }
    }
    func find(_ text: String) -> (titles: [Title], episodes: [MediaItem]) {
        let q = SearchText(text)
        func best<T>(_ found: [(T, Int)]) -> [T] { found.enumerated().sorted { ($0.element.1, $0.offset) < ($1.element.1, $1.offset) }.map(\.element.0) }
        let t = best(titles.compactMap { x in x.1.rank(q).map { (x.0, $0) } })
        let series = Set(t.filter(\.series).map(\.name))
        // “firefly shindig” finds the episode; “firefly” alone only finds the series.
        let e = episodes.compactMap { x in (x.1.rank(q) ?? (series.contains(x.0.show) ? nil : x.2.rank(q).map { $0 + 4 })).map { (x.0, $0) } }
        return (t, Array(best(e).prefix(50)))
    }
}

/// Posters, shrunk and kept in memory only, so nothing about the library is written to the device.
@MainActor final class PosterStore {
    private let cache = NSCache<NSString, UIImage>()
    private var loading: [String: Task<UIImage?, Never>] = [:]
    init() { cache.totalCostLimit = 96 << 20 }
    func clear() { cache.removeAllObjects(); loading.values.forEach { $0.cancel() }; loading = [:] }
    func cached(_ item: String, show: Bool) -> UIImage? { cache.object(forKey: (item + (show ? "s" : "")) as NSString) }
    func image(_ item: String, show: Bool, from client: ZestClient) async -> UIImage? {
        if let i = cached(item, show: show) { return i }
        let key = item + (show ? "s" : "")
        if let t = loading[key] { return await t.value }
        let t = Task.detached(priority: .utility) { () -> UIImage? in
            guard let d = try? await client.artwork(item, show: show) else { return nil }
            return smallPicture(d, longest: 720)
        }
        loading[key] = t
        let i = await t.value
        if loading[key] == t { loading[key] = nil; if let i { cache.setObject(i, forKey: key as NSString, cost: Int(i.size.width * i.size.height * 4)) } }
        return i
    }
}

/// Nil for anything of an absurd size: a small file can unpack to gigabytes, and iOS would then close the app.
nonisolated func smallPicture(_ d: Data, longest: Int) -> UIImage? {
    let plain = [kCGImageSourceShouldCache: false] as CFDictionary
    guard let s = CGImageSourceCreateWithData(d as CFData, plain), let about = CGImageSourceCopyPropertiesAtIndex(s, 0, plain) as? [CFString: Any],
          let w = about[kCGImagePropertyPixelWidth] as? Int, let h = about[kCGImagePropertyPixelHeight] as? Int, w > 0, h > 0, w <= 20_000, h <= 20_000, w * h <= 50_000_000 else { return nil }
    let o: [CFString: Any] = [kCGImageSourceCreateThumbnailFromImageAlways: true, kCGImageSourceCreateThumbnailWithTransform: true, kCGImageSourceShouldCacheImmediately: true, kCGImageSourceThumbnailMaxPixelSize: longest]
    return CGImageSourceCreateThumbnailAtIndex(s, 0, o as CFDictionary).map { UIImage(cgImage: $0) }
}

/// Decorative: the title is always written beside it.
struct Poster: View {
    @Environment(AppModel.self) private var model
    let item: MediaItem, name: String
    var show = false
    @State private var image: UIImage?
    @State private var loading = false
    var body: some View {
        Color.zestSlate.aspectRatio(2 / 3, contentMode: .fit)
            .overlay {
                if let i = image ?? model.posters.cached(item.id, show: show) { Image(uiImage: i).resizable().scaledToFill() }
                else { TitleCard(name: name).overlay(alignment: .bottomTrailing) { if loading { ProgressView().padding(10) } } }
            }
            .clipShape(.rect(cornerRadius: 12)).accessibilityHidden(true)
            .task(id: "\(item.id) \(item.artwork) \(model.posterRound)") {
                guard item.artwork || show, let c = model.client else { return }
                let slow = Task { try? await Task.sleep(for: .milliseconds(400)); if !Task.isCancelled { loading = true } }  // most arrive sooner
                defer { slow.cancel(); loading = false }
                if let i = await model.posters.image(item.id, show: show, from: c) { image = i }
            }
    }
}

/// Stands in for a poster: the title, set on a colour of its own.
private struct TitleCard: View {
    let name: String
    private static let inks: [(UInt32, UInt32)] = [(0x1f4e5f, 0x12283a), (0x6b3a2a, 0x2c1a22), (0x3d5a45, 0x182a2b), (0x5b3b57, 0x231a35), (0x3a4a78, 0x181f3e), (0x6a5227, 0x2b2320)]
    var body: some View {
        let c = Self.inks[name.unicodeScalars.reduce(0) { ($0 &* 31 &+ Int($1.value)) & 0xffff } % Self.inks.count]  // always the same one for a title
        GeometryReader { g in
            Text(verbatim: name).font(.custom("Space Grotesk", fixedSize: g.size.width * 0.15).weight(.medium)).lineSpacing(-1).lineLimit(5).minimumScaleFactor(0.6).multilineTextAlignment(.leading)
                .foregroundStyle(Color.zestInk.opacity(0.92)).padding(g.size.width * 0.1).frame(width: g.size.width, height: g.size.height, alignment: .topLeading)
                .background(LinearGradient(colors: [Color(hex: c.0), Color(hex: c.1)], startPoint: .topLeading, endPoint: .bottomTrailing))
        }
    }
}
/// The words under a poster. They always take the same room, so every card is the same size.
struct CardText<Detail: View>: View {
    let name: String
    @ViewBuilder let detail: Detail
    var body: some View {
        VStack(alignment: .leading, spacing: 3) { Text(verbatim: " \n ").font(.subheadline.weight(.semibold)); Text(verbatim: " ").font(.footnote) }  // the most it can need
            .hidden().accessibilityHidden(true).frame(maxWidth: .infinity, alignment: .leading)
            .overlay(alignment: .topLeading) {
                VStack(alignment: .leading, spacing: 3) {
                    Text(verbatim: name).font(.subheadline.weight(.semibold)).lineLimit(2).multilineTextAlignment(.leading)
                    detail.font(.footnote).foregroundStyle(Color.zestDim).lineLimit(1)
                }
            }
    }
}
/// Cards in as many equal columns as fit.
struct CardGrid<Cards: View>: View {
    @Environment(\.dynamicTypeSize) private var type
    @ViewBuilder let cards: Cards
    var body: some View { LazyVGrid(columns: [GridItem(.adaptive(minimum: type.isAccessibilitySize ? 150 : 104, maximum: 190), spacing: 14, alignment: .top)], spacing: 22) { cards } }
}
struct TitleTile: View {
    let title: Title
    var body: some View {
        NavigationLink(value: title) {
            VStack(alignment: .leading, spacing: 3) {
                Poster(item: title.first, name: title.name, show: title.series).fixedSize(horizontal: false, vertical: true).padding(.bottom, 5)
                CardText(name: title.name) { if title.series { Text("^[\(title.episodes.count) episode](inflect: true)") } else { Text(verbatim: title.first.year > 0 ? String(title.first.year) : " ") } }
            }
            .contentShape(.rect)
        }
        .buttonStyle(.plain).accessibilityElement(children: .combine).accessibilityIdentifier("item")
    }
}
struct TitleRow: View {
    let title: Title
    var body: some View {
        NavigationLink(value: title) {
            HStack(spacing: 14) {
                VStack(alignment: .leading, spacing: 2) {
                    Text(verbatim: title.name).font(.body.weight(.medium)).multilineTextAlignment(.leading)
                    if !title.first.folder.isEmpty { Text(verbatim: title.first.folder).font(.subheadline).foregroundStyle(Color.zestDim).lineLimit(1) }
                }
                Spacer(minLength: 0)
                Image(systemName: "chevron.right").font(.footnote.weight(.semibold)).foregroundStyle(Color.zestDim).accessibilityHidden(true)
            }
            .frame(minHeight: 52).contentShape(.rect)
        }
        .buttonStyle(.plain).accessibilityIdentifier("item")
    }
}

/// Every title in a library. Home videos rarely have posters, so they are listed by name.
struct ShelfGrid: View {
    let shelf: Shelf
    var body: some View {
        if shelf.library.type == .home {
            LazyVStack(spacing: 0) { ForEach(shelf.titles) { TitleRow(title: $0); Divider().overlay(Color.zestDim.opacity(0.2)) } }
        } else {
            CardGrid { ForEach(shelf.titles) { TitleTile(title: $0) } }
        }
    }
}

struct LibraryView: View {
    @Environment(AppModel.self) private var model
    @Environment(\.dynamicTypeSize) private var type
    @State private var settings = false
    @State private var query = ""
    private var searching: Bool { !query.trimmingCharacters(in: .whitespaces).isEmpty }
    var body: some View {
        NavigationStack {
            ScrollView {
                if searching { SearchResults(query: query) } else {
                LazyVStack(alignment: .leading, spacing: 24) {
                    if let p = model.problem { ProblemLabel(text: p).padding(.horizontal, 16) }
                    if model.unidentified > 0 { NeedsIdentifyingRow().padding(.horizontal, 16) }
                    if !model.going.isEmpty { going }
                    if model.shelves.count == 1 { ShelfGrid(shelf: model.shelves[0]).padding(.horizontal, 16) }
                    else { ForEach(model.shelves) { section($0) } }
                }
                .padding(.vertical, 12)
                }
            }
            .background(Color.zestNavy)
            .searchable(text: $query, prompt: Text("Films, series and episodes")).autocorrectionDisabled()
            .overlay {
                if !searching, model.shelves.isEmpty, model.problem == nil {
                    if model.loading { Working(text: model.profile == nil ? "Connecting" : "Loading your library") } else { ContentUnavailableView("No videos yet", systemImage: "film", description: Text("Add a library in your server’s web admin. MP4 and MOV videos will appear here.")) }
                }
            }
            .navigationTitle(model.shelves.count == 1 ? Text(verbatim: model.shelves[0].library.name) : Text("Library"))
            .navigationDestination(for: Title.self) { t in if t.series { SeriesView(title: t) } else { DetailsView(item: t.first) } }
            .navigationDestination(for: Season.self) { SeasonView(season: $0) }
            .navigationDestination(for: MediaItem.self) { DetailsView(item: $0) }
            .navigationDestination(for: NeedsIdentifying.self) { _ in NeedsIdentifyingView() }
            .navigationDestination(for: Unidentified.self) { IdentifyView(video: $0) }
            .navigationDestination(for: Shelf.self) { s in
                ScrollView { ShelfGrid(shelf: s).padding(16) }.background(Color.zestNavy).navigationTitle(Text(verbatim: s.library.name))
            }
            .refreshable { await model.refresh() }.task { if model.shelves.isEmpty { await model.refresh() } }
            .toolbar {
                if model.loading, !model.shelves.isEmpty { ToolbarItem(placement: .topBarTrailing) { ProgressView().accessibilityLabel(Text("Loading your library")) }.sharedBackgroundVisibility(.hidden) }
                ToolbarItem(placement: .topBarTrailing) {
                    Menu("Options", systemImage: "ellipsis") {
                        if let p = model.profile, model.profiles.count > 1 { Section { Button("Switch profile", systemImage: "person.2") { Task { await model.switchProfile() } } } header: { Text(verbatim: p.name) } }
                        if model.servers.count > 1 {
                            Picker("Server", selection: Binding { model.server?.id } set: { id in if id != model.server?.id, let s = model.servers.first(where: { $0.id == id }) { model.open(s) } }) {
                                ForEach(model.servers) { Text(verbatim: $0.label).tag(Data?.some($0.id)) }
                            }
                        }
                        Button("Settings", systemImage: "gearshape") { settings = true }
                    }
                }
            }
            .sheet(isPresented: $settings) { SettingsView() }
        }
    }
    private var going: some View {
        VStack(alignment: .leading, spacing: 6) {
            Text("Continue watching").font(.zest(22, .title2).weight(.medium)).accessibilityAddTraits(.isHeader).frame(minHeight: 44).padding(.horizontal, 16)
            ScrollView(.horizontal) {
                HStack(alignment: .top, spacing: 14) { ForEach(model.going) { ContinueTile(item: $0).frame(width: type.isAccessibilitySize ? 180 : 124) } }.padding(.horizontal, 16)
            }
            .scrollIndicators(.hidden)
        }
    }
    @ViewBuilder private func section(_ s: Shelf) -> some View {
        let home = s.library.type == .home, limit = home ? 4 : 15
        VStack(alignment: .leading, spacing: 6) {
            HStack(alignment: .firstTextBaseline) {
                Text(verbatim: s.library.name).font(.zest(22, .title2).weight(.medium)).accessibilityAddTraits(.isHeader)
                Spacer()
                if s.titles.count > (home ? limit : 3) { NavigationLink("See all", value: s).font(.callout).foregroundStyle(Color.zestBright).frame(minHeight: 44).contentShape(.rect).accessibilityLabel(Text("See all in \(s.library.name)")) }
            }
            .frame(minHeight: 44).padding(.horizontal, 16)
            if home { ShelfGrid(shelf: Shelf(library: s.library, titles: Array(s.titles.prefix(limit)))).padding(.horizontal, 16) }
            else {
                ScrollView(.horizontal) {
                    HStack(alignment: .top, spacing: 14) { ForEach(s.titles.prefix(limit)) { TitleTile(title: $0).frame(width: type.isAccessibilitySize ? 180 : 124) } }.padding(.horizontal, 16)
                }
                .scrollIndicators(.hidden)
            }
        }
    }
}

struct SearchResults: View {
    @Environment(AppModel.self) private var model
    let query: String
    var body: some View {
        let found = model.index.find(query)
        LazyVStack(alignment: .leading, spacing: 28) {
            if !found.titles.isEmpty { CardGrid { ForEach(found.titles) { TitleTile(title: $0) } } }
            if !found.episodes.isEmpty {
                VStack(alignment: .leading, spacing: 4) {
                    Text("Episodes").font(.zest(22, .title2).weight(.medium)).accessibilityAddTraits(.isHeader)
                    ForEach(found.episodes) { e in EpisodeRow(episode: e, show: true); Divider().overlay(Color.zestDim.opacity(0.2)) }
                }
            }
            if found.titles.isEmpty, found.episodes.isEmpty { ContentUnavailableView.search(text: query).padding(.top, 40) }
        }
        .padding(16)
    }
}
