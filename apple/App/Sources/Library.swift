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
    /// In order, with anything not numbered last.
    var seasons: [Season] { Dictionary(grouping: episodes, by: \.season).sorted { ($0.key == 0 ? Int.max : $0.key) < ($1.key == 0 ? Int.max : $1.key) }.map { Season(show: name, number: $0.key, episodes: $0.value) } }
}
/// A series opened from one of its episodes.
struct EpisodeList: Hashable { let title: Title, current: MediaItem }
/// An episode opened from the list of its season, which going back returns to.
struct ListedEpisode: Hashable { let item: MediaItem }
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
    func cached(_ item: String, show: Bool, version: String = "") -> UIImage? { cache.object(forKey: (item + (show ? "s" : "") + version) as NSString) }
    func image(_ item: String, show: Bool, version: String = "", from client: ZestClient) async -> UIImage? {
        if let i = cached(item, show: show, version: version) { return i }
        let key = item + (show ? "s" : "") + version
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
