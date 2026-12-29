import SwiftUI
import ZestKit

struct ProfilesView: View {
    @Environment(AppModel.self) private var model
    @State private var asking: Profile?
    @State private var pin = ""
    @State private var busy = false
    @State private var settings = false
    var body: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 24) {
                HStack(alignment: .firstTextBaseline) {
                    Text("Who’s watching?").font(.zest(34, .largeTitle).weight(.medium)).accessibilityAddTraits(.isHeader)
                    Spacer(minLength: 0)
                    Button("Settings", systemImage: "gearshape") { settings = true }.labelStyle(.iconOnly).font(.title3).foregroundStyle(Color.zestBright).frame(width: 44, height: 44).contentShape(.rect)
                }
                if model.servers.count > 1, let s = model.server { Text(verbatim: s.label).foregroundStyle(Color.zestDim).padding(.top, -16) }
                if let p = model.problem { ProblemLabel(text: p) }
                VStack(spacing: 0) {
                    ForEach(model.profiles) { p in
                        Button { model.problem = nil; if p.pin { pin = ""; asking = p } else { choose(p, "") } } label: {
                            HStack(spacing: 16) {
                                Text(verbatim: String(p.name.prefix(1)).uppercased()).font(.zest(24, .title2).weight(.medium)).foregroundStyle(Color.zestDim)
                                    .frame(minWidth: 56, minHeight: 56).background(Color.zestSlate, in: .rect(cornerRadius: 12)).accessibilityHidden(true)
                                Text(verbatim: p.name).font(.zest(22, .title2).weight(.medium)).multilineTextAlignment(.leading)
                                Spacer(minLength: 0)
                                if p.pin { Image(systemName: "lock.fill").foregroundStyle(Color.zestDim).accessibilityLabel(Text("Needs a PIN")) }
                            }
                            .padding(.vertical, 12).contentShape(.rect)
                        }
                        .buttonStyle(.plain).accessibilityIdentifier("profile")
                        Divider().overlay(Color.zestDim.opacity(0.2))
                    }
                }
                if model.profiles.isEmpty, !model.loading { Button("Try again") { Task { await model.switchProfile() } }.buttonStyle(ZestButton()) }
            }
            .padding(24).frame(maxWidth: 460).frame(maxWidth: .infinity).disabled(busy)
        }
        .background(Color.zestNavy)
        .overlay { if busy { Working(text: "Opening the library") } else if model.loading, model.profiles.isEmpty { Working(text: "Connecting") } }
        .sheet(isPresented: $settings) { SettingsView() }
        .alert(Text("PIN for \(asking?.name ?? "")"), isPresented: Binding { asking != nil } set: { if !$0 { asking = nil } }, presenting: asking) { p in
            SecureField("PIN", text: $pin).keyboardType(.numberPad)
            Button("Continue") { choose(p, pin) }
            Button("Cancel", role: .cancel) {}
        }
    }
    private func choose(_ p: Profile, _ pin: String) {
        busy = true
        Task { model.problem = await model.use(p, pin: pin); busy = false }
    }
}

/// A video to carry on with, or the next episode of a series.
struct ContinueTile: View {
    @Environment(AppModel.self) private var model
    let item: MediaItem
    var body: some View {
        let series = !item.show.isEmpty, name = series ? item.show : item.title
        NavigationLink(value: item) {
            VStack(alignment: .leading, spacing: 3) {
                Poster(item: item, name: name, show: series).fixedSize(horizontal: false, vertical: true)
                    .overlay(alignment: .bottom) { if let f = item.fraction { ProgressBar(fraction: f).padding(8) } }.padding(.bottom, 5)
                CardText(name: name) {
                    HStack(spacing: 8) {
                        if item.episode > 0 { Text("S\(item.season) E\(item.episodes)").accessibilityLabel(Text("Season \(item.season), episode \(item.episode)")) }
                        if let m = item.minutesLeft { Text("\(m) min left") } else if item.episode == 0 { Text(verbatim: " ") }
                    }
                }
            }
            .contentShape(.rect)
        }
        .buttonStyle(.plain).accessibilityElement(children: .combine).accessibilityIdentifier("continue")
    }
}
struct ProgressBar: View {
    let fraction: Double
    var body: some View {
        GeometryReader { g in
            Capsule().fill(Color.zestNavy.opacity(0.8)).overlay(alignment: .leading) { Capsule().fill(Color.zestBright).frame(width: max(5, g.size.width * fraction)) }
        }
        .frame(height: 5).accessibilityHidden(true)
    }
}
struct WatchedMark: View {
    var body: some View { Image(systemName: "checkmark").font(.footnote.weight(.semibold)).foregroundStyle(Color.zestBright).accessibilityLabel(Text("Watched")) }
}
extension MediaItem {
    /// "3", or "3–4" for a file that holds both.
    var episodes: String { if let last, last > episode { "\(episode)–\(last)" } else { String(episode) } }
    /// Where to resume, if it was started and not finished.
    var resume: Double? { position.flatMap { $0 > 0 && $0 < 604_800 ? $0 : nil } }  // a week, as no video is longer
    var fraction: Double? { if let resume, let duration, duration > 0 { min(1, resume / duration) } else { nil } }
    var minutesLeft: Int? { if let resume, let duration, duration > resume, duration < 604_800 { max(1, Int(((duration - resume) / 60).rounded())) } else { nil } }
}
