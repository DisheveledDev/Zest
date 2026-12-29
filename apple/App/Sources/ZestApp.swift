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
                case .library: LibraryView()
                }
            }
            .environment(model).tint(.zestBright).foregroundStyle(Color.zestInk).preferredColorScheme(.dark)
        }
    }
}

@MainActor @Observable final class AppModel {
    enum Stage: Equatable { case setup, waiting(String?), confirming(String, alone: Bool), profiles, library }
    private(set) var stage = Stage.setup
    private(set) var shelves: [Shelf] = []
    private(set) var profiles: [Profile] = []
    private(set) var unidentified = 0
    private(set) var profile: Profile?
    private(set) var index = SearchIndex([])
    private(set) var going: [MediaItem] = []  // to continue watching
    private var items: [String: MediaItem] = [:]
    private(set) var loading = false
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
        if let s = SecretStore.load() { client = ZestClient(s, remember: SecretStore.update); stage = .library }
    }

    func pair(email: String, code: String, address: String) {
        problem = nil
        stage = .waiting(nil)
        let name = UIDevice.current.name
        attempt += 1
        let mine = attempt
        pairing = Task {
            do {
                let s = try await ZestClient.pair(email: email, code: code, address: address.isEmpty ? nil : address, deviceName: name, onNumber: { n in
                    Task { @MainActor in if self.attempt == mine, case .waiting = self.stage { self.stage = .waiting(n) } }
                }, confirm: { n, alone in await self.ask(n, alone, attempt: mine) })
                guard attempt == mine else { return }
                try SecretStore.save(s)
                client = ZestClient(s, remember: SecretStore.update)
                stage = .library
            } catch { if attempt == mine { stage = .setup; if !Task.isCancelled { problem = Self.describe(error) } } }
        }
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
        loading = true
        defer { loading = false }
        do {
            if profile == nil {
                profiles = try await client.profiles()
                // One open profile needs no choosing.
                guard profiles.count == 1, !profiles[0].pin else { problem = nil; stage = .profiles; return }
                try await client.use(profiles[0])
                profile = profiles[0]
            }
            let l = try await client.list()
            items = Dictionary(l.items.map { ($0.id, $0) }) { a, _ in a }
            going = l.continue.compactMap { items[$0] }
            unidentified = l.unidentified
            shelves = Shelf.make(l.libraries, l.items)
            index = SearchIndex(shelves)
            posterRound += 1
            problem = nil
        } catch ZestError.chooseProfile { await switchProfile() } catch is CancellationError {} catch { if !Task.isCancelled { shelves = []; problem = Self.describe(error) } }
    }
    /// Nil when it worked, or what to tell the person.
    func use(_ p: Profile, pin: String = "") async -> LocalizedStringResource? {
        guard let client else { return nil }
        do { try await client.use(p, pin: pin) } catch { return Self.describe(error) }
        clearLibrary()
        profile = p
        stage = .library
        return nil
    }
    func switchProfile() async {
        clearLibrary()
        profile = nil
        await client?.leaveProfile()
        do { profiles = try await client?.profiles() ?? []; problem = nil } catch { problem = Self.describe(error) }
        stage = .profiles
    }
    private func clearLibrary() { unidentified = 0; shelves = []; index = SearchIndex([]); going = []; items = [:]; posters.clear() }
    /// The latest copy of an item, with where this profile stopped.
    func latest(_ i: MediaItem) -> MediaItem { items[i.id] ?? i }
    func setWatched(_ i: MediaItem, _ watched: Bool) async {
        do { try await client?.setWatched(i.id, watched); await refresh() } catch { problem = Self.describe(error) }
    }
    func forget() { unidentified = 0; profile = nil; profiles = []; going = []; items = [:]; SecretStore.clear(); posters.clear(); client = nil; shelves = []; index = SearchIndex([]); problem = nil; stage = .setup }

    static func describe(_ e: Error) -> LocalizedStringResource {
        switch e as? ZestError {
        case .wrongDetails: "That email or private code doesn’t match this server."
        case .wrongServer: "This isn’t the server you paired with. If you set the server up again, forget it here and pair again."
        case .denied: "This device isn’t approved. Ask whoever runs the server to approve it, or pair again."
        case .notAllowed: "This profile can’t change the library."
        case .wrongPin: "That PIN isn’t right."
        case .tooManyPins: "Too many wrong PINs. Wait five minutes, then try again."
        case .notConfirmed: "The numbers didn’t match, so nothing was saved. Remove this device in your server’s web admin, then try again. If it happens twice, change your private code."
        case .missing: "That video isn’t on the server any more, or this profile can’t see it. Pull down on the library to refresh it."
        case .unplayable: "This video needs converting before Zest can play it."
        case .unsafeVideo: "This file tries to fetch video from another address, or can’t be read, so Zest won’t play it."
        case .remote: "The server couldn’t do that. Check what you entered and try again."
        case .timedOut: "Your server is taking too long to answer. Try again in a moment."
        case .notFound: "Zest couldn’t find your server. At home, check that Local Network is on for Zest in Settings. Away from home, remote access has to be on in your server’s web admin."
        default: "Zest couldn’t reach your server. Check that it’s running. Away from home, remote access has to be on in your server’s web admin."
        }
    }
}
