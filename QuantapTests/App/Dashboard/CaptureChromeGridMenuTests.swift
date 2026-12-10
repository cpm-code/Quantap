@testable import Quantap
import XCTest

extension CaptureChromeTests {
    func testGridVoteHopSourceOutIsTapOutAliasEveryBranch() {
        XCTAssertEqual(CaptureChrome.GridVoteHop.allCases.map(\.rawValue), ["sourceOut", "tapOutAlias"])
        XCTAssertEqual(CaptureChrome.GridVoteHop.hopTitle, "Source Out")
        XCTAssertEqual(CaptureChrome.GridVoteHop.gridAlias, "TAP Out")
        XCTAssertNotEqual(CaptureChrome.GridVoteHop.hopTitle, CaptureChrome.GridVoteHop.gridAlias)
        for role in CaptureChrome.GridVoteHop.allCases {
            XCTAssertFalse(role.title.isEmpty, "\(role)")
            XCTAssertEqual(CaptureChrome.GridVoteHop(rawValue: role.rawValue), role)
        }
        XCTAssertNil(CaptureChrome.GridVoteHop(rawValue: "TAP Out"))

        let rule = CaptureChrome.GridVoteHop.aliasRule
        XCTAssertTrue(rule.contains(CaptureChrome.GridVoteHop.hopTitle), rule)
        XCTAssertTrue(rule.contains("int16/int24"), rule)
        XCTAssertTrue(rule.contains("after pack"), rule)
        XCTAssertTrue(rule.contains("not a second hop title"), rule)
        XCTAssertFalse(rule.contains(CaptureChrome.GridVoteHop.gridAlias), rule)
        // aliasRule must not paint TAP Out at all.
        XCTAssertFalse(rule.hasPrefix(CaptureChrome.GridVoteHop.gridAlias), "hop chrome must lead with Source Out, not TAP Out")

        XCTAssertEqual(CaptureChrome.GridVoteHop.hopHoverHelp(qualityDetail: ""), rule)
        XCTAssertEqual(CaptureChrome.GridVoteHop.hopHoverHelp(qualityDetail: "   "), rule)
        let withQuality = CaptureChrome.GridVoteHop.hopHoverHelp(qualityDetail: "Bit-direct on-grid. Pack raw i24.")
        XCTAssertTrue(withQuality.hasPrefix(rule), withQuality)
        XCTAssertTrue(withQuality.contains("Bit-direct on-grid"), withQuality)
        XCTAssertEqual(CaptureChrome.GridVoteHop.hopHoverHelp(qualityDetail: "  detail  "), "\(rule) detail")

        let spectrum = CaptureChrome.GridVoteHop.spectrumSourceHopHelp
        XCTAssertTrue(spectrum.contains(rule), spectrum)
        XCTAssertTrue(spectrum.contains("packed grid"), spectrum)
        XCTAssertTrue(spectrum.contains("float Source In"), spectrum)
        XCTAssertFalse(spectrum.contains("CATap"), spectrum)
        XCTAssertTrue(spectrum.contains("Solid Nyquist"), spectrum)
        XCTAssertFalse(
            spectrum.contains("TAP Out / PackedPipe"),
            "do not present TAP Out as a competing hop without the alias rule: \(spectrum)"
        )
        let short = CaptureChrome.GridVoteHop.spectrumSourceShortHelp
        XCTAssertTrue(short.contains(rule), short)
        XCTAssertTrue(short.hasPrefix(CaptureChrome.GridVoteHop.hopTitle), short)

        XCTAssertEqual(HopLaneID.tapOut.hoverTitle, CaptureChrome.GridVoteHop.hopTitle)
        XCTAssertEqual(HopLaneID.tapOut.hoverTitle, "Source Out")
        XCTAssertNotEqual(HopLaneID.tapOut.hoverTitle, "TAP Out")
        for id in HopLaneID.allCases {
            XCTAssertNotEqual(id.hoverTitle, CaptureChrome.GridVoteHop.gridAlias, "\(id.rawValue) must not use TAP Out as a hop title")
        }
    }

    func testUserChromeBansNonFIRTapProductStrings() {
        let banned = [
            "TAP Hold", "Hearing TAP Hold", "A/B TAP Hold",
            "TAP bits", "TAP×L", "TAP×2", "2× TAP",
            "TAP-in", "DSP TAP-in", "TAP-hold", "TAP hold",
            "PEQ TAP", "TAP Nyquist", "Log=TAP", "Log>TAP", "TAP>Log",
            "TAP↔Hold", "TAP Out / PackedPipe", "TAP container",
            "CATap", "process tap", "tap aggregate",
        ]
        let abHold = dspPaintHold(multiplier: 4, outputRateLabel: "176.4 kHz")
        let gridSurfaces: [(String, String)] = [
            ("aliasRule", CaptureChrome.GridVoteHop.aliasRule),
            ("spectrumSourceHopHelp", CaptureChrome.GridVoteHop.spectrumSourceHopHelp),
            ("spectrumSourceShortHelp", CaptureChrome.GridVoteHop.spectrumSourceShortHelp),
            ("hopHover", CaptureChrome.GridVoteHop.hopHoverHelp(qualityDetail: "detail")),
            ("hopTitle", CaptureChrome.GridVoteHop.hopTitle),
        ]
        let dspSurfaces: [(String, String)] = [
            ("enablePointless", DSPEnableGate.reason(.pointless)),
            ("enableOneX", DSPEnableGate.oneXBanner()),
            ("abHoldHeadline", abHold.headline),
            ("abHoldRing", abHold.ring),
            ("abHoldChips", abHold.chips.joined(separator: "|")),
            ("cardHold", DSPABCopy.cardStatus(
                dspOn: true,
                output: Int32(quantapDSPABOutputHold),
                interpLabel: "Live",
                peqLabel: "Live"
            )),
            ("modeHold", DSPABCopy.modeRow(
                interpLabel: "Live",
                peqLabel: "Live",
                output: Int32(quantapDSPABOutputHold),
                designing: false,
                filling: false
            )),
            ("gateHold", DSPABCopy.gateHelp(
                dspOn: true,
                gateOn: false,
                secondLive: false,
                costCaption: "cost"
            )),
            ("holdCost", DSPABCopy.costCaption(cost: Int32(quantapDSPABCostHoldPack), live: false)),
        ]
        let spectrumSurfaces: [(String, String)] = [
            ("overlayHold", SpectrumOverlayTrace.bypassHold.pickerLabel),
            ("overlayTone", SpectrumOverlayTrace.tone.pickerLabel),
            ("holdTitle", SpectrumOverlayTrace.holdTitle),
            ("logMatch", SpectrumClockMismatch.match.pickerLabel),
            ("logAbove", SpectrumClockMismatch.logAboveTap.pickerLabel),
            ("tapAbove", SpectrumClockMismatch.tapAboveLog.pickerLabel),
            ("cursorHelp", SpectrumCopy.cursorHelp),
            ("nyquistHelp", SpectrumCopy.nyquistHelp),
            ("overlayHelp", SpectrumCopy.overlayHelp),
            ("sourceDepth16", SpectrumSourceOut.int16.help),
            ("sourceDepth24", SpectrumSourceOut.int24.help),
            ("stageHandoffCatap", StageHandoff.catap().help),
        ]
        let checklistSurfaces: [(String, String)] = [
            ("captureSilent", CaptureError.tapSilent.errorDescription ?? ""),
            ("logQuiet", QuantapLogAmount.quiet.help),
            ("logGeneral", QuantapLogAmount.general.help),
            ("logDebug", QuantapLogAmount.debug.help),
            ("firstRunMusic", FirstRunChecklist.help(for: .musicOpen, state: .todo)),
            ("firstRunAllow", FirstRunChecklist.help(for: .systemAudioAllow, state: .waiting)),
            ("liveAllow", LiveChainBoringChecklist.help(for: .allowOnceHeld, state: .waiting)),
            ("liveSignal", LiveChainBoringChecklist.help(for: .tapSignal, state: .blocked)),
            ("liveIngest", LiveChainBoringChecklist.help(for: .ingestLive, state: .blocked)),
            ("liveOutput", LiveChainBoringChecklist.help(for: .outputLive, state: .waiting)),
            ("setupClear", SetupClearChrome.help(for: .resetListeningDefaults)),
            ("settingsReset", SettingsManager.help(for: .resetListeningDefaults)),
        ]
        let setupSurfaces: [(String, String)] = SetupSettingsTopic.allCases.map { topic in
            ("setupSettings.\(topic)", SetupSettingsOverview.caption(for: topic))
        }
        let convertHop = BitExactPathSnapshot(
            source: .synthetic(depth: .int24, rateLabel: "44.1 kHz", stereo: .identical),
            tapOutWidth: .int24, tapQuality: "bit-perfect", handoffWidth: .int24, packedWidth: .int24,
            packedRateLabel: "44.1 kHz", dspOn: false, always24: false, always24Parked: false,
            showsHTTP: false, httpSending: false, showsDAC: true, auhalWidth: .int24, deviceWidth: .int24,
            integerClient: true, integerDeclined: false, usbVolume: true, deviceName: "DAC",
            remainingSeconds: 4, active: true, ingestOn: true, musicPlaying: false
        ).diagnosticHops().first(where: { $0.id == "convert" })?.detail ?? ""
        let surfaces: [(String, String)] = gridSurfaces + dspSurfaces + spectrumSurfaces
            + checklistSurfaces + setupSurfaces + [("convertHop", convertHop)]
        for (name, text) in surfaces {
            for ban in banned {
                XCTAssertFalse(text.contains(ban), "\(name) must not contain \(ban): \(text)")
            }
            XCTAssertFalse(text.contains("TAP Out"), "\(name) must not paint TAP Out: \(text)")
        }
        XCTAssertEqual(CaptureChrome.GridVoteHop.hopTitle, "Source Out")
        XCTAssertEqual(SpectrumOverlayTrace.bypassHold.pickerLabel, "Hold")
        XCTAssertEqual(SpectrumOverlayTrace.tone.pickerLabel, "PEQ")
        XCTAssertTrue(DSPEnableGate.oneXBanner().contains("upsampler is bypassed"))
        XCTAssertTrue(CaptureChrome.GridVoteHop.aliasRule.contains("grid vote"), CaptureChrome.GridVoteHop.aliasRule)
        // Historical alias token stays typed — never painted above.
        XCTAssertEqual(CaptureChrome.GridVoteHop.gridAlias, "TAP Out")
    }

    func testStateKindMapsEveryCaptureStateAssociatedValue() {
        let fmt = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2)
        let other = StreamFormat(sampleRate: 96_000, bitDepth: 16, channels: 2)
        XCTAssertEqual(CaptureChrome.stateKind(.idle), .idle)
        XCTAssertEqual(CaptureChrome.stateKind(.running(fmt)), .running)
        XCTAssertEqual(CaptureChrome.stateKind(.running(other)), .running)
        XCTAssertEqual(CaptureChrome.stateKind(.switching(from: fmt, to: other)), .switching)
        XCTAssertEqual(CaptureChrome.stateKind(.switching(from: other, to: fmt)), .switching)
        XCTAssertEqual(CaptureChrome.stateKind(.failed("")), .failed)
        XCTAssertEqual(CaptureChrome.stateKind(.failed("no PCM")), .failed)
        for kind in CaptureChrome.StateKind.allCases {
            XCTAssertEqual(CaptureChrome.StateKind(rawValue: kind.rawValue), kind)
        }
    }

    func testIsDepthConfirmedEveryConfirmIncludingFloorAndOverflow() {
        let windows = AudioFormatAnalyzer.confirmWindows
        XCTAssertEqual(windows, 2)
        let below = [Int.min, -8, -1, 0, 1, windows - 1]
        for confirm in below {
            XCTAssertFalse(CaptureChrome.isDepthConfirmed(gridConfirm: confirm), "\(confirm)")
        }
        for confirm in [windows, windows + 1, 7, 64, Int.max] {
            XCTAssertTrue(CaptureChrome.isDepthConfirmed(gridConfirm: confirm), "\(confirm)")
        }
        XCTAssertFalse(CaptureChrome.default.depthConfirmed)
        var live = CaptureChrome.default
        live.depthConfirmed = true
        XCTAssertTrue(live.depthConfirmed)
    }

    func testGridVoteHopHoverWrapsEveryQualityHelpBranch() {
        let rule = CaptureChrome.GridVoteHop.aliasRule
        struct Row { var silent: Bool; var on: Bool; var off: Bool; var kind: TapPayloadKind; var handoff24: Bool }
        for row in (0..<8).flatMap({ i in
            TapPayloadKind.allCases.flatMap { kind in
                [false, true].map { h in
                    Row(silent: i & 4 != 0, on: i & 2 != 0, off: i & 1 != 0, kind: kind, handoff24: h)
                }
            }
        }) {
            let detail = CaptureChrome.qualityHelp(
                streaming: true, gridPhase: row.on ? .playing : .idle,
                silent: row.silent, slidingOn: row.on, slidingOff: row.off,
                slidingBuilding: !row.on && !row.off, floatPCMUnitDyadic: false,
                payloadKind: row.kind, handoff24: row.handoff24
            )
            let hover = CaptureChrome.GridVoteHop.hopHoverHelp(qualityDetail: detail)
            XCTAssertTrue(hover.hasPrefix(rule), "\(row)")
            XCTAssertTrue(hover.contains(detail), hover)
            XCTAssertFalse(hover.hasPrefix("TAP Out"), hover)
        }
    }

    func testHuntCadenceSnapshotInactiveUnlessArmedHunting() {
        XCTAssertEqual(MixHuntCadenceSnapshot.inactive.huntActive, false)
        for phase in GridSessionPhase.allCases where phase != .hunting {
            XCTAssertEqual(MixHuntCadenceSnapshot.load(hunt: nil, phase: phase), .inactive, "\(phase)")
        }
    }

    func testMenuBarGridEveryPriority() {
        XCTAssertEqual(MenuBarStatus.Grid.allCases, [.idle, .confirming, .silent, .holding, .held, .offUnitDyadic, .bitPerfect])
        XCTAssertEqual(Set(MenuBarStatus.Grid.allCases.map(\.rawValue)).count, MenuBarStatus.Grid.allCases.count)
        var labels = Set<String>()
        var tones = Set<CaptureChrome.Tone>()
        for mark in MenuBarStatus.Grid.allCases {
            XCTAssertTrue(labels.insert(mark.label).inserted, mark.rawValue)
            tones.insert(mark.tone)
            switch mark {
            case .idle, .confirming, .silent:
                XCTAssertEqual(mark.tone, .gray, mark.rawValue)
            case .holding, .held:
                XCTAssertEqual(mark.tone, .yellow, mark.rawValue)
            case .offUnitDyadic:
                XCTAssertEqual(mark.tone, .orange, mark.rawValue)
            case .bitPerfect:
                XCTAssertEqual(mark.tone, .green, mark.rawValue)
            }
        }
        XCTAssertEqual(tones, [.gray, .yellow, .orange, .green])
        XCTAssertFalse(tones.contains(.blue), "renderer rate is the other dot")
        for (hold, kind) in [
            (MenuBarStatus.Grid.holding, LocalDACHoldCause.startHog),
            (MenuBarStatus.Grid.holding, .keepProve),
            (MenuBarStatus.Grid.held, .waitExpired),
        ] as [(MenuBarStatus.Grid, LocalDACHoldCause)] {
            XCTAssertEqual(kind.menuBarLabel, hold.label(holdCause: kind), "\(kind)")
        }
        XCTAssertEqual(
            MenuBarStatus.grid(
                streaming: true,
                holdCause: .keepProve,
                silent: false,
                modified24: false,
                slidingOn: true
            ),
            .holding,
            "keepProve must Holding even when leftover slidingOn looks bit-perfect"
        )
        XCTAssertEqual(
            MenuBarStatus.grid(
                streaming: true,
                holdCause: .keepProve,
                silent: true,
                modified24: true,
                slidingOn: false
            ),
            .holding,
            "keepProve wins over silent / off-grid"
        )

        var seen = Set<MenuBarStatus.Grid>()
        for stream in [false, true] {
            for hold in LocalDACHoldCause.allCases {
                for silent in [false, true] {
                    for mod in [false, true] {
                        for on in [false, true] {
                            let mark = MenuBarStatus.grid(
                                streaming: stream, holdCause: hold, silent: silent,
                                modified24: mod, slidingOn: on
                            )
                            seen.insert(mark)
                            let want: MenuBarStatus.Grid = if !stream {
                                .idle
                            } else if hold == .waitExpired {
                                .held
                            } else if hold.isHolding {
                                .holding
                            } else if silent {
                                .silent
                            } else if mod {
                                .offUnitDyadic
                            } else if on {
                                .bitPerfect
                            } else {
                                .confirming
                            }
                            XCTAssertEqual(mark, want, "\(hold)")
                        }
                    }
                }
            }
        }
        XCTAssertEqual(seen, Set(MenuBarStatus.Grid.allCases))
        XCTAssertTrue(LocalDACHoldCause.allCases.contains(.keepProve), "cartesian above must include keepProve")
    }

    func testMenuBarRateDotIsSeparateFromGrid() {
        let rate = 192_000.0
        XCTAssertEqual(MenuBarStatus.Rate.allCases, [.unknown, .capable, .incapable])
        XCTAssertEqual(Set(MenuBarStatus.Rate.allCases.map(\.rawValue)).count, 3)
        for (mark, tone) in [(MenuBarStatus.Rate.unknown, CaptureChrome.Tone.gray), (.capable, .green), (.incapable, .blue)] {
            XCTAssertEqual(mark.tone, tone)
        }
        XCTAssertEqual(MenuBarStatus.Rate.capable.label(sampleRate: rate), "Renderer 192 kHz")
        XCTAssertEqual(MenuBarStatus.Rate.incapable.label(sampleRate: rate), "Renderer has no 192 kHz")
        XCTAssertEqual(Set(MenuBarStatus.Rate.allCases.map { $0.label(sampleRate: rate) }).count, MenuBarStatus.Rate.allCases.count)
        let junk = [StreamFormat.minRate - 1, 0.0, Double.nan, .infinity, -.infinity]
        let capses: [RendererCapabilities] = [.unknown, .none, .usbGrid(maxRate: 192_000, maxDepth: 24)]
        for caps in capses {
            for hz in junk {
                XCTAssertEqual(MenuBarStatus.rate(sampleRate: hz, caps: caps), .unknown, "\(hz) \(caps)")
            }
        }
        var depthsOnly = RendererCapabilities.unknown
        depthsOnly.bitDepths = [16, 24]
        XCTAssertEqual(MenuBarStatus.rate(sampleRate: rate, caps: depthsOnly), .unknown)
        var open = RendererCapabilities.unknown
        open.pcmRateOpen = true
        XCTAssertEqual(MenuBarStatus.rate(sampleRate: rate, caps: open), .capable)
        var noneOpen = RendererCapabilities.none
        noneOpen.pcmRateOpen = true
        XCTAssertEqual(MenuBarStatus.rate(sampleRate: rate, caps: noneOpen), .incapable)
        let grid = RendererCapabilities.usbGrid(maxRate: 96_000, maxDepth: 24)
        XCTAssertEqual(MenuBarStatus.rate(sampleRate: rate, caps: grid), .incapable)
        XCTAssertEqual(MenuBarStatus.rate(sampleRate: StreamFormat.minRate, caps: grid), .capable)
        let modeOnly = RendererCapabilities(rates: [], bitDepths: [], channels: 2, modes: [StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2)])
        XCTAssertEqual(MenuBarStatus.rate(sampleRate: StreamFormat.dvdRate, caps: modeOnly), .incapable)
        let spoken = MenuBarStatus.accessibilityLabel(grid: .bitPerfect, rate: .incapable, sampleRate: rate)
        XCTAssertEqual(spoken, "Grid bit-perfect. Renderer has no 192 kHz. DAC client idle")
        for grid in MenuBarStatus.Grid.allCases {
            let line = MenuBarStatus.accessibilityLabel(grid: grid, rate: .incapable, sampleRate: rate)
            XCTAssertTrue(line.contains(grid.label) && line.contains(MenuBarStatus.Rate.incapable.label(sampleRate: rate)))
        }
        struct ClientRow { var layout: DACHALClientKind; var declined: Bool; var want: MenuBarStatus.Client }
        XCTAssertEqual(MenuBarStatus.Client.from(.float32, integerDeclined: false), .float)
        XCTAssertEqual(MenuBarStatus.Client.from(.float32Declined, integerDeclined: true), .float)
        XCTAssertEqual(MenuBarStatus.Client.from(.idle, integerDeclined: true), .float)
        XCTAssertEqual(MenuBarStatus.Client.from(.idle, integerDeclined: false), .idle)
        let intLayout = DACHALClientKind.integer(DACIntegerLayout(planar: false, containerBytes: 3, bits: 24, alignedHigh: false, channels: 2))
        XCTAssertEqual(MenuBarStatus.Client.from(intLayout, integerDeclined: false), .integer)
        for row in MenuBarStatus.Grid.allCases.flatMap({ g in MenuBarStatus.Rate.allCases.flatMap { r in MenuBarStatus.Client.allCases.map { (g, r, $0) } } }) {
            let green = row.0.tone == .green && row.1.tone == .green && row.2.tone == .green
            XCTAssertEqual(MenuBarStatus.allGreen(grid: row.0, rate: row.1, client: row.2), green)
        }
    }
}
