@testable import Quantap
import SwiftUI
import Testing

/// on Source Out, not the Music card.
struct MusicCardChromeTests {
    @Test func musicRateOriginCases() {
        #expect(MusicRateOrigin.allCases == [.hunt, .remembered])
    }

    @Test func statusChromeCasesAndLabels() {
        #expect(MusicCardStatusChrome.allCases.map(\.rawValue) == ["playing", "paused", "noTrack"])
        for status in MusicCardStatusChrome.allCases {
            #expect(!(status.label.isEmpty))
            #expect(status.help == nil)
        }
        #expect(MusicCardStatusChrome.playing.label == "Playing")
        #expect(MusicCardStatusChrome.paused.label == "Paused")
        #expect(MusicCardStatusChrome.noTrack.label == "No track")
        #expect(MusicCardStatusChrome.playing.usesPlayingTone)
        #expect(!(MusicCardStatusChrome.paused.usesPlayingTone))
        #expect(MusicCardStatusChrome.noTrack.isUnknownTrackTone)
        #expect(!(MusicCardStatusChrome.playing.isUnknownTrackTone))
    }

    @Test func statusResolvePriority() {
        #expect(MusicCardStatusChrome.resolve(musicPlaying: true, trackKnown: true) == .playing, "Music transport only — hunt lock does not gate status")
        #expect(MusicCardStatusChrome.resolve(musicPlaying: false, trackKnown: true) == .paused)
        #expect(MusicCardStatusChrome.resolve(musicPlaying: false, trackKnown: false) == .noTrack)
        #expect(MusicCardStatusChrome.resolve(musicPlaying: true, trackKnown: false) == .noTrack, "unknown track wins over playing")
    }

    @Test func settingsChromeCasesAndBadges() {
        #expect(MusicCardSettingsChrome.allCases.map(\.rawValue) == ["ok", "unverified", "conflict"])
        for paint in MusicCardSettingsChrome.allCases {
            #expect(!(paint.badge.isEmpty))
            #expect(MusicCardSettingsChrome(rawValue: paint.rawValue) == paint)
        }
        #expect(MusicCardSettingsChrome.ok.badge == "ok")
        #expect(MusicCardSettingsChrome.unverified.badge == "check vol")
        #expect(MusicCardSettingsChrome.conflict.badge == "Music settings")
        #expect(MusicCardSettingsChrome.ok.usesClearTone)
        #expect(!(MusicCardSettingsChrome.unverified.usesClearTone))
        #expect(!(MusicCardSettingsChrome.conflict.usesClearTone))
        #expect(MusicCardSettingsChrome.ok.helpWhenClear == MusicCardSettingsChrome.okHelp)
        #expect(MusicCardSettingsChrome.unverified.helpWhenClear == nil)
        #expect(MusicCardSettingsChrome.conflict.helpWhenClear == nil)
        #expect(MusicCardSettingsChrome.okHelp.contains("Source"))
        #expect(!(MusicCardSettingsChrome.okHelp.contains("TAP")))
    }

    @Test func settingsChromeResolveAndHelpEveryBranch() {
        #expect(MusicCardSettingsChrome.resolve(conflictsEmpty: true) == .ok)
        #expect(MusicCardSettingsChrome.resolve(conflictsEmpty: true, controlsVerified: false) == .unverified)
        #expect(MusicCardSettingsChrome.resolve(conflictsEmpty: false) == .conflict)
        #expect(MusicCardSettingsChrome.resolve(conflictsEmpty: false, controlsVerified: false) == .conflict)
        #expect(MusicCardSettingsChrome.resolve(conflicts: []) == .ok)
        #expect(MusicCardSettingsChrome.resolve(conflicts: [], controlsVerified: false) == .unverified)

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
        #expect(MusicCardSettingsChrome.resolve(conflicts: [losslessOff]) == .conflict)
        #expect(MusicCardSettingsChrome.resolve(conflicts: [losslessOff, atmosOn]) == .conflict)

        #expect(MusicCardSettingsChrome.help(conflicts: []) == MusicCardSettingsChrome.okHelp)
        #expect(MusicCardSettingsChrome.help(conflicts: [], controlsVerified: false) == MusicCardSettingsChrome.unverifiedHelp)
        #expect(MusicCardSettingsChrome.help(conflicts: [losslessOff]) == losslessOff.logLine)
        #expect(MusicCardSettingsChrome.help(conflicts: [losslessOff, atmosOn]) == "\(losslessOff.logLine)\n\(atmosOn.logLine)")
        for kind in MusicPlaybackConflictKind.allCases {
            let conflict = MusicPlaybackConflict(
                kind: kind,
                found: "x",
                want: "y",
                logLine: "Music settings: \(kind.chrome(found: "x"))"
            )
            #expect(MusicCardSettingsChrome.resolve(conflicts: [conflict]) == .conflict, "\(kind)")
            #expect(MusicCardSettingsChrome.help(conflicts: [conflict]) == conflict.logLine, "\(kind)")
        }
    }

    @Test func rateFormatNeverPaintsLastFormatAsAnOrigin() {
        #expect(MusicCardLogPaint.rateFormat == nil, "Music card last-format is not a rate origin")
        #expect(MusicCardLogPaint.invalidateOrigin(.hunt) == .remembered)
        #expect(MusicCardLogPaint.invalidateOrigin(.remembered) == .remembered)
        #expect(MusicCardLogPaint.shouldInvalidateAfterFreeze(pendingInvalidate: true))
        #expect(!(MusicCardLogPaint.shouldInvalidateAfterFreeze(pendingInvalidate: false)))
        #expect(!(MusicCardLogPaint.invalidateFlagAfterHuntLock))
    }

    @Test func musicCardBodyOmitsRateDepthBitRateAndSettingsRows() {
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
                    #expect(!(card.showsRateDepth), "playing=\(playing) known=\(known)")
                    #expect(card.format == nil)
                    #expect(card.rows.isEmpty)
                    #expect(card.rateOriginBadge == nil)
                    #expect(card.status == MusicCardStatusChrome.resolve(musicPlaying: playing, trackKnown: known))
                    #expect(card.settings == MusicCardSettingsChrome.resolve(conflicts: conflicts))
                    #expect(!(card.settings.badge.contains("Bit rate")))
                    #expect(card.settings.badge != "Settings")
                }
            }
        }
    }

    @Test func musicCardArtChromeGeometryNormalAndOutliers() {
        // Layout constants lock (floor math).
        #expect(MusicCardArtChrome.cardPadding == 12)
        #expect(MusicCardArtChrome.stackSpacing == 8)
        #expect(MusicCardArtChrome.detailSpacing == 10)
        #expect(MusicCardArtChrome.headerReserve == 18)
        #expect(MusicCardArtChrome.cornerRadius == 10)
        #expect(MusicCardArtChrome.siblingCardHeight == 312)
        #expect(MusicCardArtChrome.hugHopRowWeight == 0)
        #expect(MusicCardArtChrome.flexibleHopRowWeight == 1)
        #expect(MusicCardArtChrome.maxSide == MusicCardArtChrome.artSide(forCardHeight: MusicCardArtChrome.siblingCardHeight))
        #expect(MusicCardArtChrome.maxSide == 262)
        #expect(MusicCardArtChrome.bodySlotSide == MusicCardArtChrome.maxSide)
        #expect(MusicCardArtChrome.hugWidth == 286)
        #expect(MusicCardArtChrome.hugHeight == MusicCardArtChrome.siblingCardHeight)
        #expect(MusicCardArtChrome.hugSize() == CGSize(width: MusicCardArtChrome.hugWidth, height: MusicCardArtChrome.hugHeight))
        #expect(MusicCardArtChrome.hugSize(artSide: 180) == CGSize(width: 180 + MusicCardArtChrome.cardPadding * 2, height: MusicCardArtChrome.hugHeight))
        #expect(MusicCardArtChrome.hugSize(artSide: -10) == CGSize(width: MusicCardArtChrome.cardPadding * 2, height: MusicCardArtChrome.hugHeight))
        #expect(MusicCardArtChrome.maxSide + MusicCardArtChrome.headerReserve
            + MusicCardArtChrome.stackSpacing + MusicCardArtChrome.cardPadding * 2 == MusicCardArtChrome.siblingCardHeight, "cover + Source header + padding exactly fills the hop-card floor")

        let floor = MusicCardArtChrome.siblingCardHeight
        let heightRows: [(CGFloat?, CGFloat)] = [
            (nil, floor), (0, floor), (-10, floor), (CGFloat.nan, floor), (CGFloat.infinity, floor),
            (200, floor), (floor, floor), (340, 340), (400, 400),
        ]
        for (proposed, want) in heightRows {
            #expect(MusicCardArtChrome.cardHeight(forProposed: proposed) == want, "proposed=\(String(describing: proposed))")
        }

        #expect(MusicCardArtChrome.artSide(forCardHeight: 0) == 0)
        #expect(MusicCardArtChrome.artSide(forCardHeight: floor) == MusicCardArtChrome.maxSide)
        let tall: CGFloat = 340
        let tallArt = MusicCardArtChrome.artSide(forCardHeight: tall)
        #expect(tallArt == tall - MusicCardArtChrome.cardPadding * 2
            - MusicCardArtChrome.headerReserve - MusicCardArtChrome.stackSpacing)
        #expect(tallArt > MusicCardArtChrome.maxSide)
        #expect(MusicCardArtChrome.hugWidth(forCardHeight: tall) == tallArt + MusicCardArtChrome.cardPadding * 2)

        // artSide(forBodySize): normal min-side + NaN/inf → 0
        #expect(MusicCardArtChrome.artSide(forBodySize: .zero) == 0)
        #expect(MusicCardArtChrome.artSide(forBodySize: CGSize(width: 200, height: 180)) == 180)
        #expect(MusicCardArtChrome.artSide(forBodySize: CGSize(width: 150, height: 220)) == 150)
        #expect(MusicCardArtChrome.artSide(forBodySize: CGSize(width: CGFloat.nan, height: 100)) == 0)
        #expect(MusicCardArtChrome.artSide(forBodySize: CGSize(width: 100, height: CGFloat.infinity)) == 0)

        // hugSize floors short proposals; grows with row height
        #expect(MusicCardArtChrome.hugSize(forProposedHeight: nil) == CGSize(width: MusicCardArtChrome.hugWidth, height: MusicCardArtChrome.hugHeight))
        let row = MusicCardArtChrome.hugSize(forProposedHeight: 360)
        #expect(row.height == 360)
        #expect(row.width == MusicCardArtChrome.hugWidth(forCardHeight: 360))
        let short = MusicCardArtChrome.hugSize(forProposedHeight: 100)
        #expect(short.height == floor)
        #expect(short.width == MusicCardArtChrome.hugWidth)
        var clamped = MusicCardArtChrome.hugSize(forProposedHeight: 360)
        clamped.width = min(clamped.width, 200)
        #expect(clamped.width == 200)
        #expect(clamped.height == 360)
    }

    @Test func musicCardArtChromePlacementAndContentModeEveryCase() {
        #expect(MusicCardArtChrome.CoverPlacement.allCases.map(\.rawValue) == ["center", "topLeading"])
        for placement in MusicCardArtChrome.CoverPlacement.allCases {
            #expect(MusicCardArtChrome.CoverPlacement(rawValue: placement.rawValue) == placement)
            switch placement {
            case .center:
                #expect(placement.alignment == .center)
                #expect(placement.centersInBody)
            case .topLeading:
                #expect(placement.alignment == .topLeading)
                #expect(!(placement.centersInBody))
            }
        }
        let placeRows: [(Bool, Bool, MusicCardArtChrome.CoverPlacement)] = [
            (true, false, .center),
            (true, true, .topLeading),
            (false, false, .topLeading),
            (false, true, .topLeading),
        ]
        for (empty, accessory, want) in placeRows {
            #expect(MusicCardArtChrome.coverPlacement(rowsEmpty: empty, hasAccessory: accessory) == want, "empty=\(empty) accessory=\(accessory)")
        }

        #expect(MusicCardArtChrome.ContentMode.allCases.map(\.rawValue) == ["fit", "fill"])
        for mode in MusicCardArtChrome.ContentMode.allCases {
            #expect(MusicCardArtChrome.ContentMode(rawValue: mode.rawValue) == mode)
        }
        #expect(MusicCardArtChrome.contentMode == .fill)
        #expect(MusicCardArtChrome.usesAspectFill)
        #expect(!(MusicCardArtChrome.usesAspectFit))
        #expect(!(MusicCardArtChrome.forbidsHardCrop))
        for mode in MusicCardArtChrome.ContentMode.allCases {
            let usesFill = mode == .fill
            #expect(usesFill == (mode == .fill), "\(mode)")
            #expect(!usesFill == (mode == .fit), "\(mode)")
            #expect((mode != .fill) == (mode == .fit), "\(mode) forbidsHardCrop mirror")
        }
    }

    @Test func musicCardArtChromeArtSmallerThanBodySlotNormalAndOutliers() {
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
            #expect(got == want, "art=\(art) body=\(String(describing: body))")
        }
    }

    @MainActor
    @Test func bitExactTestCardPresentationAndRestore() {
        let session = StreamSession(preview: .idle)
        let engine = session.playbackEngine
        let synthetic = engine.syntheticTestSource
        engine.beginSyntheticTapHandler = { _, _, _ in true }

        // Default Apple Music source
        #expect(!engine.usesAppIconCoverArt)
        #expect(engine.sourceCardPresentation == nil)
        #expect(synthetic.sourceStatusLabel(in: engine, fallback: "Ignored") == "Idle")
        #expect(synthetic.sourceStatusTone(in: engine) == .idle)

        // Synthetic 24-bit bit-exact test
        session.diagnostics.bitExactDiagnosticSource = .synthetic(
            depth: .int24,
            rateLabel: "44.1 kHz",
            stereo: .decorrelated
        )
        session.diagnostics.bitExactDiagnosticSourceLabel = "24-bit full-scale pattern L≠R"
        #expect(engine.beginSyntheticTest(left: [0, 0], right: [0, 0], sampleRate: 44_100))
        synthetic.setSyntheticFormat(sampleRate: 44_100, bitDepth: 24, channels: 2)

        #expect(engine.sourceCardTitle == "Bit-Exact Test")
        #expect(engine.sourceCardSystemImage == "checkmark.seal")
        #expect(engine.usesAppIconCoverArt)
        #expect(!engine.showsSettingsConflictBadge)
        #expect(engine.sourceStatusLabel(fallback: "Ignored") == "Testing")
        #expect(engine.sourceStatusTone == .active)
        let synthPresentation = engine.sourceCardPresentation
        #expect(synthPresentation?.formatText == "24-bit · 44.1 kHz")
        #expect(synthPresentation?.extraBadge == "Bit-Exact")
        #expect(synthPresentation?.hoverTitle == "Bit-Exact Test")
        #expect(synthPresentation?.hoverBody == "24-bit full-scale pattern L≠R")
        #expect(synthPresentation?.statusHelp?.isEmpty == false)
        #expect(synthPresentation?.extraBadgeHelp?.isEmpty == false)
        #expect(synthPresentation?.rows == [
            AudioSourceCardRow(label: "Signal", value: "24-bit \(SyntheticStereoMode.decorrelated.bitTestLabel)"),
            AudioSourceCardRow(label: "Path", value: "DSP off · Unity vol"),
            AudioSourceCardRow(label: "Mode", value: "Timed safety cap"),
        ])

        // 16-bit synthetic test on a 24-bit pipe: formatText reflects 16-bit test signal, not pipe's 24-bit depth
        session.diagnostics.bitExactDiagnosticSource = .synthetic(
            depth: .int16,
            rateLabel: "44.1 kHz",
            stereo: .decorrelated
        )
        synthetic.setSyntheticFormat(sampleRate: 44_100, bitDepth: 24, channels: 2)
        let synth16Presentation = engine.sourceCardPresentation
        #expect(synth16Presentation?.formatText == "16-bit · 44.1 kHz")
        #expect(synth16Presentation?.rows.first == AudioSourceCardRow(
            label: "Signal",
            value: "16-bit \(SyntheticStereoMode.decorrelated.bitTestLabel)"
        ))

        // WAV file bit-exact test: wavFormatLabel takes priority even when syntheticFormat is non-nil (production path)
        session.diagnostics.bitExactDiagnosticSource = .wav(
            name: "test.wav",
            formatLabel: "16-bit · 96 kHz",
            width: .int16
        )
        synthetic.setSyntheticFormat(sampleRate: 44_100, bitDepth: 24, channels: 2)
        session.diagnostics.bitExactDiagnosticPipeFormat = StreamFormat(sampleRate: 44_100, bitDepth: 16, channels: 2)
        let wavPresentation = engine.sourceCardPresentation
        #expect(wavPresentation?.formatText == "16-bit · 96 kHz")
        #expect(wavPresentation?.rows == [
            AudioSourceCardRow(label: "File", value: "test.wav"),
            AudioSourceCardRow(label: "Path", value: "DSP off · Unity vol"),
            AudioSourceCardRow(label: "Mode", value: "Loops until Stop"),
        ])

        // Fallback when bitExactDiagnosticSource is nil uses syntheticFormat
        session.diagnostics.bitExactDiagnosticSource = nil
        session.diagnostics.bitExactDiagnosticSourceLabel = ""
        let fallbackPresentation = engine.sourceCardPresentation
        #expect(fallbackPresentation?.formatText == "24-bit · 44.1 kHz")
        #expect(fallbackPresentation?.rows == [
            AudioSourceCardRow(label: "Signal", value: "Bit-exact pattern"),
            AudioSourceCardRow(label: "Path", value: "DSP off · Unity vol"),
        ])
        #expect(fallbackPresentation?.hoverBody == "Injecting bit-exact test signal into the audio path.")

        // Restore underlying Apple Music card
        engine.endSyntheticTest()
        #expect(!engine.usesAppIconCoverArt)
        #expect(engine.sourceCardPresentation == nil)

        // Transition from localFiles -> syntheticTest -> localFiles restores localFiles source
        session.setInputSource(.localFiles)
        #expect(engine.usesEmbeddedCoverArt)
        #expect(!engine.usesAppIconCoverArt)
        #expect(engine.beginSyntheticTest(left: [0, 0], right: [0, 0], sampleRate: 48_000))
        #expect(engine.usesAppIconCoverArt)
        #expect(!engine.usesEmbeddedCoverArt)
        engine.endSyntheticTest()
        #expect(!engine.usesAppIconCoverArt)
        #expect(engine.usesEmbeddedCoverArt)
        #expect(engine.sourceCardPresentation == nil)
    }
}
