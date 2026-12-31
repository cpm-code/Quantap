@testable import Quantap
import Testing

extension CaptureChromeTests {
    @Test func gridVoteHopSourceOutIsTapOutAliasEveryBranch() {
        #expect(CaptureChrome.GridVoteHop.allCases.map(\.rawValue) == ["sourceOut", "tapOutAlias"])
        #expect(CaptureChrome.GridVoteHop.hopTitle == "Source Out")
        #expect(CaptureChrome.GridVoteHop.gridAlias == "TAP Out")
        #expect(CaptureChrome.GridVoteHop.hopTitle != CaptureChrome.GridVoteHop.gridAlias)
        for role in CaptureChrome.GridVoteHop.allCases {
            #expect(!(role.title.isEmpty), "\(role)")
            #expect(CaptureChrome.GridVoteHop(rawValue: role.rawValue) == role)
        }
        #expect(CaptureChrome.GridVoteHop(rawValue: "TAP Out") == nil)

        let rule = CaptureChrome.GridVoteHop.aliasRule
        #expect(rule.contains(CaptureChrome.GridVoteHop.hopTitle), "\(rule)")
        #expect(rule.contains("verified 16- or 24-bit"), "\(rule)")
        #expect(!(rule.contains("not a second hop title")), "\(rule)")
        #expect(!(rule.contains(CaptureChrome.GridVoteHop.gridAlias)), "\(rule)")
        // aliasRule must not paint TAP Out at all.
        #expect(!(rule.hasPrefix(CaptureChrome.GridVoteHop.gridAlias)), "hop chrome must lead with Source Out, not TAP Out")

        #expect(CaptureChrome.GridVoteHop.hopHoverHelp(qualityDetail: "") == rule)
        #expect(CaptureChrome.GridVoteHop.hopHoverHelp(qualityDetail: "   ") == rule)
        let withQuality = CaptureChrome.GridVoteHop.hopHoverHelp(qualityDetail: "Bit-perfect 24-bit PCM.")
        #expect(withQuality.hasPrefix(rule), "\(withQuality)")
        #expect(withQuality.contains("Bit-perfect 24-bit PCM."), "\(withQuality)")
        #expect(CaptureChrome.GridVoteHop.hopHoverHelp(qualityDetail: "  detail  ") == "\(rule) detail")

        let spectrum = CaptureChrome.GridVoteHop.spectrumSourceHopHelp
        #expect(spectrum.contains(rule), "\(spectrum)")
        #expect(spectrum.contains("packed grid"), "\(spectrum)")
        #expect(spectrum.contains("float Source In"), "\(spectrum)")
        #expect(!(spectrum.contains("CATap")), "\(spectrum)")
        #expect(spectrum.contains("Solid Nyquist"), "\(spectrum)")
        #expect(!(spectrum.contains("TAP Out / PackedPipe")), "do not present TAP Out as a competing hop without the alias rule: \(spectrum)")
        let short = CaptureChrome.GridVoteHop.spectrumSourceShortHelp
        #expect(short.contains(rule), "\(short)")
        #expect(short.hasPrefix(CaptureChrome.GridVoteHop.hopTitle), "\(short)")

        #expect(HopLaneID.tapOut.hoverTitle == CaptureChrome.GridVoteHop.hopTitle)
        #expect(HopLaneID.tapOut.hoverTitle == "Source Out")
        #expect(HopLaneID.tapOut.hoverTitle != "TAP Out")
        for id in HopLaneID.allCases {
            #expect(id.hoverTitle != CaptureChrome.GridVoteHop.gridAlias, "\(id.rawValue) must not use TAP Out as a hop title")
        }
    }

    @Test func userChromeBansNonFIRTapProductStrings() {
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
            ("stageHandoffCatap", StageHandoff.catap().help),
        ]
        let checklistSurfaces: [(String, String)] = [
            ("captureSilent", CaptureError.tapSilent.errorDescription ?? ""),
            ("logQuiet", QuantapLogAmount.quiet.help),
            ("logGeneral", QuantapLogAmount.general.help),
            ("logDebug", QuantapLogAmount.debug.help),
            ("firstRunMusic", FirstRunChecklist.help(for: .musicOpen, state: .todo)),
            ("firstRunAllow", FirstRunChecklist.help(for: .systemAudioAllow, state: .waiting)),
            ("liveAllow", LiveChainHealthChecklist.help(for: .allowOnceHeld, state: .waiting)),
            ("liveSignal", LiveChainHealthChecklist.help(for: .tapSignal, state: .blocked)),
            ("liveIngest", LiveChainHealthChecklist.help(for: .ingestLive, state: .blocked)),
            ("liveOutput", LiveChainHealthChecklist.help(for: .outputLive, state: .waiting)),
            ("setupClear", SetupClearChrome.help(for: .resetListeningDefaults)),
            ("settingsReset", SettingsManager.help(for: .resetListeningDefaults)),
        ]
        let setupSurfaces: [(String, String)] = [
            ("setupSettings.neverClear", SetupSettingsOverview.neverClearCaption),
        ]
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
                #expect(!(text.contains(ban)), "\(name) must not contain \(ban): \(text)")
            }
            #expect(!(text.contains("TAP Out")), "\(name) must not paint TAP Out: \(text)")
        }
        #expect(CaptureChrome.GridVoteHop.hopTitle == "Source Out")
        #expect(SpectrumOverlayTrace.bypassHold.pickerLabel == "Hold")
        #expect(SpectrumOverlayTrace.tone.pickerLabel == "PEQ")
        #expect(DSPEnableGate.oneXBanner().contains("upsampler is bypassed"))
        #expect(CaptureChrome.GridVoteHop.aliasRule.contains("verified 16- or 24-bit"), "\(CaptureChrome.GridVoteHop.aliasRule)")
        // Historical alias token stays typed — never painted above.
        #expect(CaptureChrome.GridVoteHop.gridAlias == "TAP Out")
    }

    @Test func stateKindMapsEveryCaptureStateAssociatedValue() {
        let fmt = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2)
        let other = StreamFormat(sampleRate: 96_000, bitDepth: 16, channels: 2)
        #expect(CaptureChrome.stateKind(.idle) == .idle)
        #expect(CaptureChrome.stateKind(.running(fmt)) == .running)
        #expect(CaptureChrome.stateKind(.running(other)) == .running)
        #expect(CaptureChrome.stateKind(.switching(from: fmt, to: other)) == .switching)
        #expect(CaptureChrome.stateKind(.switching(from: other, to: fmt)) == .switching)
        #expect(CaptureChrome.stateKind(.failed("")) == .failed)
        #expect(CaptureChrome.stateKind(.failed("no PCM")) == .failed)
        for kind in CaptureChrome.StateKind.allCases {
            #expect(CaptureChrome.StateKind(rawValue: kind.rawValue) == kind)
        }
    }

    @Test func isDepthConfirmedEveryConfirmIncludingFloorAndOverflow() {
        let windows = AudioFormatAnalyzer.confirmWindows
        #expect(windows == 2)
        let below = [Int.min, -8, -1, 0, 1, windows - 1]
        for confirm in below {
            #expect(!(CaptureChrome.isDepthConfirmed(gridConfirm: confirm)), "\(confirm)")
        }
        for confirm in [windows, windows + 1, 7, 64, Int.max] {
            #expect(CaptureChrome.isDepthConfirmed(gridConfirm: confirm), "\(confirm)")
        }
        #expect(!(CaptureChrome.default.depthConfirmed))
        var live = CaptureChrome.default
        live.depthConfirmed = true
        #expect(live.depthConfirmed)
    }

    @Test func gridVoteHopHoverWrapsEveryQualityHelpBranch() {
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
            #expect(hover.hasPrefix(rule), "\(row)")
            #expect(hover.contains(detail), "\(hover)")
            #expect(!(hover.hasPrefix("TAP Out")), "\(hover)")
        }
    }

    @Test func huntCadenceSnapshotInactiveUnlessArmedHunting() {
        #expect(MixHuntCadenceSnapshot.inactive.huntActive == false)
        for phase in GridSessionPhase.allCases where phase != .hunting {
            #expect(MixHuntCadenceSnapshot.load(hunt: nil, phase: phase) == .inactive, "\(phase)")
        }
    }

    @Test func menuBarGridEveryPriority() {
        #expect(MenuBarStatus.Grid.allCases == [.idle, .confirming, .silent, .holding, .held, .offUnitDyadic, .bitPerfect])
        #expect(Set(MenuBarStatus.Grid.allCases.map(\.rawValue)).count == MenuBarStatus.Grid.allCases.count)
        var labels = Set<String>()
        var tones = Set<CaptureChrome.Tone>()
        for mark in MenuBarStatus.Grid.allCases {
            #expect(labels.insert(mark.label).inserted, "\(mark.rawValue)")
            tones.insert(mark.tone)
            switch mark {
            case .idle, .confirming, .silent:
                #expect(mark.tone == .gray, "\(mark.rawValue)")
            case .holding, .held:
                #expect(mark.tone == .yellow, "\(mark.rawValue)")
            case .offUnitDyadic:
                #expect(mark.tone == .orange, "\(mark.rawValue)")
            case .bitPerfect:
                #expect(mark.tone == .green, "\(mark.rawValue)")
            }
        }
        #expect(tones == [.gray, .yellow, .orange, .green])
        #expect(!(tones.contains(.blue)), "renderer rate is the other dot")
        for (hold, kind) in [
            (MenuBarStatus.Grid.holding, LocalDACHoldCause.startHog),
            (MenuBarStatus.Grid.holding, .keepProve),
            (MenuBarStatus.Grid.held, .waitExpired),
        ] as [(MenuBarStatus.Grid, LocalDACHoldCause)] {
            #expect(kind.menuBarLabel == hold.label(holdCause: kind), "\(kind)")
        }
        #expect(MenuBarStatus.grid(
            streaming: true,
            holdCause: .keepProve,
            silent: false,
            modified24: false,
            slidingOn: true
        ) == .holding, "keepProve must Holding even when leftover slidingOn looks bit-perfect")
        #expect(MenuBarStatus.grid(
            streaming: true,
            holdCause: .keepProve,
            silent: true,
            modified24: true,
            slidingOn: false
        ) == .holding, "keepProve wins over silent / off-grid")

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
                            #expect(mark == want, "\(hold)")
                        }
                    }
                }
            }
        }
        #expect(seen == Set(MenuBarStatus.Grid.allCases))
        #expect(LocalDACHoldCause.allCases.contains(.keepProve), "cartesian above must include keepProve")
    }

    @Test func menuBarRateDotIsSeparateFromGrid() {
        let rate = 192_000.0
        #expect(MenuBarStatus.Rate.allCases == [.unknown, .capable, .incapable])
        #expect(Set(MenuBarStatus.Rate.allCases.map(\.rawValue)).count == 3)
        for (mark, tone) in [(MenuBarStatus.Rate.unknown, CaptureChrome.Tone.gray), (.capable, .green), (.incapable, .blue)] {
            #expect(mark.tone == tone)
        }
        #expect(MenuBarStatus.Rate.capable.label(sampleRate: rate) == "Renderer 192 kHz")
        #expect(MenuBarStatus.Rate.incapable.label(sampleRate: rate) == "Renderer has no 192 kHz")
        #expect(MenuBarStatus.Rate.capable.label(sampleRate: .infinity) == "Renderer can take this rate")
        #expect(MenuBarStatus.Rate.incapable.label(sampleRate: .infinity) == "Renderer cannot take this rate")
        #expect(MenuBarStatus.Rate.capable.label(sampleRate: .nan) == "Renderer can take this rate")
        #expect(Set(MenuBarStatus.Rate.allCases.map { $0.label(sampleRate: rate) }).count == MenuBarStatus.Rate.allCases.count)
        let junk = [StreamFormat.minRate - 1, 0.0, Double.nan, .infinity, -.infinity]
        let capses: [RendererCapabilities] = [.unknown, .none, .usbGrid(maxRate: 192_000, maxDepth: 24)]
        for caps in capses {
            for hz in junk {
                #expect(MenuBarStatus.rate(sampleRate: hz, caps: caps) == .unknown, "\(hz) \(caps)")
            }
        }
        var depthsOnly = RendererCapabilities.unknown
        depthsOnly.bitDepths = [16, 24]
        #expect(MenuBarStatus.rate(sampleRate: rate, caps: depthsOnly) == .unknown)
        var open = RendererCapabilities.unknown
        open.pcmRateOpen = true
        #expect(MenuBarStatus.rate(sampleRate: rate, caps: open) == .capable)
        var noneOpen = RendererCapabilities.none
        noneOpen.pcmRateOpen = true
        #expect(MenuBarStatus.rate(sampleRate: rate, caps: noneOpen) == .incapable)
        let grid = RendererCapabilities.usbGrid(maxRate: 96_000, maxDepth: 24)
        #expect(MenuBarStatus.rate(sampleRate: rate, caps: grid) == .incapable)
        #expect(MenuBarStatus.rate(sampleRate: StreamFormat.minRate, caps: grid) == .capable)
        let modeOnly = RendererCapabilities(rates: [], bitDepths: [], channels: 2, modes: [StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2)])
        #expect(MenuBarStatus.rate(sampleRate: StreamFormat.dvdRate, caps: modeOnly) == .incapable)
        let spoken = MenuBarStatus.accessibilityLabel(grid: .bitPerfect, rate: .incapable, sampleRate: rate)
        #expect(spoken == "Grid bit-perfect. Renderer has no 192 kHz. DAC client idle")
        for grid in MenuBarStatus.Grid.allCases {
            let line = MenuBarStatus.accessibilityLabel(grid: grid, rate: .incapable, sampleRate: rate)
            #expect(line.contains(grid.label) && line.contains(MenuBarStatus.Rate.incapable.label(sampleRate: rate)))
        }
        struct ClientRow { var layout: DACHALClientKind; var declined: Bool; var want: MenuBarStatus.Client }
        #expect(MenuBarStatus.Client.from(.float32, integerDeclined: false) == .float)
        #expect(MenuBarStatus.Client.from(.float32Declined, integerDeclined: true) == .float)
        #expect(MenuBarStatus.Client.from(.idle, integerDeclined: true) == .float)
        #expect(MenuBarStatus.Client.from(.idle, integerDeclined: false) == .idle)
        let intLayout = DACHALClientKind.integer(DACIntegerLayout(planar: false, containerBytes: 3, bits: 24, alignedHigh: false, channels: 2))
        #expect(MenuBarStatus.Client.from(intLayout, integerDeclined: false) == .integer)
        for row in MenuBarStatus.Grid.allCases.flatMap({ g in MenuBarStatus.Rate.allCases.flatMap { r in MenuBarStatus.Client.allCases.map { (g, r, $0) } } }) {
            let green = row.0.tone == .green && row.1.tone == .green && row.2.tone == .green
            #expect(MenuBarStatus.allGreen(grid: row.0, rate: row.1, client: row.2) == green)
        }
    }
}
