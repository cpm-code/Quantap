@testable import Quantap
import XCTest

final class DSPABCompareTests: XCTestCase {
    func testHoldAllowedWhenDSPOn() {
        let v = DSPABCompare.verdictShort(.hold)
        XCTAssertEqual(v, .allow)
        XCTAssertFalse(DSPABCompareTarget.hold.needsDualInterpolator)
    }

    func testHoldBlockedWhenDSPOff() {
        let v = DSPABCompare.verdictShort(.hold, dsp: false, shaping: true)
        XCTAssertEqual(v, .block(Int32(quantapDSPABBlockDSPOff), liveL: 4, wantL: 4))
    }

    func testPEQOffNeedsShaping() {
        XCTAssertEqual(DSPABCompare.verdictShort(.peqOff), .block(Int32(quantapDSPABBlockPEQNeedsShaping), liveL: 4, wantL: 4))
        XCTAssertEqual(DSPABCompare.verdictShort(.peqOff, shaping: true), .allow)
        XCTAssertTrue(DSPABCompareTarget.peqOff.needsDualInterpolator)
        XCTAssertTrue(DSPABCompareTarget.peqOff.isPEQCompare)
        XCTAssertEqual(quantap_dspab_cost_resolve(Int32(quantapDSPABOutputDual)), Int32(quantapDSPABCostSecondInterpolator))
        XCTAssertEqual(quantap_dspab_cost_resolve(Int32(quantapDSPABOutputHold)), Int32(quantapDSPABCostHoldPack))
        XCTAssertEqual(quantap_dspab_cost_resolve(Int32(quantapDSPABOutputLiveFIR)), Int32(quantapDSPABCostLiveOnly))
    }

    func testDSPPresetDoesNotNeedASimpleAlignMode() throws {
        let linear = try XCTUnwrap(DSPUserConfig.factory.first { $0.phase == .linear })
        XCTAssertEqual(DSPABCompare.verdictShort(.dsp(linear.id), shaping: true, dspPreset: linear, presetL: 4), .allow)
        XCTAssertTrue(DSPABCompareTarget.dsp(linear.id).needsDualInterpolator)
        XCTAssertEqual(quantap_dspab_cost_resolve(Int32(quantapDSPABOutputDual)), Int32(quantapDSPABCostSecondInterpolator))
    }

    func testSecondInterpolatorLiveNeedsDualRunning() {
        for output in [
            Int32(quantapDSPABOutputLiveFIR),
            Int32(quantapDSPABOutputHold),
            Int32(quantapDSPABOutputDual),
        ] {
            for running in [false, true] {
                XCTAssertEqual(
                    DSPABCompare.secondInterpolatorLive(output: output, running: running),
                    output == Int32(quantapDSPABOutputDual) && running,
                    "out=\(output) run=\(running)"
                )
                XCTAssertEqual(
                    DSPABCompare.keepDualPipeline(output: output),
                    output == Int32(quantapDSPABOutputDual),
                    "keep \(output)"
                )
            }
        }
        for kind in [
            Int32(quantapDSPABKindNone),
            Int32(quantapDSPABKindPEQOff),
            Int32(quantapDSPABKindPEQCurve),
            Int32(quantapDSPABKindDSP),
        ] {
            XCTAssertFalse(DSPABCompare.shouldKickSecondInterpolator(hasPipeline: false, kind: kind), "\(kind)")
            XCTAssertEqual(
                DSPABCompare.shouldKickSecondInterpolator(hasPipeline: true, kind: kind),
                kind != Int32(quantapDSPABKindNone),
                "\(kind)"
            )
        }
    }

    func testSlotCycleAndLiveNameReplacement() {
        XCTAssertEqual(DSPABSlot.allCases.count, 3)
        XCTAssertEqual(DSPABBank.allCases.count, 2)
        XCTAssertEqual([
            Int32(quantapDSPABOutputLiveFIR),
            Int32(quantapDSPABOutputHold),
            Int32(quantapDSPABOutputDual),
        ].count, 3)
        XCTAssertEqual(DSPABCycleAction.allCases.count, 2)
        XCTAssertEqual(DSPABSlot.cycle(from: .live, presetReady: true), .preset)
        XCTAssertEqual(DSPABSlot.cycle(from: .live, presetReady: false), .bypass)
        XCTAssertEqual(DSPABSlot.cycle(from: .preset, presetReady: true), .bypass)
        XCTAssertEqual(DSPABSlot.cycle(from: .preset, presetReady: false), .bypass)
        XCTAssertEqual(DSPABSlot.cycle(from: .bypass, presetReady: true), .live)
        XCTAssertEqual(DSPABSlot.cycle(from: .bypass, presetReady: false), .live)
        for from in DSPABSlot.allCases {
            for ready in [false, true] {
                let next = DSPABSlot.cycle(from: from, presetReady: ready)
                XCTAssertNotEqual(next, from, "\(from) ready=\(ready)")
                if from == .live {
                    XCTAssertEqual(next, ready ? .preset : .bypass)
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
                    XCTAssertEqual(got, want, "slot=\(slot) live=\(String(describing: liveName)) preset=\(String(describing: presetName))")
                    XCTAssertFalse(got.isEmpty)
                    XCTAssertFalse(got.contains("A | B"), "radio \(slot.rawValue)")
                    XCTAssertFalse(got.contains(DSPABCopy.gateLabel), "radio \(slot.rawValue)")
                }
            }
        }
        XCTAssertEqual(DSPABSlot.radioLabel(slot: .live, liveName: "Linear-phase", presetName: "Preset 2"), "Linear-phase")
        XCTAssertEqual(DSPABSlot.radioLabel(slot: .preset, liveName: "Linear-phase", presetName: "Preset 2"), "Preset 2")
        for dspOn in [false, true] {
            XCTAssertEqual(DSPABCycleAction.resolve(dspOn: dspOn), dspOn ? .cycle : .needsDSP)
            XCTAssertEqual(DSPABCompare.radiosEnabled(dspOn: dspOn), dspOn)
            for ready in [false, true] {
                XCTAssertEqual(
                    DSPABCompare.presetRadioEnabled(dspOn: dspOn, presetReady: ready),
                    dspOn && ready,
                    "dsp=\(dspOn) ready=\(ready)"
                )
            }
        }
        for action in DSPABCycleAction.allCases {
            XCTAssertFalse(action.rawValue.isEmpty, "\(action)")
        }
        for bank in DSPABBank.allCases {
            XCTAssertFalse(bank.rawValue.isEmpty, "\(bank)")
        }
        XCTAssertEqual([quantapDSPABGateNeedsDSP, quantapDSPABGateAlreadyOn, quantapDSPABGateHold, quantapDSPABGateLive].count, 4)
    }

    func testGateOnEverySlotPair() {
        XCTAssertEqual(DSPABCopy.gateLabel, "A|B")
        XCTAssertEqual(DSPABCopy.outlineTitle, DSPABCopy.gateLabel)

        for interp in DSPABSlot.allCases {
            for peq in DSPABSlot.allCases {
                let on = DSPABCompare.gateOn(interp: interp, peq: peq)
                XCTAssertEqual(on, interp != .live || peq != .live, "gateOn \(interp.rawValue) \(peq.rawValue)")
            }
        }
        XCTAssertFalse(DSPABCompare.gateOn(interp: .live, peq: .live))
        XCTAssertTrue(DSPABCompare.gateOn(interp: .bypass, peq: .live))
        XCTAssertTrue(DSPABCompare.gateOn(interp: .live, peq: .preset))
    }

    func testGateActionEveryDSPWantAndSlot() {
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
                        XCTAssertEqual(action, want, "dsp=\(dspOn) want=\(wantOn) \(interp.rawValue) \(peq.rawValue)")
                    }
                }
            }
        }
        XCTAssertEqual(DSPABCompare.gateAction(dspOn: true, wantOn: true, interp: .live, peq: .live), Int32(quantapDSPABGateHold))
        XCTAssertEqual(
            DSPABCompare.gateAction(dspOn: true, wantOn: true, interp: .bypass, peq: .live),
            Int32(quantapDSPABGateAlreadyOn)
        )
        XCTAssertEqual(DSPABCompare.gateAction(dspOn: true, wantOn: false, interp: .bypass, peq: .preset), Int32(quantapDSPABGateLive))
        XCTAssertEqual(DSPABCompare.gateAction(dspOn: false, wantOn: true, interp: .live, peq: .live), Int32(quantapDSPABGateNeedsDSP))
    }

    /// Parallel `xcodebuild` omits the XCTAssert line. Keep messages ASCII-only
    /// (no `|`) and do not XCTAssertEqual full A/B copy — expected-vs-actual
    /// would re-inject the pipe into the runner log.
    func testReminderTriangleEveryGateAndSecondLive() {
        for gateOn in [false, true] {
            for secondLive in [false, true] {
                let got = DSPABCompare.reminderTriangle(gateOn: gateOn, secondLive: secondLive)
                if gateOn, secondLive {
                    XCTAssertTrue(got, "triangle on gate=\(gateOn) second=\(secondLive)")
                } else {
                    XCTAssertFalse(got, "triangle off gate=\(gateOn) second=\(secondLive)")
                }
            }
        }
        XCTAssertFalse(DSPABCompare.reminderTriangle(gateOn: false, secondLive: false))
        XCTAssertFalse(DSPABCompare.reminderTriangle(gateOn: false, secondLive: true))
        XCTAssertFalse(DSPABCompare.reminderTriangle(gateOn: true, secondLive: false))
        XCTAssertTrue(DSPABCompare.reminderTriangle(gateOn: true, secondLive: true))
    }

    func testGateHelpEveryDSPGateAndSecondLive() {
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
                    XCTAssertFalse(got.contains("Simple"), tag)
                    XCTAssertFalse(got.contains("May smear"), tag)
                    XCTAssertFalse(got.contains("Time aligned"), tag)
                }
            }
        }
        XCTAssertTrue(warning.hasPrefix("Second interpolator"), warning)
        XCTAssertTrue(warning.contains("Hold does not use this path"), warning)
        XCTAssertFalse(warning.contains("Compare off"), warning)
        XCTAssertFalse(warning.contains("1 min"), warning)
    }

    func testPEQToggleHelpNamesOrangeTriangle() {
        let help = DSPABCopy.peqToggleHelp
        XCTAssertTrue(help.contains("Orange triangle while that filter is kicking."))
        XCTAssertTrue(help.contains("second interpolator"))
        XCTAssertFalse(help.contains("Simple"))
        XCTAssertFalse(help.contains("Time aligned"))
        XCTAssertFalse(help.contains("May smear"))
        XCTAssertFalse(help.contains("Compare"))
    }
}
