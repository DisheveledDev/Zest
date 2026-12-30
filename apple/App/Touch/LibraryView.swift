import SwiftUI
import ZestKit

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
                    if model.tab == .categories { CategoryHome().padding(.horizontal, 16) }
                    else {
                        if model.unidentified > 0 { NeedsIdentifyingRow().padding(.horizontal, 16) }
                        if !model.going.isEmpty { going }
                        if model.shelves.count == 1 { ShelfGrid(shelf: model.shelves[0]).padding(.horizontal, 16) }
                        else { ForEach(model.shelves) { section($0) } }
                    }
                }
                .padding(.vertical, 12)
                }
            }
            .id(model.tab)  // each starts at its top
            .background(Color.zestNavy)
            .searchable(text: $query, prompt: Text("Films, series and episodes")).autocorrectionDisabled()
            .overlay {
                if !searching, model.shelves.isEmpty, model.problem == nil {
                    if model.loading { Working(text: model.profile == nil ? "Connecting" : "Loading your library") } else { ContentUnavailableView("No videos yet", systemImage: "film", description: Text("Add a library in your server’s web admin. MP4 and MOV videos will appear here.")) }
                }
            }
            .categoryPages()
            .navigationTitle(model.tab == .categories ? Text("Categories") : Text("Library")).navigationBarTitleDisplayMode(model.hasCategories ? .inline : .large)
            .navigationDestination(for: Title.self) { t in if t.series { SeriesView(title: t) } else { DetailsView(item: t.first) } }
            .navigationDestination(for: Season.self) { SeasonView(season: $0) }
            .navigationDestination(for: MediaItem.self) { DetailsView(item: $0) }
            .navigationDestination(for: ListedEpisode.self) { DetailsView(item: $0.item, listed: true) }
            .navigationDestination(for: EpisodeList.self) { l in if let s = l.title.seasons.first(where: { $0.episodes.contains { $0.id == l.current.id } }) { SeasonView(season: s, current: l.current) } }
            .navigationDestination(for: NeedsIdentifying.self) { _ in NeedsIdentifyingView() }
            .navigationDestination(for: Unidentified.self) { IdentifyView(video: $0) }
            .navigationDestination(for: Shelf.self) { s in
                ScrollView { ShelfGrid(shelf: s).padding(16) }.background(Color.zestNavy).navigationTitle(Text(verbatim: s.library.name))
            }
            .refreshable { await model.refresh() }.task { if model.shelves.isEmpty { await model.refresh() } }
            .toolbar {
                if model.hasCategories {
                    ToolbarItem(placement: .principal) {
                        Picker("Show", selection: Bindable(model).tab) { Text("Library").tag(AppModel.HomeTab.library); Text("Categories").tag(AppModel.HomeTab.categories) }
                            .pickerStyle(.segmented).frame(minWidth: 210, maxWidth: 320).accessibilityIdentifier("tabs")
                    }
                }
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
