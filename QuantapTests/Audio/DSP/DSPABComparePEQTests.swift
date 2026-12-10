@testable import Quantap
import XCTest

extension DSPABCompareTests {
    func testPEQPresetEligibility() throws {
        let flat = DSPToneUserConfig.factory[0]
        let phones = try XCTUnwrap(DSPToneUserConfig.factory.first { $0.curve.isShaping })
        XCTAssertFalse(flat.curve.isShaping)
        XCTAssertEqual(
            DSPABCompare.verdictShort(.peq(flat.id), shaping: true, peqPreset: flat),
            .block(Int32(quantapDSPABBlockPEQNotShaping), liveL: 4, wantL: 4)
        )
        XCTAssertEqual(DSPABCompare.verdictShort(.peq(phones.id), shaping: true, peqPreset: phones), .allow)
    }

    func testSameAutoModeMatchesLiveL() {
        XCTAssertTrue(DSPABCompare.resolvedLMatches(
            liveMode: 0,
            liveL: 8,
            presetMode: 0,
            presetResolvedL: 1
        ))
        XCTAssertTrue(DSPABCompare.resolvedLMatches(
            liveMode: 4,
            liveL: 4,
            presetMode: 4,
            presetResolvedL: 4
        ))
        XCTAssertTrue(DSPABCompare.resolvedLMatches(
            liveMode: 0,
            liveL: 8,
            presetMode: 8,
            presetResolvedL: 8
        ))
        XCTAssertFalse(DSPABCompare.resolvedLMatches(
            liveMode: 0,
            liveL: 8,
            presetMode: 4,
            presetResolvedL: 4
        ))
    }

    func testTapPadAlignsShorterGroupDelay() {
        XCTAssertEqual(DSPABCompare.tapPadFrames(groupDelayA: 10, groupDelayB: 40).padA, 30)
        XCTAssertEqual(DSPABCompare.tapPadFrames(groupDelayA: 10, groupDelayB: 40).padB, 0)
        XCTAssertEqual(DSPABCompare.tapPadFrames(groupDelayA: 40, groupDelayB: 10).padA, 0)
        XCTAssertEqual(DSPABCompare.tapPadFrames(groupDelayA: 40, groupDelayB: 10).padB, 30)
        XCTAssertEqual(DSPABCompare.tapPadFrames(groupDelayA: 12, groupDelayB: 12).padA, 0)
        XCTAssertEqual(DSPABCompare.tapPadFrames(groupDelayA: 12, groupDelayB: 12).padB, 0)
        XCTAssertEqual(DSPABCompare.livePadB(groupDelayA: 10, groupDelayB: 40), 0)
        XCTAssertEqual(DSPABCompare.livePadB(groupDelayA: 40, groupDelayB: 10), 30)
        XCTAssertEqual(DSPABCompare.livePadB(groupDelayA: 12, groupDelayB: 12), 0)
        XCTAssertEqual(DSPABCompare.groupDelayTapFrames(peakIndex: 400, multiplier: 4, limiterTapFrames: 3), 103)
        XCTAssertFalse(DSPABCompare.fillReady(tapFrames: 50, needTapFrames: 103))
        XCTAssertTrue(DSPABCompare.fillReady(tapFrames: 103, needTapFrames: 103))
        XCTAssertTrue(DSPABCompare.fillReady(tapFrames: 0, needTapFrames: 0))
        XCTAssertTrue(DSPABCompare.fillReady(tapFrames: -1, needTapFrames: -8))
        XCTAssertFalse(DSPABCompare.fillReady(tapFrames: -1, needTapFrames: 1))
    }

    func testAlignPlanDoesNotDelayLiveA() {
        let longerB = DSPABAlignPlan(groupDelayA: 10, groupDelayB: 40)
        XCTAssertEqual(longerB.padB, 0)
        XCTAssertEqual(longerB.needTapFrames, 40)

        let shorterB = DSPABAlignPlan(groupDelayA: 40, groupDelayB: 10)
        XCTAssertEqual(shorterB.padB, 30)
        XCTAssertEqual(shorterB.needTapFrames, 40)
    }

    func testMinPhaseVsLinearArmDoesNotPadA() {
        let n = DSPSincKernel.TapLength.default
        let minp = DSPSincKernel.delayVisual(length: n, multiplier: 4, phase: .minimum)
        let lin = DSPSincKernel.delayVisual(length: n, multiplier: 4, phase: .linear)
        let gdA = DSPABCompare.groupDelayTapFrames(peakIndex: minp.peakIndex, multiplier: 4, limiterTapFrames: 3)
        let gdB = DSPABCompare.groupDelayTapFrames(peakIndex: lin.peakIndex, multiplier: 4, limiterTapFrames: 3)
        XCTAssertGreaterThan(DSPABCompare.tapPadFrames(groupDelayA: gdA, groupDelayB: gdB).padA, 1_000)
        let plan = DSPABAlignPlan(groupDelayA: gdA, groupDelayB: gdB)
        XCTAssertEqual(plan.padB, 0)
        XCTAssertEqual(plan.needTapFrames, gdB)
    }

    func testModeCopyNamesHearingAndTarget() {
        XCTAssertEqual(
            DSPABCopy.modeRow(
                interpLabel: "Live",
                peqLabel: "Live",
                output: Int32(quantapDSPABOutputLiveFIR),
                designing: false,
                filling: false
            ),
            "Live · Live"
        )
        XCTAssertEqual(
            DSPABCopy.modeRow(
                interpLabel: "Bypass",
                peqLabel: "Live",
                output: Int32(quantapDSPABOutputHold),
                designing: false,
                filling: false
            ),
            "Hearing Hold"
        )
        XCTAssertEqual(
            DSPABCopy.modeRow(
                interpLabel: "Linear-phase",
                peqLabel: "Live",
                output: Int32(quantapDSPABOutputLiveFIR),
                designing: false,
                filling: false
            ),
            "Linear-phase · Live"
        )
        XCTAssertEqual(
            DSPABCopy.modeRow(
                interpLabel: "Linear-phase",
                peqLabel: "Harman",
                output: Int32(quantapDSPABOutputDual),
                designing: false,
                filling: false
            ),
            "Hearing Linear-phase · Harman"
        )
        XCTAssertEqual(
            DSPABCopy.modeRow(
                interpLabel: "Live",
                peqLabel: "Bypass",
                output: Int32(quantapDSPABOutputDual),
                designing: false,
                filling: true
            ),
            "Live · Bypass · filling"
        )
        XCTAssertEqual(
            DSPABCopy.modeRow(
                interpLabel: "Live",
                peqLabel: "Transient bandwidth",
                output: Int32(quantapDSPABOutputDual),
                designing: true,
                filling: false
            ),
            "Live · Transient bandwidth · designing"
        )
        for output in [
            Int32(quantapDSPABOutputLiveFIR),
            Int32(quantapDSPABOutputHold),
            Int32(quantapDSPABOutputDual),
        ] {
            for designing in [false, true] {
                for filling in [false, true] {
                    let row = DSPABCopy.modeRow(
                        interpLabel: "A",
                        peqLabel: "B",
                        output: output,
                        designing: designing,
                        filling: filling
                    )
                    XCTAssertFalse(row.isEmpty, "\(output) d=\(designing) f=\(filling)")
                    if designing {
                        XCTAssertTrue(row.contains("designing"), row)
                    } else if filling {
                        XCTAssertTrue(row.contains("filling"), row)
                    }
                }
            }
        }
        XCTAssertEqual(
            DSPABCopy.cardStatus(
                dspOn: false,
                output: Int32(quantapDSPABOutputDual),
                interpLabel: "Linear-phase",
                peqLabel: "Live"
            ),
            "Idle"
        )
        XCTAssertEqual(
            DSPABCopy.cardStatus(
                dspOn: true,
                output: Int32(quantapDSPABOutputLiveFIR),
                interpLabel: "Linear-phase",
                peqLabel: "Live"
            ),
            "On"
        )
        XCTAssertEqual(
            DSPABCopy.cardStatus(
                dspOn: true,
                output: Int32(quantapDSPABOutputHold),
                interpLabel: "Bypass",
                peqLabel: "Live"
            ),
            "Hold"
        )
        XCTAssertEqual(
            DSPABCopy.cardStatus(
                dspOn: true,
                output: Int32(quantapDSPABOutputDual),
                interpLabel: "Live",
                peqLabel: "Bypass"
            ),
            DSPABCopy.outlineTitle + " Live · Bypass"
        )
        for output in [
            Int32(quantapDSPABOutputLiveFIR),
            Int32(quantapDSPABOutputHold),
            Int32(quantapDSPABOutputDual),
        ] {
            for dspOn in [false, true] {
                let status = DSPABCopy.cardStatus(dspOn: dspOn, output: output, interpLabel: "I", peqLabel: "P")
                XCTAssertFalse(status.isEmpty, "\(output) on=\(dspOn)")
                if !dspOn { XCTAssertEqual(status, "Idle") }
            }
        }
        XCTAssertEqual(
            DSPABCopy.cardBadge(
                output: Int32(quantapDSPABOutputDual),
                interpLabel: "Linear-phase",
                peqLabel: "Live",
                cheapCurveOff: false,
                peqOn: true
            ),
            "Hearing Linear-phase · Live"
        )
        XCTAssertEqual(
            DSPABCopy.cardBadge(
                output: Int32(quantapDSPABOutputHold),
                interpLabel: "Bypass",
                peqLabel: "Live",
                cheapCurveOff: false,
                peqOn: true
            ),
            "Hearing Hold"
        )
        XCTAssertEqual(
            DSPABCopy.cardBadge(
                output: Int32(quantapDSPABOutputLiveFIR),
                interpLabel: "Live",
                peqLabel: "Live",
                cheapCurveOff: true,
                peqOn: true
            ),
            "PEQ Bypass"
        )
        XCTAssertEqual(
            DSPABCopy.cardBadge(
                output: Int32(quantapDSPABOutputLiveFIR),
                interpLabel: "Live",
                peqLabel: "Live",
                cheapCurveOff: false,
                peqOn: true
            ),
            "PEQ"
        )
        XCTAssertNil(
            DSPABCopy.cardBadge(
                output: Int32(quantapDSPABOutputLiveFIR),
                interpLabel: "Live",
                peqLabel: "Live",
                cheapCurveOff: false,
                peqOn: false
            )
        )
        for output in [
            Int32(quantapDSPABOutputLiveFIR),
            Int32(quantapDSPABOutputHold),
            Int32(quantapDSPABOutputDual),
        ] {
            for cheap in [false, true] {
                for peqOn in [false, true] {
                    let badge = DSPABCopy.cardBadge(
                        output: output,
                        interpLabel: "I",
                        peqLabel: "P",
                        cheapCurveOff: cheap,
                        peqOn: peqOn
                    )
                    switch output {
                    case Int32(quantapDSPABOutputHold), Int32(quantapDSPABOutputDual):
                        XCTAssertNotNil(badge, "\(output)")
                    case Int32(quantapDSPABOutputLiveFIR):
                        if cheap || peqOn {
                            XCTAssertNotNil(badge, "live cheap=\(cheap) peq=\(peqOn)")
                        } else {
                            XCTAssertNil(badge)
                        }
                    default:
                        break
                    }
                }
            }
        }
    }
}
