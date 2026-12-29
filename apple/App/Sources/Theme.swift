import SwiftUI

/// ZestDeck brand values; see docs/SPEC.md, "Branding".
extension Color {
    init(hex: UInt32) { self.init(red: Double(hex >> 16 & 255) / 255, green: Double(hex >> 8 & 255) / 255, blue: Double(hex & 255) / 255) }
    static let zestNavy = Color(hex: 0x0b1020), zestRaised = Color(hex: 0x121731), zestSlate = Color(hex: 0x272c48)
    static let zestInk = Color(hex: 0xeef2f8), zestDim = Color(hex: 0xa6b3c8)
    static let zestOrange = Color(hex: 0xff7a00), zestBright = Color(hex: 0xff9a2e), zestOnOrange = Color(hex: 0x1b0d02)
}
extension Font {
    static func zest(_ size: CGFloat, _ style: TextStyle = .title) -> Font { .custom("Space Grotesk", size: size, relativeTo: style) }
}
@MainActor func useZestTitles() {
#if os(iOS)
    let d = UIFontDescriptor(fontAttributes: [.family: "Space Grotesk", .traits: [UIFontDescriptor.TraitKey.weight: UIFont.Weight.medium]])
    UINavigationBar.appearance().largeTitleTextAttributes = [.font: UIFontMetrics(forTextStyle: .largeTitle).scaledFont(for: UIFont(descriptor: d, size: 34))]
    UINavigationBar.appearance().titleTextAttributes = [.font: UIFontMetrics(forTextStyle: .headline).scaledFont(for: UIFont(descriptor: d, size: 18))]
#endif
}
#if os(iOS)
struct ZestButton: ButtonStyle {
    @Environment(\.isEnabled) private var enabled
    func makeBody(configuration: Configuration) -> some View {
        configuration.label.font(.body.weight(.semibold)).foregroundStyle(enabled ? Color.zestOnOrange : .zestDim)
            .padding(.vertical, 14).frame(maxWidth: .infinity)
            .background(enabled ? AnyShapeStyle(LinearGradient(colors: [Color(hex: 0xffb04d), Color(hex: 0xff8a1f), Color(hex: 0xf4511e)], startPoint: .topLeading, endPoint: .bottomTrailing)) : AnyShapeStyle(Color.zestSlate), in: .capsule)
            .opacity(configuration.isPressed ? 0.8 : 1)
    }
}
#else
/// Orange while the remote is on it. A quieter one is for everything but the main thing to do.
struct ZestButton: ButtonStyle {
    var wide = true
    func makeBody(configuration: Configuration) -> some View { Face(configuration: configuration, wide: wide) }
    private struct Face: View {
        let configuration: Configuration, wide: Bool
        @Environment(\.isFocused) private var focused
        @Environment(\.isEnabled) private var enabled
        @Environment(\.accessibilityReduceMotion) private var still
        var body: some View {
            configuration.label.font(.body.weight(.semibold)).foregroundStyle(focused ? Color.zestOnOrange : enabled ? .zestInk : .zestDim)
                .padding(.vertical, 20).padding(.horizontal, 40).frame(maxWidth: wide ? .infinity : nil)
                .background(focused ? AnyShapeStyle(LinearGradient(colors: [Color(hex: 0xffb04d), Color(hex: 0xff8a1f), Color(hex: 0xf4511e)], startPoint: .topLeading, endPoint: .bottomTrailing)) : AnyShapeStyle(Color.zestSlate), in: .capsule)
                .scaleEffect(focused && !still ? (configuration.isPressed ? 1.01 : 1.05) : 1).animation(still ? nil : .easeOut(duration: 0.15), value: focused)
        }
    }
}
#endif
