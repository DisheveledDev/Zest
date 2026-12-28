import SwiftUI

/// ZestDeck brand values; see docs/SPEC.md, "Branding".
extension Color {
    init(hex: UInt32) { self.init(red: Double(hex >> 16 & 255) / 255, green: Double(hex >> 8 & 255) / 255, blue: Double(hex & 255) / 255) }
    static let zestNavy = Color(hex: 0x0b1020), zestRaised = Color(hex: 0x121731)
    static let zestInk = Color(hex: 0xeef2f8), zestDim = Color(hex: 0xa6b3c8)
    static let zestOrange = Color(hex: 0xff7a00), zestBright = Color(hex: 0xff9a2e), zestOnOrange = Color(hex: 0x1b0d02)
}
extension Font {
    static func zest(_ size: CGFloat, _ style: TextStyle = .title) -> Font { .custom("Space Grotesk", size: size, relativeTo: style) }
}
struct ZestButton: ButtonStyle {
    @Environment(\.isEnabled) private var enabled
    func makeBody(configuration: Configuration) -> some View {
        configuration.label.font(.body.weight(.semibold)).foregroundStyle(Color.zestOnOrange)
            .padding(.vertical, 14).frame(maxWidth: .infinity)
            .background(LinearGradient(colors: [Color(hex: 0xffb04d), Color(hex: 0xff8a1f), Color(hex: 0xf4511e)], startPoint: .topLeading, endPoint: .bottomTrailing), in: .capsule)
            .opacity(enabled ? (configuration.isPressed ? 0.8 : 1) : 0.4)
    }
}
