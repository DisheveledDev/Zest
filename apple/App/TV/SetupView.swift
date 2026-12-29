import SwiftUI

/// Words on the left, what to do on the right, as on Apple’s own TV screens.
struct Halves<Words: View, Doing: View>: View {
    @ViewBuilder let words: Words
    @ViewBuilder let doing: Doing
    var body: some View {
        HStack(alignment: .center, spacing: 100) {
            VStack(alignment: .leading, spacing: 28) { words }.frame(maxWidth: .infinity, alignment: .leading)
            VStack(spacing: 28) { doing }.frame(maxWidth: 760).focusSection()
        }
        .padding(.horizontal, 40).frame(maxWidth: .infinity, maxHeight: .infinity).background(Color.zestNavy)
    }
}
private struct Heading: View {
    let text: LocalizedStringKey
    var body: some View { Text(text).font(.zest(64, .largeTitle).weight(.medium)).accessibilityAddTraits(.isHeader) }
}

struct SetupView: View {
    @Environment(AppModel.self) private var model
    @State private var email = ""
    @State private var code = ""
    @State private var address = ""
    @State private var manual = false
    var body: some View {
        Halves {
            HStack(spacing: 18) { Image("Logo").resizable().scaledToFit().frame(width: 80).accessibilityHidden(true); Text(verbatim: "Zest").font(.zest(44).weight(.semibold)) }
            Heading(text: model.servers.isEmpty ? "Pair with your server" : "Add a server")
            Text("Use the email and private code from when you set up your server. They stay on this device.").foregroundStyle(Color.zestDim)
            Text("If your iPhone is nearby, you can type with its keyboard.").foregroundStyle(Color.zestDim)
            if let p = model.problem { ProblemLabel(text: p) }
        } doing: {
            // Not an email keyboard: tvOS remembers what is typed there and offers it to every app.
            TextField("Email", text: $email).accessibilityIdentifier("email")
            SecureField("Private code", text: $code).accessibilityIdentifier("code")
            if manual { TextField("Server address", text: $address).keyboardType(.URL).accessibilityIdentifier("address") }
            Button("Pair this device") {
                let (e, c) = (email, code)
                email = ""; code = ""
                model.pair(email: e, code: c, address: manual ? address : "")
            }
            .buttonStyle(ZestButton()).disabled(!email.contains("@") || code.isEmpty || (manual && address.isEmpty)).accessibilityIdentifier("pair")
            Button(manual ? "Find my server automatically" : "Enter the server’s address") { manual.toggle() }.buttonStyle(ZestButton()).accessibilityIdentifier("manual")
            if !model.servers.isEmpty { Button("Cancel") { model.stopAdding() }.buttonStyle(ZestButton()) }
        }
        .textInputAutocapitalization(.never).autocorrectionDisabled()
        .onExitCommand(perform: model.servers.isEmpty ? nil : { model.stopAdding() })
    }
}
private struct Number: View {
    let number: String
    var body: some View {
        Text(verbatim: "\(number.prefix(3)) \(number.suffix(3))").font(.zest(150, .largeTitle).weight(.semibold)).monospacedDigit().lineLimit(1).minimumScaleFactor(0.5)
            .foregroundStyle(Color.zestBright).accessibilityLabel(Text(verbatim: number.map(String.init).joined(separator: " "))).accessibilityIdentifier("number")
    }
}
struct WaitingView: View {
    @Environment(AppModel.self) private var model
    let number: String?
    var body: some View {
        Halves {
            if let number {
                Heading(text: "Check this number")
                Number(number: number)
                Text("On your server, approve this device only if you see the same number.").foregroundStyle(Color.zestDim)
            }
            HStack(spacing: 20) { ProgressView(); Text(number == nil ? "Looking for your server" : "Waiting for approval") }
        } doing: { Button("Cancel") { model.cancelPairing() }.buttonStyle(ZestButton()) }
        .onExitCommand { model.cancelPairing() }
    }
}
struct ConfirmView: View {
    @Environment(AppModel.self) private var model
    let number: String, alone: Bool
    var body: some View {
        Halves {
            if alone {
                Heading(text: "Your server let this device in")
                Text("It’s set to approve new devices automatically. If you didn’t turn that on, this may not be your server.").foregroundStyle(Color.zestDim)
            } else {
                Heading(text: "Did your server show this number?")
                Number(number: number)
                Text("If it did, you’re connected to your own server and nobody is in between.").foregroundStyle(Color.zestDim)
            }
        } doing: {
            Button(alone ? "Continue" : "Yes, it was the same") { model.confirm(true) }.buttonStyle(ZestButton()).accessibilityIdentifier("same")
            Button(alone ? "I didn’t turn that on" : "No, or I didn’t see one") { model.confirm(false) }.buttonStyle(ZestButton())
        }
        .onExitCommand { model.confirm(false) }
    }
}
