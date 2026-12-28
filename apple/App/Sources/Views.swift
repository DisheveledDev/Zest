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
            VStack(spacing: 18) {
                Image("Logo").resizable().scaledToFit().frame(width: 96).accessibilityHidden(true)
                VStack(spacing: 4) {
                    Text(verbatim: "Zest").font(.zest(44, .largeTitle).weight(.semibold))
                    Text("by ZestDeck").font(.subheadline).foregroundStyle(Color.zestDim)
                }
                Text("Enter the email and private code from your server. They stay on this device.")
                    .multilineTextAlignment(.center).foregroundStyle(Color.zestDim)
                if let p = model.problem { ProblemLabel(text: p) }
                field { TextField("Email", text: $email).keyboardType(.emailAddress).accessibilityIdentifier("email") }
                field { TextField("Private code", text: $code).accessibilityIdentifier("code") }
                if manual { field { TextField("Server address", text: $address).keyboardType(.URL).accessibilityIdentifier("address") } }
                Button("Pair this device") { model.pair(email: email, code: code, address: manual ? address : "") }
                    .buttonStyle(ZestButton()).disabled(!email.contains("@") || code.isEmpty).accessibilityIdentifier("pair")
                Button(manual ? "Find my server automatically" : "Enter an address instead") { manual.toggle() }.font(.callout).accessibilityIdentifier("manual")
            }
            .padding(24).frame(maxWidth: 460).frame(maxWidth: .infinity)
        }
        .scrollDismissesKeyboard(.interactively).background(Color.zestNavy)
    }
    private func field(@ViewBuilder _ f: () -> some View) -> some View {
        f().textInputAutocapitalization(.never).autocorrectionDisabled().padding(14)
            .background(Color.zestRaised, in: .rect(cornerRadius: 12))
            .overlay(RoundedRectangle(cornerRadius: 12).stroke(Color.zestDim.opacity(0.32)))
    }
}

struct WaitingView: View {
    @Environment(AppModel.self) private var model
    let number: String?
    var body: some View {
        VStack(spacing: 22) {
            if let number {
                Text("Waiting for approval").font(.zest(28).weight(.medium))
                Text(verbatim: "\(number.prefix(3)) \(number.suffix(3))").font(.zest(60, .largeTitle).weight(.semibold)).monospacedDigit()
                    .foregroundStyle(Color.zestBright).accessibilityIdentifier("number").accessibilityLabel(Text(verbatim: number))
                Text("Approve this device on your server only if it shows the same number.").multilineTextAlignment(.center).foregroundStyle(Color.zestDim)
            } else { Text("Looking for your server").font(.zest(28).weight(.medium)) }
            ProgressView()
            Button("Cancel") { model.cancelPairing() }
        }
        .padding(24).frame(maxWidth: .infinity, maxHeight: .infinity).background(Color.zestNavy)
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
                        HStack {
                            Image(systemName: "play.circle.fill").font(.title2).foregroundStyle(Color.zestOrange)
                            VStack(alignment: .leading) {
                                Text(verbatim: item.title).font(.zest(18, .headline).weight(.medium)).foregroundStyle(Color.zestInk)
                                if !item.folder.isEmpty { Text(verbatim: item.folder).font(.caption).foregroundStyle(Color.zestDim) }
                            }
                        }
                    }
                    .listRowBackground(Color.zestRaised).accessibilityIdentifier("item")
                }
            }
            .scrollContentBackground(.hidden).background(Color.zestNavy)
            .overlay {
                if model.items.isEmpty, model.problem == nil {
                    if model.loading { ProgressView() } else { ContentUnavailableView("No videos yet", systemImage: "film", description: Text("Add MP4 or MOV files to your server's media folder.")) }
                }
            }
            .navigationTitle("Library").refreshable { await model.refresh() }.task { await model.refresh() }
            .toolbar { Button("Forget server", systemImage: "rectangle.portrait.and.arrow.right") { confirming = true } }
            .confirmationDialog("Forget this server?", isPresented: $confirming, titleVisibility: .visible) {
                Button("Forget server", role: .destructive) { model.forget() }
            } message: { Text("You'll need the email and private code to pair again.") }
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
                    if p.currentItem?.status == .failed { problem = "This video can't be played on this device yet."; player = nil; break }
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
