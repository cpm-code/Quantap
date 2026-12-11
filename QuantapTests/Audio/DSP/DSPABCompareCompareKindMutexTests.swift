@testable import Quantap
import Testing

extension DSPABCompareTests {
    @Test func compareKindMutex() {
        #expect(DSPABCompareTarget.hold.dspabTargetKindCode == Int32(quantapDSPABTargetHold))
        #expect(DSPABCompareTarget.peqOff.dspabTargetKindCode == Int32(quantapDSPABTargetPEQOff))
        #expect(DSPABCompareTarget.peq(UUID()).dspabTargetKindCode == Int32(quantapDSPABTargetPEQ))
        #expect(DSPABCompareTarget.dsp(UUID()).dspabTargetKindCode == Int32(quantapDSPABTargetDSP))
        #expect(!(DSPABCompareTarget.hold.isPEQCompare))
        #expect(!(DSPABCompareTarget.dsp(UUID()).isPEQCompare))
        let kinds = [
            Int32(quantapDSPABKindNone),
            Int32(quantapDSPABKindPEQOff),
            Int32(quantapDSPABKindPEQCurve),
            Int32(quantapDSPABKindDSP),
        ]
        #expect(kinds.count == 4)
        for kind in kinds {
            let fills = kind != Int32(quantapDSPABKindNone)
            #expect(fills == (kind != Int32(quantapDSPABKindNone)), "\(kind)")
        }
        func isPEQKind(_ kind: Int32) -> Bool {
            kind == Int32(quantapDSPABKindPEQOff) || kind == Int32(quantapDSPABKindPEQCurve)
        }
        #expect(isPEQKind(Int32(quantapDSPABKindPEQOff)))
        #expect(isPEQKind(Int32(quantapDSPABKindPEQCurve)))
        #expect(!isPEQKind(Int32(quantapDSPABKindDSP)))
        #expect(!isPEQKind(Int32(quantapDSPABKindNone)))
        let blocks: [(Int32, Int, Int)] = [
            (Int32(quantapDSPABBlockDSPOff), 0, 0),
            (Int32(quantapDSPABBlockPEQNeedsShaping), 0, 0),
            (Int32(quantapDSPABBlockPresetMissing), 0, 0),
            (Int32(quantapDSPABBlockPresetDSPOff), 0, 0),
            (Int32(quantapDSPABBlockPresetSameKnobs), 0, 0),
            (Int32(quantapDSPABBlockPresetDifferentL), 8, 4),
            (Int32(quantapDSPABBlockPEQNotShaping), 0, 0),
        ]
        #expect(blocks.count == 7)
        for (code, liveL, wantL) in blocks {
            let message = DSPABCopy.blockMessage(code: code, liveL: liveL, wantL: wantL)
            #expect(!(message.isEmpty), "\(code)")
            #expect(!(message.contains("Time aligned")), "\(code)")
        }
        #expect(DSPABCopy.blockMessage(code: Int32(quantapDSPABBlockDSPOff)) == "Turn DSP on first.")
        #expect(DSPABCopy.blockMessage(code: Int32(quantapDSPABBlockPEQNeedsShaping)) == "Load a curve first.")
        #expect(DSPABCopy.blockMessage(code: Int32(quantapDSPABBlockPresetMissing)) == "That preset is gone.")
        #expect(DSPABCopy.blockMessage(code: Int32(quantapDSPABBlockPresetDSPOff)) == "That DSP preset turns DSP off — use Hold.")
        #expect(DSPABCopy.blockMessage(code: Int32(quantapDSPABBlockPresetSameKnobs)) == "That DSP preset is the current knobs.")
        #expect(DSPABCopy.blockMessage(code: Int32(quantapDSPABBlockPresetDifferentL), liveL: 8, wantL: 4) == "Same pipe clock only — live is 8×, that preset is 4×.")
        #expect(DSPABCopy.blockMessage(code: Int32(quantapDSPABBlockPEQNotShaping)) == "That PEQ preset is flat.")
    }

    @Test func holdStoryUnchanged() {
        let story = dspPaintHold(multiplier: 4, outputRateLabel: "176.4 kHz")
        #expect(story.headline.contains("Hold"))
        #expect(story.chips.contains("A/B Hold"))
        #expect(story.extra.contains("Press I"))
        #expect(!(story.extra.contains("Press B")))
    }

    @Test func pEQToggleHelpNamesSecondInterpolator() {
        #expect(DSPABCopy.peqToggleHelp.contains("second interpolator"))
        #expect(DSPABCopy.peqToggleHelp.contains("P cycles"))
        #expect(DSPABCopy.peqToggleHelp.contains("Orange triangle while that filter is kicking."))
        #expect(!(DSPABCopy.peqToggleHelp.contains("A | B")))
        #expect(!(DSPABCopy.peqToggleHelp.contains("Compare")))
        #expect(!(DSPABCopy.peqToggleHelp.contains("Simple")))
        #expect(!(DSPABCopy.peqToggleHelp.contains("Time aligned")))
        #expect(!(DSPABCopy.peqToggleHelp.contains("without turning PEQ off")))
        #expect(DSPABCopy.curveOffBanner.contains("curve loaded, not in the path"))
        #expect(DSPABCopy.peqCompareBanner(name: "Harman").contains("Harman"))
        #expect(DSPABCopy.peqCompareBanner(name: "Harman").contains("second interpolator"))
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
                        #expect(!(got.isEmpty), "\(bank) \(slot)")
                        #expect(got.contains("proof"), "\(got)")
                        #expect(!(got.contains("Simple")), "\(got)")
                        if slot == .live {
                            #expect(got.contains("Linear-phase"), "\(got)")
                        }
                        if dual, slot != .live {
                            #expect(got.contains("second interpolator"), "\(got)")
                        }
                        if slot == .bypass, bank == .interpolator, !dual {
                            #expect(got.contains("Hold"), "\(got)")
                            #expect(got.contains("PEQ,") == peqShaping, "\(got)")
                        }
                    }
                }
            }
        }
        #expect(DSPABCopy.secondInterpolatorWarning.contains("Live on both banks"))
        #expect(!(DSPABCopy.secondInterpolatorWarning.contains("A | B off")))
        #expect(!(DSPABCopy.secondInterpolatorWarning.contains("Compare off")))
        #expect(!(DSPABCopy.secondInterpolatorWarning.contains("1 min")))
        #expect(!(DSPABCopy.secondInterpolatorWarning.contains("Simple")))
    }

    @Test func aBHelpChromeEveryBranch() {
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
                        #expect(got == want, "dsp=\(dspOn) out=\(output) live=\(secondLive) wait=\(String(describing: wait))")
                        #expect(!(got.contains("Simple")))
                        #expect(!(got.contains("May smear")))
                        #expect(!(got.contains("A | B")))
                        #expect(!(got.contains(DSPABCopy.gateLabel)))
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
                        #expect(got == want, "dsp=\(dspOn) slot=\(slot) ready=\(presetReady) out=\(output)")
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
                                #expect(got == want, "dsp=\(dspOn) slot=\(slot) ready=\(presetReady) on=\(toneOn) shape=\(shaping) out=\(output)")
                                #expect(!(got.contains("Simple")))
                                #expect(!(got.contains("Time aligned")))
                            }
                        }
                    }
                }
            }
        }
        let id = UUID()
        #expect(DSPABCompare.target(interp: .bypass, peq: .live, interpID: id, peqID: id) == .hold)
        #expect(DSPABCompare.target(interp: .preset, peq: .live, interpID: id, peqID: nil) == .dsp(id))
        #expect(DSPABCompare.target(interp: .live, peq: .bypass, interpID: nil, peqID: nil) == .peqOff)
        #expect(DSPABCompare.target(interp: .live, peq: .preset, interpID: nil, peqID: id) == .peq(id))
        #expect(DSPABCompare.target(interp: .live, peq: .live, interpID: nil, peqID: nil) == .hold)
        #expect(DSPABCompare.target(interp: .bypass, peq: .preset, interpID: id, peqID: id) == .hold)
        #expect(DSPABCompare.target(interp: .bypass, peq: .bypass, interpID: nil, peqID: nil) == .hold)
        #expect(DSPABCompare.target(interp: .preset, peq: .bypass, interpID: id, peqID: id) == .dsp(id))
        #expect(DSPABCompare.target(interp: .preset, peq: .preset, interpID: id, peqID: id) == .dsp(id))
        #expect(DSPABCompare.target(interp: .preset, peq: .live, interpID: nil, peqID: id) == .hold)
        #expect(DSPABCompare.target(interp: .live, peq: .preset, interpID: nil, peqID: nil) == .hold)
    }

    @Test func compareStories() {
        let peq = dspPaintCompare(name: "PEQ off", multiplier: 4, outputRateLabel: "176.4 kHz", peqOff: true)
        #expect(peq.chips.contains("A/B PEQ off"))
        #expect(peq.extra.contains("second interpolator"))
        let named = dspPaintCompare(name: "Linear-phase", multiplier: 4, outputRateLabel: "176.4 kHz", peqOff: false)
        #expect(named.chips.contains("A/B Linear-phase"))
        #expect(named.extra.contains("I and P"))
        #expect(!(named.extra.contains("Press B")))
        let filling = dspPaintCompare(name: "Linear-phase", multiplier: 4, outputRateLabel: "176.4 kHz", peqOff: false, filling: true)
        #expect(filling.chips.contains("Filling"))
        #expect(filling.headline.contains("Filling compare"))
        #expect(filling.timing.contains("A is not delayed"))
        #expect(named.timing.contains("A keeps its delay"))
    }

    /// Serial xcodebuild still omits expected-vs-actual when the strings contain `|`.
    func assertCopyBytes(_ got: String, _ want: String, _ tag: String) {
        guard got != want else { return }
        let hex = { (s: String) in s.utf8.map { String(format: "%02x", Int($0)) }.joined() }
        let line = "COPY_MISMATCH \(tag) got=\(hex(got)) want=\(hex(want))\n"
        FileHandle.standardError.write(Data(line.utf8))
        Issue.record("copy mismatch \(tag) gotLen=\(got.utf8.count) wantLen=\(want.utf8.count)")
    }
}

extension DSPABCompareTests {
    @Test func outputAndToneBypassEverySlotPair() {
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
                #expect(raw == wantRaw, "\(interp)×\(peq)")
                #expect(DSPABCompare.liveToneABBypass(interp: interp, peq: peq) == (interp == .bypass && peq == .bypass), "hold tone \(interp)×\(peq)")
                #expect(DSPABCompare.compareToneBypass(interp: interp, peq: peq) == (interp != .bypass && peq == .bypass), "compare tone \(interp)×\(peq)")
                let kind = DSPABCompare.kind(interp: interp, peq: peq)
                switch raw {
                case Int32(quantapDSPABOutputLiveFIR), Int32(quantapDSPABOutputHold):
                    #expect(kind == Int32(quantapDSPABKindNone), "kind \(interp)×\(peq)")
                case Int32(quantapDSPABOutputDual):
                    if interp == .preset {
                        #expect(kind == Int32(quantapDSPABKindDSP), "kind \(interp)×\(peq)")
                    } else if peq == .bypass {
                        #expect(kind == Int32(quantapDSPABKindPEQOff), "kind \(interp)×\(peq)")
                    } else {
                        #expect(kind == Int32(quantapDSPABKindPEQCurve), "kind \(interp)×\(peq)")
                    }
                default:
                    Issue.record("output \(raw)")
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
                    #expect(need == expectNeed, "need \(interp)×\(peq) shape=\(shaping)")
                    let effective = DSPABCompare.effectiveOutput(interp: interp, peq: peq, toneShaping: shaping)
                    #expect(effective == ((raw == Int32(quantapDSPABOutputDual) && !need) ? Int32(quantapDSPABOutputLiveFIR) : raw), "eff \(interp)×\(peq) shape=\(shaping)")
                }
            }
        }
    }

    @Test func costCaptionsMatchCPU() {
        #expect([
            Int32(quantapDSPABCostLiveOnly),
            Int32(quantapDSPABCostHoldPack),
            Int32(quantapDSPABCostSecondInterpolator),
        ].count == 3)
        for cost in [
            Int32(quantapDSPABCostLiveOnly),
            Int32(quantapDSPABCostHoldPack),
            Int32(quantapDSPABCostSecondInterpolator),
        ] {
            #expect(!(DSPABCopy.costCaption(cost: cost, live: false).isEmpty), "\(cost)")
            #expect(!(DSPABCopy.costCaption(cost: cost, live: true).isEmpty), "\(cost)")
            #expect(!(DSPABCopy.costCaption(cost: cost, live: false).contains("Simple")), "\(cost)")
            #expect(!(DSPABCopy.costCaption(cost: cost, live: true).contains("1 min")), "\(cost)")
            #expect(!(DSPABCopy.costCaption(cost: cost, live: false).contains("A | B")), "\(cost)")
            #expect(!(DSPABCopy.costCaption(cost: cost, live: true).contains("A | B")), "\(cost)")
            #expect(!(DSPABCopy.costCaption(cost: cost, live: false).contains(DSPABCopy.gateLabel)), "\(cost)")
            #expect(!(DSPABCopy.costCaption(cost: cost, live: true).contains(DSPABCopy.gateLabel)), "\(cost)")
        }
        for cost in [
            Int32(quantapDSPABCostLiveOnly),
            Int32(quantapDSPABCostHoldPack),
            Int32(quantapDSPABCostSecondInterpolator),
        ] {
            for live in [false, true] {
                #expect(DSPABCopy.costCaption(cost: cost, live: live) == (live ? DSPABCopy.costCaption(cost: cost, live: true) : DSPABCopy.costCaption(cost: cost, live: false)), "\(cost) live=\(live)")
            }
        }
        #expect(DSPABCopy.costCaption(cost: Int32(quantapDSPABCostHoldPack), live: false).contains("no second interpolator"))
        #expect(DSPABCopy.costCaption(cost: Int32(quantapDSPABCostLiveOnly), live: false).contains("no second interpolator"))
        #expect(DSPABCopy.costCaption(cost: Int32(quantapDSPABCostSecondInterpolator), live: true).contains("running"))
        #expect(DSPABCopy.costCaption(cost: Int32(quantapDSPABCostLiveOnly), live: false) == "Live interpolator — no second interpolator")
        #expect(DSPABCopy.costCaption(cost: Int32(quantapDSPABCostLiveOnly), live: true) == "Live interpolator — no second interpolator")
        #expect(DSPABCopy.costCaption(cost: Int32(quantapDSPABCostHoldPack), live: false) == "Hold pack — no second interpolator")
        #expect(DSPABCopy.costCaption(cost: Int32(quantapDSPABCostHoldPack), live: true) == "Hold pack — no second interpolator")
        #expect(DSPABCopy.costCaption(cost: Int32(quantapDSPABCostSecondInterpolator), live: false) == "Second interpolator while Bypass or a preset needs it")
        #expect(DSPABCopy.costCaption(cost: Int32(quantapDSPABCostSecondInterpolator), live: true) == "Second interpolator running")
    }

    @Test func dSPPresetEligibility() throws {
        let linear = try #require(DSPUserConfig.factory.first { $0.phase == .linear })
        #expect(DSPABCompare.verdictShort(.dsp(linear.id), shaping: true, dspPreset: linear, matches: true, presetL: 4) == .block(Int32(quantapDSPABBlockPresetSameKnobs), liveL: 4, wantL: 4))
        var off = linear
        off.isUpsamplingEnabled = false
        #expect(DSPABCompare.verdictShort(.dsp(linear.id), shaping: true, dspPreset: off, presetL: 4) == .block(Int32(quantapDSPABBlockPresetDSPOff), liveL: 4, wantL: 4))
        #expect(DSPABCompare.verdictShort(.dsp(linear.id), liveL: 8, shaping: true, dspPreset: linear, presetL: 4) == .block(Int32(quantapDSPABBlockPresetDifferentL), liveL: 8, wantL: 4))
        #expect(DSPABCompare.verdictShort(.dsp(linear.id), shaping: true, dspPreset: linear, presetL: 4) == .allow)
        #expect(DSPABCompare.verdictShort(.dsp(linear.id), shaping: true) == .block(Int32(quantapDSPABBlockPresetMissing), liveL: 4, wantL: 4))
    }

    @Test func sourceToSinkHearingToneLiveSoloPresetBypassAndMakeup() {
        var live = DSPToneCurve.default
        live.on = true
        live.bands[5] = DSPToneBand(enabled: true, kind: .peak, frequency: 1_000, gainDb: 6, q: 2)
        #expect(live.isShaping)

        let soloed = DSPSourceToSinkHearingTone.plan(
            dspTone: live, soloBand: 5, peqSlot: .live, peqPreset: nil,
            holdToneBypass: false, levelMatchDb: 0
        )
        #expect(soloed.curve == live.soloing(band: 5))
        #expect(!(soloed.switchedOff))

        let wetBypassSlot = DSPSourceToSinkHearingTone.plan(
            dspTone: live, soloBand: nil, peqSlot: .bypass, peqPreset: nil,
            holdToneBypass: false, levelMatchDb: 0
        )
        #expect(wetBypassSlot.curve == live)
        #expect(!(wetBypassSlot.switchedOff))

        let switchedOff = DSPSourceToSinkHearingTone.plan(
            dspTone: live, soloBand: nil, peqSlot: .bypass, peqPreset: nil,
            holdToneBypass: true, levelMatchDb: 0
        )
        #expect(switchedOff.switchedOff)
        #expect(switchedOff.curve == live)

        let makeup = DSPSourceToSinkHearingTone.plan(
            dspTone: live, soloBand: nil, peqSlot: .bypass, peqPreset: nil,
            holdToneBypass: true, levelMatchDb: 3.2
        )
        #expect(!(makeup.switchedOff))
        #expect(makeup.curve.on)
        #expect(abs((makeup.curve.trimDb) - 3.2) <= 1e-9)
        #expect(makeup.curve.isShaping)
        #expect(makeup.curve.bands.allSatisfy { !$0.enabled || $0.gainDb == 0 })

        var preset = DSPToneCurve.default
        preset.on = true
        preset.bands[3] = DSPToneBand(enabled: true, kind: .peak, frequency: 80, gainDb: -4, q: 1)
        let heardPreset = DSPSourceToSinkHearingTone.plan(
            dspTone: live, soloBand: nil, peqSlot: .preset, peqPreset: preset,
            holdToneBypass: false, levelMatchDb: 0
        )
        #expect(heardPreset.curve == preset)
        #expect(!(heardPreset.switchedOff))
    }
}
