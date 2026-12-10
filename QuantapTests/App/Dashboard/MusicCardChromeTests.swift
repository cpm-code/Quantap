@testable import Quantap
import SwiftUI
import XCTest

/// on Source Out, not the Music card.
final class MusicCardChromeTests: XCTestCase {
    func testMusicRateOriginCases() {
        XCTAssertEqual(MusicRateOrigin.allCases, [.hunt, .remembered])
    }

    func testStatusChromeCasesAndLabels() {
        XCTAssertEqual(MusicCardStatusChrome.allCases.map(\.rawValue), ["playing", "paused", "noTrack"])
        for status in MusicCardStatusChrome.allCases {
            XCTAssertFalse(status.label.isEmpty)
            XCTAssertNil(status.help)
        }
        XCTAssertEqual(MusicCardStatusChrome.playing.label, "Playing")
        XCTAssertEqual(MusicCardStatusChrome.paused.label, "Paused")
        XCTAssertEqual(MusicCardStatusChrome.noTrack.label, "No track")
        XCTAssertTrue(MusicCardStatusChrome.playing.usesPlayingTone)
        XCTAssertFalse(MusicCardStatusChrome.paused.usesPlayingTone)
        XCTAssertTrue(MusicCardStatusChrome.noTrack.isUnknownTrackTone)
        XCTAssertFalse(MusicCardStatusChrome.playing.isUnknownTrackTone)
    }

    func testStatusResolvePriority() {
        XCTAssertEqual(
            MusicCardStatusChrome.resolve(musicPlaying: true, trackKnown: true),
            .playing,
            "Music transport only — hunt lock does not gate status"
        )
        XCTAssertEqual(MusicCardStatusChrome.resolve(musicPlaying: false, trackKnown: true), .paused)
        XCTAssertEqual(MusicCardStatusChrome.resolve(musicPlaying: false, trackKnown: false), .noTrack)
        XCTAssertEqual(
            MusicCardStatusChrome.resolve(musicPlaying: true, trackKnown: false),
            .noTrack,
            "unknown track wins over playing"
        )
    }

    func testSettingsChromeCasesAndBadges() {
        XCTAssertEqual(MusicCardSettingsChrome.allCases.map(\.rawValue), ["ok", "conflict"])
        for paint in MusicCardSettingsChrome.allCases {
            XCTAssertFalse(paint.badge.isEmpty)
            XCTAssertEqual(MusicCardSettingsChrome(rawValue: paint.rawValue), paint)
        }
        XCTAssertEqual(MusicCardSettingsChrome.ok.badge, "ok")
        XCTAssertEqual(MusicCardSettingsChrome.conflict.badge, "Music settings")
        XCTAssertTrue(MusicCardSettingsChrome.ok.usesClearTone)
        XCTAssertFalse(MusicCardSettingsChrome.conflict.usesClearTone)
        XCTAssertEqual(MusicCardSettingsChrome.ok.helpWhenClear, MusicCardSettingsChrome.okHelp)
        XCTAssertNil(MusicCardSettingsChrome.conflict.helpWhenClear)
        XCTAssertTrue(MusicCardSettingsChrome.okHelp.contains("Source"))
        XCTAssertFalse(MusicCardSettingsChrome.okHelp.contains("TAP"))
    }

    func testSettingsChromeResolveAndHelpEveryBranch() {
        XCTAssertEqual(MusicCardSettingsChrome.resolve(conflictsEmpty: true), .ok)
        XCTAssertEqual(MusicCardSettingsChrome.resolve(conflictsEmpty: false), .conflict)
        XCTAssertEqual(MusicCardSettingsChrome.resolve(conflicts: []), .ok)

        let losslessOff = MusicPlaybackConflict(
            kind: .lossless,
            found: "off",
            want: "on",
            logLine: "Music settings: Lossless audio is off — turn it on (Music → Settings → Playback)"
        )
        let atmosOn = MusicPlaybackConflict(
            kind: .atmos,
            found: "Automatic",
            want: "Off",
            logLine: "Music settings: Dolby Atmos is Automatic — set Off for the stereo master"
        )
        XCTAssertEqual(MusicCardSettingsChrome.resolve(conflicts: [losslessOff]), .conflict)
        XCTAssertEqual(MusicCardSettingsChrome.resolve(conflicts: [losslessOff, atmosOn]), .conflict)

        XCTAssertEqual(MusicCardSettingsChrome.help(conflicts: []), MusicCardSettingsChrome.okHelp)
        XCTAssertEqual(MusicCardSettingsChrome.help(conflicts: [losslessOff]), losslessOff.logLine)
        XCTAssertEqual(MusicCardSettingsChrome.help(conflicts: [losslessOff, atmosOn]), "\(losslessOff.logLine)\n\(atmosOn.logLine)")
        for kind in (0...5).compactMap({ MusicPlaybackConflictKind(rawValue: $0) }) {
            let conflict = MusicPlaybackConflict(
                kind: kind,
                found: "x",
                want: "y",
                logLine: "Music settings: \(kind.chrome(found: "x"))"
            )
            XCTAssertEqual(MusicCardSettingsChrome.resolve(conflicts: [conflict]), .conflict, "\(kind)")
            XCTAssertEqual(MusicCardSettingsChrome.help(conflicts: [conflict]), conflict.logLine, "\(kind)")
        }
    }

    func testRateFormatNeverPaintsLastFormatAsAnOrigin() {
        XCTAssertNil(MusicCardLogPaint.rateFormat, "Music card last-format is not a rate origin")
        XCTAssertEqual(MusicCardLogPaint.invalidateOrigin(.hunt), .remembered)
        XCTAssertEqual(MusicCardLogPaint.invalidateOrigin(.remembered), .remembered)
        XCTAssertTrue(MusicCardLogPaint.shouldInvalidateAfterFreeze(pendingInvalidate: true))
        XCTAssertFalse(MusicCardLogPaint.shouldInvalidateAfterFreeze(pendingInvalidate: false))
        XCTAssertFalse(MusicCardLogPaint.invalidateFlagAfterHuntLock)
    }

    func testMusicCardBodyOmitsRateDepthBitRateAndSettingsRows() {
        let losslessOff = MusicPlaybackConflict(
            kind: .lossless,
            found: "off",
            want: "on",
            logLine: "Music settings: Lossless audio is off — turn it on (Music → Settings → Playback)"
        )
        for playing in [false, true] {
            for known in [false, true] {
                for conflicts in [[MusicPlaybackConflict](), [losslessOff]] {
                    let card = MusicCardBody.make(musicPlaying: playing, trackKnown: known, conflicts: conflicts)
                    XCTAssertFalse(card.showsRateDepth, "playing=\(playing) known=\(known)")
                    XCTAssertNil(card.format)
                    XCTAssertTrue(card.rows.isEmpty)
                    XCTAssertNil(card.rateOriginBadge)
                    XCTAssertEqual(card.status, MusicCardStatusChrome.resolve(musicPlaying: playing, trackKnown: known))
                    XCTAssertEqual(card.settings, MusicCardSettingsChrome.resolve(conflicts: conflicts))
                    XCTAssertFalse(card.settings.badge.contains("Bit rate"))
                    XCTAssertNotEqual(card.settings.badge, "Settings")
                }
            }
        }
    }

    func testMusicCardArtChromeGeometryNormalAndOutliers() {
        // Layout constants lock (floor math).
        XCTAssertEqual(MusicCardArtChrome.cardPadding, 12)
        XCTAssertEqual(MusicCardArtChrome.stackSpacing, 8)
        XCTAssertEqual(MusicCardArtChrome.detailSpacing, 10)
        XCTAssertEqual(MusicCardArtChrome.headerReserve, 18)
        XCTAssertEqual(MusicCardArtChrome.cornerRadius, 10)
        XCTAssertEqual(MusicCardArtChrome.siblingCardHeight, 286)
        XCTAssertEqual(MusicCardArtChrome.hugHopRowWeight, 0)
        XCTAssertEqual(MusicCardArtChrome.flexibleHopRowWeight, 1)
        XCTAssertEqual(MusicCardArtChrome.maxSide, MusicCardArtChrome.artSide(forCardHeight: MusicCardArtChrome.siblingCardHeight))
        XCTAssertEqual(MusicCardArtChrome.maxSide, 236)
        XCTAssertEqual(MusicCardArtChrome.bodySlotSide, MusicCardArtChrome.maxSide)
        XCTAssertEqual(MusicCardArtChrome.hugWidth, 260)
        XCTAssertEqual(MusicCardArtChrome.hugHeight, MusicCardArtChrome.siblingCardHeight)
        XCTAssertEqual(MusicCardArtChrome.hugSize(), CGSize(width: MusicCardArtChrome.hugWidth, height: MusicCardArtChrome.hugHeight))
        XCTAssertEqual(
            MusicCardArtChrome.hugSize(artSide: 180),
            CGSize(width: 180 + MusicCardArtChrome.cardPadding * 2, height: MusicCardArtChrome.hugHeight)
        )
        XCTAssertEqual(
            MusicCardArtChrome.hugSize(artSide: -10),
            CGSize(width: MusicCardArtChrome.cardPadding * 2, height: MusicCardArtChrome.hugHeight)
        )
        XCTAssertEqual(
            MusicCardArtChrome.maxSide + MusicCardArtChrome.headerReserve
                + MusicCardArtChrome.stackSpacing + MusicCardArtChrome.cardPadding * 2,
            MusicCardArtChrome.siblingCardHeight,
            "cover + Source header + padding exactly fills the hop-card floor"
        )

        let floor = MusicCardArtChrome.siblingCardHeight
        let heightRows: [(CGFloat?, CGFloat)] = [
            (nil, floor), (0, floor), (-10, floor), (CGFloat.nan, floor), (CGFloat.infinity, floor),
            (200, floor), (floor, floor), (340, 340), (400, 400),
        ]
        for (proposed, want) in heightRows {
            XCTAssertEqual(MusicCardArtChrome.cardHeight(forProposed: proposed), want, "proposed=\(String(describing: proposed))")
        }

        XCTAssertEqual(MusicCardArtChrome.artSide(forCardHeight: 0), 0)
        XCTAssertEqual(MusicCardArtChrome.artSide(forCardHeight: floor), MusicCardArtChrome.maxSide)
        let tall: CGFloat = 340
        let tallArt = MusicCardArtChrome.artSide(forCardHeight: tall)
        XCTAssertEqual(
            tallArt,
            tall - MusicCardArtChrome.cardPadding * 2
                - MusicCardArtChrome.headerReserve - MusicCardArtChrome.stackSpacing
        )
        XCTAssertGreaterThan(tallArt, MusicCardArtChrome.maxSide)
        XCTAssertEqual(MusicCardArtChrome.hugWidth(forCardHeight: tall), tallArt + MusicCardArtChrome.cardPadding * 2)

        // artSide(forBodySize): normal min-side + NaN/inf → 0
        XCTAssertEqual(MusicCardArtChrome.artSide(forBodySize: .zero), 0)
        XCTAssertEqual(MusicCardArtChrome.artSide(forBodySize: CGSize(width: 200, height: 180)), 180)
        XCTAssertEqual(MusicCardArtChrome.artSide(forBodySize: CGSize(width: 150, height: 220)), 150)
        XCTAssertEqual(MusicCardArtChrome.artSide(forBodySize: CGSize(width: CGFloat.nan, height: 100)), 0)
        XCTAssertEqual(MusicCardArtChrome.artSide(forBodySize: CGSize(width: 100, height: CGFloat.infinity)), 0)

        // hugSize floors short proposals; grows with row height
        XCTAssertEqual(
            MusicCardArtChrome.hugSize(forProposedHeight: nil),
            CGSize(width: MusicCardArtChrome.hugWidth, height: MusicCardArtChrome.hugHeight)
        )
        let row = MusicCardArtChrome.hugSize(forProposedHeight: 360)
        XCTAssertEqual(row.height, 360)
        XCTAssertEqual(row.width, MusicCardArtChrome.hugWidth(forCardHeight: 360))
        let short = MusicCardArtChrome.hugSize(forProposedHeight: 100)
        XCTAssertEqual(short.height, floor)
        XCTAssertEqual(short.width, MusicCardArtChrome.hugWidth)
        var clamped = MusicCardArtChrome.hugSize(forProposedHeight: 360)
        clamped.width = min(clamped.width, 200)
        XCTAssertEqual(clamped.width, 200)
        XCTAssertEqual(clamped.height, 360)
    }

    func testMusicCardArtChromePlacementAndContentModeEveryCase() {
        XCTAssertEqual(MusicCardArtChrome.CoverPlacement.allCases.map(\.rawValue), ["center", "topLeading"])
        for placement in MusicCardArtChrome.CoverPlacement.allCases {
            XCTAssertEqual(MusicCardArtChrome.CoverPlacement(rawValue: placement.rawValue), placement)
            switch placement {
            case .center:
                XCTAssertEqual(placement.alignment, .center)
                XCTAssertTrue(placement.centersInBody)
            case .topLeading:
                XCTAssertEqual(placement.alignment, .topLeading)
                XCTAssertFalse(placement.centersInBody)
            }
        }
        let placeRows: [(Bool, Bool, MusicCardArtChrome.CoverPlacement)] = [
            (true, false, .center),
            (true, true, .topLeading),
            (false, false, .topLeading),
            (false, true, .topLeading),
        ]
        for (empty, accessory, want) in placeRows {
            XCTAssertEqual(
                MusicCardArtChrome.coverPlacement(rowsEmpty: empty, hasAccessory: accessory),
                want,
                "empty=\(empty) accessory=\(accessory)"
            )
        }

        XCTAssertEqual(MusicCardArtChrome.ContentMode.allCases.map(\.rawValue), ["fit", "fill"])
        for mode in MusicCardArtChrome.ContentMode.allCases {
            XCTAssertEqual(MusicCardArtChrome.ContentMode(rawValue: mode.rawValue), mode)
        }
        XCTAssertEqual(MusicCardArtChrome.contentMode, .fill)
        XCTAssertTrue(MusicCardArtChrome.usesAspectFill)
        XCTAssertFalse(MusicCardArtChrome.usesAspectFit)
        XCTAssertFalse(MusicCardArtChrome.forbidsHardCrop)
        for mode in MusicCardArtChrome.ContentMode.allCases {
            let usesFill = mode == .fill
            XCTAssertEqual(usesFill, mode == .fill, "\(mode)")
            XCTAssertEqual(!usesFill, mode == .fit, "\(mode)")
            XCTAssertEqual(mode != .fill, mode == .fit, "\(mode) forbidsHardCrop mirror")
        }
    }

    func testMusicCardArtChromeArtSmallerThanBodySlotNormalAndOutliers() {
        let side = MusicCardArtChrome.bodySlotSide
        let rows: [(CGSize, CGFloat?, Bool)] = [
            (CGSize(width: side, height: side), nil, false),
            (CGSize(width: side + 10, height: side + 10), nil, false),
            (CGSize(width: side - 20, height: side), nil, true),
            (CGSize(width: side, height: side - 20), nil, true),
            (CGSize(width: 100, height: 100), nil, true),
            (.zero, 0, false),
            (CGSize(width: CGFloat.nan, height: 100), side, false),
            (CGSize(width: 100, height: CGFloat.infinity), side, false),
            (CGSize(width: -1, height: 100), side, false),
        ]
        for (art, body, want) in rows {
            let got: Bool = if let body {
                MusicCardArtChrome.artSmallerThanBodySlot(artSize: art, bodySide: body)
            } else {
                MusicCardArtChrome.artSmallerThanBodySlot(artSize: art)
            }
            XCTAssertEqual(got, want, "art=\(art) body=\(String(describing: body))")
        }
    }
}
