import SwiftUI
import ZestKit

struct ProfilesView: View {
    @Environment(AppModel.self) private var model
    @State private var asking: Profile?
    @State private var pin = ""
    @State private var busy = false
    @State private var settings = false
    var body: some View {
        VStack(spacing: 60) {
            Text("Who’s watching?").font(.zest(64, .largeTitle).weight(.medium)).accessibilityAddTraits(.isHeader)
            if let p = model.problem { ProblemLabel(text: p).frame(maxWidth: 1000) }
            ScrollView(.horizontal) {
                HStack(alignment: .top, spacing: 50) {
                    ForEach(model.profiles) { p in
                        Button { model.problem = nil; if p.pin { pin = ""; asking = p } else { choose(p, "") } } label: {
                            Text(verbatim: String(p.name.prefix(1)).uppercased()).font(.zest(96, .title).weight(.medium)).foregroundStyle(Color.zestInk)
                                .frame(width: 260, height: 260).background(Color.zestSlate, in: .rect(cornerRadius: 28)).hoverEffect(.highlight).accessibilityHidden(true)
                            HStack(spacing: 10) {
                                Text(verbatim: p.name).lineLimit(1)
                                if p.pin { Image(systemName: "lock.fill").font(.callout).accessibilityLabel(Text("Needs a PIN")) }
                            }
                            .frame(maxWidth: 260)
                        }
                        .buttonStyle(.borderless).accessibilityIdentifier("profile")
                    }
                }
                .padding(60)
            }
            .scrollClipDisabled().scrollIndicators(.hidden).fixedSize(horizontal: model.profiles.count < 6, vertical: true).focusSection()
            HStack(spacing: 40) {
                if model.profiles.isEmpty, !model.loading { Button("Try again") { Task { await model.switchProfile() } }.buttonStyle(ZestButton(wide: false)) }
                Button("Settings", systemImage: "gearshape") { settings = true }.buttonStyle(ZestButton(wide: false))
            }
            .focusSection()
        }
        .disabled(busy).frame(maxWidth: .infinity, maxHeight: .infinity).background(Color.zestNavy)
        .overlay { if busy { Working(text: "Opening the library") } else if model.loading, model.profiles.isEmpty { Working(text: "Connecting") } }
        .fullScreenCover(isPresented: $settings) { NavigationStack { SettingsView() }.environment(model).background(Color.zestNavy) }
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
