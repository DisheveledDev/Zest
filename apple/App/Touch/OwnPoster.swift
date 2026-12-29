import PhotosUI
import SwiftUI
import UniformTypeIdentifiers

/// A poster from this device, made smaller and written out again, so nothing else in the file goes with it, such as where a photo was taken.
struct OwnPoster: Equatable {
    let image: UIImage, data: Data
    nonisolated init?(_ d: Data) {
        guard let i = smallPicture(d, longest: 1200) else { return nil }
        let plain = UIGraphicsImageRendererFormat()
        plain.scale = 1; plain.opaque = true
        let flat = UIGraphicsImageRenderer(size: i.size, format: plain).image { _ in i.draw(at: .zero) }
        guard let small = [0.85, 0.6, 0.35].lazy.compactMap({ flat.jpegData(compressionQuality: $0) }).first(where: { $0.count <= 700 << 10 }) else { return nil }
        image = flat; data = small
    }
}

/// Ways to find a poster on this device: photos, files, or a picture copied from a web search.
struct OwnPosterPicker: View {
    let title: String
    @Binding var own: OwnPoster?
    @Environment(\.openURL) private var open
    @State private var photo: PhotosPickerItem?
    @State private var photos = false
    @State private var files = false
    @State private var reading = false
    @State private var bad = false
    var body: some View {
        VStack(alignment: .leading, spacing: 12) {
            HStack(alignment: .top, spacing: 14) {
                if let own {
                    Image(uiImage: own.image).resizable().scaledToFill().frame(width: 104, height: 156).clipShape(.rect(cornerRadius: 12))
                        .overlay { RoundedRectangle(cornerRadius: 12).strokeBorder(Color.zestBright, lineWidth: 3) }.accessibilityLabel(Text("Your picture")).accessibilityIdentifier("own")
                }
                VStack(alignment: .leading, spacing: 4) {
                    Text("Use your own picture").font(.subheadline.weight(.medium)).frame(minHeight: 32)
                    if reading { ProgressView().accessibilityLabel(Text("Loading the picture")).frame(minHeight: 44) }
                    row("Choose from Photos", "photo.on.rectangle") { photos = true }.accessibilityIdentifier("photos")
                    row("Choose a file", "folder") { files = true }
                    row("Search the web", "safari") {
                        var u = URLComponents(string: "https://duckduckgo.com/")!
                        u.queryItems = [.init(name: "q", value: title + " " + String(localized: "poster")), .init(name: "iax", value: "images"), .init(name: "ia", value: "images")]
                        if let u = u.url { open(u) }
                    }
                    PasteButton(supportedContentTypes: [.image]) { all in
                        guard let p = all.first(where: { $0.hasItemConformingToTypeIdentifier(UTType.image.identifier) }) else { return }
                        reading = true
                        _ = p.loadDataRepresentation(for: .image) { d, _ in Task { @MainActor in await use(d) } }
                    }
                    .buttonBorderShape(.capsule).tint(Color.zestSlate).padding(.top, 4)
                    if own != nil { row("Don’t use this picture", "xmark") { own = nil } }
                }
                .disabled(reading)
            }
            if bad { ProblemLabel(text: "Zest couldn’t read that picture. Try a JPEG, PNG or HEIC.") }
            Text("Searching opens DuckDuckGo in your browser, which sees the title. Hold a picture there, copy it, then come back and paste it. Your picture goes to your own server and nowhere else.").font(.footnote).foregroundStyle(Color.zestDim)
        }
        .photosPicker(isPresented: $photos, selection: $photo, matching: .images)
        .onChange(of: photo) {
            guard let p = photo else { return }
            photo = nil; reading = true
            Task { await use(try? await p.loadTransferable(type: Data.self)) }
        }
        .fileImporter(isPresented: $files, allowedContentTypes: [.image]) { r in
            guard case .success(let u) = r else { return }
            reading = true
            Task { await use(await Self.read(u)) }
        }
    }
    private func row(_ label: LocalizedStringKey, _ icon: String, _ act: @escaping () -> Void) -> some View {
        Button(action: act) { Label(label, systemImage: icon).frame(maxWidth: .infinity, minHeight: 44, alignment: .leading).contentShape(.rect) }.foregroundStyle(Color.zestBright)
    }
    private func use(_ d: Data?) async {
        let made = await Task.detached { d.flatMap { OwnPoster($0) } }.value
        reading = false; bad = made == nil
        if let made { own = made }
    }
    private nonisolated static func read(_ u: URL) async -> Data? {
        let allowed = u.startAccessingSecurityScopedResource()
        defer { if allowed { u.stopAccessingSecurityScopedResource() } }
        guard let n = try? u.resourceValues(forKeys: [.fileSizeKey]).fileSize, n <= 60 << 20 else { return nil }
        return try? Data(contentsOf: u)
    }
}
