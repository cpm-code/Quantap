@testable import Quantap
import Testing

extension DSPABCompareTests {
    @Test func pEQPresetEligibility() throws {
        let flat = DSPToneUserConfig.factory[0]
        let phones = try #require(DSPToneUserConfig.factory.first { $0.curve.isShaping })
        #expect(!(flat.curve.isShaping))
        #expect(DSPABCompare.verdictShort(.peq(flat.id), shaping: true, peqPreset: flat) == .block(Int32(quantapDSPABBlockPEQNotShaping), liveL: 4, wantL: 4))
        #expect(DSPABCompare.verdictShort(.peq(phones.id), shaping: true, peqPreset: phones) == .allow)
    }

    @Test func sameAutoModeMatchesLiveL() {
        #expect(DSPABCompare.resolvedLMatches(
            liveMode: 0,
            liveL: 8,
            presetMode: 0,
            presetResolvedL: 1
        ))
        #expect(DSPABCompare.resolvedLMatches(
            liveMode: 4,
            liveL: 4,
            presetMode: 4,
            presetResolvedL: 4
        ))
        #expect(DSPABCompare.resolvedLMatches(
            liveMode: 0,
            liveL: 8,
            presetMode: 8,
            presetResolvedL: 8
        ))
        #expect(!(DSPABCompare.resolvedLMatches(
            liveMode: 0,
            liveL: 8,
            presetMode: 4,
            presetResolvedL: 4
        )))
    }

    @Test func tapPadAlignsShorterGroupDelay() {
        #expect(DSPABCompare.tapPadFrames(groupDelayA: 10, groupDelayB: 40).padA == 30)
        #expect(DSPABCompare.tapPadFrames(groupDelayA: 10, groupDelayB: 40).padB == 0)
        #expect(DSPABCompare.tapPadFrames(groupDelayA: 40, groupDelayB: 10).padA == 0)
        #expect(DSPABCompare.tapPadFrames(groupDelayA: 40, groupDelayB: 10).padB == 30)
        #expect(DSPABCompare.tapPadFrames(groupDelayA: 12, groupDelayB: 12).padA == 0)
        #expect(DSPABCompare.tapPadFrames(groupDelayA: 12, groupDelayB: 12).padB == 0)
        #expect(DSPABCompare.livePadB(groupDelayA: 10, groupDelayB: 40) == 0)
        #expect(DSPABCompare.livePadB(groupDelayA: 40, groupDelayB: 10) == 30)
        #expect(DSPABCompare.livePadB(groupDelayA: 12, groupDelayB: 12) == 0)
        #expect(DSPABCompare.groupDelayTapFrames(peakIndex: 400, multiplier: 4, limiterTapFrames: 3) == 103)
        #expect(!(DSPABCompare.fillReady(tapFrames: 50, needTapFrames: 103)))
        #expect(DSPABCompare.fillReady(tapFrames: 103, needTapFrames: 103))
        #expect(DSPABCompare.fillReady(tapFrames: 0, needTapFrames: 0))
        #expect(DSPABCompare.fillReady(tapFrames: -1, needTapFrames: -8))
        #expect(!(DSPABCompare.fillReady(tapFrames: -1, needTapFrames: 1)))
    }

    @Test func alignPlanDoesNotDelayLiveA() {
        let longerB = DSPABAlignPlan(groupDelayA: 10, groupDelayB: 40)
        #expect(longerB.padB == 0)
        #expect(longerB.needTapFrames == 40)

        let shorterB = DSPABAlignPlan(groupDelayA: 40, groupDelayB: 10)
        #expect(shorterB.padB == 30)
        #expect(shorterB.needTapFrames == 40)
    }

    @Test func minPhaseVsLinearArmDoesNotPadA() {
        let n = DSPSincKernel.TapLength.default
        let minp = DSPSincKernel.delayVisual(length: n, multiplier: 4, phase: .minimum)
        let lin = DSPSincKernel.delayVisual(length: n, multiplier: 4, phase: .linear)
        let gdA = DSPABCompare.groupDelayTapFrames(peakIndex: minp.peakIndex, multiplier: 4, limiterTapFrames: 3)
        let gdB = DSPABCompare.groupDelayTapFrames(peakIndex: lin.peakIndex, multiplier: 4, limiterTapFrames: 3)
        #expect(DSPABCompare.tapPadFrames(groupDelayA: gdA, groupDelayB: gdB).padA > 1_000)
        let plan = DSPABAlignPlan(groupDelayA: gdA, groupDelayB: gdB)
        #expect(plan.padB == 0)
        #expect(plan.needTapFrames == gdB)
    }

    @Test func modeCopyNamesHearingAndTarget() {
        #expect(DSPABCopy.modeRow(
            interpLabel: "Live",
            peqLabel: "Live",
            output: Int32(quantapDSPABOutputLiveFIR),
            designing: false,
            filling: false
        ) == "Live · Live")
        #expect(DSPABCopy.modeRow(
            interpLabel: "Bypass",
            peqLabel: "Live",
            output: Int32(quantapDSPABOutputHold),
            designing: false,
            filling: false
        ) == "Hearing Hold")
        #expect(DSPABCopy.modeRow(
            interpLabel: "Linear-phase",
            peqLabel: "Live",
            output: Int32(quantapDSPABOutputLiveFIR),
            designing: false,
            filling: false
        ) == "Linear-phase · Live")
        #expect(DSPABCopy.modeRow(
            interpLabel: "Linear-phase",
            peqLabel: "Harman",
            output: Int32(quantapDSPABOutputDual),
            designing: false,
            filling: false
        ) == "Hearing Linear-phase · Harman")
        #expect(DSPABCopy.modeRow(
            interpLabel: "Live",
            peqLabel: "Bypass",
            output: Int32(quantapDSPABOutputDual),
            designing: false,
            filling: true
        ) == "Live · Bypass · filling")
        #expect(DSPABCopy.modeRow(
            interpLabel: "Live",
            peqLabel: "Transient bandwidth",
            output: Int32(quantapDSPABOutputDual),
            designing: true,
            filling: false
        ) == "Live · Transient bandwidth · designing")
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
                    #expect(!(row.isEmpty), "\(output) d=\(designing) f=\(filling)")
                    if designing {
                        #expect(row.contains("designing"), "\(row)")
                    } else if filling {
                        #expect(row.contains("filling"), "\(row)")
                    }
                }
            }
        }
        #expect(DSPABCopy.cardStatus(
            dspOn: false,
            output: Int32(quantapDSPABOutputDual),
            interpLabel: "Linear-phase",
            peqLabel: "Live"
        ) == "Idle")
        #expect(DSPABCopy.cardStatus(
            dspOn: true,
            output: Int32(quantapDSPABOutputLiveFIR),
            interpLabel: "Linear-phase",
            peqLabel: "Live"
        ) == "On")
        #expect(DSPABCopy.cardStatus(
            dspOn: true,
            output: Int32(quantapDSPABOutputHold),
            interpLabel: "Bypass",
            peqLabel: "Live"
        ) == "Hold")
        #expect(DSPABCopy.cardStatus(
            dspOn: true,
            output: Int32(quantapDSPABOutputDual),
            interpLabel: "Live",
            peqLabel: "Bypass"
        ) == DSPABCopy.outlineTitle + " Live · Bypass")
        for output in [
            Int32(quantapDSPABOutputLiveFIR),
            Int32(quantapDSPABOutputHold),
            Int32(quantapDSPABOutputDual),
        ] {
            for dspOn in [false, true] {
                let status = DSPABCopy.cardStatus(dspOn: dspOn, output: output, interpLabel: "I", peqLabel: "P")
                #expect(!(status.isEmpty), "\(output) on=\(dspOn)")
                if !dspOn { #expect(status == "Idle") }
            }
        }
        #expect(DSPABCopy.cardBadge(
            output: Int32(quantapDSPABOutputDual),
            interpLabel: "Linear-phase",
            peqLabel: "Live",
            cheapCurveOff: false,
            peqOn: true
        ) == "Hearing Linear-phase · Live")
        #expect(DSPABCopy.cardBadge(
            output: Int32(quantapDSPABOutputHold),
            interpLabel: "Bypass",
            peqLabel: "Live",
            cheapCurveOff: false,
            peqOn: true
        ) == "Hearing Hold")
        #expect(DSPABCopy.cardBadge(
            output: Int32(quantapDSPABOutputLiveFIR),
            interpLabel: "Live",
            peqLabel: "Live",
            cheapCurveOff: true,
            peqOn: true
        ) == "PEQ Bypass")
        #expect(DSPABCopy.cardBadge(
            output: Int32(quantapDSPABOutputLiveFIR),
            interpLabel: "Live",
            peqLabel: "Live",
            cheapCurveOff: false,
            peqOn: true
        ) == "PEQ")
        #expect(DSPABCopy.cardBadge(
            output: Int32(quantapDSPABOutputLiveFIR),
            interpLabel: "Live",
            peqLabel: "Live",
            cheapCurveOff: false,
            peqOn: false
        ) == nil)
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
                        #expect(badge != nil, "\(output)")
                    case Int32(quantapDSPABOutputLiveFIR):
                        if cheap || peqOn {
                            #expect(badge != nil, "live cheap=\(cheap) peq=\(peqOn)")
                        } else {
                            #expect(badge == nil)
                        }
                    default:
                        break
                    }
                }
            }
        }
    }
}
