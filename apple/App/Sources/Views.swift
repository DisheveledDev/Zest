import SwiftUI

struct ProblemLabel: View {
    let text: LocalizedStringResource
    var body: some View {
        Label { Text(text) } icon: { Image(systemName: "exclamationmark.triangle.fill") }
            .font(.callout).padding().frame(maxWidth: .infinity, alignment: .leading)
            .background(Color.zestRaised, in: .rect(cornerRadius: 18)).accessibilityIdentifier("problem")
    }
}

/// Shown over a screen while the server does something.
struct Working: View {
    let text: LocalizedStringKey
    var body: some View {
        HStack(spacing: 12) { ProgressView(); Text(text) }
            .padding(.horizontal, 20).padding(.vertical, 14).background(Color.zestSlate, in: .capsule).shadow(color: .black.opacity(0.35), radius: 16, y: 6)
            .accessibilityElement(children: .combine).accessibilityIdentifier("working")
    }
}

struct SetupView: View {
    @Environment(AppModel.self) private var model
    @State private var email = ""
    @State private var code = ""
    @State private var address = ""
    @State private var manual = false
    @State private var visible = false
    var body: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 20) {
                HStack(spacing: 10) {
                    Image("Logo").resizable().scaledToFit().frame(width: 44).accessibilityHidden(true)
                    Text(verbatim: "Zest").font(.zest(24).weight(.semibold))
                    Text("by ZestDeck").font(.subheadline).foregroundStyle(Color.zestDim)
                    if !model.servers.isEmpty { Spacer(minLength: 0); Button("Cancel") { model.stopAdding() }.foregroundStyle(Color.zestBright).frame(minWidth: 60, minHeight: 44, alignment: .trailing).contentShape(.rect) }
                }
                VStack(alignment: .leading, spacing: 8) {
                    Text(model.servers.isEmpty ? "Pair with your server" : "Add a server").font(.zest(34, .largeTitle).weight(.medium)).accessibilityAddTraits(.isHeader)
                    Text("Use the email and private code from when you set up your server. They stay on this device.").foregroundStyle(Color.zestDim)
                }
                .padding(.top, 20)
                if let p = model.problem { ProblemLabel(text: p) }
                field("Email") { TextField("Email", text: $email, prompt: Text(verbatim: "")).keyboardType(.emailAddress).textContentType(.emailAddress).accessibilityIdentifier("email") }
                field("Private code") {
                    HStack {
                        // Hidden by default, which also keeps it from other makers' keyboards and out of the app switcher.
                        Group { if visible { TextField("Private code", text: $code, prompt: Text(verbatim: "")) } else { SecureField("Private code", text: $code, prompt: Text(verbatim: "")) } }.accessibilityIdentifier("code")
                        Button(visible ? "Hide" : "Show") { visible.toggle() }.font(.callout).foregroundStyle(Color.zestBright).frame(minWidth: 52, minHeight: 44).contentShape(.rect).padding(.vertical, -12)
                    }
                }
                if manual { field("Server address") { TextField("Server address", text: $address, prompt: Text(verbatim: "192.168.1.20").foregroundStyle(Color.zestDim)).keyboardType(.URL).accessibilityIdentifier("address") } }
                Button("Pair this device") {
                    // Emptied before this screen goes. Otherwise iOS offers to save the code as a password, and those can leave the device.
                    let (e, c) = (email, code)
                    email = ""; code = ""
                    Task { model.pair(email: e, code: c, address: manual ? address : "") }
                }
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
                Text("Check this number").font(.zest(28).weight(.medium)).multilineTextAlignment(.center).accessibilityAddTraits(.isHeader)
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

/// The server has approved this device. It counts only if it was the right server, which the number shows.
/// A server that approves by itself has nobody looking at the number, so the person only says whether they expected that.
struct ConfirmView: View {
    @Environment(AppModel.self) private var model
    let number: String, alone: Bool
    var body: some View { if alone { letIn } else { compare } }
    private var letIn: some View {
        VStack(spacing: 20) {
            Spacer()
            Text("Your server let this device in").font(.zest(28).weight(.medium)).multilineTextAlignment(.center).accessibilityAddTraits(.isHeader)
            Text("It’s set to approve new devices automatically. If you didn’t turn that on, this may not be your server.").multilineTextAlignment(.center).foregroundStyle(Color.zestDim)
            Spacer()
            Button("Continue") { model.confirm(true) }.buttonStyle(ZestButton()).accessibilityIdentifier("same")
            Button("I didn’t turn that on") { model.confirm(false) }.foregroundStyle(Color.zestBright).frame(maxWidth: .infinity, minHeight: 44).contentShape(.rect)
        }
        .padding(24).frame(maxWidth: 460).frame(maxWidth: .infinity, maxHeight: .infinity).background(Color.zestNavy)
    }
    private var compare: some View {
        VStack(spacing: 20) {
            Spacer()
            Text("Did your server show this number?").font(.zest(28).weight(.medium)).multilineTextAlignment(.center).accessibilityAddTraits(.isHeader)
            Text(verbatim: "\(number.prefix(3)) \(number.suffix(3))").font(.zest(76, .largeTitle).weight(.semibold)).monospacedDigit().lineLimit(1).minimumScaleFactor(0.5)
                .foregroundStyle(Color.zestBright).accessibilityLabel(Text(verbatim: number.map(String.init).joined(separator: " ")))
            Text("If it did, you’re connected to your own server and nobody is in between.").multilineTextAlignment(.center).foregroundStyle(Color.zestDim)
            Spacer()
            Button("Yes, it was the same") { model.confirm(true) }.buttonStyle(ZestButton()).accessibilityIdentifier("same")
            Button("No, or I didn’t see one") { model.confirm(false) }.foregroundStyle(Color.zestBright).frame(maxWidth: .infinity, minHeight: 44).contentShape(.rect)
        }
        .padding(24).frame(maxWidth: 460).frame(maxWidth: .infinity, maxHeight: .infinity).background(Color.zestNavy)
    }
}
