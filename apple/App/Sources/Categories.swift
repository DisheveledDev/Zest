import SwiftUI
import ZestKit

/// One group of titles, such as a genre.
struct CategoryPage: Hashable { let kind: Categories.Kind, name: String }
extension Categories.Kind {
    var name: LocalizedStringResource { switch self { case .genre: "Genres"; case .actor: "Actors"; case .age: "Age ratings"; case .best: "Highest rated" } }
}

/// The Categories tab: a few large tiles instead of rows of posters.
struct CategoryHome: View {
    @Environment(AppModel.self) private var model
    var body: some View {
        TileGrid {
            ForEach(model.shelves) { s in
                CategoryTile(name: Text(verbatim: s.library.name), count: s.titles.count, title: s.titles.first { $0.first.artwork } ?? s.titles.first, value: s)
            }
            if let c = model.categories {
                ForEach([Categories.Kind.genre, .actor, .age], id: \.self) { k in
                    if let first = c.list(k).first { CategoryTile(name: Text(k.name), count: nil, title: model.title(first.item), value: k) }
                }
                if c.best > 0 { CategoryTile(name: Text(Categories.Kind.best.name), count: c.best, title: nil, value: CategoryPage(kind: .best, name: "")) }
            } else if model.loading, !model.shelves.isEmpty { ProgressView().accessibilityLabel(Text("Loading")).frame(maxWidth: .infinity, minHeight: 104) }
        }
    }
}
/// Every genre, actor or age rating.
struct CategoryList: View {
    @Environment(AppModel.self) private var model
    let kind: Categories.Kind
    var body: some View {
        Page(name: Text(kind.name)) {
            TileGrid {
                ForEach(model.categories?.list(kind) ?? []) { g in
                    CategoryTile(name: Text(verbatim: g.name), count: g.count, title: model.title(g.item), value: CategoryPage(kind: kind, name: g.name))
                }
            }
        }
    }
}
struct CategoryTitles: View {
    @Environment(AppModel.self) private var model
    let page: CategoryPage
    @State private var titles: [Title]?
    @State private var problem: LocalizedStringResource?
    @State private var round = 0
    var body: some View {
        Page(name: page.name.isEmpty ? Text(page.kind.name) : Text(verbatim: page.name)) {
            if let titles {
                if titles.isEmpty { ContentUnavailableView("Nothing here any more", systemImage: "film") }
                else {
                    CardGrid {
#if os(tvOS)
                        ForEach(titles) { TitleCardLink(title: $0) }
#else
                        ForEach(titles) { TitleTile(title: $0) }
#endif
                    }
                }
            } else if let problem {
                VStack(alignment: .leading, spacing: 16) { ProblemLabel(text: problem); Button("Try again") { round += 1 } }
            } else { ProgressView().accessibilityLabel(Text("Loading")).frame(maxWidth: .infinity).padding(.top, 60) }
        }
        .task(id: round) {
            guard titles == nil, let c = model.client else { return }
            problem = nil
            do { titles = try await c.category(page.kind, page.name).compactMap(model.title) }
            catch is CancellationError {} catch { if !Task.isCancelled { problem = AppModel.describe(error) } }
        }
    }
}

private struct Page<Content: View>: View {
    let name: Text
    @ViewBuilder let content: Content
    var body: some View {
        ScrollView {
#if os(tvOS)
            VStack(alignment: .leading, spacing: 40) { name.font(.zest(56, .largeTitle).weight(.medium)).accessibilityAddTraits(.isHeader); content }.frame(maxWidth: .infinity, alignment: .leading)
#else
            content.padding(16)
#endif
        }
#if os(tvOS)
        .scrollClipDisabled()
#else
        .navigationTitle(name)
#endif
        .background(Color.zestNavy)
    }
}
private struct TileGrid<Tiles: View>: View {
    @Environment(\.dynamicTypeSize) private var type
    @ViewBuilder let tiles: Tiles
    var body: some View {
#if os(tvOS)
        LazyVGrid(columns: Array(repeating: GridItem(.flexible(), spacing: 40), count: 4), spacing: 40) { tiles }.focusSection()
#else
        LazyVGrid(columns: [GridItem(.adaptive(minimum: type.isAccessibilitySize ? 280 : 160), spacing: 12)], spacing: 12) { tiles }
#endif
    }
}
/// A name to press, with a poster from inside at the side.
private struct CategoryTile<Value: Hashable>: View {
    @Environment(\.dynamicTypeSize) private var type
    let name: Text, count: Int?, title: Title?, value: Value
#if os(tvOS)
    private let height: CGFloat = 200, inset: CGFloat = 28, size: CGFloat = 34, small = Font.caption
#else
    private var height: CGFloat { type.isAccessibilitySize ? 150 : 104 }
    private let inset: CGFloat = 14, size: CGFloat = 18, small = Font.footnote
#endif
    var body: some View {
        NavigationLink(value: value) {
            HStack(spacing: 0) {
                VStack(alignment: .leading, spacing: 4) {
                    name.font(.zest(size, .headline).weight(.medium)).lineLimit(3).minimumScaleFactor(0.75).multilineTextAlignment(.leading)
                    if let count { Text("^[\(count) title](inflect: true)").font(small).foregroundStyle(Color.zestDim) }
                }
                .foregroundStyle(Color.zestInk).padding(inset).frame(maxWidth: .infinity, alignment: .leading)
                if let title { Poster(item: title.first, name: title.name, show: title.series).frame(width: height * 2 / 3, height: height) }
            }
            .frame(height: height).background(Color.zestSlate).clipShape(.rect(cornerRadius: 12)).contentShape(.rect)
        }
#if os(tvOS)
        .buttonStyle(.card)
#else
        .buttonStyle(.plain)
#endif
        .accessibilityElement(children: .combine).accessibilityIdentifier("category")
    }
}
extension View {
    func categoryPages() -> some View {
        navigationDestination(for: Categories.Kind.self) { CategoryList(kind: $0) }.navigationDestination(for: CategoryPage.self) { CategoryTitles(page: $0) }
    }
}

/// The languages and first tab that go with the profile. Servers up to 0.1.2 do not keep them, so there only subtitles can be chosen, for this device.
struct ProfileChoices: View {
    enum Part { case languages, layout }
    @Environment(AppModel.self) private var model
    let part: Part
    var body: some View {
        switch part {
        case .languages:
            if let sound = model.profile?.audio {
                Picker("Sound", selection: Binding { sound } set: { model.choose(audio: $0) }) {
                    Text("As the video comes").tag("")
                    ForEach(Preferences.languages(with: sound), id: \.code) { Text(verbatim: $0.name).tag($0.code) }
                }
                .pickerStyle(.navigationLink).accessibilityIdentifier("sound")
            }
            Picker("Subtitles", selection: Binding { model.subtitles } set: { model.choose(subtitles: $0) }) {
                Text("Off").tag("")
                ForEach(Preferences.languages(with: model.subtitles), id: \.code) { Text(verbatim: $0.name).tag($0.code) }
            }
            .pickerStyle(.navigationLink)
        case .layout:
            if let layout = model.profile?.layout {
                Picker("Open first", selection: Binding { layout } set: { model.choose(layout: $0) }) {
                    Text(model.usualLayout == "categories" ? "Server’s choice (Categories)" : "Server’s choice (Library)").tag("")
                    Text("Library").tag("library")
                    Text("Categories").tag("categories")
                }
                .pickerStyle(.navigationLink).accessibilityIdentifier("layout")
            }
        }
    }
}
