import AVKit
import SwiftUI
import ZestKit

struct PlayerScreen: View {
    let client: ZestClient, item: MediaItem
    let subtitle: (index: Int, format: String)?
    @Environment(\.dismiss) private var dismiss
    @State private var player: AVPlayer?
    @State private var server: PlaybackServer?
    @State private var subtitles: Subtitles?
    @State private var problem: LocalizedStringResource?
    @State private var noSubtitles = false
    var body: some View {
        ZStack {
            Color.black.ignoresSafeArea()
            if let problem {
                VStack(spacing: 16) { ProblemLabel(text: problem); Button("Close") { dismiss() } }.padding()
            } else if let player { Player(player: player, subtitles: subtitles) { dismiss() }.ignoresSafeArea() } else { ProgressView() }
        }
        .alert("Subtitles couldn’t be loaded", isPresented: $noSubtitles) { Button("Play without them") { player?.play() }; Button("Close", role: .cancel) { dismiss() } }
        .task {
            do {
                try? AVAudioSession.sharedInstance().setCategory(.playback, mode: .moviePlayback)
                let s = try PlaybackServer(client: client, item: item)
                server = s
                if let subtitle {
                    do {
                        let t = try await client.subtitles(item.id, index: subtitle.index, format: subtitle.format)
                        if t.cues.isEmpty { noSubtitles = true } else { subtitles = t }
                    } catch is CancellationError { return } catch { noSubtitles = true }
                }
                let p = AVPlayer(url: try await s.start())
                player = p
                if !noSubtitles { p.play() }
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
    let subtitles: Subtitles?
    let onClose: () -> Void
    func makeCoordinator() -> Coordinator { Coordinator(onClose) }
    func makeUIViewController(context: Context) -> AVPlayerViewController {
        let v = AVPlayerViewController()
        v.player = player
        v.delegate = context.coordinator
        if let subtitles { context.coordinator.show(subtitles, in: v, player) }
        return v
    }
    func updateUIViewController(_ v: AVPlayerViewController, context: Context) {}
    static func dismantleUIViewController(_ v: AVPlayerViewController, coordinator: Coordinator) { coordinator.stop() }

    @MainActor final class Coordinator: NSObject, @preconcurrency AVPlayerViewControllerDelegate {
        let onClose: () -> Void
        private var observer: Any?
        private var player: AVPlayer?
        init(_ f: @escaping () -> Void) { onClose = f }
        func playerViewController(_: AVPlayerViewController, willEndFullScreenPresentationWithAnimationCoordinator c: any UIViewControllerTransitionCoordinator) { onClose() }

        /// Drawn over the picture and under the controls, following the user's text size.
        func show(_ s: Subtitles, in v: AVPlayerViewController, _ p: AVPlayer) {
            guard let over = v.contentOverlayView else { return }
            let label = SubtitleLabel()
            label.translatesAutoresizingMaskIntoConstraints = false
            over.addSubview(label)
            let bottom = label.bottomAnchor.constraint(lessThanOrEqualTo: over.safeAreaLayoutGuide.bottomAnchor, constant: -12)
            let picture = label.bottomAnchor.constraint(equalTo: over.centerYAnchor)  // moved to the foot of the picture below
            picture.priority = .defaultHigh
            NSLayoutConstraint.activate([bottom, picture, label.centerXAnchor.constraint(equalTo: over.centerXAnchor), label.widthAnchor.constraint(lessThanOrEqualTo: over.safeAreaLayoutGuide.widthAnchor, multiplier: 0.9)])
            player = p
            observer = p.addPeriodicTimeObserver(forInterval: CMTime(value: 1, timescale: 10), queue: .main) { [weak v, weak label] t in
                MainActor.assumeIsolated {
                    guard let v, let label else { return }
                    label.show(s.text(at: t.seconds))
                    let box = v.videoBounds
                    if box.height > 0 { picture.constant = box.maxY - v.view.bounds.midY - 10 }
                }
            }
        }
        func stop() { if let observer { player?.removeTimeObserver(observer) }; observer = nil; player = nil }
    }
}

private final class SubtitleLabel: UILabel {
    private let pad = UIEdgeInsets(top: 4, left: 10, bottom: 4, right: 10)
    init() {
        super.init(frame: .zero)
        numberOfLines = 0; textAlignment = .center; textColor = .white; isHidden = true
        font = UIFontMetrics(forTextStyle: .title3).scaledFont(for: .systemFont(ofSize: UIDevice.current.userInterfaceIdiom == .pad ? 28 : 20, weight: .semibold), maximumPointSize: 44)
        adjustsFontForContentSizeCategory = true
        backgroundColor = .black.withAlphaComponent(0.6); layer.cornerRadius = 8; clipsToBounds = true
        accessibilityIdentifier = "subtitle"
    }
    required init?(coder: NSCoder) { nil }
    func show(_ s: String?) { if text != s { text = s; isHidden = s == nil } }
    override func drawText(in r: CGRect) { super.drawText(in: r.inset(by: pad)) }
    override func textRect(forBounds b: CGRect, limitedToNumberOfLines n: Int) -> CGRect { super.textRect(forBounds: b.inset(by: pad), limitedToNumberOfLines: n).inset(by: UIEdgeInsets(top: -pad.top, left: -pad.left, bottom: -pad.bottom, right: -pad.right)) }
}
