import SwiftUI
import ZestKit

@main struct ZestApp: App {
    @State private var model = AppModel()
    var body: some Scene {
        WindowGroup {
            Group {
                switch model.stage {
                case .setup: SetupView()
                case .waiting(let number): WaitingView(number: number)
                case .confirming(let number, let alone): ConfirmView(number: number, alone: alone)
                case .profiles: ProfilesView()
                case .library: LibraryView().id(model.server?.id)  // nothing left over from another server
                }
            }
            .environment(model).preferredColorScheme(.dark)
#if os(iOS)
            .tint(.zestBright).foregroundStyle(Color.zestInk)  // on a TV, words have to turn dark while their row is lit
#endif
        }
    }
}

@MainActor @Observable final class AppModel {
    enum Stage: Equatable { case setup, waiting(String?), confirming(String, alone: Bool), profiles, library }
    enum HomeTab: Hashable { case library, categories, search, settings }  // the last two are tabs only on Apple TV
    private(set) var stage = Stage.setup
    var tab = HomeTab.library
    private(set) var shelves: [Shelf] = []
    private(set) var profiles: [Profile] = []
    private(set) var unidentified = 0
    private(set) var profile: Profile?
    private(set) var index = SearchIndex([])
    private(set) var going: [MediaItem] = []  // to continue watching
    private var items: [String: MediaItem] = [:]
    private var titles: [String: Title] = [:]  // by each of their items
    private(set) var categories: Categories?
    private(set) var usualLayout = "library"  // for profiles that have not chosen one
    private var deviceSubtitles = UserDefaults.standard.string(forKey: Preferences.subtitles) ?? ""
    private var jobs = 0
    var loading: Bool { jobs > 0 }
    /// Every server this device is paired with, and the one in use.
    private(set) var servers: [PairedServer] = []
    private(set) var server: PairedServer?
    var problem: LocalizedStringResource?
    private(set) var client: ZestClient?
    let posters = PosterStore()
    private(set) var posterRound = 0  // changes when posters are worth asking for again
    private var pairing: Task<Void, Never>?
    private var attempt = 0  // so that one given up on cannot change what is on the screen
    private var answer: CheckedContinuation<Bool, Never>?

    init() {
        useZestTitles()
        SecretStore.clearIfReinstalled()
        if let s = SecretStore.all().first { open(s) }
    }

    /// Changes to another server, or opens the first one.
    func open(_ s: PairedServer) {
        let old = client
        Task { await old?.leaveProfile() }
        SecretStore.use(s.id)
        reload(s.id)
        clearLibrary()
        jobs = 0; problem = nil; profile = nil; profiles = []
        client = ZestClient(s, remember: SecretStore.update, mobile: { Preferences.mobileData })
        stage = .library
    }
    private func reload(_ id: Data?) {
        servers = SecretStore.all().sorted { ($0.label, $0.id.base64EncodedString()) < ($1.label, $1.id.base64EncodedString()) }
        server = servers.first { $0.id == id }
    }
    func rename(_ s: PairedServer, _ name: String) {
        let name = name.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !name.isEmpty, name != s.label else { return }
        SecretStore.rename(s.id, String(name.prefix(60)))
        reload(server?.id)
    }
    /// The one in use goes on working until another is paired.
    func addServer() { problem = nil; stage = .setup }
    func stopAdding() { problem = nil; if client != nil { stage = .library } }
    /// Closes the connection, so that the next one follows the new preferences.
    func reconnect() async { await client?.reconnect() }

    func pair(email: String, code: String, address: String) {
        problem = nil
        stage = .waiting(nil)
        let name = UIDevice.current.name
        attempt += 1
        let mine = attempt, mobile = Preferences.mobileData
        pairing = Task {
            do {
                var s = try await ZestClient.pair(email: email, code: code, address: address.isEmpty ? nil : address, deviceName: name, mobile: mobile, onNumber: { n in
                    Task { @MainActor in if self.attempt == mine, case .waiting = self.stage { self.stage = .waiting(n) } }
                }, confirm: { n, alone in await self.ask(n, alone, attempt: mine) })
                guard attempt == mine else { return }
                s.name = servers.first { $0.same(as: s) }?.name ?? newName()
                try SecretStore.save(s)
                open(s)
            } catch { if attempt == mine { stage = .setup; if !Task.isCancelled { problem = Self.describe(error) } } }
        }
    }
    /// “My server”, then “My server 2”
    private func newName() -> String {
        let taken = Set(servers.map(\.label)), first = PairedServer.usualName
        return taken.contains(first) ? (2...).lazy.map { "\(first) \($0)" }.first { !taken.contains($0) }! : first
    }
    private func ask(_ number: String, _ alone: Bool, attempt mine: Int) async -> Bool {
        guard attempt == mine else { return false }
        stage = .confirming(number, alone: alone)
        return await withCheckedContinuation { answer = $0 }
    }
    /// Whether the server showed the same number.
    func confirm(_ same: Bool) { let a = answer; answer = nil; a?.resume(returning: same) }
    func cancelPairing() { attempt += 1; pairing?.cancel(); confirm(false); stage = .setup }
    func refresh() async {
        guard let client else { return }
        jobs += 1
        defer { done(client) }
        do {
            if profile == nil {
                let got = try await client.profiles(), all = got.profiles
                guard client === self.client else { return }  // another server was chosen meanwhile
                profiles = all; usualLayout = got.layout ?? "library"
                // One open profile needs no choosing.
                guard profiles.count == 1, !profiles[0].pin else { problem = nil; stage = .profiles; return }
                try await client.use(all[0])
                guard client === self.client else { return }
                profile = all[0]
                openFirstTab()
            } else {
                let got = try await client.profiles()
                guard client === self.client else { return }
                usualLayout = got.layout ?? "library"
                if let p = got.profiles.first(where: { $0.id == profile?.id }), p != profile { profile = p }  // changed on the server since it was chosen
            }
            let l = try await client.list()
            guard client === self.client else { return }
            items = Dictionary(l.items.map { ($0.id, $0) }) { a, _ in a }
            going = l.continue.compactMap { items[$0] }
            unidentified = l.unidentified
            shelves = Shelf.make(l.libraries, l.items)
            titles = Dictionary(shelves.flatMap(\.titles).flatMap { t in t.episodes.map { ($0.id, t) } }) { a, _ in a }
            index = SearchIndex(shelves)
            posterRound += 1
            problem = nil
            // Afterwards, so that the library need not wait for them.
            let who = profile?.id
            if hasCategories, let groups = try? await client.categories(), client === self.client, who == profile?.id { categories = groups }
        } catch ZestError.chooseProfile { if client === self.client { await switchProfile() } } catch is CancellationError {} catch { if !Task.isCancelled, client === self.client { shelves = []; problem = Self.describe(error) } }
    }
    private func done(_ c: ZestClient) { if c === client { jobs = max(0, jobs - 1) } }
    /// Nil when it worked, or what to tell the person.
    func use(_ p: Profile, pin: String = "") async -> LocalizedStringResource? {
        guard let client else { return nil }
        do { try await client.use(p, pin: pin) } catch { return client === self.client ? Self.describe(error) : nil }
        guard client === self.client else { return nil }
        clearLibrary()
        profile = p
        openFirstTab()
        stage = .library
        return nil
    }
    func switchProfile() async {
        guard let client else { return }
        clearLibrary()
        profile = nil
        stage = .profiles
        jobs += 1
        defer { done(client) }
        await client.leaveProfile()
        do {
            let all = try await client.profiles().profiles
            if client === self.client { profiles = all; problem = nil }
        } catch { if client === self.client { problem = Self.describe(error) } }
    }
    private func clearLibrary() { unidentified = 0; shelves = []; index = SearchIndex([]); going = []; items = [:]; titles = [:]; categories = nil; tab = .library; posters.clear() }
    func title(_ item: String) -> Title? { titles[item] }
    /// Servers up to 0.1.2 cannot group videos.
    var hasCategories: Bool { profile?.layout != nil }
    private func openFirstTab() {
        let own = profile?.layout ?? ""
        if tab == .library, hasCategories, (own.isEmpty ? usualLayout : own) == "categories" { tab = .categories }
    }
    /// The language subtitles start in, or empty for none. The profile’s choice comes before this device’s.
    var subtitles: String { switch profile?.subtitles ?? "" { case "": deviceSubtitles; case "off": ""; case let l: l } }
    /// Kept with the profile, where the server can, and on this device for the servers that cannot.
    func choose(audio: String? = nil, subtitles: String? = nil, layout: String? = nil) {
        if let subtitles {
            guard subtitles != self.subtitles else { return }
            deviceSubtitles = subtitles; UserDefaults.standard.set(subtitles, forKey: Preferences.subtitles)
        }
        guard let client, var p = profile, p.layout != nil else { return }
        let said = subtitles.map { $0.isEmpty ? "off" : $0 }
        if let audio { p.audio = audio }
        if let said { p.subtitles = said }
        if let layout { p.layout = layout }
        profile = p
        Task {
            do { try await client.choose(audio: audio, subtitles: said, layout: layout) } catch { if client === self.client { problem = Self.describe(error) } }
            if problem != nil { await refresh() }
        }
    }
    /// The latest copy of an item, with where this profile stopped.
    func latest(_ i: MediaItem) -> MediaItem { items[i.id] ?? i }
    /// The episode to go on to, if both this device and the profile are set to.
    func next(after i: MediaItem) -> MediaItem? {
        guard Preferences.nextEpisode, profile?.next_episode != false else { return nil }
        return series(of: i)?.episodes.next(after: latest(i))
    }
    func series(of i: MediaItem) -> Title? { titles[i.id].flatMap { $0.series ? $0 : nil } }
    func setWatched(_ i: MediaItem, _ watched: Bool) async {
        do { try await client?.setWatched(i.id, watched); await refresh() } catch { problem = Self.describe(error) }
    }
    /// Forgets how to reach a server. If it was in use, the one used before it opens.
    func forget(_ s: PairedServer) {
        SecretStore.remove(s.id)
        guard s.id == server?.id else { return reload(server?.id) }
        if let next = SecretStore.all().first { return open(next) }
        let old = client
        Task { await old?.leaveProfile() }
        clearLibrary(); reload(nil)
        jobs = 0; profile = nil; profiles = []; client = nil; problem = nil; stage = .setup
    }

    static func describe(_ e: Error) -> LocalizedStringResource {
        let mobile = Preferences.mobileData
        return switch e as? ZestError {
        case .wrongDetails: "That email or private code doesn’t match this server."
        case .wrongServer: "What answered isn’t the server you paired with. Check which network you’re on, then try again."
        case .denied: "The server didn’t accept this device. Try again in a moment. If it keeps happening, ask whoever runs the server whether this device is still approved, or pair again."
        case .tooManyTries: "Too many attempts. Wait ten minutes, then try again."
        case .notAllowed: "This profile can’t change the library."
        case .wrongPin: "That PIN isn’t right."
        case .tooManyPins: "Too many wrong PINs. Wait five minutes, then try again."
        case .notConfirmed: "The numbers didn’t match, so nothing was saved and this device wasn’t added. Try again. If it happens twice, change your private code."
        case .missing: "That video isn’t on the server any more, or this profile can’t see it. Pull down on the library to refresh it."
        case .unplayable: "This video needs converting before Zest can play it."
        case .unsafeVideo: "This file tries to fetch video from another address, or can’t be read, so Zest won’t play it."
        case .remote: "The server couldn’t do that. Check what you entered and try again."
        case .timedOut: "Your server is taking too long to answer. Try again in a moment."
        case .notFound where mobile: "Zest couldn’t find your server. At home, check that Local Network is on for Zest in Settings. Away from home, remote access has to be on in your server’s web admin."
        case _ where !mobile: "Zest couldn’t reach your server, and mobile data is off in Zest’s settings. Connect to Wi-Fi, or turn mobile data on. At home, check that the server is running."
        default: "Zest couldn’t reach your server. Check that it’s running. Away from home, remote access has to be on in your server’s web admin."
        }
    }
}
