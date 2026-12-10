@testable import Quantap
import XCTest

/// Exhaustive DSP last-stage / enable / load-never-reduces-quality. Live interpolator
/// goldens stay in `DSPQuantizerGoldenTests` / `DSPLiveGoldenTests`.
final class DSPLastStagePolicyTests: XCTestCase {
    func testDSPEnableBlockIsFirstMatchAndEveryCaseReachable() {
        XCTAssertEqual(DSPEnableBlock.allCases.count, 1)
        XCTAssertEqual(DSPEnableGate.minLiveMultiplier, 2)

        var seen: Set<DSPEnableBlock> = []
        for pointless in [false, true] {
            let block = DSPEnableGate.block(pointless: pointless)
            let may = DSPEnableGate.mayEnable(pointless: pointless)
            let reason = DSPEnableGate.disabledReason(pointless: pointless)
            if pointless {
                XCTAssertEqual(block, .pointless)
                XCTAssertFalse(may)
                XCTAssertEqual(reason, DSPEnableGate.reason(.pointless))
                seen.insert(.pointless)
            } else {
                XCTAssertNil(block)
                XCTAssertTrue(may)
                XCTAssertEqual(reason, "")
            }
        }
        XCTAssertEqual(seen, Set(DSPEnableBlock.allCases))
        XCTAssertEqual(DSPEnableGate.reason(.pointless), "Needs 24-bit at the source rate.")
        XCTAssertEqual(
            DSPEnableGate.oneXBanner(),
            "1× — the DAC can't take Source×2, so the upsampler is bypassed. PEQ, crossfeed and the limiter still run."
        )
        for block in DSPEnableBlock.allCases {
            XCTAssertFalse(DSPEnableGate.reason(block).isEmpty, "\(block)")
        }
        XCTAssertTrue(DSPEnableGate.oneXBanner().contains("upsampler is bypassed"))
    }

    func testDSPEnableGateDoesNotTreatUnknownCapsAsPointlessByItself() {
        XCTAssertTrue(DSPEnableGate.mayEnable(pointless: false))
        XCTAssertNil(DSPEnableGate.block(pointless: false), "resolved 1× is a live DSP path")
        XCTAssertNil(
            DSPEnableGate.block(pointless: false, capsUnresolved: true),
            "unknown caps must not clamp DSP off before the DAC grid exists"
        )
        XCTAssertEqual(
            DSPEnableGate.block(pointless: true),
            .pointless,
            "16-bit / 48 kHz-only wins even if someone stored L=16"
        )
    }

    func testDSPEnableBlockUnknownPositiveCodeStaysBlocked() {
        let missing: DSPEnableBlock? = policyFromCode(-1)
        XCTAssertNil(missing)
        let pointless: DSPEnableBlock? = policyFromCode(0)
        XCTAssertEqual(pointless, .pointless)
        let oneX: DSPEnableBlock? = policyFromCode(1)
        XCTAssertNil(oneX, "1× is no longer an enable-block code")
        XCTAssertEqual(policyFromCode(Int32(DSPEnableBlock.allCases.count), unknown: DSPEnableBlock.pointless), .pointless)
        XCTAssertEqual(policyFromCode(Int32.max, unknown: DSPEnableBlock.pointless), .pointless)
        XCTAssertEqual(policyFromCode(Int32.min, unknown: DSPEnableBlock.pointless), .pointless)
    }

    func testIdleArmClaimDACWritesClockAfterStopKeepingHog() {
        // Post-Stop hog: claimDAC must Set (not defer). shouldClaim coverage
        // lives in NativeTests MixPlaybackDoorDevicePickPolicyTests.
        XCTAssertTrue(
            DACAUHALPolicy.claimDACWritesClock(hasUnit: true, isLive: false),
            "idle arm after stopIOKeepingHog must write — live defer was the follow-then-revert"
        )
        XCTAssertFalse(DACAUHALPolicy.claimDACWritesClock(hasUnit: true, isLive: true), "live+held still defers to play adopt")
        XCTAssertFalse(
            DACAUHALPolicy.claimDACWritesClock(
                hasUnit: true, isLive: false, playWillFollow: true
            ),
            "pre-play hog must not USB-restamp — playAndWait owns the single Set"
        )
        XCTAssertFalse(
            DACAUHALPolicy.claimDACWritesClock(
                hasUnit: false, isLive: false, playWillFollow: true
            ),
            "pre-play hog without unit still defers clock to playAndWait"
        )
        XCTAssertTrue(
            DACAUHALPolicy.claimDACWritesClock(
                hasUnit: true, isLive: false, playWillFollow: false
            ),
            "idle arm without play still writes (#41)"
        )
        XCTAssertTrue(
            DACAUHALPolicy.claimDACWritesClock(
                hasUnit: true, isLive: false, parkedSilentKeepAUHAL: true
            ),
            "park-silent keep-AUHAL idle-writes like stopIOKeepingHog (#41)"
        )
    }

    /// Exclusive reclaim / cold claim: same dual as Ready USB / prepareLocalDACSink (holdsPipeReadyUSB).
    /// may-write-clock coverage lives in NativeTests MixPlaybackDoorDevicePickPolicyTests.
    func testHoldsPipeReadyUSBStreamingAndMonitoringDual() {
        // Streaming: idle Start-before-park + hunt/held hold.
        for hold in [GridSessionPhase.idle, .hunting, .held] {
            XCTAssertTrue(GridSession.holdsPipeReadyUSB(phase: hold, streaming: true), "\(hold) streaming reclaim held")
        }
        XCTAssertFalse(GridSession.holdsPipeReadyUSB(phase: .idle, streaming: false), "monitoring idle reclaim may Set")
        for hold in [GridSessionPhase.hunting, .held] {
            XCTAssertTrue(GridSession.holdsPipeReadyUSB(phase: hold, streaming: false), "\(hold) monitoring reclaim held")
        }
        for open in [GridSessionPhase.playing, .handingOff] {
            XCTAssertFalse(GridSession.holdsPipeReadyUSB(phase: open, streaming: true), "\(open) may program")
        }
    }

    func testDSPLastStageDitherByLNeverUsesGoldenOnlyModes() {
        XCTAssertEqual(DSPLastStage.noiseShapeAtMultiplier, 4)
        let live: Set<DSPDither> = [.hpTPDF, .hpTPDFShaped]
        let multipliers: [Int] = [
            Int.min, -16, -1, 0, 1, 2, 3, 4, 5, 7, 8, 16, 32, 64, Int.max,
        ]
        var seen: Set<DSPDither> = []
        for L in multipliers {
            let mode = DSPLastStage.dither(multiplier: L)
            XCTAssertTrue(live.contains(mode), "L=\(L) \(mode)")
            XCTAssertNotEqual(mode, .tpdf, "L=\(L)")
            XCTAssertNotEqual(mode, .rpdf, "L=\(L)")
            XCTAssertNotEqual(mode, .truncate, "L=\(L)")
            if L >= 4 {
                XCTAssertEqual(mode, .hpTPDFShaped, "NS at L=\(L)")
            } else {
                XCTAssertEqual(mode, .hpTPDF, "no NS at L=\(L)")
            }
            XCTAssertEqual(DSPLastStage.chromeLabel(multiplier: L), mode.shortLabel)
            XCTAssertEqual(DSPLastStage.cardRow(multiplier: L), mode.shortLabel)
            seen.insert(mode)
        }
        XCTAssertEqual(seen, live)
        XCTAssertEqual(DSPLastStage.dither(multiplier: 2).shortLabel, "HP-TPDF")
        XCTAssertEqual(DSPLastStage.dither(multiplier: 4).shortLabel, "HP-TPDF+NS")
        XCTAssertEqual(DSPLastStage.dither(multiplier: 8).shortLabel, "HP-TPDF+NS")
        XCTAssertEqual(DSPLastStage.dither(multiplier: 16).shortLabel, "HP-TPDF+NS")
    }

    func testDSPLastStagePathSentenceSplitsNSAtFourX() {
        let ns = DSPLastStage.pathSentence(multiplier: 4, bits: 24, ceiling: "−0.1 dBFS")
        XCTAssertTrue(ns.contains("noise shaping"), ns)
        XCTAssertTrue(ns.contains("24-bit"), ns)
        XCTAssertTrue(ns.contains("−0.1 dBFS"), ns)
        XCTAssertFalse(ns.contains("too low"), ns)

        for L in [2, 3] {
            let tpdf = DSPLastStage.pathSentence(multiplier: L, bits: 32, ceiling: "−0.3 dBFS")
            XCTAssertTrue(tpdf.contains("no noise shaping"), "L=\(L) \(tpdf)")
            XCTAssertTrue(tpdf.contains("2× Nyquist"), "L=\(L) \(tpdf)")
            XCTAssertTrue(tpdf.contains("32-bit"), "L=\(L) \(tpdf)")
            XCTAssertFalse(tpdf.contains("plus 1st-order"), "L=\(L) \(tpdf)")
        }
        for L in [4, 8, 16] {
            let shaped = DSPLastStage.pathSentence(multiplier: L, bits: 24, ceiling: "−0.05 dBFS")
            XCTAssertTrue(shaped.contains("plus 1st-order noise shaping"), "L=\(L)")
        }
        let below = DSPLastStage.pathSentence(multiplier: 1, bits: 24, ceiling: "−0.1 dBFS")
        XCTAssertTrue(below.contains("no noise shaping"), below)
        XCTAssertEqual(DSPLastStage.dither(multiplier: 1), .hpTPDF, "1× is not live; still not NS if a pack bug hits")
    }

    func testDSPLoadDitherFollowsLastStageAndDefaultFIRStaysOneMillion() {
        let usages: [Double] = [
            .nan, .infinity, -.infinity, -1, 0, 0.5, 0.999, 1.0, 1.000_000_1, 1.5, 16,
        ]
        for usage in usages {
            for L in DSPLive.allowedMultipliers + [1, 3, 32] {
                let mode = quantap_dsp_load_dither(Int32(clamping: L))
                XCTAssertEqual(mode, DSPLastStage.dither(multiplier: L).cMode, "last-stage is L only, usage=\(usage) L=\(L)")
            }
        }
        XCTAssertEqual(quantap_dsp_load_dither(2), QuantapDSPDither.hpTPDF.rawValue)
        XCTAssertEqual(quantap_dsp_load_dither(16), QuantapDSPDither.hpTPDFShaped.rawValue)
        XCTAssertEqual(DSPSincKernel.TapLength.default, 1_048_576, "default FIR stays 1M — load must not shorten it")
    }
}
