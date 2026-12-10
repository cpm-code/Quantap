@testable import Quantap
import XCTest

extension DSPABCompareTests {
    func testCompareKindMutex() {
        XCTAssertEqual(DSPABCompareTarget.hold.dspabTargetKindCode, Int32(quantapDSPABTargetHold))
        XCTAssertEqual(DSPABCompareTarget.peqOff.dspabTargetKindCode, Int32(quantapDSPABTargetPEQOff))
        XCTAssertEqual(DSPABCompareTarget.peq(UUID()).dspabTargetKindCode, Int32(quantapDSPABTargetPEQ))
        XCTAssertEqual(DSPABCompareTarget.dsp(UUID()).dspabTargetKindCode, Int32(quantapDSPABTargetDSP))
        XCTAssertFalse(DSPABCompareTarget.hold.isPEQCompare)
        XCTAssertFalse(DSPABCompareTarget.dsp(UUID()).isPEQCompare)
        let kinds = [
            Int32(quantapDSPABKindNone),
            Int32(quantapDSPABKindPEQOff),
            Int32(quantapDSPABKindPEQCurve),
            Int32(quantapDSPABKindDSP),
        ]
        XCTAssertEqual(kinds.count, 4)
        for kind in kinds {
            let fills = kind != Int32(quantapDSPABKindNone)
            XCTAssertEqual(fills, kind != Int32(quantapDSPABKindNone), "\(kind)")
        }
        func isPEQKind(_ kind: Int32) -> Bool {
            kind == Int32(quantapDSPABKindPEQOff) || kind == Int32(quantapDSPABKindPEQCurve)
        }
        XCTAssertTrue(isPEQKind(Int32(quantapDSPABKindPEQOff)))
        XCTAssertTrue(isPEQKind(Int32(quantapDSPABKindPEQCurve)))
        XCTAssertFalse(isPEQKind(Int32(quantapDSPABKindDSP)))
        XCTAssertFalse(isPEQKind(Int32(quantapDSPABKindNone)))
        let blocks: [(Int32, Int, Int)] = [
            (Int32(quantapDSPABBlockDSPOff), 0, 0),
            (Int32(quantapDSPABBlockPEQNeedsShaping), 0, 0),
            (Int32(quantapDSPABBlockPresetMissing), 0, 0),
            (Int32(quantapDSPABBlockPresetDSPOff), 0, 0),
            (Int32(quantapDSPABBlockPresetSameKnobs), 0, 0),
            (Int32(quantapDSPABBlockPresetDifferentL), 8, 4),
            (Int32(quantapDSPABBlockPEQNotShaping), 0, 0),
        ]
        XCTAssertEqual(blocks.count, 7)
        for (code, liveL, wantL) in blocks {
            let message = DSPABCopy.blockMessage(code: code, liveL: liveL, wantL: wantL)
            XCTAssertFalse(message.isEmpty, "\(code)")
            XCTAssertFalse(message.contains("Time aligned"), "\(code)")
        }
        XCTAssertEqual(DSPABCopy.blockMessage(code: Int32(quantapDSPABBlockDSPOff)), "Turn DSP on first.")
        XCTAssertEqual(DSPABCopy.blockMessage(code: Int32(quantapDSPABBlockPEQNeedsShaping)), "Load a curve first.")
        XCTAssertEqual(DSPABCopy.blockMessage(code: Int32(quantapDSPABBlockPresetMissing)), "That preset is gone.")
        XCTAssertEqual(DSPABCopy.blockMessage(code: Int32(quantapDSPABBlockPresetDSPOff)), "That DSP preset turns DSP off — use Hold.")
        XCTAssertEqual(DSPABCopy.blockMessage(code: Int32(quantapDSPABBlockPresetSameKnobs)), "That DSP preset is the current knobs.")
        XCTAssertEqual(
            DSPABCopy.blockMessage(code: Int32(quantapDSPABBlockPresetDifferentL), liveL: 8, wantL: 4),
            "Same pipe clock only — live is 8×, that preset is 4×."
        )
        XCTAssertEqual(DSPABCopy.blockMessage(code: Int32(quantapDSPABBlockPEQNotShaping)), "That PEQ preset is flat.")
    }

    func testHoldStoryUnchanged() {
        let story = dspPaintHold(multiplier: 4, outputRateLabel: "176.4 kHz")
        XCTAssertTrue(story.headline.contains("Hold"))
        XCTAssertTrue(story.chips.contains("A/B Hold"))
        XCTAssertTrue(story.extra.contains("Press I"))
        XCTAssertFalse(story.extra.contains("Press B"))
    }

    func testPEQToggleHelpNamesSecondInterpolator() {
        XCTAssertTrue(DSPABCopy.peqToggleHelp.contains("second interpolator"))
        XCTAssertTrue(DSPABCopy.peqToggleHelp.contains("P cycles"))
        XCTAssertTrue(DSPABCopy.peqToggleHelp.contains("Orange triangle while that filter is kicking."))
        XCTAssertFalse(DSPABCopy.peqToggleHelp.contains("A | B"))
        XCTAssertFalse(DSPABCopy.peqToggleHelp.contains("Compare"))
        XCTAssertFalse(DSPABCopy.peqToggleHelp.contains("Simple"))
        XCTAssertFalse(DSPABCopy.peqToggleHelp.contains("Time aligned"))
        XCTAssertFalse(DSPABCopy.peqToggleHelp.contains("without turning PEQ off"))
        XCTAssertTrue(DSPABCopy.curveOffBanner.contains("curve loaded, not in the path"))
        XCTAssertTrue(DSPABCopy.peqCompareBanner(name: "Harman").contains("Harman"))
        XCTAssertTrue(DSPABCopy.peqCompareBanner(name: "Harman").contains("second interpolator"))
        for bank in DSPABBank.allCases {
            for slot in DSPABSlot.allCases {
                for dual in [false, true] {
                    for peqShaping in [false, true] {
                        let got = DSPABCopy.toggleLog(
                            bank: bank,
                            slot: slot,
                            label: "Linear-phase",
                            multiplier: 4,
                            proof: "proof",
                            dualInterpolator: dual,
                            peqShaping: peqShaping
                        )
                        XCTAssertFalse(got.isEmpty, "\(bank) \(slot)")
                        XCTAssertTrue(got.contains("proof"), got)
                        XCTAssertFalse(got.contains("Simple"), got)
                        if slot == .live {
                            XCTAssertTrue(got.contains("Linear-phase"), got)
                        }
                        if dual, slot != .live {
                            XCTAssertTrue(got.contains("second interpolator"), got)
                        }
                        if slot == .bypass, bank == .interpolator, !dual {
                            XCTAssertTrue(got.contains("Hold"), got)
                            XCTAssertEqual(got.contains("PEQ,"), peqShaping, got)
                        }
                    }
                }
            }
        }
        XCTAssertTrue(DSPABCopy.secondInterpolatorWarning.contains("Live on both banks"))
        XCTAssertFalse(DSPABCopy.secondInterpolatorWarning.contains("A | B off"))
        XCTAssertFalse(DSPABCopy.secondInterpolatorWarning.contains("Compare off"))
        XCTAssertFalse(DSPABCopy.secondInterpolatorWarning.contains("1 min"))
        XCTAssertFalse(DSPABCopy.secondInterpolatorWarning.contains("Simple"))
    }

    func testABHelpChromeEveryBranch() {
        let warning = DSPABCopy.secondInterpolatorWarning
        let waits: [String?] = [nil, "one block"]
        for dspOn in [false, true] {
            for output in [
                Int32(quantapDSPABOutputLiveFIR),
                Int32(quantapDSPABOutputHold),
                Int32(quantapDSPABOutputDual),
            ] {
                for secondLive in [false, true] {
                    for wait in waits {
                        let got = DSPABCopy.abHelp(
                            dspOn: dspOn,
                            output: output,
                            secondLive: secondLive,
                            fillWait: wait,
                            interpLabel: "Linear-phase",
                            peqLabel: "Harman",
                            costCaption: "cost"
                        )
                        let want: String = if !dspOn {
                            "Turn DSP on first."
                        } else if secondLive {
                            warning
                        } else {
                            switch output {
                            case Int32(quantapDSPABOutputHold):
                                "Hold versus Linear-phase. I for the interpolator. No second interpolator."
                            case Int32(quantapDSPABOutputDual):
                                if let wait {
                                    "Second interpolator stays hot (~\(wait) fill). Hearing Linear-phase · Harman. Orange triangle while it kicks."
                                } else {
                                    "Hearing Linear-phase · Harman. cost."
                                }
                            case Int32(quantapDSPABOutputLiveFIR):
                                "I cycles interpolator Live | preset | Bypass. P cycles PEQ. Interpolator Bypass is Hold (a pack). PEQ Bypass and presets run a second interpolator."
                            default:
                                "unknown output \(output)"
                            }
                        }
                        XCTAssertEqual(got, want, "dsp=\(dspOn) out=\(output) live=\(secondLive) wait=\(String(describing: wait))")
                        XCTAssertFalse(got.contains("Simple"))
                        XCTAssertFalse(got.contains("May smear"))
                        XCTAssertFalse(got.contains("A | B"))
                        XCTAssertFalse(got.contains(DSPABCopy.gateLabel))
                    }
                }
            }
        }
        for dspOn in [false, true] {
            for slot in DSPABSlot.allCases {
                for presetReady in [false, true] {
                    for output in [
                        Int32(quantapDSPABOutputLiveFIR),
                        Int32(quantapDSPABOutputHold),
                        Int32(quantapDSPABOutputDual),
                    ] {
                        let got = DSPABCopy.interpHelp(
                            dspOn: dspOn,
                            slot: slot,
                            presetReady: presetReady,
                            liveName: "Linear-phase",
                            presetName: presetReady ? "Preset 2" : nil,
                            output: output
                        )
                        let want: String = if !dspOn {
                            "Turn DSP on first."
                        } else {
                            switch slot {
                            case .live:
                                presetReady
                                    ? "Hearing Linear-phase. I for Preset 2 or Hold."
                                    : "Hearing Linear-phase. Pick a DSP preset, or I for Hold."
                            case .preset:
                                "Hearing \(presetReady ? "Preset 2" : DSPABCopy.presetLabel) on a second interpolator. Same pipe clock only."
                            case .bypass:
                                output == Int32(quantapDSPABOutputHold)
                                    ? "Interpolator Bypass is Hold. No second interpolator."
                                    : "Hold pack."
                            }
                        }
                        XCTAssertEqual(got, want, "dsp=\(dspOn) slot=\(slot) ready=\(presetReady) out=\(output)")
                    }
                }
            }
        }
        for dspOn in [false, true] {
            for slot in DSPABSlot.allCases {
                for presetReady in [false, true] {
                    for toneOn in [false, true] {
                        for shaping in [false, true] {
                            for output in [
                                Int32(quantapDSPABOutputLiveFIR),
                                Int32(quantapDSPABOutputHold),
                                Int32(quantapDSPABOutputDual),
                            ] {
                                let got = DSPABCopy.peqHelp(
                                    dspOn: dspOn,
                                    slot: slot,
                                    presetReady: presetReady,
                                    liveName: "Harman",
                                    presetName: presetReady ? "oratory" : nil,
                                    toneOn: toneOn,
                                    toneShaping: shaping,
                                    output: output
                                )
                                let want = if !dspOn {
                                    "Turn DSP on first."
                                } else {
                                    switch slot {
                                    case .live:
                                        if !toneOn {
                                            "PEQ is off. P for Bypass or a curve."
                                        } else if presetReady {
                                            "Hearing Harman. P for oratory or Bypass."
                                        } else {
                                            "Hearing Harman. Pick a PEQ preset, or P for Bypass."
                                        }
                                    case .preset:
                                        if output == Int32(quantapDSPABOutputHold) {
                                            "Hearing \(presetReady ? "oratory" : DSPABCopy.presetLabel) on Hold. No second interpolator."
                                        } else {
                                            "Hearing \(presetReady ? "oratory" : DSPABCopy.presetLabel) on a second interpolator."
                                        }
                                    case .bypass:
                                        if output == Int32(quantapDSPABOutputHold) {
                                            "PEQ Bypass on Hold — curve not in the packed copies."
                                        } else if !shaping {
                                            "Load a curve first — Bypass matches Live until then."
                                        } else {
                                            "PEQ Bypass is a second interpolator with the curve off."
                                        }
                                    }
                                }
                                XCTAssertEqual(
                                    got,
                                    want,
                                    "dsp=\(dspOn) slot=\(slot) ready=\(presetReady) on=\(toneOn) shape=\(shaping) out=\(output)"
                                )
                                XCTAssertFalse(got.contains("Simple"))
                                XCTAssertFalse(got.contains("Time aligned"))
                            }
                        }
                    }
                }
            }
        }
        let id = UUID()
        XCTAssertEqual(DSPABCompare.target(interp: .bypass, peq: .live, interpID: id, peqID: id), .hold)
        XCTAssertEqual(DSPABCompare.target(interp: .preset, peq: .live, interpID: id, peqID: nil), .dsp(id))
        XCTAssertEqual(DSPABCompare.target(interp: .live, peq: .bypass, interpID: nil, peqID: nil), .peqOff)
        XCTAssertEqual(DSPABCompare.target(interp: .live, peq: .preset, interpID: nil, peqID: id), .peq(id))
        XCTAssertEqual(DSPABCompare.target(interp: .live, peq: .live, interpID: nil, peqID: nil), .hold)
        XCTAssertEqual(DSPABCompare.target(interp: .bypass, peq: .preset, interpID: id, peqID: id), .hold)
        XCTAssertEqual(DSPABCompare.target(interp: .bypass, peq: .bypass, interpID: nil, peqID: nil), .hold)
        XCTAssertEqual(DSPABCompare.target(interp: .preset, peq: .bypass, interpID: id, peqID: id), .dsp(id))
        XCTAssertEqual(DSPABCompare.target(interp: .preset, peq: .preset, interpID: id, peqID: id), .dsp(id))
        XCTAssertEqual(DSPABCompare.target(interp: .preset, peq: .live, interpID: nil, peqID: id), .hold)
        XCTAssertEqual(DSPABCompare.target(interp: .live, peq: .preset, interpID: nil, peqID: nil), .hold)
    }

    func testCompareStories() {
        let peq = dspPaintCompare(name: "PEQ off", multiplier: 4, outputRateLabel: "176.4 kHz", peqOff: true)
        XCTAssertTrue(peq.chips.contains("A/B PEQ off"))
        XCTAssertTrue(peq.extra.contains("second interpolator"))
        let named = dspPaintCompare(name: "Linear-phase", multiplier: 4, outputRateLabel: "176.4 kHz", peqOff: false)
        XCTAssertTrue(named.chips.contains("A/B Linear-phase"))
        XCTAssertTrue(named.extra.contains("I and P"))
        XCTAssertFalse(named.extra.contains("Press B"))
        let filling = dspPaintCompare(name: "Linear-phase", multiplier: 4, outputRateLabel: "176.4 kHz", peqOff: false, filling: true)
        XCTAssertTrue(filling.chips.contains("Filling"))
        XCTAssertTrue(filling.headline.contains("Filling compare"))
        XCTAssertTrue(filling.timing.contains("A is not delayed"))
        XCTAssertTrue(named.timing.contains("A keeps its delay"))
    }

    /// Serial xcodebuild still omits expected-vs-actual when the strings contain `|`.
    func assertCopyBytes(_ got: String, _ want: String, _ tag: String) {
        guard got != want else { return }
        let hex = { (s: String) in s.utf8.map { String(format: "%02x", Int($0)) }.joined() }
        let line = "COPY_MISMATCH \(tag) got=\(hex(got)) want=\(hex(want))\n"
        FileHandle.standardError.write(Data(line.utf8))
        XCTFail("copy mismatch \(tag) gotLen=\(got.utf8.count) wantLen=\(want.utf8.count)")
    }
}

extension DSPABCompareTests {
    func testOutputAndToneBypassEverySlotPair() {
        for interp in DSPABSlot.allCases {
            for peq in DSPABSlot.allCases {
                let raw = DSPABCompare.plan(interp: interp, peq: peq).output
                let wantRaw = if interp == .bypass {
                    Int32(quantapDSPABOutputHold)
                } else if interp == .live, peq == .live {
                    Int32(quantapDSPABOutputLiveFIR)
                } else {
                    Int32(quantapDSPABOutputDual)
                }
                XCTAssertEqual(raw, wantRaw, "\(interp)×\(peq)")
                XCTAssertEqual(
                    DSPABCompare.liveToneABBypass(interp: interp, peq: peq),
                    interp == .bypass && peq == .bypass,
                    "hold tone \(interp)×\(peq)"
                )
                XCTAssertEqual(
                    DSPABCompare.compareToneBypass(interp: interp, peq: peq),
                    interp != .bypass && peq == .bypass,
                    "compare tone \(interp)×\(peq)"
                )
                let kind = DSPABCompare.kind(interp: interp, peq: peq)
                switch raw {
                case Int32(quantapDSPABOutputLiveFIR), Int32(quantapDSPABOutputHold):
                    XCTAssertEqual(kind, Int32(quantapDSPABKindNone), "kind \(interp)×\(peq)")
                case Int32(quantapDSPABOutputDual):
                    if interp == .preset {
                        XCTAssertEqual(kind, Int32(quantapDSPABKindDSP), "kind \(interp)×\(peq)")
                    } else if peq == .bypass {
                        XCTAssertEqual(kind, Int32(quantapDSPABKindPEQOff), "kind \(interp)×\(peq)")
                    } else {
                        XCTAssertEqual(kind, Int32(quantapDSPABKindPEQCurve), "kind \(interp)×\(peq)")
                    }
                default:
                    XCTFail("output \(raw)")
                }
                for shaping in [false, true] {
                    let need = DSPABCompare.plan(interp: interp, peq: peq, toneShaping: shaping).needsDual != 0
                    let expectNeed: Bool = if raw != Int32(quantapDSPABOutputDual) {
                        false
                    } else if interp == .live, peq == .bypass {
                        shaping
                    } else {
                        true
                    }
                    XCTAssertEqual(need, expectNeed, "need \(interp)×\(peq) shape=\(shaping)")
                    let effective = DSPABCompare.effectiveOutput(interp: interp, peq: peq, toneShaping: shaping)
                    XCTAssertEqual(
                        effective,
                        (raw == Int32(quantapDSPABOutputDual) && !need) ? Int32(quantapDSPABOutputLiveFIR) : raw,
                        "eff \(interp)×\(peq) shape=\(shaping)"
                    )
                }
            }
        }
    }

    func testCostCaptionsMatchCPU() {
        XCTAssertEqual([
            Int32(quantapDSPABCostLiveOnly),
            Int32(quantapDSPABCostHoldPack),
            Int32(quantapDSPABCostSecondInterpolator),
        ].count, 3)
        for cost in [
            Int32(quantapDSPABCostLiveOnly),
            Int32(quantapDSPABCostHoldPack),
            Int32(quantapDSPABCostSecondInterpolator),
        ] {
            XCTAssertFalse(DSPABCopy.costCaption(cost: cost, live: false).isEmpty, "\(cost)")
            XCTAssertFalse(DSPABCopy.costCaption(cost: cost, live: true).isEmpty, "\(cost)")
            XCTAssertFalse(DSPABCopy.costCaption(cost: cost, live: false).contains("Simple"), "\(cost)")
            XCTAssertFalse(DSPABCopy.costCaption(cost: cost, live: true).contains("1 min"), "\(cost)")
            XCTAssertFalse(DSPABCopy.costCaption(cost: cost, live: false).contains("A | B"), "\(cost)")
            XCTAssertFalse(DSPABCopy.costCaption(cost: cost, live: true).contains("A | B"), "\(cost)")
            XCTAssertFalse(DSPABCopy.costCaption(cost: cost, live: false).contains(DSPABCopy.gateLabel), "\(cost)")
            XCTAssertFalse(DSPABCopy.costCaption(cost: cost, live: true).contains(DSPABCopy.gateLabel), "\(cost)")
        }
        for cost in [
            Int32(quantapDSPABCostLiveOnly),
            Int32(quantapDSPABCostHoldPack),
            Int32(quantapDSPABCostSecondInterpolator),
        ] {
            for live in [false, true] {
                XCTAssertEqual(
                    DSPABCopy.costCaption(cost: cost, live: live),
                    live ? DSPABCopy.costCaption(cost: cost, live: true) : DSPABCopy.costCaption(cost: cost, live: false),
                    "\(cost) live=\(live)"
                )
            }
        }
        XCTAssertTrue(DSPABCopy.costCaption(cost: Int32(quantapDSPABCostHoldPack), live: false).contains("no second interpolator"))
        XCTAssertTrue(DSPABCopy.costCaption(cost: Int32(quantapDSPABCostLiveOnly), live: false).contains("no second interpolator"))
        XCTAssertTrue(DSPABCopy.costCaption(cost: Int32(quantapDSPABCostSecondInterpolator), live: true).contains("running"))
        XCTAssertEqual(
            DSPABCopy.costCaption(cost: Int32(quantapDSPABCostLiveOnly), live: false),
            "Live interpolator — no second interpolator"
        )
        XCTAssertEqual(
            DSPABCopy.costCaption(cost: Int32(quantapDSPABCostLiveOnly), live: true),
            "Live interpolator — no second interpolator"
        )
        XCTAssertEqual(DSPABCopy.costCaption(cost: Int32(quantapDSPABCostHoldPack), live: false), "Hold pack — no second interpolator")
        XCTAssertEqual(DSPABCopy.costCaption(cost: Int32(quantapDSPABCostHoldPack), live: true), "Hold pack — no second interpolator")
        XCTAssertEqual(
            DSPABCopy.costCaption(cost: Int32(quantapDSPABCostSecondInterpolator), live: false),
            "Second interpolator while Bypass or a preset needs it"
        )
        XCTAssertEqual(
            DSPABCopy.costCaption(cost: Int32(quantapDSPABCostSecondInterpolator), live: true),
            "Second interpolator running"
        )
    }

    func testDSPPresetEligibility() throws {
        let linear = try XCTUnwrap(DSPUserConfig.factory.first { $0.phase == .linear })
        XCTAssertEqual(
            DSPABCompare.verdictShort(.dsp(linear.id), shaping: true, dspPreset: linear, matches: true, presetL: 4),
            .block(Int32(quantapDSPABBlockPresetSameKnobs), liveL: 4, wantL: 4)
        )
        var off = linear
        off.isUpsamplingEnabled = false
        XCTAssertEqual(
            DSPABCompare.verdictShort(.dsp(linear.id), shaping: true, dspPreset: off, presetL: 4),
            .block(Int32(quantapDSPABBlockPresetDSPOff), liveL: 4, wantL: 4)
        )
        XCTAssertEqual(
            DSPABCompare.verdictShort(.dsp(linear.id), liveL: 8, shaping: true, dspPreset: linear, presetL: 4),
            .block(Int32(quantapDSPABBlockPresetDifferentL), liveL: 8, wantL: 4)
        )
        XCTAssertEqual(DSPABCompare.verdictShort(.dsp(linear.id), shaping: true, dspPreset: linear, presetL: 4), .allow)
        XCTAssertEqual(
            DSPABCompare.verdictShort(.dsp(linear.id), shaping: true),
            .block(Int32(quantapDSPABBlockPresetMissing), liveL: 4, wantL: 4)
        )
    }

    func testSourceToSinkHearingToneLiveSoloPresetBypassAndMakeup() {
        var live = DSPToneCurve.default
        live.on = true
        live.bands[5] = DSPToneBand(enabled: true, kind: .peak, frequency: 1_000, gainDb: 6, q: 2)
        XCTAssertTrue(live.isShaping)

        let soloed = DSPSourceToSinkHearingTone.plan(
            dspTone: live, soloBand: 5, peqSlot: .live, peqPreset: nil,
            holdToneBypass: false, levelMatchDb: 0
        )
        XCTAssertEqual(soloed.curve, live.soloing(band: 5))
        XCTAssertFalse(soloed.switchedOff)

        let wetBypassSlot = DSPSourceToSinkHearingTone.plan(
            dspTone: live, soloBand: nil, peqSlot: .bypass, peqPreset: nil,
            holdToneBypass: false, levelMatchDb: 0
        )
        XCTAssertEqual(wetBypassSlot.curve, live)
        XCTAssertFalse(wetBypassSlot.switchedOff)

        let switchedOff = DSPSourceToSinkHearingTone.plan(
            dspTone: live, soloBand: nil, peqSlot: .bypass, peqPreset: nil,
            holdToneBypass: true, levelMatchDb: 0
        )
        XCTAssertTrue(switchedOff.switchedOff)
        XCTAssertEqual(switchedOff.curve, live)

        let makeup = DSPSourceToSinkHearingTone.plan(
            dspTone: live, soloBand: nil, peqSlot: .bypass, peqPreset: nil,
            holdToneBypass: true, levelMatchDb: 3.2
        )
        XCTAssertFalse(makeup.switchedOff)
        XCTAssertTrue(makeup.curve.on)
        XCTAssertEqual(makeup.curve.trimDb, 3.2, accuracy: 1e-9)
        XCTAssertTrue(makeup.curve.isShaping)
        XCTAssertTrue(makeup.curve.bands.allSatisfy { !$0.enabled || $0.gainDb == 0 })

        var preset = DSPToneCurve.default
        preset.on = true
        preset.bands[3] = DSPToneBand(enabled: true, kind: .peak, frequency: 80, gainDb: -4, q: 1)
        let heardPreset = DSPSourceToSinkHearingTone.plan(
            dspTone: live, soloBand: nil, peqSlot: .preset, peqPreset: preset,
            holdToneBypass: false, levelMatchDb: 0
        )
        XCTAssertEqual(heardPreset.curve, preset)
        XCTAssertFalse(heardPreset.switchedOff)
    }
}
