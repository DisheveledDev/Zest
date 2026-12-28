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
            guard let d = try? await client.artwork(item, show: show), let s = CGImageSourceCreateWithData(d as CFData, [kCGImageSourceShouldCache: false] as CFDictionary) else { return nil }
            let o: [CFString: Any] = [kCGImageSourceCreateThumbnailFromImageAlways: true, kCGImageSourceCreateThumbnailWithTransform: true, kCGImageSourceShouldCacheImmediately: true, kCGImageSourceThumbnailMaxPixelSize: 720]
            return CGImageSourceCreateThumbnailAtIndex(s, 0, o as CFDictionary).map { UIImage(cgImage: $0) }
        }
        loading[key] = t
        let i = await t.value
        if loading[key] == t { loading[key] = nil; if let i { cache.setObject(i, forKey: key as NSString, cost: Int(i.size.width * i.size.height * 4)) } }
        return i
    }
}

/// Decorative: the title is always written beside it.
struct Poster: View {
    @Environment(AppModel.self) private var model
    let item: MediaItem, name: String
    var show = false
    @State private var image: UIImage?
    var body: some View {
        Color.zestSlate.aspectRatio(2 / 3, contentMode: .fit)
            .overlay {
                if let i = image ?? model.posters.cached(item.id, show: show) { Image(uiImage: i).resizable().scaledToFill() }
                else { Text(verbatim: String(name.prefix(1))).font(.zest(48, .largeTitle).weight(.medium)).foregroundStyle(Color.zestDim) }
            }
            .clipShape(.rect(cornerRadius: 12)).accessibilityHidden(true)
            .task(id: item.id) {
                image = nil
                guard item.artwork || show, let c = model.client else { return }
                image = await model.posters.image(item.id, show: show, from: c)
            }
    }
}

struct TitleTile: View {
    let title: Title
    var body: some View {
        NavigationLink(value: title) {
            VStack(alignment: .leading, spacing: 3) {
                Poster(item: title.first, name: title.name, show: title.series).fixedSize(horizontal: false, vertical: true).padding(.bottom, 5)
                Text(verbatim: title.name).font(.subheadline.weight(.semibold)).lineLimit(2).multilineTextAlignment(.leading)
                if title.series { Text("\(title.episodes.count) episodes").font(.footnote).foregroundStyle(Color.zestDim) }
                else if title.first.year > 0 { Text(verbatim: String(title.first.year)).font(.footnote).foregroundStyle(Color.zestDim) }
            }
            .frame(maxHeight: .infinity, alignment: .top).contentShape(.rect)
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
    @Environment(\.dynamicTypeSize) private var type
    let shelf: Shelf
    var body: some View {
        if shelf.library.type == .home {
            LazyVStack(spacing: 0) { ForEach(shelf.titles) { TitleRow(title: $0); Divider().overlay(Color.zestDim.opacity(0.2)) } }
        } else {
            LazyVGrid(columns: [GridItem(.adaptive(minimum: type.isAccessibilitySize ? 150 : 104, maximum: 190), spacing: 14, alignment: .top)], spacing: 22) { ForEach(shelf.titles) { TitleTile(title: $0) } }
        }
    }
}

struct LibraryView: View {
    @Environment(AppModel.self) private var model
    @Environment(\.dynamicTypeSize) private var type
    @State private var confirming = false
    var body: some View {
        NavigationStack {
            ScrollView {
                LazyVStack(alignment: .leading, spacing: 24) {
                    if let p = model.problem { ProblemLabel(text: p).padding(.horizontal, 16) }
                    if model.unidentified > 0 { NeedsIdentifyingRow().padding(.horizontal, 16) }
                    if !model.going.isEmpty { going }
                    if model.shelves.count == 1 { ShelfGrid(shelf: model.shelves[0]).padding(.horizontal, 16) }
                    else { ForEach(model.shelves) { section($0) } }
                }
                .padding(.vertical, 12)
            }
            .background(Color.zestNavy)
            .overlay {
                if model.shelves.isEmpty, model.problem == nil {
                    if model.loading { ProgressView() } else { ContentUnavailableView("No videos yet", systemImage: "film", description: Text("Add a library in your server’s web admin. MP4 and MOV videos will appear here.")) }
                }
            }
            .navigationTitle(model.shelves.count == 1 ? Text(verbatim: model.shelves[0].library.name) : Text("Library"))
            .navigationDestination(for: Title.self) { t in if t.series { SeriesView(title: t) } else { DetailsView(item: t.first) } }
            .navigationDestination(for: MediaItem.self) { DetailsView(item: $0) }
            .navigationDestination(for: NeedsIdentifying.self) { _ in NeedsIdentifyingView() }
            .navigationDestination(for: Unidentified.self) { IdentifyView(video: $0) }
            .navigationDestination(for: Shelf.self) { s in
                ScrollView { ShelfGrid(shelf: s).padding(16) }.background(Color.zestNavy).navigationTitle(Text(verbatim: s.library.name))
            }
            .refreshable { await model.refresh() }.task { if model.shelves.isEmpty { await model.refresh() } }
            .toolbar { Menu("Server options", systemImage: "ellipsis") {
                if let p = model.profile, model.profiles.count > 1 { Section { Button("Switch profile", systemImage: "person.2") { Task { await model.switchProfile() } } } header: { Text(verbatim: p.name) } }
                Button("Forget server", systemImage: "trash", role: .destructive) { confirming = true } } }
            .confirmationDialog("Forget this server?", isPresented: $confirming, titleVisibility: .visible) {
                Button("Forget server", role: .destructive) { model.forget() }
            } message: { Text("You’ll need your email and private code to pair again.") }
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
