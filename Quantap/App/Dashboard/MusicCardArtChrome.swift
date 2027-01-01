import SwiftUI

enum MusicCardArtChrome {
    static let cardPadding: CGFloat = 12
    static let stackSpacing: CGFloat = 8
    static let detailSpacing: CGFloat = 10
    static let headerReserve: CGFloat = 18
    static let cornerRadius: CGFloat = 10
    static let siblingCardHeight: CGFloat = 312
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
    @ObservationIgnored private lazy var coverFetchTask = LatestTask(bag: teardownBag, key: "cover")
    @ObservationIgnored private var albumKey = ""
    @ObservationIgnored private var inFlightKey = ""
    @ObservationIgnored private var missedKey = ""
    @ObservationIgnored private var coverOwnerKey = ""
    private static let coverCacheCap = 64
    @ObservationIgnored private var coverCache: [String: URL] = [:]
    @ObservationIgnored private var coverCacheOrder: [String] = []

    func resetTransientKeys() {
        inFlightKey = ""
        missedKey = ""
    }

    func clearForLocalCover() {
        coverURL = nil
        followKey = ""
        albumKey = ""
        coverOwnerKey = ""
        resetTransientKeys()
        abandonFetch()
    }

    func follow(artist: String, title: String, cardLine: String, album: String, durationMs: Int = 0) {
        guard let query = MusicInsightQuery.request(artist: artist, title: title, cardLine: cardLine, album: album, durationMs: durationMs) else {
            coverURL = nil; followKey = ""; albumKey = ""; coverOwnerKey = ""; resetTransientKeys()
            abandonFetch()
            return
        }
        let cacheKey = MusicInsightQuery.cacheKey(query)
        let releaseKey = MusicInsightQuery.releaseCacheKey(query) ?? ""
        let coverCacheKey = releaseKey.isEmpty ? cacheKey : releaseKey
        var clearCoverOnMiss = true
        if cacheKey == followKey {
            if coverURL != nil, coverOwnerKey == coverCacheKey { return }
            if adoptCachedCover(query: query, coverCacheKey: coverCacheKey) { return }
            if missedKey == cacheKey { return }
            if inFlightKey == cacheKey { return }
        } else {
            let nextAlbumKey = MusicInsightQuery.normalized(query.album)
            let albumChanged = nextAlbumKey != albumKey || followKey.isEmpty
            clearCoverOnMiss = albumChanged
            followKey = cacheKey; albumKey = nextAlbumKey; resetTransientKeys()
            if adoptCachedCover(query: query, coverCacheKey: coverCacheKey) {
                abandonFetch()
                return
            }
            if !albumChanged, !nextAlbumKey.isEmpty, coverURL != nil, coverOwnerKey == coverCacheKey {
                abandonFetch()
                return
            }
        }
        startCoverFetch(
            query: query,
            cacheKey: cacheKey,
            coverCacheKey: coverCacheKey,
            clearCoverOnMiss: clearCoverOnMiss
        )
    }

    private func adoptCachedCover(query: MusicInsightQuery.Request, coverCacheKey: String) -> Bool {
        if case .ready(let insight) = MusicInsightMemory.load(for: query), let url = insight.coverURL {
            rememberCover(url, key: coverCacheKey)
            return true
        }
        if let cached = coverCache[coverCacheKey] {
            coverURL = cached
            coverOwnerKey = coverCacheKey
            missedKey = ""
            return true
        }
        return false
    }

    private func rememberCover(_ url: URL, key: String) {
        coverURL = url
        coverOwnerKey = key
        missedKey = ""
        MusicInsightLRU.insert(url, key: key, cap: Self.coverCacheCap, order: &coverCacheOrder, storage: &coverCache)
    }

    private func abandonFetch() {
        inFlightKey = ""
        coverFetchTask.cancel()
    }

    private func startCoverFetch(
        query: MusicInsightQuery.Request,
        cacheKey: String,
        coverCacheKey: String,
        clearCoverOnMiss: Bool
    ) {
        inFlightKey = cacheKey
        let country = Locale.current.region?.identifier ?? "US"
        coverFetchTask.run { [weak self] token in
            let customFetch = Self.coverHTTPFetch
            let fetch = customFetch ?? { await MusicInsightURLFetch.data(for: $0) }
            let version = QuantapVersion.current()?.markedVersion ?? "0"
            let userAgent = "Quantap/\(version) (com.quantap.app)"
            let lookup: MusicInsightCoverLookup
            if customFetch == nil {
                let catalogResult = await MusicCatalogCoordinator.shared.resolveSong(query: query, country: country, fetch: fetch)
                switch catalogResult {
                case .found(let song):
                    if let url = MusicInsightArtwork.itunesDisplayURL(song.artwork) {
                        lookup = .found(url)
                    } else {
                        lookup = await MusicInsightClient.coverWaterfall(
                            query,
                            country: country,
                            userAgent: userAgent,
                            sources: [.musicBrainzArchive, .deezer, .audioDB, .wikipedia],
                            rateLimitMusicBrainz: true,
                            fetch: fetch
                        )
                    }
                case .missing:
                    lookup = await MusicInsightClient.coverWaterfall(
                        query,
                        country: country,
                        userAgent: userAgent,
                        sources: [.musicBrainzArchive, .deezer, .audioDB, .wikipedia],
                        rateLimitMusicBrainz: true,
                        fetch: fetch
                    )
                case .failed:
                    lookup = await MusicInsightClient.coverWaterfall(
                        query,
                        country: country,
                        userAgent: userAgent,
                        rateLimitMusicBrainz: true,
                        fetch: fetch
                    )
                }
            } else {
                lookup = await MusicInsightClient.coverWaterfall(
                    query,
                    country: country,
                    userAgent: userAgent,
                    rateLimitMusicBrainz: false,
                    fetch: fetch
                )
            }
            guard let self, coverFetchTask.isCurrent(token), followKey == cacheKey else { return }
            inFlightKey = ""
            switch lookup {
            case .found(let url):
                rememberCover(url, key: coverCacheKey)
            case .missing:
                missedKey = cacheKey
                if clearCoverOnMiss {
                    coverURL = nil
                    coverOwnerKey = ""
                }
            case .failed:
                break
            }
        }
    }
}

struct MusicCardCover: View {
    var session: StreamSession
    @Environment(\.openWindow) private var openWindow
    @State private var model = MusicCardArtModel()
    @State private var pendingFollow = false

    var body: some View {
        Group {
            if session.playbackEngine.usesAppIconCoverArt {
                let presentation = session.playbackEngine.sourceCardPresentation
                bitExactCardFace(presentation: presentation)
                    .accessibilityLabel("Quantap bit-exact test")
                    .infoHover(
                        presentation?.hoverBody ?? loc("Injecting bit-exact test signal into the audio path."),
                        title: presentation?.hoverTitle ?? loc("Bit-Exact Test")
                    )
            } else {
                Button {
                    openWindow(id: MusicInsightWindow.id)
                } label: {
                    if session.playbackEngine.usesEmbeddedCoverArt,
                       let localCover = session.playbackEngine.embeddedCoverImage {
                        coverImage(Image(nsImage: localCover))
                            .frame(maxWidth: .infinity, maxHeight: .infinity)
                            .clipped()
                    } else {
                        AsyncImage(url: model.coverURL) { phase in
                            switch phase {
                            case .success(let image):
                                coverImage(image)
                            default:
                                coverPlaceholder
                            }
                        }
                        .id(model.coverURL?.absoluteString ?? "empty")
                        .frame(maxWidth: .infinity, maxHeight: .infinity)
                        .clipped()
                    }
                }
                .buttonStyle(.plain)
                .accessibilityLabel("Album art")
                .accessibilityHint(MusicInsightWindow.openHint)
                .infoHover(artHover, title: MusicInsightWindow.artHoverTitle)
            }
        }
        .onAppear(perform: follow)
        .onChange(of: session.inputSource) { _, _ in follow() }
        .onChange(of: session.musicCardTrackName) { _, _ in follow() }
        .onChange(of: session.music.musicAlbumName) { _, _ in follow() }
        .onChange(of: session.playbackEngine.usesAppIconCoverArt) { _, _ in follow() }
        .onChange(of: session.playbackEngine.embeddedCoverImage != nil) { _, _ in follow() }
        .onChange(of: session.playbackEngine.isLoadingEmbeddedCoverArt) { _, _ in follow() }
        .onReceive(NotificationCenter.default.publisher(for: LiveScroll.didChange)) { _ in
            if pendingFollow, LiveScroll.allowsLayout { follow() }
        }
    }

    private func bitExactCardFace(presentation: AudioSourceCardPresentation?) -> some View {
        ZStack {
            RoundedRectangle(cornerRadius: MusicCardArtChrome.cornerRadius, style: .continuous)
                .fill(.quaternary.opacity(0.45))
            VStack(spacing: 8) {
                if Bundle.main.bundleURL.pathExtension == "app",
                   let icon = NSImage(named: NSImage.applicationIconName) {
                    Image(nsImage: icon)
                        .resizable()
                        .interpolation(.high)
                        .scaledToFit()
                        .frame(width: 84, height: 84)
                        .accessibilityHidden(true)
                } else {
                    Image(systemName: "checkmark.seal.fill")
                        .font(.system(size: 46, weight: .semibold))
                        .foregroundStyle(Color.accentColor)
                        .accessibilityHidden(true)
                }
                if let formatText = presentation?.formatText, !formatText.isEmpty {
                    Text(formatText)
                        .font(.subheadline.weight(.semibold).monospacedDigit())
                        .foregroundStyle(.primary)
                        .lineLimit(1)
                }
                if let rows = presentation?.rows, !rows.isEmpty {
                    VStack(spacing: 3) {
                        ForEach(rows, id: \.label) { row in
                            HStack(spacing: 6) {
                                Text(row.label)
                                    .font(.caption2)
                                    .foregroundStyle(.secondary)
                                Text(row.value)
                                    .font(.caption2.weight(.medium).monospacedDigit())
                                    .foregroundStyle(.primary)
                                    .lineLimit(1)
                                    .truncationMode(.middle)
                            }
                        }
                    }
                    .padding(.horizontal, 12)
                }
            }
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity)
    }

    private var coverPlaceholder: some View {
        ZStack {
            RoundedRectangle(cornerRadius: MusicCardArtChrome.cornerRadius, style: .continuous)
                .fill(.quaternary)
            if Bundle.main.bundleURL.pathExtension == "app",
               let icon = NSImage(named: NSImage.applicationIconName) {
                Image(nsImage: icon)
                    .resizable()
                    .interpolation(.high)
                    .scaledToFit()
                    .saturation(0)
                    .opacity(0.16)
                    .padding(26)
                    .accessibilityHidden(true)
            } else {
                Image(systemName: "music.note")
                    .font(.system(size: 36, weight: .light))
                    .foregroundStyle(.secondary.opacity(0.28))
                    .accessibilityHidden(true)
            }
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity)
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
        if session.playbackEngine.usesAppIconCoverArt {
            pendingFollow = false
            model.clearForLocalCover()
            return
        }
        if session.playbackEngine.usesEmbeddedCoverArt,
           session.playbackEngine.embeddedCoverImage != nil || session.playbackEngine.isLoadingEmbeddedCoverArt {
            pendingFollow = false
            model.clearForLocalCover()
            return
        }
        guard LiveScroll.allowsLayout else {
            pendingFollow = true
            return
        }
        pendingFollow = false
        let input = session.playbackEngine.trackInsightInput
        model.follow(
            artist: input.artist,
            title: input.title,
            cardLine: input.cardLine,
            album: input.album,
            durationMs: input.durationMs
        )
    }
}
