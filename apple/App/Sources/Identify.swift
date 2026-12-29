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
    @State private var saving = false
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
        .overlay { if saving { Working(text: "Saving") } else if videos == nil, problem == nil { Working(text: "Loading") } else if videos?.isEmpty == true { ContentUnavailableView("Nothing left to identify", systemImage: "checkmark") } }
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
        saving = true
        defer { saving = false }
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
    var item: MediaItem?  // set when shown as a dialog over a video that is already known
    private var editing: Bool { item != nil }
    @State private var now: MediaDetails?  // what is shown at the moment
    @State private var looked: TitleLookup?
    @State private var looking = false
    @State private var imdb = ""
    @State private var year = 0
    @State private var name = ""  // of the episode
    @State private var certificate = ""
    @State private var genres: Set<String> = []
    @State private var byHand = false  // season and episode typed, not picked
    @State private var share = true
    @State private var kind: Library.Kind?
    @State private var query = ""
    @State private var found: Suggestions?
    @State private var chosen: Suggestions.Choice?
    @State private var pictures: Pictures?
    @State private var picture = ""  // the poster to use, or empty to leave it as it is
    @State private var season = ""
    @State private var episode = ""
    @State private var whole = false
    @State private var folder = false
    @State private var startingQuery = ""
    @State private var busy = false
    @State private var saving = false
    @State private var own: OwnPoster?  // a picture from this device
    @State private var problem: LocalizedStringResource?
    private var listed: Bool { !video.reason.isEmpty }
    var body: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 24) {
                VStack(alignment: .leading, spacing: 4) {
                    Text(verbatim: found?.file ?? video.file).font(.title3.weight(.semibold)).accessibilityAddTraits(.isHeader).accessibilityIdentifier("file")
                    if !video.folder.isEmpty { Text(verbatim: video.folder).font(.subheadline).foregroundStyle(Color.zestDim) }
                }
                VStack(alignment: .leading, spacing: 8) {
                    Text("What is it?").font(.subheadline.weight(.medium))
                    Picker("What is it?", selection: Binding { kind ?? video.kind } set: { k in kind = k; chosen = nil; Task { await suggest(k, search: false) } }) {
                        Text("Film").tag(Library.Kind.films)
                        Text("Series").tag(Library.Kind.tv)
                        Text("Personal video").tag(Library.Kind.home)
                    }
                    .pickerStyle(.segmented)
                }
                if kind == .home { personal } else if kind != nil { titles; if chosen != nil { details; sharing } }
                VStack(spacing: 6) {
                    if listed { Button("Keep it as it is") { Task { await act { var d = Identification(kind: nil); d.whole = video.together > 1; try await $0.identify(video.item, as: d) } } }.modifier(Quiet()) }
                    else { Button("Go back to the file name") { Task { await act { try await $0.forgetIdentity(video.item) } } }.modifier(Quiet()) }
                }
                .disabled(busy)
            }
            .padding(16).frame(maxWidth: 560, alignment: .leading).frame(maxWidth: .infinity).disabled(saving)
        }
        .scrollDismissesKeyboard(.interactively)
        .background(Color.zestNavy).navigationTitle(editing ? "Edit details" : "Identify video").navigationBarTitleDisplayMode(.inline)
        .toolbar {
            if editing { ToolbarItem(placement: .cancellationAction) { Button("Cancel", role: .cancel) { dismiss() }.disabled(saving) } }
            ToolbarItem(placement: .confirmationAction) { if saving { ProgressView().accessibilityLabel(Text("Saving")) } else { Button("Save") { Task { await save() } }.disabled(!ready || busy).accessibilityIdentifier("save") } }
        }
        .overlay { if saving { Working(text: "Saving") } else if busy, found == nil { Working(text: "Loading") } }
        .safeAreaInset(edge: .bottom) { if let problem { ProblemLabel(text: problem).padding(.horizontal, 16).padding(.bottom, 8).frame(maxWidth: 592) } }  // in sight wherever the form is scrolled to
        .task {
            guard found == nil else { return }
            whole = video.together > 1
            now = try? await model.client?.details(video.item)
            if let n = now { share = n.private != true; imdb = n.imdb ?? ""; certificate = n.certificate; genres = Set(n.genres) }
            year = video.year; name = video.kind == .tv ? video.title : ""
            await suggest(nil, search: false)
        }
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
                if busy { ProgressView().accessibilityLabel(Text("Searching")).frame(width: 48, height: 48) }
                else { Button("Search", systemImage: "magnifyingglass") { Task { await suggest(kind, search: true) } }.labelStyle(.iconOnly).foregroundStyle(Color.zestBright).frame(width: 48, height: 48).contentShape(.rect) }
            }
        }
        if let f = found {
            VStack(alignment: .leading, spacing: 0) {
                Text("Choose one").font(.subheadline.weight(.medium)).padding(.bottom, 4)
                ForEach(choices(f), id: \.self) { c in
                    Button { choose(c) } label: {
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
                    else if f.suggestions.contains(where: { $0.source == "omdb" }) { Text("Search results from OMDb (omdbapi.com, CC BY-NC 4.0) and TVmaze (tvmaze.com, CC BY-SA 4.0).") }
                    else { Text("Nothing found online. Try a shorter title, or another year.") }
                }
                .font(.footnote).foregroundStyle(Color.zestDim).padding(.top, 10)
            }
        }
        if chosen != nil { posters }
        if kind == .tv {
            if !video.show.isEmpty, video.kind == .tv, !listed || video.together > 1 { Toggle("Change every episode of \(video.show)", isOn: $whole).tint(.zestBright) }
            if !whole { episodes }
        }
    }
    private var known: [TitleLookup.Episode] { looked?.episodes ?? [] }
    /// Picked from the series’ own list when there is one, or typed.
    @ViewBuilder private var episodes: some View {
        let inSeason = known.filter { String($0.season) == season }
        if !known.isEmpty, !byHand {
            VStack(alignment: .leading, spacing: 14) {
                Row("Season") { Picker("Season", selection: Binding { season } set: { season = $0; episode = ""; name = "" }) {
                    if !known.contains(where: { String($0.season) == season }) { Text("Choose").tag(season) }
                    ForEach(Set(known.map(\.season)).sorted(), id: \.self) { n in Group { if n == 0 { Text("Specials") } else { Text("Season \(n)") } }.tag(String(n)) }
                } }
                Row("Episode") { Picker("Episode", selection: Binding { episode } set: { n in episode = n; if let e = inSeason.first(where: { String($0.episode) == n }) { name = e.title } }) {
                    if !inSeason.contains(where: { String($0.episode) == episode }) { Text("Choose").tag(episode) }
                    ForEach(inSeason, id: \.self) { e in Text(verbatim: "\(e.episode). \(e.title)").tag(String(e.episode)) }
                }.accessibilityIdentifier("episodes") }
                Button("Not in the list") { byHand = true }.modifier(Quiet())
            }
        } else {
            VStack(alignment: .leading, spacing: 14) {
                HStack(spacing: 14) { number("Season", $season); number("Episode", $episode) }
                Typed("Episode name", text: $name)
                if !known.isEmpty { Button("Pick from the list") { byHand = false }.modifier(Quiet()) }
            }
        }
    }
    private var details: some View {
        VStack(alignment: .leading, spacing: 18) {
            HStack { Text("Details").font(.zest(22, .title2).weight(.medium)).accessibilityAddTraits(.isHeader); Spacer(); if looking { ProgressView() } }
            Row(kind == .tv ? "First year of the series" : "Year") { Picker("Year", selection: $year) {
                Text("Not set").tag(0)
                ForEach((1888...max(Calendar.current.component(.year, from: .now) + 1, 1888)).reversed(), id: \.self) { Text(verbatim: String($0)).tag($0) }
            } }
            Row("Age rating") { Picker("Age rating", selection: $certificate) {
                Text("Not set").tag("")
                ForEach(with(looked?.certificates ?? Self.usualCertificates, [certificate]), id: \.self) { Text(verbatim: $0).tag($0) }
            } }
            VStack(alignment: .leading, spacing: 4) {
                Text("Genres")
                LazyVGrid(columns: [GridItem(.adaptive(minimum: 140), spacing: 12, alignment: .leading)], alignment: .leading, spacing: 0) {
                    ForEach(with(looked?.genres ?? Self.usualGenres, genres.sorted()), id: \.self) { g in
                        let on = genres.contains(g)
                        Button { if on { genres.remove(g) } else { genres.insert(g) } } label: {
                            HStack(spacing: 10) { Image(systemName: on ? "checkmark.square.fill" : "square").foregroundStyle(on ? Color.zestBright : Color.zestDim); Text(verbatim: g).lineLimit(1); Spacer(minLength: 0) }.frame(minHeight: 44).contentShape(.rect)
                        }
                        .buttonStyle(.plain).accessibilityAddTraits(on ? .isSelected : []).accessibilityIdentifier("genre")
                    }
                }
            }
            VStack(alignment: .leading, spacing: 8) {
                HStack(alignment: .bottom, spacing: 10) {
                    Typed(kind == .tv ? "IMDb number of the series" : "IMDb number", text: $imdb, prompt: "tt0133093").textInputAutocapitalization(.never)
                    if found?.online == true { Button("Look up") { Task { await lookUp(fill: true) } }.foregroundStyle(Color.zestBright).frame(minWidth: 72, minHeight: 48).contentShape(.rect).disabled(!validID || imdb.isEmpty || looking) }
                }
                if !validID { ProblemLabel(text: "An IMDb number looks like tt0133093.") }
            }
            if kind == .tv { Text("The year, age rating, genres and poster cover the whole series.").font(.footnote).foregroundStyle(Color.zestDim) }
        }
    }
    @ViewBuilder private var sharing: some View {
        if found?.sharing == true {
            VStack(alignment: .leading, spacing: 10) {
                Label("Nothing Zest sends says who you are", systemImage: "person.fill.questionmark").font(.zest(20, .title3).weight(.medium)).accessibilityAddTraits(.isHeader)
                Text("Your correction helps other people with the same file. Zest shares its fingerprint, the IMDb number, season and episode, the age rating, genres and poster you picked, and a random number that can’t be traced back to you. For a series, that covers each of its episodes. It never shares your name, email, server, file name, the titles you typed or a poster from your device. Our service sees an internet address while it answers, as every website does, and never records it.").font(.subheadline).foregroundStyle(Color.zestDim)
                Toggle("Share this correction", isOn: $share).tint(.zestBright).frame(minHeight: 44)
                if share, imdb.isEmpty { Text("Without an IMDb number there’s nothing to share, so this stays on your server.").font(.footnote).foregroundStyle(Color.zestDim) }
            }
            .padding(18).background(Color.zestRaised, in: .rect(cornerRadius: 16))
        }
    }
    // Until the server has answered with its own lists
    private static let usualCertificates = ["U", "PG", "12", "12A", "15", "18", "G", "PG-13", "R", "TV-PG", "TV-14", "TV-MA"]
    private static let usualGenres = ["Action", "Adventure", "Animation", "Comedy", "Crime", "Documentary", "Drama", "Family", "Fantasy", "History", "Horror", "Musical", "Mystery", "Romance", "Sci-Fi", "Sport", "Thriller", "War", "Western"]
    private var validID: Bool { imdb.isEmpty || imdb.wholeMatch(of: /tt[0-9]{7,10}/) != nil }
    /// The usual values, and any others already in use.
    private func with(_ usual: [String]?, _ extra: [String]) -> [String] { (usual ?? []) + extra.filter { !$0.isEmpty && usual?.contains($0) != true } }
    private struct Row<Control: View>: View {
        let label: LocalizedStringKey
        @ViewBuilder let control: Control
        init(_ label: LocalizedStringKey, @ViewBuilder control: () -> Control) { self.label = label; self.control = control() }
        var body: some View { HStack { Text(label); Spacer(minLength: 12); control.labelsHidden().tint(.zestBright).lineLimit(1) }.frame(minHeight: 48).padding(.leading, 14).padding(.trailing, 4).background(Color.zestSlate.opacity(0.6), in: .rect(cornerRadius: 12)) }
    }
    private struct Typed: View {
        let label: LocalizedStringKey
        @Binding var text: String
        var prompt = ""
        init(_ label: LocalizedStringKey, text: Binding<String>, prompt: String = "") { self.label = label; _text = text; self.prompt = prompt }
        var body: some View {
            VStack(alignment: .leading, spacing: 8) {
                Text(label).font(.subheadline.weight(.medium))
                TextField(label, text: $text, prompt: Text(verbatim: prompt)).textFieldStyle(.plain).autocorrectionDisabled().padding(.horizontal, 14).frame(minHeight: 48).background(Color.zestSlate.opacity(0.6), in: .rect(cornerRadius: 12))
            }
        }
    }
    /// Finds what is known about the chosen title. `fill` replaces what is on the screen; otherwise only gaps are filled.
    private func lookUp(fill: Bool) async {
        guard let kind, kind != .home, let c = chosen, let client = model.client else { return }
        looking = true
        defer { looking = false }
        guard let l = try? await client.lookup(video.item, kind: kind, title: c.title, year: c.year, imdb: imdb), !Task.isCancelled, chosen == c else { return }
        looked = l
        guard let d = l.details else { return }
        if imdb.isEmpty { imdb = d.imdb }
        if d.year > 0, fill || year == 0 || kind == .tv { year = d.year }
        if !d.certificate.isEmpty, fill || certificate.isEmpty { certificate = d.certificate }
        if !d.genres.isEmpty, fill || genres.isEmpty { genres = Set(d.genres) }
    }
    /// The poster in use, and others to choose from.
    private var posters: some View {
        VStack(alignment: .leading, spacing: 10) {
            Text(kind == .tv ? "Poster for the series" : "Poster").font(.subheadline.weight(.medium))
            if let item {
                HStack(spacing: 14) {
                    let staying = picture.isEmpty && own == nil
                    Poster(item: item, name: item.show.isEmpty ? item.title : item.show, show: !item.show.isEmpty).frame(width: 104).opacity(staying ? 1 : 0.4)
                    Text(staying ? "In use now. If it’s missing or not good enough, choose another below." : "The one you chose will replace this.").font(.subheadline).foregroundStyle(Color.zestDim)
                }
            }
            if found?.online != true {} else if let p = pictures {
                if p.pictures.isEmpty { Text(p.trouble ? "Zest couldn’t look for posters just now." : "No free posters found for this title.").foregroundStyle(Color.zestDim) }
                else {
                    ScrollView(.horizontal) {
                        LazyHStack(spacing: 12) {
                            ForEach(Array(p.pictures.enumerated()), id: \.element) { n, x in
                                Button { picture = picture == x.image ? "" : x.image; own = nil } label: { PictureChoice(picture: x, chosen: picture == x.image) }
                                    .buttonStyle(.plain).accessibilityLabel(Text("Poster \(n + 1) of \(p.pictures.count), from \(x.from)")).accessibilityAddTraits(picture == x.image ? .isSelected : []).accessibilityIdentifier("picture")
                            }
                        }
                        .padding(3)
                    }
                    .scrollIndicators(.hidden).frame(height: 162)
                    Text("\(editing ? "" : String(localized: "If you don’t choose one, Zest picks for you. "))Posters from \(Set(p.pictures.map(\.from)).sorted().formatted(.list(type: .and))).").font(.footnote).foregroundStyle(Color.zestDim)
                }
            } else { ProgressView().accessibilityLabel(Text("Looking for posters")).frame(maxWidth: .infinity, minHeight: 162) }
            if found?.upload == true { OwnPosterPicker(title: chosen.map { $0.year > 0 ? "\($0.title) \($0.year)" : $0.title } ?? "", own: Binding { own } set: { own = $0; if $0 != nil { picture = "" } }) }
            else if found != nil { Text("Update your server to use a picture from this device.").font(.footnote).foregroundStyle(Color.zestDim) }
        }
        .task(id: chosen) {
            pictures = nil; picture = own == nil ? chosen?.image ?? "" : ""
            guard found?.online == true, let c = chosen, let kind, let client = model.client else { return }
            let p = try? await client.pictures(video.item, kind: kind, title: c.title, year: c.year, imdb: c.imdb)
            if !Task.isCancelled { pictures = p ?? .unreachable }
        }
    }
    /// What other people said includes which episode it is.
    private func choose(_ c: Suggestions.Choice) {
        chosen = c
        imdb = c.imdb; year = c.year; looked = nil; byHand = false
        if let v = c.certificate, !v.isEmpty { certificate = v }
        if let g = c.genres, !g.isEmpty { genres = Set(g) }
        Task { await lookUp(fill: c.source != "shared" && c.source != "typed") }
        if c.source == "shared", let s = c.season, let e = c.episode, e > 0 { season = String(s); episode = String(e) }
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
    private func source(_ c: Suggestions.Choice) -> LocalizedStringResource { switch c.source { case "omdb": "Found online"; case "ai": "AI’s best guess from the name. Check it’s right."; case "shared": c.servers ?? 1 == 1 ? "Someone else said the same file is this" : "\(c.servers ?? 1) other people said the same file is this"; case "library": "Already in this library"; default: query == startingQuery ? "From the file name" : "As you typed it" } }
    private var ready: Bool { kind == .home || (chosen != nil && validID && (kind == .films || whole || (Int(season) != nil && (Int(episode) ?? 0) > 0))) }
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
            chosen = f.year > 0 || editing ? choices(f).first { (c: Suggestions.Choice) in (c.year == f.year || editing) && c.title.lowercased() == name } : nil
            if let c = chosen { if imdb.isEmpty || search { imdb = c.imdb }; if year == 0 || k == .tv || f.guess.kind == .tv { year = c.year } }
            Task { await lookUp(fill: false) }
        } catch is CancellationError {} catch { problem = AppModel.describe(error) }
    }
    private func save() async {
        guard let kind else { return }
        var d = Identification(kind: kind)
        if kind == .home { let f = (found?.file ?? video.file) as NSString; d.title = f.deletingPathExtension; d.folder = folder }
        else if let chosen {
            d.title = chosen.title; d.year = year; d.imdb = imdb; d.whole = kind == .tv && whole; d.image = picture; d.picture = own?.data
            if kind == .tv, !whole { d.season = Int(season) ?? 0; d.episode = Int(episode) ?? 0; if let l = chosen.last, l > d.episode, chosen.episode == d.episode { d.last = l } else if let g = found?.guess, g.episode == d.episode, g.last > g.episode { d.last = g.last } }
        }
        if kind != .home {
            // Only what was changed is written down, so details found online can still be refreshed.
            var e = Identification.Edits()
            let on = looked?.details, was = now?.edited == true
            if certificate != on?.certificate, was || certificate != now?.certificate { e.certificate = certificate }
            if genres != Set(on?.genres ?? []), was || genres != Set(now?.genres ?? []) { e.genres = genres.sorted() }
            if kind == .tv { if !whole, name != video.title || was, !name.hasPrefix("Episode ") { e.name = name.trimmingCharacters(in: .whitespaces) } }
            e.private = !share
            d.edits = e
        }
        await act { try await $0.identify(video.item, as: d) }
    }
    private func act(_ f: (ZestClient) async throws -> Void) async {
        guard let c = model.client else { return }
        busy = true; saving = true
        defer { busy = false; saving = false }
        do { try await f(c); model.posters.clear(); await model.refresh(); dismiss() } catch { problem = AppModel.describe(error) }
    }
}

/// One poster to choose. All are the same size, whatever shape the picture is.
private struct PictureChoice: View {
    @Environment(AppModel.self) private var model
    let picture: Pictures.Picture, chosen: Bool
    @State private var image: UIImage?
    @State private var failed = false
    var body: some View {
        Color.zestSlate.frame(width: 104, height: 156)
            .overlay {
                if let image { Image(uiImage: image).resizable().scaledToFill() }
                else if failed { Image(systemName: "photo").foregroundStyle(Color.zestDim) } else { ProgressView() }
            }
            .clipShape(.rect(cornerRadius: 12))
            .overlay { if chosen { RoundedRectangle(cornerRadius: 12).strokeBorder(Color.zestBright, lineWidth: 3) } }
            .overlay(alignment: .bottomTrailing) { if chosen { Image(systemName: "checkmark.circle.fill").font(.title2).foregroundStyle(Color.zestNavy, Color.zestBright).padding(8) } }
            .contentShape(.rect)
            .task {
                guard image == nil, let c = model.client else { return }
                let i = await Task.detached { [picture] in (try? await c.picture(picture.image)).flatMap { smallPicture($0, longest: 480) } }.value
                if !Task.isCancelled { image = i; failed = i == nil }
            }
    }
}
