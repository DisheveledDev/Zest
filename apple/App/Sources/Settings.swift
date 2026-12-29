import SwiftUI
import ZestKit

/// What this device remembers about how Zest should behave. The server is never told.
enum Preferences {
    static let subtitles = "subtitleLanguage", size = "subtitleSize", mobile = "mobileData", next = "nextEpisode"
    static var mobileData: Bool { UserDefaults.standard.object(forKey: mobile) as? Bool ?? true }
    static var nextEpisode: Bool { UserDefaults.standard.object(forKey: next) as? Bool ?? true }
    /// How much bigger or smaller than usual subtitles are.
    static var subtitleScale: Double { SubtitleSize(rawValue: UserDefaults.standard.string(forKey: size) ?? "")?.scale ?? 1 }
}
enum SubtitleSize: String, CaseIterable {
    case small, medium, large, largest
    var scale: Double { switch self { case .small: 0.8; case .medium: 1; case .large: 1.3; case .largest: 1.7 } }
    var name: LocalizedStringResource { switch self { case .small: "Small"; case .medium: "Medium"; case .large: "Large"; case .largest: "Largest" } }
}
extension PairedServer {
    static var usualName: String { String(localized: "My server") }
    var label: String { name ?? Self.usualName }
}

struct SettingsView: View {
    @Environment(AppModel.self) private var model
    @Environment(\.dismiss) private var dismiss
    @AppStorage(Preferences.subtitles) private var language = ""
    @AppStorage(Preferences.size) private var size = SubtitleSize.medium
    @AppStorage(Preferences.mobile) private var mobile = true
    @AppStorage(Preferences.next) private var next = true
    @State private var path: [Data] = []
    var body: some View {
        NavigationStack(path: $path) {
            Form { Group {
                Section {
                    ForEach(model.servers) { s in
                        HStack(spacing: 0) {
                            Button { if s.id == model.server?.id { dismiss() } else { model.open(s) } } label: {
                                HStack(spacing: 12) {
                                    Image(systemName: "checkmark").fontWeight(.semibold).foregroundStyle(Color.zestBright).opacity(s.id == model.server?.id ? 1 : 0).accessibilityHidden(true)
                                    Text(verbatim: s.label).foregroundStyle(Color.zestInk).multilineTextAlignment(.leading)
                                    Spacer(minLength: 0)
                                }
                                .frame(minHeight: 44).contentShape(.rect)
                            }
                            .accessibilityAddTraits(s.id == model.server?.id ? .isSelected : []).accessibilityIdentifier("server")
                            Button { path = [s.id] } label: { Image(systemName: "info.circle").font(.title3).foregroundStyle(Color.zestBright).frame(width: 44, height: 44).contentShape(.rect) }.accessibilityLabel(Text("Change \(s.label)")).accessibilityIdentifier("change")
                        }
                        .buttonStyle(.borderless)
                    }
                    Button("Add a server", systemImage: "plus") { model.addServer() }.foregroundStyle(Color.zestBright).frame(minHeight: 44).accessibilityIdentifier("add")
                } header: { Text("Servers") } footer: { Text("Tap a server to use it. Zest is connected to one at a time.").foregroundStyle(Color.zestDim) }
                Section {
                    Picker("Subtitles", selection: $language) {
                        Text("Off").tag("")
                        ForEach(languages, id: \.code) { Text(verbatim: $0.name).tag($0.code) }
                    }
                    .pickerStyle(.navigationLink)
                    Picker("Subtitle size", selection: $size) { ForEach(SubtitleSize.allCases, id: \.self) { Text($0.name).tag($0) } }
                } header: { Text("Playing") } footer: { Text("Subtitles start in this language when a video has them. Choosing others on a video’s page changes this too.").foregroundStyle(Color.zestDim) }
                Section {
                    let off = model.profile?.next_episode == false
                    Toggle("Play next episode", isOn: off ? .constant(false) : $next).tint(.zestBright).disabled(off).accessibilityIdentifier("next")
                } footer: {
                    Group {
                        if model.profile?.next_episode == false, let p = model.profile { Text("This is off for \(p.name) on the server. It can be turned on in the web admin, under Profiles.") }
                        else { Text("When an episode ends, the next one starts after 10 seconds unless you cancel it.") }
                    }
                    .foregroundStyle(Color.zestDim)
                }
                Section {
                    Toggle("Use mobile data", isOn: $mobile).tint(.zestBright).accessibilityIdentifier("mobile")
                } header: { Text("Connection") } footer: { Text("Switch this off to connect only over Wi-Fi or a cable. Personal hotspots count as mobile data.").foregroundStyle(Color.zestDim) }
                Section {
                    LabeledContent("Version", value: Bundle.main.object(forInfoDictionaryKey: "CFBundleShortVersionString") as? String ?? "")
                    Link("Source code on GitHub", destination: URL(string: "https://github.com/DisheveledDev/Zest")!).foregroundStyle(Color.zestBright)
                } header: { Text("About Zest") } footer: { Text("Zest is free and open source. These settings stay on this device, and your servers aren’t told about them.").foregroundStyle(Color.zestDim) }
            }.listRowBackground(Color.zestRaised) }
            .scrollContentBackground(.hidden).background(Color.zestNavy)
            .navigationTitle("Settings").navigationBarTitleDisplayMode(.inline)
            .toolbar { ToolbarItem(placement: .confirmationAction) { Button("Done") { dismiss() } } }
            .navigationDestination(for: Data.self) { id in if let s = model.servers.first(where: { $0.id == id }) { ServerView(server: s) { path = [] } } }
            .onChange(of: mobile) { Task { await model.reconnect() } }
        }
        .tint(.zestBright).foregroundStyle(Color.zestInk)
    }
    /// Subtitle files use these codes. One chosen on a video’s page is added if it isn’t here.
    private var languages: [(code: String, name: String)] {
        var codes = ["ar", "bg", "cs", "da", "de", "el", "en", "es", "et", "fa", "fi", "fr", "he", "hi", "hr", "hu", "id", "it", "ja", "ko", "lt", "lv", "ms", "nl", "no", "pl", "pt", "ro", "ru", "sk", "sl", "sr", "sv", "ta", "te", "th", "tr", "uk", "vi", "zh"]
        if !language.isEmpty, !codes.contains(language) { codes.append(language) }
        return codes.map { ($0, $0 == "und" ? String(localized: "Unknown language") : Locale.current.localizedString(forLanguageCode: $0)?.capitalized(with: .current) ?? $0) }.sorted { $0.1.localizedStandardCompare($1.1) == .orderedAscending }
    }
}

/// One server’s name, and forgetting it.
private struct ServerView: View {
    @Environment(AppModel.self) private var model
    let server: PairedServer
    let back: () -> Void  // on iPad, `dismiss` would close all the settings
    @State private var name = ""
    @State private var confirming = false
    var body: some View {
        Form { Group {
            Section {
                TextField("Name", text: $name).autocorrectionDisabled().submitLabel(.done).onSubmit { model.rename(server, name) }.accessibilityIdentifier("name")
            } header: { Text("Name") } footer: { Text("Only this device uses the name.").foregroundStyle(Color.zestDim) }
            Section {
                Button("Forget server", role: .destructive) { confirming = true }.foregroundStyle(.red).frame(minHeight: 44)
            } footer: { Text("You’ll need your email and private code to pair again. Your server keeps this device on its list until you remove it there.").foregroundStyle(Color.zestDim) }
        }.listRowBackground(Color.zestRaised) }
        .scrollContentBackground(.hidden).background(Color.zestNavy)
        .navigationTitle(Text(verbatim: server.label)).navigationBarTitleDisplayMode(.inline)
        .onAppear { name = server.label }.onDisappear { model.rename(server, name) }
        .confirmationDialog("Forget \(server.label)?", isPresented: $confirming, titleVisibility: .visible) {
            Button("Forget server", role: .destructive) { name = server.label; back(); model.forget(server) }
        }
    }
}
