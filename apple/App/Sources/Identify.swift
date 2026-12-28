import SwiftUI
import ZestKit

struct NeedsIdentifying: Hashable {}
struct NeedsIdentifyingRow: View {
    @Environment(AppModel.self) private var model
    var body: some View {
        NavigationLink(value: NeedsIdentifying()) {
            HStack(spacing: 14) {
                Image(systemName: "questionmark.folder").foregroundStyle(Color.zestBright).accessibilityHidden(true)
                Text("Needs identifying")
                Spacer(minLength: 0)
                Text(model.unidentified, format: .number).foregroundStyle(Color.zestDim)
                Image(systemName: "chevron.right").font(.footnote.weight(.semibold)).foregroundStyle(Color.zestDim).accessibilityHidden(true)
            }
            .padding(.horizontal, 16).frame(minHeight: 52).background(Color.zestSlate.opacity(0.5), in: .rect(cornerRadius: 12)).contentShape(.rect)
        }
        .buttonStyle(.plain).accessibilityElement(children: .combine).accessibilityIdentifier("identify")
    }
}

struct NeedsIdentifyingView: View {
    @Environment(AppModel.self) private var model
    @State private var videos: [Unidentified]?
    @State private var problem: LocalizedStringResource?
    @State private var confirming = false
    var body: some View {
        ScrollView {
            LazyVStack(alignment: .leading, spacing: 0) {
                if let problem { ProblemLabel(text: problem).padding(.bottom, 12) }
                if let videos {
                    if !videos.isEmpty { Text("Zest isn’t sure what these are. They still play as they are.").foregroundStyle(Color.zestDim).padding(.bottom, 12) }
                    ForEach(videos) { v in
                        NavigationLink(value: v) {
                            HStack(spacing: 14) {
                                VStack(alignment: .leading, spacing: 2) {
                                    Text(verbatim: v.reason == "no_match" && v.together > 1 ? v.show : v.file).font(.body.weight(.medium)).multilineTextAlignment(.leading)
                                    Text(reason(v)).font(.subheadline).foregroundStyle(Color.zestDim).multilineTextAlignment(.leading)
                                }
                                Spacer(minLength: 0)
                                Image(systemName: "chevron.right").font(.footnote.weight(.semibold)).foregroundStyle(Color.zestDim).accessibilityHidden(true)
                            }
                            .padding(.vertical, 10).frame(minHeight: 52).contentShape(.rect)
                        }
                        .buttonStyle(.plain).accessibilityIdentifier("unidentified")
                        Divider().overlay(Color.zestDim.opacity(0.2))
                    }
                }
            }
            .padding(16).frame(maxWidth: 720).frame(maxWidth: .infinity)
        }
        .background(Color.zestNavy).navigationTitle("Needs identifying").navigationBarTitleDisplayMode(.inline)
        .overlay { if videos == nil, problem == nil { ProgressView() } else if videos?.isEmpty == true { ContentUnavailableView("Nothing left to identify", systemImage: "checkmark") } }
        .toolbar {
            if videos?.contains(where: { $0.reason == "no_year" }) == true {
                Menu("List options", systemImage: "ellipsis") { Button("Keep names without a year", systemImage: "checkmark") { confirming = true } }
            }
        }
        .confirmationDialog("Keep names without a year?", isPresented: $confirming, titleVisibility: .visible) {
            Button("Keep names") { Task { await act { try await $0.keepNames() } } }
        } message: { Text("Films that only lack a year keep the names they have, and leave this list.") }
        .onAppear { Task { await load() } }  // again after coming back from one
    }
    private func load() async { do { videos = try await model.client?.unidentified(); problem = nil } catch is CancellationError {} catch { problem = AppModel.describe(error) } }
    private func act(_ f: (ZestClient) async throws -> Void) async {
        guard let c = model.client else { return }
        do { try await f(c); await load(); await model.refresh() } catch { problem = AppModel.describe(error) }
    }
    private func reason(_ v: Unidentified) -> LocalizedStringResource {
        switch v.reason {
        case "no_match": v.together > 1 ? "No match for this series, \(v.together) episodes" : "No match online"
        case "no_year": "No year in the name"
        case "no_series": "No series name"
        case "no_episode": v.show.isEmpty ? "No episode number" : "\(v.show), no episode number"
        default: "Looks like an episode of a series"
        }
    }
}

struct IdentifyView: View {
    @Environment(AppModel.self) private var model
    @Environment(\.dismiss) private var dismiss
    let video: Unidentified
    @State private var kind: Library.Kind?
    @State private var query = ""
    @State private var found: Suggestions?
    @State private var chosen: Suggestions.Choice?
    @State private var season = ""
    @State private var episode = ""
    @State private var whole = false
    @State private var folder = false
    @State private var startingQuery = ""
    @State private var busy = false
    @State private var problem: LocalizedStringResource?
    private var listed: Bool { !video.reason.isEmpty }
    var body: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 24) {
                VStack(alignment: .leading, spacing: 4) {
                    Text(verbatim: found?.file ?? video.file).font(.title3.weight(.semibold)).accessibilityAddTraits(.isHeader).accessibilityIdentifier("file")
                    if !video.folder.isEmpty { Text(verbatim: video.folder).font(.subheadline).foregroundStyle(Color.zestDim) }
                }
                if let problem { ProblemLabel(text: problem) }
                VStack(alignment: .leading, spacing: 8) {
                    Text("What is it?").font(.subheadline.weight(.medium))
                    Picker("What is it?", selection: Binding { kind ?? video.kind } set: { k in kind = k; chosen = nil; Task { await suggest(k, search: false) } }) {
                        Text("Film").tag(Library.Kind.films)
                        Text("Series").tag(Library.Kind.tv)
                        Text("Personal video").tag(Library.Kind.home)
                    }
                    .pickerStyle(.segmented)
                }
                if kind == .home { personal } else if kind != nil { titles }
                VStack(spacing: 6) {
                    Button("Save") { Task { await save() } }.buttonStyle(ZestButton()).disabled(!ready || busy).accessibilityIdentifier("save")
                    if listed { Button("Keep it as it is") { Task { await act { var d = Identification(kind: nil); d.whole = video.together > 1; try await $0.identify(video.item, as: d) } } }.modifier(Quiet()) }
                    else { Button("Go back to the file name") { Task { await act { try await $0.forgetIdentity(video.item) } } }.modifier(Quiet()) }
                }
                .disabled(busy)
            }
            .padding(16).frame(maxWidth: 560, alignment: .leading).frame(maxWidth: .infinity)
        }
        .scrollDismissesKeyboard(.interactively)
        .background(Color.zestNavy).navigationTitle("Identify video").navigationBarTitleDisplayMode(.inline)
        .overlay { if busy, found == nil { ProgressView() } }
        .task { if found == nil { whole = video.together > 1; await suggest(nil, search: false) } }
    }
    private struct Quiet: ViewModifier { func body(content: Content) -> some View { content.foregroundStyle(Color.zestBright).frame(maxWidth: .infinity, minHeight: 44).contentShape(.rect) } }
    private var personal: some View {
        VStack(alignment: .leading, spacing: 12) {
            Text("Zest shows the file name, and won’t look this video up online.").foregroundStyle(Color.zestDim)
            if video.nearby > 1 { Toggle("All \(video.nearby) unsure videos in this folder", isOn: $folder).tint(.zestBright) }
        }
    }
    @ViewBuilder private var titles: some View {
        VStack(alignment: .leading, spacing: 8) {
            Text("Title").font(.subheadline.weight(.medium))
            HStack(spacing: 10) {
                TextField("Title and year", text: $query).textFieldStyle(.plain).autocorrectionDisabled().submitLabel(.search).padding(.horizontal, 14).frame(minHeight: 48)
                    .background(Color.zestSlate.opacity(0.6), in: .rect(cornerRadius: 12)).accessibilityIdentifier("title").onSubmit { Task { await suggest(kind, search: true) } }
                Button("Search", systemImage: "magnifyingglass") { Task { await suggest(kind, search: true) } }.labelStyle(.iconOnly).foregroundStyle(Color.zestBright).frame(width: 48, height: 48).contentShape(.rect).disabled(busy)
            }
        }
        if let f = found {
            VStack(alignment: .leading, spacing: 0) {
                Text("Choose one").font(.subheadline.weight(.medium)).padding(.bottom, 4)
                ForEach(choices(f), id: \.self) { c in
                    Button { chosen = c } label: {
                        HStack(spacing: 14) {
                            VStack(alignment: .leading, spacing: 2) {
                                Text(verbatim: c.year > 0 ? "\(c.title) (\(c.year))" : c.title).font(.body.weight(.medium)).multilineTextAlignment(.leading)
                                Text(source(c)).font(.subheadline).foregroundStyle(Color.zestDim)
                            }
                            Spacer(minLength: 0)
                            Image(systemName: chosen == c ? "checkmark.circle.fill" : "circle").font(.title3).foregroundStyle(chosen == c ? Color.zestBright : Color.zestDim).accessibilityHidden(true)
                        }
                        .padding(.vertical, 10).frame(minHeight: 52).contentShape(.rect)
                    }
                    .buttonStyle(.plain).accessibilityAddTraits(chosen == c ? .isSelected : []).accessibilityIdentifier("choice")
                    Divider().overlay(Color.zestDim.opacity(0.2))
                }
                Group {
                    if f.trouble == true { Text("Zest couldn’t search online just now. You can still use the title you typed.") }
                    else if !f.online { Text("Online lookups are off for this library, so these come from your own files.") }
                    else if f.suggestions.contains(where: { $0.source == "omdb" }) { Text("Search results from OMDb (omdbapi.com), licensed CC BY-NC 4.0.") }
                    else { Text("Nothing found online. Try a shorter title, or another year.") }
                }
                .font(.footnote).foregroundStyle(Color.zestDim).padding(.top, 10)
            }
        }
        if kind == .tv {
            if !video.show.isEmpty, video.kind == .tv, !listed || video.together > 1 { Toggle("Change every episode of \(video.show)", isOn: $whole).tint(.zestBright) }
            if !whole { HStack(spacing: 14) { number("Season", $season); number("Episode", $episode) } }
        }
    }
    private func number(_ label: LocalizedStringKey, _ value: Binding<String>) -> some View {
        VStack(alignment: .leading, spacing: 8) {
            Text(label).font(.subheadline.weight(.medium))
            TextField(label, text: value).textFieldStyle(.plain).keyboardType(.numberPad).padding(.horizontal, 14).frame(minHeight: 48).background(Color.zestSlate.opacity(0.6), in: .rect(cornerRadius: 12))
        }
    }
    /// Suggestions first, then the title as typed.
    private func choices(_ f: Suggestions) -> [Suggestions.Choice] {
        var seen = Set<String>()
        let all = f.suggestions.filter { seen.insert($0.imdb.isEmpty ? "\($0.title.lowercased())|\($0.year)" : $0.imdb).inserted }
        let typed = Suggestions.Choice(title: f.title, year: f.year, imdb: "", source: "typed")
        let name = f.title.lowercased()
        let repeated = all.contains { (c: Suggestions.Choice) in c.imdb.isEmpty && c.year == f.year && c.title.lowercased() == name }
        return name.isEmpty || repeated ? all : all + [typed]
    }
    private func source(_ c: Suggestions.Choice) -> LocalizedStringResource { switch c.source { case "omdb": "From OMDb"; case "library": "Already in this library"; default: query == startingQuery ? "From the file name" : "As you typed it" } }
    private var ready: Bool { kind == .home || (chosen != nil && (kind == .films || whole || (Int(season) != nil && (Int(episode) ?? 0) > 0))) }
    private func suggest(_ k: Library.Kind?, search: Bool) async {
        guard let c = model.client else { return }
        busy = true
        defer { busy = false }
        do {
            let f = try await c.suggestions(video.item, kind: k, query: search ? query.trimmingCharacters(in: .whitespaces) : "")
            guard k == nil || k == kind else { return }  // changed meanwhile
            problem = nil
            found = f; kind = f.guess.kind
            if !search {
                query = f.guess.year > 0 ? "\(f.guess.title) (\(f.guess.year))" : f.guess.title
                startingQuery = query
                season = f.guess.episode > 0 || f.guess.season > 0 ? String(f.guess.season) : ""; episode = f.guess.episode > 0 ? String(f.guess.episode) : ""
            }
            let name = f.title.lowercased()
            chosen = f.year > 0 ? choices(f).first { (c: Suggestions.Choice) in c.year == f.year && c.title.lowercased() == name } : nil
        } catch is CancellationError {} catch { problem = AppModel.describe(error) }
    }
    private func save() async {
        guard let kind else { return }
        var d = Identification(kind: kind)
        if kind == .home { let f = (found?.file ?? video.file) as NSString; d.title = f.deletingPathExtension; d.folder = folder }
        else if let chosen {
            d.title = chosen.title; d.year = chosen.year; d.imdb = chosen.imdb; d.whole = kind == .tv && whole
            if kind == .tv, !whole { d.season = Int(season) ?? 0; d.episode = Int(episode) ?? 0; if let g = found?.guess, g.episode == d.episode, g.last > g.episode { d.last = g.last } }
        }
        await act { try await $0.identify(video.item, as: d) }
    }
    private func act(_ f: (ZestClient) async throws -> Void) async {
        guard let c = model.client else { return }
        busy = true
        defer { busy = false }
        do { try await f(c); await model.refresh(); dismiss() } catch { problem = AppModel.describe(error) }
    }
}
