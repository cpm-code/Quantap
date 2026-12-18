import SwiftUI

enum MusicCardArtChrome {
    static let cardPadding: CGFloat = 12
    static let stackSpacing: CGFloat = 8
    static let detailSpacing: CGFloat = 10
    static let headerReserve: CGFloat = 18
    static let cornerRadius: CGFloat = 10
    static let siblingCardHeight: CGFloat = 286
    static let hugHopRowWeight: CGFloat = 0
    static let flexibleHopRowWeight: CGFloat = 1

    static func artSide(forCardHeight height: CGFloat) -> CGFloat {
        max(0, height - cardPadding * 2 - headerReserve - stackSpacing)
    }

    static func artSide(forBodySize size: CGSize) -> CGFloat {
        let w = size.width
        let h = size.height
        guard w.isFinite, h.isFinite else { return 0 }
        return max(0, min(w, h))
    }

    static func cardHeight(forProposed proposed: CGFloat?) -> CGFloat {
        guard let proposed, proposed.isFinite, proposed > 0 else {
            return siblingCardHeight
        }
        return max(proposed, siblingCardHeight)
    }

    static func hugWidth(forCardHeight height: CGFloat) -> CGFloat {
        artSide(forCardHeight: height) + cardPadding * 2
    }

    static var maxSide: CGFloat {
        artSide(forCardHeight: siblingCardHeight)
    }

    static var hugWidth: CGFloat {
        hugWidth(forCardHeight: siblingCardHeight)
    }

    static var hugHeight: CGFloat {
        siblingCardHeight
    }

    static var bodySlotSide: CGFloat {
        maxSide
    }

    enum CoverPlacement: String, Equatable, Sendable, CaseIterable {
        case center
        case topLeading

        var alignment: Alignment {
            switch self {
            case .center: .center
            case .topLeading: .topLeading
            }
        }
    }

    enum ContentMode: String, Equatable, Sendable, CaseIterable {
        case fit
        case fill
    }

    static let contentMode: ContentMode = .fill

    static var usesAspectFill: Bool {
        contentMode == .fill
    }

    static func size(imageSize: CGSize, maxSide: CGFloat = Self.maxSide) -> CGSize {
        guard maxSide > 0 else { return .zero }
        let width = imageSize.width
        let height = imageSize.height
        guard width > 0, height > 0, width.isFinite, height.isFinite else {
            return CGSize(width: maxSide, height: maxSide)
        }
        let scale = min(maxSide / width, maxSide / height)
        return CGSize(width: width * scale, height: height * scale)
    }

    static func showsDetailColumn(rowsEmpty: Bool, hasAccessory: Bool) -> Bool {
        !rowsEmpty || hasAccessory
    }

    static func hugsCoverColumn(rowsEmpty: Bool, hasAccessory: Bool) -> Bool {
        !showsDetailColumn(rowsEmpty: rowsEmpty, hasAccessory: hasAccessory)
    }

    static func hopRowWeight(rowsEmpty: Bool, hasAccessory: Bool) -> CGFloat {
        hugsCoverColumn(rowsEmpty: rowsEmpty, hasAccessory: hasAccessory)
            ? hugHopRowWeight
            : flexibleHopRowWeight
    }

    static func isHugHopRowWeight(_ weight: CGFloat) -> Bool {
        weight <= 0
    }

    static func coverPlacement(rowsEmpty: Bool, hasAccessory: Bool) -> CoverPlacement {
        hugsCoverColumn(rowsEmpty: rowsEmpty, hasAccessory: hasAccessory)
            ? .center
            : .topLeading
    }

    static func hugSize(artSide: CGFloat = maxSide) -> CGSize {
        let side = max(0, artSide)
        return CGSize(width: side + cardPadding * 2, height: hugHeight)
    }

    static func hugSize(forProposedHeight proposed: CGFloat?) -> CGSize {
        let height = cardHeight(forProposed: proposed)
        return CGSize(width: hugWidth(forCardHeight: height), height: height)
    }
}

struct MusicCoverAloneCardLayout: Layout {
    func sizeThatFits(proposal: ProposedViewSize, subviews: Subviews, cache: inout ()) -> CGSize {
        var size = MusicCardArtChrome.hugSize(forProposedHeight: proposal.height)
        if let width = proposal.width, width.isFinite, width > 0 {
            size.width = min(size.width, width)
        }
        return size
    }

    func placeSubviews(in bounds: CGRect, proposal: ProposedViewSize, subviews: Subviews, cache: inout ()) {
        guard let subview = subviews.first else { return }
        subview.place(
            at: CGPoint(x: bounds.minX, y: bounds.minY),
            proposal: ProposedViewSize(width: bounds.width, height: bounds.height)
        )
    }
}

@MainActor
@Observable
final class MusicCardArtModel {
    static var coverHTTPFetch: (@Sendable (URLRequest) async -> MusicInsightHTTP)?

    var coverURL: URL?
    private(set) var followKey = ""
    @ObservationIgnored private let teardownBag = DeinitTeardownBag()
    @ObservationIgnored private var albumKey = ""
    @ObservationIgnored private var inFlightKey = ""
    @ObservationIgnored private var missedKey = ""
    private static let coverCacheCap = 64
    @ObservationIgnored private var coverCache: [String: URL] = [:]
    @ObservationIgnored private var coverCacheOrder: [String] = []

    func resetTransientKeys() {
        inFlightKey = ""
        missedKey = ""
    }

    func follow(artist: String, title: String, cardLine: String, album: String) {
        guard let query = MusicInsightQuery.request(artist: artist, title: title, cardLine: cardLine, album: album) else {
            coverURL = nil; followKey = ""; albumKey = ""; resetTransientKeys()
            teardownBag.cancelTask(forKey: "cover")
            return
        }
        let cacheKey = MusicInsightQuery.cacheKey(query)
        let releaseKey = MusicInsightQuery.releaseCacheKey(query) ?? ""
        let coverCacheKey = releaseKey.isEmpty ? cacheKey : releaseKey
        var albumChanged = false
        if cacheKey == followKey {
            if coverURL != nil { return }
            if case .ready(let insight) = MusicInsightMemory.load(for: query), let url = insight.coverURL {
                coverURL = url; missedKey = ""
                MusicInsightLRU.insert(url, key: coverCacheKey, cap: Self.coverCacheCap, order: &coverCacheOrder, storage: &coverCache)
                return
            }
            if let cached = coverCache[coverCacheKey] {
                coverURL = cached; missedKey = ""
                return
            }
            if inFlightKey == cacheKey || missedKey == cacheKey { return }
        } else {
            let nextAlbumKey = MusicInsightQuery.normalized(query.album)
            albumChanged = nextAlbumKey != albumKey || followKey.isEmpty
            followKey = cacheKey; albumKey = nextAlbumKey; resetTransientKeys()
            if case .ready(let insight) = MusicInsightMemory.load(for: query), let url = insight.coverURL {
                coverURL = url
                MusicInsightLRU.insert(url, key: coverCacheKey, cap: Self.coverCacheCap, order: &coverCacheOrder, storage: &coverCache)
                return
            }
            if let cached = coverCache[coverCacheKey] {
                coverURL = cached
                return
            }
            if !albumChanged, !nextAlbumKey.isEmpty, coverURL != nil {
                return
            }
            if albumChanged {
                coverURL = nil
            }
        }
        inFlightKey = cacheKey
        let country = Locale.current.region?.identifier ?? "US"
        let clearCoverOnMiss = albumChanged
        let spawned = Task { [weak self] in
            let fetch = Self.coverHTTPFetch ?? { await MusicInsightURLFetch.data(for: $0) }
            let url = await MusicInsightClient.cover(query, country: country, fetch: fetch)
            guard let self else { return }
            if Task.isCancelled || followKey != cacheKey {
                if inFlightKey == cacheKey { inFlightKey = "" }
                return
            }
            inFlightKey = ""
            if let url {
                coverURL = url; missedKey = ""
                MusicInsightLRU.insert(url, key: coverCacheKey, cap: Self.coverCacheCap, order: &coverCacheOrder, storage: &coverCache)
            } else {
                missedKey = cacheKey
                if clearCoverOnMiss { coverURL = nil }
            }
        }
        teardownBag.replaceTask(spawned, forKey: "cover")
    }
}

struct MusicCardCover: View {
    var session: StreamSession
    @Environment(\.openWindow) private var openWindow
    @State private var model = MusicCardArtModel()
    @State private var pendingFollow = false

    var body: some View {
        Button {
            openWindow(id: MusicInsightWindow.id)
        } label: {
            AsyncImage(url: model.coverURL) { phase in
                switch phase {
                case .success(let image):
                    coverImage(image)
                default:
                    RoundedRectangle(cornerRadius: MusicCardArtChrome.cornerRadius, style: .continuous)
                        .fill(.quaternary)
                }
            }
            .id(model.coverURL?.absoluteString ?? "empty")
            .frame(maxWidth: .infinity, maxHeight: .infinity)
            .clipped()
        }
        .buttonStyle(.plain)
        .accessibilityLabel("Album art")
        .accessibilityHint(MusicInsightWindow.openHint)
        .infoHover(artHover, title: MusicInsightWindow.artHoverTitle)
        .onAppear(perform: follow)
        .onChange(of: session.musicCardTrackName) { _, _ in follow() }
        .onChange(of: session.music.musicAlbumName) { _, _ in follow() }
        .onReceive(NotificationCenter.default.publisher(for: LiveScroll.didChange)) { _ in
            if pendingFollow, LiveScroll.allowsLayout { follow() }
        }
    }

    @ViewBuilder
    private func coverImage(_ image: Image) -> some View {
        if MusicCardArtChrome.usesAspectFill {
            image.resizable().scaledToFill()
        } else {
            image.resizable().scaledToFit()
        }
    }

    private var artHover: String {
        CaptureChrome.musicCardArtHover(
            cardName: session.musicCardTrackName,
            album: session.music.musicAlbumName,
            kind: session.musicCardTrackHelp
        )
    }

    private func follow() {
        guard LiveScroll.allowsLayout else {
            pendingFollow = true
            return
        }
        pendingFollow = false
        model.follow(
            artist: session.music.track?.artist ?? "",
            title: session.music.track?.name ?? "",
            cardLine: session.musicCardTrackName,
            album: session.music.musicAlbumName
        )
    }
}
