import AVKit
import SwiftUI
import ZestKit

struct ProblemLabel: View {
    let text: LocalizedStringResource
    var body: some View {
        Label { Text(text) } icon: { Image(systemName: "exclamationmark.triangle.fill") }
            .font(.callout).padding().frame(maxWidth: .infinity, alignment: .leading)
            .background(Color.zestRaised, in: .rect(cornerRadius: 18)).accessibilityIdentifier("problem")
    }
}

struct SetupView: View {
    @Environment(AppModel.self) private var model
    @State private var email = ""
    @State private var code = ""
    @State private var address = ""
    @State private var manual = false
    var body: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 20) {
                HStack(spacing: 10) {
                    Image("Logo").resizable().scaledToFit().frame(width: 44).accessibilityHidden(true)
                    Text(verbatim: "Zest").font(.zest(24).weight(.semibold))
                    Text("by ZestDeck").font(.subheadline).foregroundStyle(Color.zestDim)
                }
                VStack(alignment: .leading, spacing: 8) {
                    Text("Pair with your server").font(.zest(34, .largeTitle).weight(.medium)).accessibilityAddTraits(.isHeader)
                    Text("Use the email and private code from when you set up your server. They stay on this device.").foregroundStyle(Color.zestDim)
                }
                .padding(.top, 20)
                if let p = model.problem { ProblemLabel(text: p) }
                field("Email") { TextField("Email", text: $email, prompt: Text(verbatim: "")).keyboardType(.emailAddress).textContentType(.emailAddress).accessibilityIdentifier("email") }
                field("Private code") { TextField("Private code", text: $code, prompt: Text(verbatim: "")).accessibilityIdentifier("code") }
                if manual { field("Server address") { TextField("Server address", text: $address, prompt: Text(verbatim: "192.168.1.20").foregroundStyle(Color.zestDim)).keyboardType(.URL).accessibilityIdentifier("address") } }
                Button("Pair this device") { model.pair(email: email, code: code, address: manual ? address : "") }
                    .buttonStyle(ZestButton()).disabled(!email.contains("@") || code.isEmpty || (manual && address.isEmpty)).accessibilityIdentifier("pair").padding(.top, 4)
                Button(manual ? "Find my server automatically" : "Enter the server’s address") { manual.toggle() }
                    .font(.callout).foregroundStyle(Color.zestBright).frame(maxWidth: .infinity, minHeight: 44).accessibilityIdentifier("manual")
            }
            .padding(24).frame(maxWidth: 460).frame(maxWidth: .infinity)
        }
        .scrollDismissesKeyboard(.interactively).background(Color.zestNavy)
    }
    private func field(_ label: LocalizedStringKey, @ViewBuilder _ f: () -> some View) -> some View {
        VStack(alignment: .leading, spacing: 6) {
            Text(label).font(.callout).accessibilityHidden(true)
            f().textInputAutocapitalization(.never).autocorrectionDisabled().padding(14)
                .background(Color.zestRaised, in: .rect(cornerRadius: 12))
                .overlay(RoundedRectangle(cornerRadius: 12).stroke(Color.zestDim.opacity(0.55)))
        }
    }
}

struct WaitingView: View {
    @Environment(AppModel.self) private var model
    let number: String?
    var body: some View {
        VStack(spacing: 20) {
            Spacer()
            if let number {
                Text("Check this number").font(.zest(28).weight(.medium)).accessibilityAddTraits(.isHeader)
                Text(verbatim: "\(number.prefix(3)) \(number.suffix(3))").font(.zest(76, .largeTitle).weight(.semibold)).monospacedDigit().lineLimit(1).minimumScaleFactor(0.5)
                    .foregroundStyle(Color.zestBright).accessibilityIdentifier("number").accessibilityLabel(Text(verbatim: number.map(String.init).joined(separator: " ")))
                Text("On your server, approve this device only if you see the same number.").multilineTextAlignment(.center).foregroundStyle(Color.zestDim)
            }
            HStack(spacing: 10) { ProgressView(); Text(number == nil ? "Looking for your server" : "Waiting for approval") }.padding(.top, 8)
            Spacer()
            Button("Cancel") { model.cancelPairing() }.foregroundStyle(Color.zestBright).frame(minWidth: 120, minHeight: 44)
        }
        .padding(24).frame(maxWidth: 460).frame(maxWidth: .infinity, maxHeight: .infinity).background(Color.zestNavy)
    }
}

struct LibraryView: View {
    @Environment(AppModel.self) private var model
    @State private var playing: MediaItem?
    @State private var confirming = false
    var body: some View {
        NavigationStack {
            List {
                if let p = model.problem { ProblemLabel(text: p).listRowBackground(Color.clear) }
                ForEach(model.items) { item in
                    Button { playing = item } label: {
                        HStack(spacing: 16) {
                            VStack(alignment: .leading, spacing: 2) {
                                Text(verbatim: item.title).font(.zest(18, .headline).weight(.medium)).foregroundStyle(Color.zestInk)
                                if !item.folder.isEmpty { Text(verbatim: item.folder).font(.subheadline).foregroundStyle(Color.zestDim) }
                            }
                            Spacer(minLength: 0)
                            Image(systemName: "play.fill").foregroundStyle(Color.zestOrange).accessibilityHidden(true)
                        }
                    }
                    .listRowBackground(Color.zestRaised).accessibilityIdentifier("item")
                }
            }
            .scrollContentBackground(.hidden).background(Color.zestNavy)
            .overlay {
                if model.items.isEmpty, model.problem == nil {
                    if model.loading { ProgressView() } else { ContentUnavailableView("No videos yet", systemImage: "film", description: Text("Add a library in your server’s web admin. MP4 and MOV videos will appear here.")) }
                }
            }
            .navigationTitle("Library").refreshable { await model.refresh() }.task { await model.refresh() }
            .toolbar { Menu("Server options", systemImage: "ellipsis") { Button("Forget server", systemImage: "trash", role: .destructive) { confirming = true } } }
            .confirmationDialog("Forget this server?", isPresented: $confirming, titleVisibility: .visible) {
                Button("Forget server", role: .destructive) { model.forget() }
            } message: { Text("You’ll need your email and private code to pair again.") }
        }
        .fullScreenCover(item: $playing) { item in if let c = model.client { PlayerScreen(client: c, item: item) } }
    }
}

struct PlayerScreen: View {
    let client: ZestClient, item: MediaItem
    @Environment(\.dismiss) private var dismiss
    @State private var player: AVPlayer?
    @State private var server: PlaybackServer?
    @State private var problem: LocalizedStringResource?
    var body: some View {
        ZStack {
            Color.black.ignoresSafeArea()
            if let problem {
                VStack(spacing: 16) { ProblemLabel(text: problem); Button("Close") { dismiss() } }.padding()
            } else if let player { Player(player: player) { dismiss() }.ignoresSafeArea() } else { ProgressView() }
        }
        .task {
            do {
                try? AVAudioSession.sharedInstance().setCategory(.playback, mode: .moviePlayback)
                let s = try PlaybackServer(client: client, item: item)
                server = s
                let p = AVPlayer(url: try await s.start())
                player = p
                p.play()
                while !Task.isCancelled {
                    if p.currentItem?.status == .failed { problem = "Zest can’t play this video on this device yet."; player = nil; break }
                    try await Task.sleep(for: .milliseconds(500))
                }
            } catch is CancellationError {} catch { problem = AppModel.describe(error) }
        }
        .onDisappear { player?.pause(); server?.stop() }
    }
}

private struct Player: UIViewControllerRepresentable {
    let player: AVPlayer
    let onClose: () -> Void
    func makeCoordinator() -> Coordinator { Coordinator(onClose) }
    func makeUIViewController(context: Context) -> AVPlayerViewController {
        let v = AVPlayerViewController()
        v.player = player
        v.delegate = context.coordinator
        return v
    }
    func updateUIViewController(_ v: AVPlayerViewController, context: Context) {}
    final class Coordinator: NSObject, AVPlayerViewControllerDelegate {
        let onClose: () -> Void
        init(_ f: @escaping () -> Void) { onClose = f }
        func playerViewController(_: AVPlayerViewController, willEndFullScreenPresentationWithAnimationCoordinator c: any UIViewControllerTransitionCoordinator) { onClose() }
    }
}
