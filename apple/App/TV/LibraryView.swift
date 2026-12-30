import SwiftUI
import ZestKit

/// A picture that lifts when the remote is on it, with the words underneath.
struct Card<Detail: View>: View {
    static var width: CGFloat { 250 }
    let item: MediaItem, name: String, show: Bool
    @ViewBuilder let detail: Detail
    var body: some View {
        Poster(item: item, name: name, show: show).frame(width: Self.width)
            .overlay(alignment: .bottom) { if let f = item.fraction { ProgressBar(fraction: f).padding(14) } }
            .hoverEffect(.highlight)
        CardText(name: name) { detail }.frame(width: Self.width)
    }
}
struct TitleCardLink: View {
    let title: Title
    var body: some View {
        NavigationLink(value: title) {
            Card(item: title.first, name: title.name, show: title.series) { if title.series { Text("^[\(title.episodes.count) episode](inflect: true)") } else { Text(verbatim: title.first.year > 0 ? String(title.first.year) : " ") } }
        }
        .buttonStyle(.borderless).accessibilityElement(children: .combine).accessibilityIdentifier("item")
    }
}
struct VideoCardLink: View {
    let item: MediaItem
    var body: some View {
        NavigationLink(value: item) {
            Card(item: item, name: item.show.isEmpty ? item.title : item.show, show: !item.show.isEmpty) {
                HStack(spacing: 12) {
                    if item.episode > 0 { Text("S\(item.season) E\(item.episodes)").accessibilityLabel(Text("Season \(item.season), episode \(item.episode)")) }
                    if let m = item.minutesLeft { Text("\(m) min left") } else if item.episode == 0 { Text(verbatim: " ") }
                }
            }
        }
        .buttonStyle(.borderless).accessibilityElement(children: .combine).accessibilityIdentifier("continue")
    }
}
struct CardRow<Cards: View>: View {
    let name: Text
    @ViewBuilder let cards: Cards
    var body: some View {
        VStack(alignment: .leading, spacing: 10) {
            name.font(.zest(40, .title2).weight(.medium)).accessibilityAddTraits(.isHeader)
            ScrollView(.horizontal) { LazyHStack(alignment: .top, spacing: 44) { cards }.padding(.vertical, 24) }.scrollClipDisabled().scrollIndicators(.hidden)
        }
        .focusSection()
    }
}
struct CardGrid<Cards: View>: View {
    @ViewBuilder let cards: Cards
    var body: some View { LazyVGrid(columns: Array(repeating: GridItem(.fixed(Card<EmptyView>.width), spacing: 44, alignment: .top), count: 6), alignment: .leading, spacing: 50) { cards } }
}

struct LibraryView: View {
    @Environment(AppModel.self) private var model
    @Environment(\.scenePhase) private var phase
    @State private var query = ""
    var body: some View {
        @Bindable var model = model
        NavigationStack {
            TabView(selection: $model.tab) {
                Tab("Library", systemImage: "film", value: AppModel.HomeTab.library) { home { rows } }
                if model.hasCategories { Tab("Categories", systemImage: "square.grid.2x2", value: AppModel.HomeTab.categories) { home { CategoryHome() } } }
                Tab("Search", systemImage: "magnifyingglass", value: AppModel.HomeTab.search, role: .search) { search }
                Tab("Settings", systemImage: "gearshape", value: AppModel.HomeTab.settings) { SettingsView() }
            }
            .background(Color.zestNavy)
            .categoryPages()
            .navigationDestination(for: Title.self) { t in if t.series { SeriesView(title: t) } else { DetailsView(item: t.first) } }
            .navigationDestination(for: MediaItem.self) { DetailsView(item: $0) }
            .navigationDestination(for: ListedEpisode.self) { DetailsView(item: $0.item, listed: true) }
            .navigationDestination(for: EpisodeList.self) { SeriesView(title: $0.title, current: $0.current) }
            .navigationDestination(for: Shelf.self) { s in
                ScrollView {
                    VStack(alignment: .leading, spacing: 40) {
                        Text(verbatim: s.library.name).font(.zest(56, .largeTitle).weight(.medium)).accessibilityAddTraits(.isHeader)
                        CardGrid { ForEach(s.titles) { TitleCardLink(title: $0) } }
                    }
                    .frame(maxWidth: .infinity, alignment: .leading)
                }
                .scrollClipDisabled().background(Color.zestNavy)
            }
        }
        .task(id: phase) { if phase == .active { await model.refresh() } }  // there is no pulling down on a TV
    }
    @ViewBuilder private var rows: some View {
        if !model.going.isEmpty { CardRow(name: Text("Continue watching")) { ForEach(model.going) { VideoCardLink(item: $0) } } }
        ForEach(model.shelves) { s in
            CardRow(name: Text(verbatim: s.library.name)) {
                ForEach(s.titles.prefix(20)) { TitleCardLink(title: $0) }
                if s.titles.count > 20 {
                    NavigationLink(value: s) {
                        Text("See all").font(.zest(34).weight(.medium)).foregroundStyle(Color.zestInk).frame(width: 250, height: 375).background(Color.zestSlate, in: .rect(cornerRadius: 12)).hoverEffect(.highlight)
                    }
                    .buttonStyle(.borderless).accessibilityLabel(Text("See all in \(s.library.name)"))
                }
            }
        }
    }
    private func home(@ViewBuilder _ content: () -> some View) -> some View {
        ScrollView {
            LazyVStack(alignment: .leading, spacing: 40) {
                if let p = model.problem {
                    ProblemLabel(text: p)
                    Button("Try again") { Task { await model.refresh() } }.buttonStyle(ZestButton(wide: false))
                }
                content()
            }
            .frame(maxWidth: .infinity, alignment: .leading)
        }
        .scrollClipDisabled()
        .overlay {
            if model.shelves.isEmpty, model.problem == nil {
                if model.loading { Working(text: model.profile == nil ? "Connecting" : "Loading your library") } else { ContentUnavailableView("No videos yet", systemImage: "film", description: Text("Add a library in your server’s web admin. MP4 and MOV videos will appear here.")) }
            }
        }
    }
    private var search: some View {
        ScrollView {
            if !query.trimmingCharacters(in: .whitespaces).isEmpty {
                let found = model.index.find(query)
                VStack(alignment: .leading, spacing: 50) {
                    if !found.titles.isEmpty { CardGrid { ForEach(found.titles.prefix(60)) { TitleCardLink(title: $0) } } }
                    if !found.episodes.isEmpty {
                        VStack(alignment: .leading, spacing: 20) {
                            Text("Episodes").font(.zest(40, .title2).weight(.medium)).accessibilityAddTraits(.isHeader)
                            ForEach(found.episodes) { EpisodeButton(episode: $0, show: true) }
                        }
                    }
                    if found.titles.isEmpty, found.episodes.isEmpty { ContentUnavailableView.search(text: query) }
                }
                .frame(maxWidth: .infinity, alignment: .leading)
            }
        }
        .scrollClipDisabled()
        .searchable(text: $query, prompt: Text("Films, series and episodes"))
    }
}
