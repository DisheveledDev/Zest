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
                case .library: LibraryView()
                }
            }
            .environment(model).tint(.zestBright).foregroundStyle(Color.zestInk).preferredColorScheme(.dark)
        }
    }
}

@MainActor @Observable final class AppModel {
    enum Stage: Equatable { case setup, waiting(String?), library }
    private(set) var stage = Stage.setup
    private(set) var items: [MediaItem] = []
    private(set) var loading = false
    var problem: LocalizedStringResource?
    private(set) var client: ZestClient?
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
        do { items = try await client.list(); problem = nil } catch is CancellationError {} catch { items = []; problem = Self.describe(error) }
    }
    func forget() { SecretStore.clear(); client = nil; items = []; problem = nil; stage = .setup }

    static func describe(_ e: Error) -> LocalizedStringResource {
        switch e as? ZestError {
        case .wrongDetails: "That email or private code doesn’t match this server."
        case .wrongServer: "This isn’t the server you paired with. If you set the server up again, forget it here and pair again."
        case .denied: "This device isn’t approved. Ask whoever runs the server to approve it, or pair again."
        case .notFound: "Zest couldn’t find your server. Check that you’re on the same network, and that Local Network is on for Zest in Settings."
        default: "Zest couldn’t reach your server. Check that it’s running and that you’re on the same network."
        }
    }
}
