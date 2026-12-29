import AVKit
import Combine
import SwiftUI
import ZestKit

/// What to play. Shown with `fullScreenCover(item:)`, which hands over the values as they are when the button is pressed.
struct Playing: Identifiable {
    let id = UUID()
    let item: MediaItem
    let from: Double  // seconds
    var subtitle: (index: Int, format: String)?
    var follows = false  // started by the episode before it, so its subtitles have yet to be found
}

/// Plays a video, and then the episodes after it if that is wanted.
struct PlayerScreen: View {
    let client: ZestClient
    @State var now: Playing
    var body: some View {
        VideoScreen(client: client, playing: now) { now = Playing(item: $0, from: $0.resume ?? 0, follows: true) }.id(now.id)  // nothing left over from the last one
    }
}

private struct VideoScreen: View {
    let client: ZestClient, playing: Playing
    let goOn: (MediaItem) -> Void
    private var item: MediaItem { playing.item }
    private var from: Double { playing.from }
    @State private var next: MediaItem?  // this one has ended
    @State private var landed = false  // playing began where it should
    @Environment(AppModel.self) private var model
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
            } else if let player {
                Player(player: player, subtitles: subtitles) { dismiss() }.ignoresSafeArea().disabled(next != nil)  // the remote goes to what is on top
            } else {
                Working(text: from > 0 ? "Finding your place" : "Loading")
#if os(iOS)
                Button("Close", systemImage: "xmark") { dismiss() }.labelStyle(.iconOnly).font(.title3.weight(.semibold)).frame(width: 48, height: 48).contentShape(.circle).background(.white.opacity(0.14), in: .circle)
                    .padding(16).frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topLeading)
#endif
            }
            if let next { NextEpisode(item: next) { goOn(next) } cancel: { dismiss() } }
        }
        .onReceive(NotificationCenter.default.publisher(for: AVPlayerItem.didPlayToEndTimeNotification).receive(on: DispatchQueue.main)) { n in
            guard next == nil, let p = player, let i = p.currentItem, n.object as? AVPlayerItem === i else { return }
            let place = place(p)
            Task { await save(place) }  // in case the app is closed
            next = model.next(after: item)
        }
#if os(tvOS)
        .onExitCommand { dismiss() }
#endif
        .alert("Subtitles couldn’t be loaded", isPresented: $noSubtitles) { Button("Play without them") { player?.play() }; Button("Close", role: .cancel) { dismiss() } }
        .task {
            do {
                try? AVAudioSession.sharedInstance().setCategory(.playback, mode: .moviePlayback)
                let s = try PlaybackServer(client: client, item: item)
                server = s
                var subtitle = playing.subtitle
                let language = model.subtitles
                if playing.follows, !language.isEmpty {
                    do {
                        let all = try await client.details(item.id).subtitles
                        subtitle = all.firstIndex { $0.language == language }.map { ($0, all[$0].format) }
                    } catch is CancellationError { return } catch { noSubtitles = true }
                }
                if let subtitle {
                    do {
                        let t = try await client.subtitles(item.id, index: subtitle.index, format: subtitle.format)
                        if t.cues.isEmpty { noSubtitles = true } else { subtitles = t }
                    } catch is CancellationError { return } catch { noSubtitles = true }
                }
                if try await s.leadsElsewhere() { throw ZestError.unsafeVideo }
                // It may not use any other file or address either.
                let p = AVPlayer(playerItem: AVPlayerItem(asset: AVURLAsset(url: try await s.start(), options: [AVURLAssetReferenceRestrictionsKey: AVAssetReferenceRestrictions.forbidAll.rawValue])))
                if subtitles != nil {  // the file may hold the same subtitles, which iOS would show as well
                    p.appliesMediaSelectionCriteriaAutomatically = false
                    if let i = p.currentItem, let g = try? await i.asset.loadMediaSelectionGroup(for: .legible) { i.select(nil, in: g) }
                }
                if let sound = model.profile?.audio, !sound.isEmpty, let i = p.currentItem, let g = try? await i.asset.loadMediaSelectionGroup(for: .audible),
                   let o = AVMediaSelectionGroup.mediaSelectionOptions(from: g.options, filteredAndSortedAccordingToPreferredLanguages: [sound]).first { i.select(o, in: g) }
                // Shown once it is at the right place, so the start is not seen first.
                landed = from <= 0
                for _ in 0..<5 where !landed {
                    while p.currentItem?.status == .unknown { try await Task.sleep(for: .milliseconds(50)) }  // seeking works only once it is ready
                    guard p.currentItem?.status == .readyToPlay else { break }
                    let there = await p.seek(to: CMTime(seconds: from, preferredTimescale: 600), toleranceBefore: CMTime(value: 2, timescale: 1), toleranceAfter: .zero)
                    try Task.checkCancellation()
                    landed = there && p.currentTime().seconds > from - 10
                    if !landed { try await Task.sleep(for: .milliseconds(200)) }
                }
                player = p
                if !noSubtitles { p.play() }
                var ticks = 0
                while !Task.isCancelled {
                    if p.currentItem?.status == .failed { problem = "Zest can’t play this video on this device yet."; player = nil; break }
                    try await Task.sleep(for: .milliseconds(500))
                    ticks += 1
                    if ticks % 20 == 0, p.rate > 0 { let place = place(p); Task { await save(place) } }  // in case the app is closed
                }
            } catch is CancellationError {} catch { problem = AppModel.describe(error) }
        }
        .onDisappear {
            player?.pause()
            let place = player.flatMap(place)
            server?.stop()
            Task { await save(place); await model.refresh() }
        }
    }
    private func place(_ p: AVPlayer) -> (Double, Double)? {
        guard let d = p.currentItem?.duration.seconds, d.isFinite, d > 0, p.currentTime().seconds.isFinite else { return nil }
        guard landed || p.currentTime().seconds > 60 else { return nil }  // keeps the place it could not go to
        return (max(0, p.currentTime().seconds), d)
    }
    private func save(_ place: (Double, Double)?) async {
        guard let place, model.profile?.history == true else { return }
        try? await client.progress(item.id, position: place.0, duration: place.1)
    }
}

/// Shown when an episode ends, until the next one starts.
private struct NextEpisode: View {
    let item: MediaItem
    let play: () -> Void, cancel: () -> Void
    @Environment(\.scenePhase) private var phase
    @State private var left = 10
    @FocusState private var ready: Bool
#if os(tvOS)
    private static let poster = 240.0, width = 900.0, title = 56.0
#else
    private static let poster = 96.0, width = 460.0, title = 28.0
#endif
    var body: some View {
        ZStack {
            Color.black.opacity(0.85).ignoresSafeArea()
            ViewThatFits(in: .vertical) { card; ScrollView { card } }
        }
        .foregroundStyle(Color.zestInk).accessibilityAddTraits(.isModal)
        .task(id: phase) {
            guard phase == .active else { return }  // waits while the device is locked or another app is open
            while left > 0 {
                do { try await Task.sleep(for: .seconds(1)) } catch { return }
                left -= 1
            }
            play()
        }
    }
    private var card: some View {
        VStack(alignment: .leading, spacing: 24) {
            HStack(alignment: .top, spacing: 18) {
                Poster(item: item, name: item.title, show: !item.artwork).frame(width: Self.poster)
                VStack(alignment: .leading, spacing: 6) {
                    Text("Next episode").foregroundStyle(Color.zestDim)
                    Text(verbatim: item.title).font(.zest(Self.title).weight(.medium)).accessibilityAddTraits(.isHeader)
                    Text("Season \(item.season), episode \(item.episodes)").foregroundStyle(Color.zestDim)
                    Text("Starts in ^[\(left) second](inflect: true)").monospacedDigit().foregroundStyle(Color.zestDim).padding(.top, 6)
                }
            }
            VStack(spacing: 6) {
                Button(action: play) { Label("Play now", systemImage: "play.fill") }.buttonStyle(ZestButton()).focused($ready).accessibilityIdentifier("next-play")
#if os(tvOS)
                Button("Cancel", action: cancel).buttonStyle(ZestButton()).padding(.top, 12).accessibilityIdentifier("next-cancel")
#else
                Button(action: cancel) { Text("Cancel").foregroundStyle(Color.zestBright).frame(maxWidth: .infinity, minHeight: 44).contentShape(.rect) }.accessibilityIdentifier("next-cancel")
#endif
            }
        }
        .padding(24).frame(maxWidth: Self.width).onAppear { ready = true }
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

    @MainActor final class Coordinator: NSObject, @MainActor AVPlayerViewControllerDelegate {
        let onClose: () -> Void
        private var observer: Any?
        private var player: AVPlayer?
        init(_ f: @escaping () -> Void) { onClose = f }
#if os(iOS)
        func playerViewController(_: AVPlayerViewController, willEndFullScreenPresentationWithAnimationCoordinator c: any UIViewControllerTransitionCoordinator) { onClose() }
#endif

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
#if os(tvOS)
                    let shape = p.currentItem?.presentationSize ?? .zero
                    let box = shape.height > 0 ? AVMakeRect(aspectRatio: shape, insideRect: v.view.bounds) : .zero
#else
                    let box = v.videoBounds
#endif
                    if box.height > 0 { picture.constant = box.maxY - v.view.bounds.midY - 10 }
                }
            }
        }
        func stop() { if let observer { player?.removeTimeObserver(observer) }; observer = nil; player = nil }
    }
}

private final class SubtitleLabel: UILabel {
    private static var size: Double { switch UIDevice.current.userInterfaceIdiom { case .tv: 46; case .pad: 28; default: 20 } }
    private let pad = UIEdgeInsets(top: 4, left: 10, bottom: 4, right: 10)
    init() {
        super.init(frame: .zero)
        numberOfLines = 0; textAlignment = .center; textColor = .white; isHidden = true
        font = UIFontMetrics(forTextStyle: .title3).scaledFont(for: .systemFont(ofSize: Self.size * Preferences.subtitleScale, weight: .semibold), maximumPointSize: max(44, Self.size * 1.3) * max(1, Preferences.subtitleScale))
        adjustsFontForContentSizeCategory = true
        backgroundColor = .black.withAlphaComponent(0.6); layer.cornerRadius = 8; clipsToBounds = true
        accessibilityIdentifier = "subtitle"
    }
    required init?(coder: NSCoder) { nil }
    func show(_ s: String?) { if text != s { text = s; isHidden = s == nil } }
    override func drawText(in r: CGRect) { super.drawText(in: r.inset(by: pad)) }
    override func textRect(forBounds b: CGRect, limitedToNumberOfLines n: Int) -> CGRect { super.textRect(forBounds: b.inset(by: pad), limitedToNumberOfLines: n).inset(by: UIEdgeInsets(top: -pad.top, left: -pad.left, bottom: -pad.bottom, right: -pad.right)) }
}
