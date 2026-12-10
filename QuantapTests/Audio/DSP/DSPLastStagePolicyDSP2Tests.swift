@testable import Quantap
import XCTest

extension DSPLastStagePolicyTests {
    func testDSPLoadQualityDiagnosticHoldIsFirstMatchAndEveryBranch() {
        XCTAssertEqual(UInt64(quantap_dsp_diagnostic_hold_stride()), 8)
        let blocks: [UInt64] = [0, 1, 7, 8, 9, 15, 16, 17, 24, UInt64.max]
        for leaving in [false, true] {
            for compare in [false, true] {
                for hold in [false, true] {
                    for overflow in [false, true] {
                        for block in blocks {
                            let may = quantap_dsp_load_may_pack_diagnostic_hold(
                                hold ? 1 : 0,
                                leaving ? 1 : 0,
                                compare ? 1 : 0,
                                overflow ? 1 : 0,
                                block
                            ) != 0
                            let cpp = quantap_may_pack_diagnostic_hold(
                                hold ? 1 : 0,
                                leaving ? 1 : 0,
                                compare ? 1 : 0,
                                overflow ? 1 : 0,
                                block
                            ) != 0
                            XCTAssertEqual(cpp, may, "C hold gate leaving=\(leaving) compare=\(compare) hold=\(hold) overflow=\(overflow) block=\(block)")
                            if leaving {
                                XCTAssertTrue(
                                    may,
                                    "fading out of Hold packs first, compare=\(compare) hold=\(hold) overflow=\(overflow) block=\(block)"
                                )
                            } else if compare {
                                XCTAssertFalse(may, "compare hold=\(hold) overflow=\(overflow) block=\(block)")
                            } else if hold {
                                XCTAssertTrue(may, "hearing Hold must pack, overflow=\(overflow) block=\(block)")
                            } else if overflow {
                                XCTAssertFalse(may, "DSP-in overflow skips meter pack, block=\(block)")
                            } else {
                                let onStride = block % UInt64(quantap_dsp_diagnostic_hold_stride()) == 0
                                XCTAssertEqual(may, onStride, "stride pack block=\(block)")
                            }
                        }
                    }
                }
            }
        }
        XCTAssertTrue(
            quantap_dsp_load_may_pack_diagnostic_hold(
                1,
                0,
                0,
                1,
                1
            ) != 0,
            "A/B Hold is audio, not a meter we may drop under overflow"
        )
        XCTAssertFalse(quantap_dsp_load_may_pack_diagnostic_hold(1, 0, 1, 0, 8) != 0, "second interpolator is B — compareActive wins")
        XCTAssertTrue(
            quantap_dsp_load_may_pack_diagnostic_hold(
                0,
                1,
                1,
                1,
                1
            ) != 0,
            "Hold → compare fade needs the outgoing Hold copy even under overflow with B armed"
        )
        XCTAssertFalse(quantap_dsp_load_may_pack_diagnostic_hold(0, 0, 0, 0, 1) != 0)
        XCTAssertTrue(quantap_dsp_load_may_pack_diagnostic_hold(0, 0, 0, 0, 8) != 0)
    }

    func testDSPEnableGateComposesCapsModeAndResolvedL() {
        let allowed = DSPLive.allowedMultipliers
        XCTAssertEqual(allowed, [2, 4, 8, 16])
        XCTAssertEqual(allowed.first, DSPEnableGate.minLiveMultiplier)
        XCTAssertTrue(allowed.contains(DSPLastStage.noiseShapeAtMultiplier))
        XCTAssertEqual(DSPMultiplierMode.clamped(1), .auto)
        XCTAssertEqual(DSPMultiplierMode.clamped(-1), .auto)
        XCTAssertEqual(DSPMultiplierMode.clamped(3), .auto)
        XCTAssertEqual(DSPMultiplierMode.clamped(32), .auto)
        for L in allowed {
            XCTAssertEqual(DSPMultiplierMode.clamped(L), DSPMultiplierMode.clamped(L))
        }

        func block(
            _ caps: RendererCapabilities,
            native: Double,
            mode _: Int
        ) -> DSPEnableBlock? {
            DSPEnableGate.block(pointless: caps.dspPointless(nativeRate: native, allowed: allowed))
        }

        XCTAssertNil(block(.unknown, native: StreamFormat.cdRate, mode: 0))
        XCTAssertNil(block(.unknown, native: StreamFormat.cdRate, mode: 2))
        XCTAssertNil(block(.unknown, native: StreamFormat.cdRate, mode: 4))
        XCTAssertNil(block(.unknown, native: StreamFormat.cdRate, mode: 16))
        XCTAssertNil(block(.unknown, native: StreamFormat.cdRate, mode: 1))
        XCTAssertEqual(block(.none, native: StreamFormat.cdRate, mode: 0), .pointless)
        XCTAssertEqual(block(.none, native: StreamFormat.cdRate, mode: 16), .pointless)

        let dac48 = RendererCapabilities.make()
        XCTAssertNil(block(dac48, native: StreamFormat.cdRate, mode: 0))
        XCTAssertNil(block(dac48, native: StreamFormat.cdRate, mode: 2))
        XCTAssertNil(block(dac48, native: StreamFormat.dvdRate, mode: 0))

        let dac16 = RendererCapabilities.make(rates: [StreamFormat.cdRate, StreamFormat.dvdRate, 88_200, 96_000, 176_400, 192_000], bits: [16])
        XCTAssertEqual(block(dac16, native: StreamFormat.cdRate, mode: 0), .pointless)
        XCTAssertEqual(block(dac16, native: StreamFormat.cdRate, mode: 16), .pointless)

        var open16 = RendererCapabilities(rates: [], bitDepths: [16], channels: 2)
        open16.pcmRateOpen = true
        XCTAssertEqual(block(open16, native: StreamFormat.cdRate, mode: 0), .pointless)
        XCTAssertEqual(
            block(open16, native: StreamFormat.cdRate, mode: 2),
            .pointless,
            "16-bit open grid is pointless even if manual L resolves to 2"
        )

        var open24 = RendererCapabilities(rates: [], bitDepths: [16, 24], channels: 2)
        open24.pcmRateOpen = true
        XCTAssertNil(block(open24, native: StreamFormat.cdRate, mode: 0))
        XCTAssertNil(block(open24, native: StreamFormat.cdRate, mode: 2))

        let empty24 = RendererCapabilities(rates: [], bitDepths: [16, 24], channels: 2)
        XCTAssertNil(block(empty24, native: StreamFormat.cdRate, mode: 0))
        XCTAssertNil(block(empty24, native: StreamFormat.cdRate, mode: 4))

        let dac192 = RendererCapabilities.make(rates: [StreamFormat.cdRate, StreamFormat.dvdRate, 88_200, 96_000, 176_400, 192_000])
        XCTAssertNil(block(dac192, native: StreamFormat.cdRate, mode: 0))
        XCTAssertNil(block(dac192, native: StreamFormat.cdRate, mode: 2))
        XCTAssertNil(block(dac192, native: StreamFormat.dvdRate, mode: 0))
        XCTAssertEqual(dac192.resolvedMultiplier(mode: 0, nativeRate: StreamFormat.cdRate, allowed: allowed), 4)

        let tap24Only = RendererCapabilities.make()
        XCTAssertNil(block(tap24Only, native: StreamFormat.cdRate, mode: 0), "24-bit at the source rate is a live 1× path")

        let twoX24 = RendererCapabilities.make(rates: [StreamFormat.cdRate, 88_200, 176_400], modes: [
            StreamFormat.live(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2),
            StreamFormat.live(sampleRate: 88_200, bitDepth: 24, channels: 2),
            StreamFormat.live(sampleRate: 176_400, bitDepth: 16, channels: 2),
        ])
        XCTAssertNil(block(twoX24, native: StreamFormat.cdRate, mode: 0))
        XCTAssertEqual(twoX24.resolvedMultiplier(mode: 0, nativeRate: StreamFormat.cdRate, allowed: allowed), 2)

        let fourX24 = RendererCapabilities.make(rates: [StreamFormat.cdRate, 88_200, 176_400], modes: [
            StreamFormat.live(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2),
            StreamFormat.live(sampleRate: 88_200, bitDepth: 16, channels: 2),
            StreamFormat.live(sampleRate: 176_400, bitDepth: 24, channels: 2),
        ])
        XCTAssertNil(block(fourX24, native: StreamFormat.cdRate, mode: 0))
        XCTAssertEqual(fourX24.resolvedMultiplier(mode: 0, nativeRate: StreamFormat.cdRate, allowed: allowed), 4)
    }

    func testDSPLastStagePathSentenceCoversEveryLiveLAndDepth() {
        XCTAssertNotEqual(DSPLastStage.dither(multiplier: 2), DSPDither.default, "live 2× must not use DSPDither.default (NS)")
        XCTAssertEqual(DSPDither.default, .hpTPDFShaped)
        XCTAssertEqual(DSPLastStage.dither(multiplier: 4), DSPDither.default)
        let ceilings = DSPLimitCeiling.allCases.map(\.pickerLabel) + ["−0.1 dBFS"]
        for L in DSPLive.allowedMultipliers + [1, 3] {
            for bits in [24, 32] {
                for ceiling in ceilings {
                    let sentence = DSPLastStage.pathSentence(multiplier: L, bits: bits, ceiling: ceiling)
                    XCTAssertTrue(sentence.contains("\(bits)-bit"), "L=\(L) bits=\(bits)")
                    XCTAssertTrue(sentence.contains(ceiling), "L=\(L) \(ceiling)")
                    XCTAssertTrue(sentence.contains("high-pass TPDF"), sentence)
                    if L >= DSPLastStage.noiseShapeAtMultiplier {
                        XCTAssertTrue(sentence.contains("plus 1st-order noise shaping"), "NS L=\(L) \(sentence)")
                        XCTAssertFalse(sentence.contains("too low"), sentence)
                    } else {
                        XCTAssertTrue(sentence.contains("no noise shaping"), "no NS L=\(L) \(sentence)")
                        XCTAssertTrue(sentence.contains("2× Nyquist is too low"), sentence)
                        XCTAssertFalse(sentence.contains("plus 1st-order"), sentence)
                    }
                }
            }
        }
    }
}

extension DSPLastStagePolicyTests {
    func testDSPComboCopyAndListeningStoryFollowLastStageForEveryAllowedL() {
        func snap(L: Int, bits: Int = 24, enabled: Bool = true) -> DSPComboSnapshot {
            DSPComboSnapshot(
                enabled: enabled,
                multiplierMode: DSPMultiplierMode.clamped(L),
                multiplier: L,
                taps: 1_048_576,
                phase: .minimum,
                passband: .brickWall,
                allowImaging: false,
                prototype: .hann,
                phaseMath: .soxLerp,
                hybridSplit: .complementary,
                convolve: .polyphase,
                soloDelta: false,
                outputRateLabel: "176.4 kHz",
                outputBits: bits,
                delaySeconds: 0.002,
                delayRemainingSeconds: 0
            )
        }

        for L in DSPLive.allowedMultipliers {
            for bits in [24, 32] {
                let copy = DSPComboCopy.make(snap(L: L, bits: bits))
                let label = DSPLastStage.chromeLabel(multiplier: L)
                XCTAssertTrue(copy.headline.contains("\(bits)-bit \(label)"), "L=\(L) bits=\(bits) \(copy.headline)")
                XCTAssertEqual(copy.headline.contains("HP-TPDF+NS"), L >= 4, "L=\(L) \(copy.headline)")
                let sentence = DSPLastStage.pathSentence(multiplier: L, bits: bits, ceiling: DSPLimitCeiling.standard.pickerLabel)
                XCTAssertTrue(copy.joined.contains(sentence), "L=\(L) \(copy.joined)")
                XCTAssertFalse(copy.joined.contains("DSP stays off"), "L=\(L)")
                XCTAssertFalse(copy.joined.contains("DSP still runs"), "L=\(L)")
            }
            let story = dspPaintStory(snap(L: L))
            XCTAssertFalse(story.headline.contains("DSP stays off"), "L=\(L)")
            XCTAssertFalse(story.ring.contains("packed bits"), "L=\(L) \(story.ring)")
            XCTAssertFalse(story.chips.contains("packed bits"), "L=\(L)")
        }

        let unityCopy = DSPComboCopy.make(snap(L: 1))
        XCTAssertTrue(unityCopy.headline.contains("upsampler bypassed"), unityCopy.headline)
        XCTAssertTrue(unityCopy.joined.contains("source rate"), unityCopy.joined)
        XCTAssertFalse(unityCopy.joined.contains("DSP stays off"), unityCopy.joined)
        XCTAssertFalse(unityCopy.headline.contains("HP-TPDF"), unityCopy.headline)
        XCTAssertFalse(unityCopy.joined.contains("DSP still runs"), unityCopy.joined)
        XCTAssertFalse(unityCopy.joined.contains("quiet hiss"), unityCopy.joined)

        let unityStory = dspPaintStory(snap(L: 1))
        XCTAssertTrue(unityStory.headline.contains("upsampler bypassed"), unityStory.headline)
        XCTAssertFalse(unityStory.headline.contains("DSP stays off"), unityStory.headline)
        XCTAssertTrue(unityStory.timing.contains("source rate"), unityStory.timing)
        XCTAssertTrue(unityStory.ring.contains("look-ahead"), unityStory.ring)
        XCTAssertTrue(unityStory.chips.contains("1×"))
        XCTAssertFalse(unityStory.chips.contains("packed bits"))
        XCTAssertFalse(unityStory.ring.contains("quiet hiss"), unityStory.ring)
        XCTAssertFalse(unityStory.headline.contains("DSP on"), unityStory.headline)
        XCTAssertFalse(unityStory.extra.contains("Parked:"), unityStory.extra)
    }

    func testDSPEnablePersistBlocksAutoClampWrite() {
        XCTAssertFalse(DSPEnablePersist.mayWriteEnabled(fromAutoClamp: true))
        XCTAssertTrue(DSPEnablePersist.mayWriteEnabled(fromAutoClamp: false))
    }

    func testDSPColdLaunchOneReconcileGates() {
        XCTAssertFalse(quantap_dsp_cold_multiplier_before_reconcile() != 0)
        XCTAssertFalse(quantap_dsp_cold_reconfigure_before_first_handshake() != 0)
        XCTAssertTrue(quantap_dsp_cold_should_reconfigure_after_reconcile(1, 1) != 0)
        XCTAssertFalse(quantap_dsp_cold_should_reconfigure_after_reconcile(0, 1) != 0)
        XCTAssertFalse(quantap_dsp_cold_should_reconfigure_after_reconcile(1, 0) != 0)
    }

    func testStoredDSPEnabledGlobalFalseWinsOverStaleRow() {
        let row = LocalDACEndpointRecord(dspEnabled: true)
        XCTAssertFalse(
            LocalDACEndpointRecord.storedDSPEnabled(record: row, global: false),
            "global false (user toggled off) must win over stale per-UID true"
        )
        XCTAssertTrue(LocalDACEndpointRecord.storedDSPEnabled(record: row, global: true))
        XCTAssertFalse(LocalDACEndpointRecord.storedDSPEnabled(record: row, global: false))
    }
}
