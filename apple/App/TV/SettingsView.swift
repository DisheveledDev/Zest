import SwiftUI
import ZestKit

struct SettingsView: View {
    @Environment(AppModel.self) private var model
    @AppStorage(Preferences.subtitles) private var language = ""
    @AppStorage(Preferences.size) private var size = SubtitleSize.medium
    @AppStorage(Preferences.next) private var next = true
    var body: some View {
        Form {
            if let p = model.profile, model.profiles.count > 1 {
                Section { Button("Switch profile", systemImage: "person.2") { Task { await model.switchProfile() } } } header: { Text(verbatim: p.name) }
            }
            Section {
                ForEach(model.servers) { s in
                    NavigationLink { ServerView(server: s) } label: {
                        HStack { Text(verbatim: s.label); Spacer(); if s.id == model.server?.id { Text("In use").foregroundStyle(.secondary) } }
                    }
                    .accessibilityIdentifier("server")
                }
                Button("Add a server", systemImage: "plus") { model.addServer() }.accessibilityIdentifier("add")
            } header: { Text("Servers") }
            Section {
                Picker("Subtitles", selection: $language) {
                    Text("Off").tag("")
                    ForEach(Preferences.languages(with: language), id: \.code) { Text(verbatim: $0.name).tag($0.code) }
                }
                .pickerStyle(.navigationLink)
                Picker("Subtitle size", selection: $size) { ForEach(SubtitleSize.allCases, id: \.self) { Text($0.name).tag($0) } }.pickerStyle(.navigationLink)
                let off = model.profile?.next_episode == false
                Toggle("Play next episode", isOn: off ? .constant(false) : $next).disabled(off).accessibilityIdentifier("next")
            } header: { Text("Playing") } footer: {
                if model.profile?.next_episode == false, let p = model.profile { Text("This is off for \(p.name) on the server. It can be turned on in the web admin, under Profiles.") }
                else { Text("When an episode ends, the next one starts after 10 seconds unless you cancel it.") }
            }
            Section {
                LabeledContent("Version", value: Bundle.main.object(forInfoDictionaryKey: "CFBundleShortVersionString") as? String ?? "")
            } header: { Text("About Zest") } footer: { Text("Zest is free and open source. These settings stay on this device, and your servers aren’t told about them.") }
        }
        .frame(maxWidth: 1100)
    }
}

struct ServerView: View {
    @Environment(AppModel.self) private var model
    @Environment(\.dismiss) private var dismiss
    let server: PairedServer
    @State private var name = ""
    @State private var confirming = false
    var body: some View {
        Form {
            if server.id != model.server?.id { Section { Button("Use this server") { model.open(server) }.accessibilityIdentifier("use") } }
            Section { TextField("Name", text: $name).onSubmit { model.rename(server, name) }.accessibilityIdentifier("name") } header: { Text("Name") } footer: { Text("Only this device uses the name.") }
            Section { Button("Forget server", role: .destructive) { confirming = true } } footer: { Text("You’ll need your email and private code to pair again. Your server keeps this device on its list until you remove it there.") }
        }
        .frame(maxWidth: 1100).onAppear { name = server.label }
        .confirmationDialog("Forget \(server.label)?", isPresented: $confirming, titleVisibility: .visible) { Button("Forget server", role: .destructive) { dismiss(); model.forget(server) } }
    }
}
