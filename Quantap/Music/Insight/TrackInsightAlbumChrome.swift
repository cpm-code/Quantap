import CoreGraphics
import Foundation
import SwiftUI

enum TrackInsightAlbumChrome {
    static let sectionTitle = loc("Artwork")
    static let heroSide: CGFloat = 380
    static let thumbSide: CGFloat = 76
    static let thumbSideMax: CGFloat = 240
    static let stripSpacing: CGFloat = 10
    static let heroCornerRadius: CGFloat = 12
    static let thumbCornerRadius: CGFloat = 6
    static let heroFillBlur: CGFloat = 36
    /// Enlarge the fit wash past the canvas so letterbox bands are covered without `scaledToFill`.
    static let heroFillScale: CGFloat = 1.55
    static let heroFillOpacity: Double = 0.72
    static let heroFillSaturation: Double = 0.78
    static let heroFillDimOpacity: Double = 0.12
    static let heroZoomMin: CGFloat = 1
    static let heroZoomMax: CGFloat = 4
    static let heroZoomHint = loc("Pinch to zoom; drag to pan when zoomed; double-tap to reset")
    static func clampedHeroZoom(_ zoom: CGFloat) -> CGFloat {
        let z = zoom.isFinite ? zoom : heroZoomMin
        return min(max(z, heroZoomMin), heroZoomMax)
    }

    static func clampedHeroPan(_ pan: CGSize, zoom: CGFloat) -> CGSize {
        let z = clampedHeroZoom(zoom)
        guard z > heroZoomMin + 0.01 else { return .zero }
        let maxTravel = heroSide * (z - 1) / 2
        func clamp(_ v: CGFloat) -> CGFloat {
            guard v.isFinite else { return 0 }
            return min(max(v, -maxTravel), maxTravel)
        }
        return CGSize(width: clamp(pan.width), height: clamp(pan.height))
    }

    static let idleCopy = loc("Play a track to see its background, the album, and the cover.")
    static let unavailableCopy = loc("No background or artwork for this track.")
    static let loadingCopy = loc("Looking up this track…")
    static let emptyArtworkCopy = loc("No artwork found for this album.")
    static let imageLoadFailedCopy = loc("Could not load this image.")
    static let stripAccessibility = loc("Album artwork")
    /// Applied via `View.trackInsightTextSelection()`; `.enabled`/`.disabled` ternary fails to type-check.
    static let textSelectionEnabled = true

    struct StripLayout: Equatable, Sendable {
        var thumbSide: CGFloat
        var spacing: CGFloat
        var scrolls: Bool
        var leadingInset: CGFloat
        var trailingInset: CGFloat
    }

    static func stripLayout(count: Int, cardWidth: CGFloat) -> StripLayout {
        let sideMin = thumbSide
        let sideMax = thumbSideMax
        let gapMin = stripSpacing
        guard count > 0, cardWidth > 0, sideMin > 0, sideMax >= sideMin else {
            return StripLayout(thumbSide: sideMin, spacing: gapMin, scrolls: false, leadingInset: 0, trailingInset: 0)
        }
        let n = CGFloat(count)
        let gaps = count - 1
        let minRow = n * sideMin + CGFloat(gaps) * gapMin
        if minRow > cardWidth {
            return StripLayout(thumbSide: sideMin, spacing: gapMin, scrolls: true, leadingInset: 0, trailingInset: 0)
        }
        let widthForThumbs = cardWidth - CGFloat(gaps) * gapMin
        let idealSide = widthForThumbs / n
        if idealSide <= sideMax {
            return StripLayout(thumbSide: idealSide, spacing: gapMin, scrolls: false, leadingInset: 0, trailingInset: 0)
        }
        let leftover = cardWidth - n * sideMax
        if gaps == 0 {
            let inset = max(0, leftover / 2)
            return StripLayout(thumbSide: sideMax, spacing: gapMin, scrolls: false, leadingInset: inset, trailingInset: inset)
        }
        return StripLayout(thumbSide: sideMax, spacing: leftover / CGFloat(gaps), scrolls: false, leadingInset: 0, trailingInset: 0)
    }

    static func caption(for image: MusicInsightImage) -> String {
        "\(image.role.label) · \(image.source.rawValue)"
    }

    static func sourceHover(for image: MusicInsightImage) -> String {
        caption(for: image)
    }

    static func images(for insight: MusicInsight) -> [MusicInsightImage] {
        let query = MusicInsightQuery.Request(artist: insight.artist, title: insight.title, album: insight.album)
        if !insight.images.isEmpty {
            let deduped = MusicInsightArtwork.dedupeKeepingBest(
                MusicInsightArtGate.filterIdentity(insight.images, queryAlbum: insight.album)
            )
            return MusicInsightArtGate.visibleImages(deduped, query: query)
        }
        if let cover = insight.coverURL {
            let frame = MusicInsightArtGate.stamped(MusicInsightImage(url: cover, role: .cover, source: .itunes), album: insight.album)
            return MusicInsightArtGate.visibleImages([frame], query: query)
        }
        return []
    }

    static func initialSelection(in images: [MusicInsightImage]) -> URL? {
        images.first(where: { $0.role == .cover })?.url ?? images.first?.url
    }
}

enum TrackInsightHeaderChrome {
    enum Role: String, Equatable, Hashable, Sendable, CaseIterable {
        case version
        case album
        case release
        case position
        case styleMood

        var label: String {
            switch self {
            case .version: loc("Version")
            case .album: loc("Album")
            case .release: loc("Release")
            case .position: loc("Track")
            case .styleMood: loc("Style")
            }
        }

        var help: String {
            switch self {
            case .version:
                loc("MusicBrainz recording version — which mix or edition this is, not the album name.")
            case .album:
                loc("Album or release name from catalogue lookup (Music’s album when known).")
            case .release:
                loc("Release year, record label, and genre from the music catalogue.")
            case .position:
                loc("Track index on the album when the catalogue reports it.")
            case .styleMood:
                loc("Style and mood tags from the album / artist catalogue — not file kind or bit depth.")
            }
        }
    }

    struct Line: Equatable, Sendable {
        var role: Role
        var text: String
    }

    /// Matches StageCard row label width so Story headers align.
    static let labelWidth: CGFloat = 56

    static func text(for role: Role, insight: MusicInsight) -> String {
        switch role {
        case .version:
            insight.disambiguation.trimmingCharacters(in: .whitespacesAndNewlines)
        case .album:
            insight.album.trimmingCharacters(in: .whitespacesAndNewlines)
        case .release:
            insight.metaLine
        case .position:
            insight.position.trimmingCharacters(in: .whitespacesAndNewlines)
        case .styleMood:
            [insight.style, insight.mood]
                .map { $0.trimmingCharacters(in: .whitespacesAndNewlines) }
                .filter { !$0.isEmpty }
                .joined(separator: " · ")
        }
    }

    static func lines(for insight: MusicInsight) -> [Line] {
        Role.allCases.compactMap { role in
            let text = text(for: role, insight: insight)
            guard !text.isEmpty else { return nil }
            return Line(role: role, text: text)
        }
    }
}

extension View {
    @ViewBuilder
    func trackInsightTextSelection() -> some View {
        if TrackInsightAlbumChrome.textSelectionEnabled {
            textSelection(.enabled)
        } else {
            self
        }
    }
}
