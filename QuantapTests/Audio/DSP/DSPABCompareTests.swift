@testable import Quantap
import Testing

struct DSPABCompareTests {
    @Test func holdAllowedWhenDSPOn() {
        let v = DSPABCompare.verdictShort(.hold)
        #expect(v == .allow)
        #expect(!(DSPABCompareTarget.hold.needsDualInterpolator))
    }

    @Test func holdBlockedWhenDSPOff() {
        let v = DSPABCompare.verdictShort(.hold, dsp: false, shaping: true)
        #expect(v == .block(Int32(quantapDSPABBlockDSPOff), liveL: 4, wantL: 4))
    }

    @Test func pEQOffNeedsShaping() {
        #expect(DSPABCompare.verdictShort(.peqOff) == .block(Int32(quantapDSPABBlockPEQNeedsShaping), liveL: 4, wantL: 4))
        #expect(DSPABCompare.verdictShort(.peqOff, shaping: true) == .allow)
        #expect(DSPABCompareTarget.peqOff.needsDualInterpolator)
        #expect(DSPABCompareTarget.peqOff.isPEQCompare)
        #expect(quantap_dspab_cost_resolve(Int32(quantapDSPABOutputDual)) == Int32(quantapDSPABCostSecondInterpolator))
        #expect(quantap_dspab_cost_resolve(Int32(quantapDSPABOutputHold)) == Int32(quantapDSPABCostHoldPack))
        #expect(quantap_dspab_cost_resolve(Int32(quantapDSPABOutputLiveFIR)) == Int32(quantapDSPABCostLiveOnly))
    }

    @Test func dSPPresetDoesNotNeedASimpleAlignMode() throws {
        let linear = try #require(DSPUserConfig.factory.first { $0.phase == .linear })
        #expect(DSPABCompare.verdictShort(.dsp(linear.id), shaping: true, dspPreset: linear, presetL: 4) == .allow)
        #expect(DSPABCompareTarget.dsp(linear.id).needsDualInterpolator)
        #expect(quantap_dspab_cost_resolve(Int32(quantapDSPABOutputDual)) == Int32(quantapDSPABCostSecondInterpolator))
    }

    @Test func secondInterpolatorLiveNeedsDualRunning() {
        for output in [
            Int32(quantapDSPABOutputLiveFIR),
            Int32(quantapDSPABOutputHold),
            Int32(quantapDSPABOutputDual),
        ] {
            for running in [false, true] {
                #expect(DSPABCompare.secondInterpolatorLive(output: output, running: running) == (output == Int32(quantapDSPABOutputDual) && running), "out=\(output) run=\(running)")
                #expect(DSPABCompare.keepDualPipeline(output: output) == (output == Int32(quantapDSPABOutputDual)), "keep \(output)")
            }
        }
        for kind in [
            Int32(quantapDSPABKindNone),
            Int32(quantapDSPABKindPEQOff),
            Int32(quantapDSPABKindPEQCurve),
            Int32(quantapDSPABKindDSP),
        ] {
            #expect(!(DSPABCompare.shouldKickSecondInterpolator(hasPipeline: false, kind: kind)), "\(kind)")
            #expect(DSPABCompare.shouldKickSecondInterpolator(hasPipeline: true, kind: kind) == (kind != Int32(quantapDSPABKindNone)), "\(kind)")
        }
    }

    @Test func slotCycleAndLiveNameReplacement() {
        #expect(DSPABSlot.allCases.count == 3)
        #expect(DSPABBank.allCases.count == 2)
        #expect([
            Int32(quantapDSPABOutputLiveFIR),
            Int32(quantapDSPABOutputHold),
            Int32(quantapDSPABOutputDual),
        ].count == 3)
        #expect(DSPABCycleAction.allCases.count == 2)
        #expect(DSPABSlot.cycle(from: .live, presetReady: true) == .preset)
        #expect(DSPABSlot.cycle(from: .live, presetReady: false) == .bypass)
        #expect(DSPABSlot.cycle(from: .preset, presetReady: true) == .bypass)
        #expect(DSPABSlot.cycle(from: .preset, presetReady: false) == .bypass)
        #expect(DSPABSlot.cycle(from: .bypass, presetReady: true) == .live)
        #expect(DSPABSlot.cycle(from: .bypass, presetReady: false) == .live)
        for from in DSPABSlot.allCases {
            for ready in [false, true] {
                let next = DSPABSlot.cycle(from: from, presetReady: ready)
                #expect(next != from, "\(from) ready=\(ready)")
                if from == .live {
                    #expect(next == (ready ? .preset : .bypass))
                }
            }
        }
        let liveNames: [String?] = [nil, "", "   ", "Linear-phase"]
        let presetNames: [String?] = [nil, "", "Preset 2", "Transient bandwidth"]
        for slot in DSPABSlot.allCases {
            for liveName in liveNames {
                for presetName in presetNames {
                    let got = DSPABSlot.radioLabel(slot: slot, liveName: liveName, presetName: presetName)
                    let want: String
                    switch slot {
                    case .live:
                        let trimmed = liveName?.trimmingCharacters(in: .whitespacesAndNewlines) ?? ""
                        want = trimmed.isEmpty ? DSPABCopy.liveLabel : trimmed
                    case .preset:
                        let trimmed = presetName?.trimmingCharacters(in: .whitespacesAndNewlines) ?? ""
                        want = trimmed.isEmpty ? DSPABCopy.presetLabel : trimmed
                    case .bypass:
                        want = DSPABCopy.bypassLabel
                    }
                    #expect(got == want, "slot=\(slot) live=\(String(describing: liveName)) preset=\(String(describing: presetName))")
                    #expect(!(got.isEmpty))
                    #expect(!(got.contains("A | B")), "radio \(slot.rawValue)")
                    #expect(!(got.contains(DSPABCopy.gateLabel)), "radio \(slot.rawValue)")
                }
            }
        }
        #expect(DSPABSlot.radioLabel(slot: .live, liveName: "Linear-phase", presetName: "Preset 2") == "Linear-phase")
        #expect(DSPABSlot.radioLabel(slot: .preset, liveName: "Linear-phase", presetName: "Preset 2") == "Preset 2")
        for dspOn in [false, true] {
            #expect(DSPABCycleAction.resolve(dspOn: dspOn) == (dspOn ? .cycle : .needsDSP))
            #expect(DSPABCompare.radiosEnabled(dspOn: dspOn) == dspOn)
            for ready in [false, true] {
                #expect(DSPABCompare.presetRadioEnabled(dspOn: dspOn, presetReady: ready) == (dspOn && ready), "dsp=\(dspOn) ready=\(ready)")
            }
        }
        for action in DSPABCycleAction.allCases {
            #expect(!(action.rawValue.isEmpty), "\(action)")
        }
        for bank in DSPABBank.allCases {
            #expect(!(bank.rawValue.isEmpty), "\(bank)")
        }
        #expect([quantapDSPABGateNeedsDSP, quantapDSPABGateAlreadyOn, quantapDSPABGateHold, quantapDSPABGateLive].count == 4)
    }

    @Test func gateOnEverySlotPair() {
        #expect(DSPABCopy.gateLabel == "A|B")
        #expect(DSPABCopy.outlineTitle == DSPABCopy.gateLabel)

        for interp in DSPABSlot.allCases {
            for peq in DSPABSlot.allCases {
                let on = DSPABCompare.gateOn(interp: interp, peq: peq)
                #expect(on == (interp != .live || peq != .live), "gateOn \(interp.rawValue) \(peq.rawValue)")
            }
        }
        #expect(!(DSPABCompare.gateOn(interp: .live, peq: .live)))
        #expect(DSPABCompare.gateOn(interp: .bypass, peq: .live))
        #expect(DSPABCompare.gateOn(interp: .live, peq: .preset))
    }

    @Test func gateActionEveryDSPWantAndSlot() {
        for interp in DSPABSlot.allCases {
            for peq in DSPABSlot.allCases {
                let gateOn = DSPABCompare.gateOn(interp: interp, peq: peq)
                for dspOn in [false, true] {
                    for wantOn in [false, true] {
                        let action = DSPABCompare.gateAction(dspOn: dspOn, wantOn: wantOn, interp: interp, peq: peq)
                        let want: Int32 = if !dspOn {
                            Int32(quantapDSPABGateNeedsDSP)
                        } else if wantOn {
                            gateOn ? Int32(quantapDSPABGateAlreadyOn) : Int32(quantapDSPABGateHold)
                        } else {
                            Int32(quantapDSPABGateLive)
                        }
                        #expect(action == want, "dsp=\(dspOn) want=\(wantOn) \(interp.rawValue) \(peq.rawValue)")
                    }
                }
            }
        }
        #expect(DSPABCompare.gateAction(dspOn: true, wantOn: true, interp: .live, peq: .live) == Int32(quantapDSPABGateHold))
        #expect(DSPABCompare.gateAction(dspOn: true, wantOn: true, interp: .bypass, peq: .live) == Int32(quantapDSPABGateAlreadyOn))
        #expect(DSPABCompare.gateAction(dspOn: true, wantOn: false, interp: .bypass, peq: .preset) == Int32(quantapDSPABGateLive))
        #expect(DSPABCompare.gateAction(dspOn: false, wantOn: true, interp: .live, peq: .live) == Int32(quantapDSPABGateNeedsDSP))
    }

    /// Parallel `xcodebuild` omits the #expect line. Keep messages ASCII-only
    /// (no `|`) and do not #expect-equal full A/B copy — expected-vs-actual
    /// would re-inject the pipe into the runner log.
    @Test func reminderTriangleEveryGateAndSecondLive() {
        for gateOn in [false, true] {
            for secondLive in [false, true] {
                let got = DSPABCompare.reminderTriangle(gateOn: gateOn, secondLive: secondLive)
                if gateOn, secondLive {
                    #expect(got, "triangle on gate=\(gateOn) second=\(secondLive)")
                } else {
                    #expect(!got, "triangle off gate=\(gateOn) second=\(secondLive)")
                }
            }
        }
        #expect(!(DSPABCompare.reminderTriangle(gateOn: false, secondLive: false)))
        #expect(!(DSPABCompare.reminderTriangle(gateOn: false, secondLive: true)))
        #expect(!(DSPABCompare.reminderTriangle(gateOn: true, secondLive: false)))
        #expect(DSPABCompare.reminderTriangle(gateOn: true, secondLive: true))
    }

    @Test func gateHelpEveryDSPGateAndSecondLive() {
        let warning = DSPABCopy.secondInterpolatorWarning
        let cost = "cost"
        let wantOn = DSPABCopy.gateLabel
            + " is on. Interpolator and PEQ radios pick the path. Orange triangle if a second interpolator is kicking. \(cost)."
        let wantOff = DSPABCopy.gateLabel
            + " on starts Hold. Preset and PEQ Bypass radios can turn on a second interpolator."
        for dspOn in [false, true] {
            for gateOn in [false, true] {
                for secondLive in [false, true] {
                    let got = DSPABCopy.gateHelp(dspOn: dspOn, gateOn: gateOn, secondLive: secondLive, costCaption: cost)
                    let tag = "dsp=\(dspOn) gate=\(gateOn) second=\(secondLive)"
                    let want: String = if !dspOn {
                        "Turn DSP on first."
                    } else if secondLive {
                        warning
                    } else if gateOn {
                        wantOn
                    } else {
                        wantOff
                    }
                    assertCopyBytes(got, want, tag)
                    #expect(!(got.contains("Simple")), "\(tag)")
                    #expect(!(got.contains("May smear")), "\(tag)")
                    #expect(!(got.contains("Time aligned")), "\(tag)")
                }
            }
        }
        #expect(warning.hasPrefix("Second interpolator"), "\(warning)")
        #expect(warning.contains("Hold does not use this path"), "\(warning)")
        #expect(!(warning.contains("Compare off")), "\(warning)")
        #expect(!(warning.contains("1 min")), "\(warning)")
    }

    @Test func pEQToggleHelpNamesOrangeTriangle() {
        let help = DSPABCopy.peqToggleHelp
        #expect(help.contains("Orange triangle while that filter is kicking."))
        #expect(help.contains("second interpolator"))
        #expect(!(help.contains("Simple")))
        #expect(!(help.contains("Time aligned")))
        #expect(!(help.contains("May smear")))
        #expect(!(help.contains("Compare")))
    }
}
