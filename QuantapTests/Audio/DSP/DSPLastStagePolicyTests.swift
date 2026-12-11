@testable import Quantap
import Testing

/// Exhaustive DSP last-stage / enable / load-never-reduces-quality. Live interpolator
/// goldens stay in `DSPQuantizerGoldenTests` / `DSPLiveGoldenTests`.
struct DSPLastStagePolicyTests {
    @Test func dSPEnableBlockIsFirstMatchAndEveryCaseReachable() {
        #expect(DSPEnableBlock.allCases.count == 1)
        #expect(DSPEnableGate.minLiveMultiplier == 2)

        var seen: Set<DSPEnableBlock> = []
        for pointless in [false, true] {
            let block = DSPEnableGate.block(pointless: pointless)
            let may = DSPEnableGate.mayEnable(pointless: pointless)
            let reason = DSPEnableGate.disabledReason(pointless: pointless)
            if pointless {
                #expect(block == .pointless)
                #expect(!may)
                #expect(reason == DSPEnableGate.reason(.pointless))
                seen.insert(.pointless)
            } else {
                #expect(block == nil)
                #expect(may)
                #expect(reason == "")
            }
        }
        #expect(seen == Set(DSPEnableBlock.allCases))
        #expect(DSPEnableGate.reason(.pointless) == "Needs 24-bit at the source rate.")
        #expect(DSPEnableGate.oneXBanner() == "1× — the DAC can't take Source×2, so the upsampler is bypassed. PEQ, crossfeed and the limiter still run.")
        for block in DSPEnableBlock.allCases {
            #expect(!(DSPEnableGate.reason(block).isEmpty), "\(block)")
        }
        #expect(DSPEnableGate.oneXBanner().contains("upsampler is bypassed"))
    }

    @Test func dSPEnableGateDoesNotTreatUnknownCapsAsPointlessByItself() {
        #expect(DSPEnableGate.mayEnable(pointless: false))
        #expect(DSPEnableGate.block(pointless: false) == nil, "resolved 1× is a live DSP path")
        #expect(DSPEnableGate.block(pointless: false, capsUnresolved: true) == nil, "unknown caps must not clamp DSP off before the DAC grid exists")
        #expect(DSPEnableGate.block(pointless: true) == .pointless, "16-bit / 48 kHz-only wins even if someone stored L=16")
    }

    @Test func dSPEnableBlockUnknownPositiveCodeStaysBlocked() {
        let missing: DSPEnableBlock? = policyFromCode(-1)
        #expect(missing == nil)
        let pointless: DSPEnableBlock? = policyFromCode(0)
        #expect(pointless == .pointless)
        let oneX: DSPEnableBlock? = policyFromCode(1)
        #expect(oneX == nil, "1× is no longer an enable-block code")
        #expect(policyFromCode(Int32(DSPEnableBlock.allCases.count), unknown: DSPEnableBlock.pointless) == .pointless)
        #expect(policyFromCode(Int32.max, unknown: DSPEnableBlock.pointless) == .pointless)
        #expect(policyFromCode(Int32.min, unknown: DSPEnableBlock.pointless) == .pointless)
    }

    @Test func idleArmClaimDACWritesClockAfterStopKeepingHog() {
        // Post-Stop hog: claimDAC must Set (not defer). shouldClaim coverage
        // lives in NativeTests MixPlaybackDoorDevicePickPolicyTests.
        #expect(DACAUHALPolicy.claimDACWritesClock(hasUnit: true, isLive: false), "idle arm after stopIOKeepingHog must write — live defer was the follow-then-revert")
        #expect(!(DACAUHALPolicy.claimDACWritesClock(hasUnit: true, isLive: true)), "live+held still defers to play adopt")
        #expect(!(DACAUHALPolicy.claimDACWritesClock(
            hasUnit: true, isLive: false, playWillFollow: true
        )), "pre-play hog must not USB-restamp — playAndWait owns the single Set")
        #expect(!(DACAUHALPolicy.claimDACWritesClock(
            hasUnit: false, isLive: false, playWillFollow: true
        )), "pre-play hog without unit still defers clock to playAndWait")
        #expect(DACAUHALPolicy.claimDACWritesClock(
            hasUnit: true, isLive: false, playWillFollow: false
        ), "idle arm without play still writes (#41)")
        #expect(DACAUHALPolicy.claimDACWritesClock(
            hasUnit: true, isLive: false, parkedSilentKeepAUHAL: true
        ), "park-silent keep-AUHAL idle-writes like stopIOKeepingHog (#41)")
    }

    /// Exclusive reclaim / cold claim: same dual as Ready USB / prepareLocalDACSink (holdsPipeReadyUSB).
    /// may-write-clock coverage lives in NativeTests MixPlaybackDoorDevicePickPolicyTests.
    @Test func holdsPipeReadyUSBStreamingAndMonitoringDual() {
        // Streaming: idle Start-before-park + hunt/held hold.
        for hold in [GridSessionPhase.idle, .hunting, .held] {
            #expect(GridSession.holdsPipeReadyUSB(phase: hold, streaming: true), "\(hold) streaming reclaim held")
        }
        #expect(!(GridSession.holdsPipeReadyUSB(phase: .idle, streaming: false)), "monitoring idle reclaim may Set")
        for hold in [GridSessionPhase.hunting, .held] {
            #expect(GridSession.holdsPipeReadyUSB(phase: hold, streaming: false), "\(hold) monitoring reclaim held")
        }
        for open in [GridSessionPhase.playing, .handingOff] {
            #expect(!(GridSession.holdsPipeReadyUSB(phase: open, streaming: true)), "\(open) may program")
        }
    }

    @Test func dSPLastStageDitherByLNeverUsesGoldenOnlyModes() {
        #expect(DSPLastStage.noiseShapeAtMultiplier == 4)
        let live: Set<DSPDither> = [.hpTPDF, .hpTPDFShaped]
        let multipliers: [Int] = [
            Int.min, -16, -1, 0, 1, 2, 3, 4, 5, 7, 8, 16, 32, 64, Int.max,
        ]
        var seen: Set<DSPDither> = []
        for L in multipliers {
            let mode = DSPLastStage.dither(multiplier: L)
            #expect(live.contains(mode), "L=\(L) \(mode)")
            #expect(mode != .tpdf, "L=\(L)")
            #expect(mode != .rpdf, "L=\(L)")
            #expect(mode != .truncate, "L=\(L)")
            if L >= 4 {
                #expect(mode == .hpTPDFShaped, "NS at L=\(L)")
            } else {
                #expect(mode == .hpTPDF, "no NS at L=\(L)")
            }
            #expect(DSPLastStage.chromeLabel(multiplier: L) == mode.shortLabel)
            #expect(DSPLastStage.cardRow(multiplier: L) == mode.shortLabel)
            seen.insert(mode)
        }
        #expect(seen == live)
        #expect(DSPLastStage.dither(multiplier: 2).shortLabel == "HP-TPDF")
        #expect(DSPLastStage.dither(multiplier: 4).shortLabel == "HP-TPDF+NS")
        #expect(DSPLastStage.dither(multiplier: 8).shortLabel == "HP-TPDF+NS")
        #expect(DSPLastStage.dither(multiplier: 16).shortLabel == "HP-TPDF+NS")
    }

    @Test func dSPLastStagePathSentenceSplitsNSAtFourX() {
        let ns = DSPLastStage.pathSentence(multiplier: 4, bits: 24, ceiling: "−0.1 dBFS")
        #expect(ns.contains("noise shaping"), "\(ns)")
        #expect(ns.contains("24-bit"), "\(ns)")
        #expect(ns.contains("−0.1 dBFS"), "\(ns)")
        #expect(!(ns.contains("too low")), "\(ns)")

        for L in [2, 3] {
            let tpdf = DSPLastStage.pathSentence(multiplier: L, bits: 32, ceiling: "−0.3 dBFS")
            #expect(tpdf.contains("no noise shaping"), "L=\(L) \(tpdf)")
            #expect(tpdf.contains("2× Nyquist"), "L=\(L) \(tpdf)")
            #expect(tpdf.contains("32-bit"), "L=\(L) \(tpdf)")
            #expect(!(tpdf.contains("plus 1st-order")), "L=\(L) \(tpdf)")
        }
        for L in [4, 8, 16] {
            let shaped = DSPLastStage.pathSentence(multiplier: L, bits: 24, ceiling: "−0.05 dBFS")
            #expect(shaped.contains("plus 1st-order noise shaping"), "L=\(L)")
        }
        let below = DSPLastStage.pathSentence(multiplier: 1, bits: 24, ceiling: "−0.1 dBFS")
        #expect(below.contains("no noise shaping"), "\(below)")
        #expect(DSPLastStage.dither(multiplier: 1) == .hpTPDF, "1× is not live; still not NS if a pack bug hits")
    }

    @Test func dSPLoadDitherFollowsLastStageAndDefaultFIRStaysOneMillion() {
        let usages: [Double] = [
            .nan, .infinity, -.infinity, -1, 0, 0.5, 0.999, 1.0, 1.000_000_1, 1.5, 16,
        ]
        for usage in usages {
            for L in DSPLive.allowedMultipliers + [1, 3, 32] {
                let mode = quantap_dsp_load_dither(Int32(clamping: L))
                #expect(mode == DSPLastStage.dither(multiplier: L).cMode, "last-stage is L only, usage=\(usage) L=\(L)")
            }
        }
        #expect(quantap_dsp_load_dither(2) == QuantapDSPDither.hpTPDF.rawValue)
        #expect(quantap_dsp_load_dither(16) == QuantapDSPDither.hpTPDFShaped.rawValue)
        #expect(DSPSincKernel.TapLength.default == 1_048_576, "default FIR stays 1M — load must not shorten it")
    }
}
