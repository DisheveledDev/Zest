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
