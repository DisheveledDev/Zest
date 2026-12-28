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
                case .profiles: ProfilesView()
                case .library: LibraryView()
                }
            }
            .environment(model).tint(.zestBright).foregroundStyle(Color.zestInk).preferredColorScheme(.dark)
        }
    }
}

@MainActor @Observable final class AppModel {
    enum Stage: Equatable { case setup, waiting(String?), profiles, library }
    private(set) var stage = Stage.setup
    private(set) var shelves: [Shelf] = []
    private(set) var profiles: [Profile] = []
    private(set) var unidentified = 0
    private(set) var profile: Profile?
    private(set) var going: [MediaItem] = []  // to continue watching
    private var items: [String: MediaItem] = [:]
    private(set) var loading = false
    var problem: LocalizedStringResource?
    private(set) var client: ZestClient?
    let posters = PosterStore()
    private var pairing: Task<Void, Never>?

    init() {
        useZestTitles()
        if let s = SecretStore.load() { client = ZestClient(s); stage = .library }
    }

    func pair(email: String, code: String, address: String) {
        problem = nil
        stage = .waiting(nil)
        let name = UIDevice.current.name
        pairing = Task {
            do {
                let s = try await ZestClient.pair(email: email, code: code, address: address.isEmpty ? nil : address, deviceName: name) { n in
                    Task { @MainActor in if case .waiting = self.stage { self.stage = .waiting(n) } }
                }
                try SecretStore.save(s)
                client = ZestClient(s)
                stage = .library
            } catch { stage = .setup; if !Task.isCancelled { problem = Self.describe(error) } }
        }
    }
    func cancelPairing() { pairing?.cancel(); stage = .setup }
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
    private func clearLibrary() { unidentified = 0; shelves = []; going = []; items = [:]; posters.clear() }
    /// The latest copy of an item, with where this profile stopped.
    func latest(_ i: MediaItem) -> MediaItem { items[i.id] ?? i }
    func setWatched(_ i: MediaItem, _ watched: Bool) async {
        do { try await client?.setWatched(i.id, watched); await refresh() } catch { problem = Self.describe(error) }
    }
    func forget() { unidentified = 0; profile = nil; profiles = []; going = []; items = [:]; SecretStore.clear(); posters.clear(); client = nil; shelves = []; problem = nil; stage = .setup }

    static func describe(_ e: Error) -> LocalizedStringResource {
        switch e as? ZestError {
        case .wrongDetails: "That email or private code doesn’t match this server."
        case .wrongServer: "This isn’t the server you paired with. If you set the server up again, forget it here and pair again."
        case .denied: "This device isn’t approved. Ask whoever runs the server to approve it, or pair again."
        case .notAllowed: "This profile can’t change the library."
        case .wrongPin: "That PIN isn’t right."
        case .tooManyPins: "Too many wrong PINs. Wait five minutes, then try again."
        case .notFound: "Zest couldn’t find your server. Check that you’re on the same network, and that Local Network is on for Zest in Settings."
        default: "Zest couldn’t reach your server. Check that it’s running and that you’re on the same network."
        }
    }
}
