@testable import Quantap
import Testing

extension DSPLastStagePolicyTests {
    @Test func dSPLoadQualityDiagnosticHoldIsFirstMatchAndEveryBranch() {
        #expect(UInt64(quantap_dsp_diagnostic_hold_stride()) == 8)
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
                            #expect(cpp == may, "C hold gate leaving=\(leaving) compare=\(compare) hold=\(hold) overflow=\(overflow) block=\(block)")
                            if leaving {
                                #expect(may, "fading out of Hold packs first, compare=\(compare) hold=\(hold) overflow=\(overflow) block=\(block)")
                            } else if compare {
                                #expect(!may, "compare hold=\(hold) overflow=\(overflow) block=\(block)")
                            } else if hold {
                                #expect(may, "hearing Hold must pack, overflow=\(overflow) block=\(block)")
                            } else if overflow {
                                #expect(!may, "DSP-in overflow skips meter pack, block=\(block)")
                            } else {
                                let onStride = block % UInt64(quantap_dsp_diagnostic_hold_stride()) == 0
                                #expect(may == onStride, "stride pack block=\(block)")
                            }
                        }
                    }
                }
            }
        }
        #expect(quantap_dsp_load_may_pack_diagnostic_hold(
            1,
            0,
            0,
            1,
            1
        ) != 0, "A/B Hold is audio, not a meter we may drop under overflow")
        #expect(!(quantap_dsp_load_may_pack_diagnostic_hold(1, 0, 1, 0, 8) != 0), "second interpolator is B — compareActive wins")
        #expect(quantap_dsp_load_may_pack_diagnostic_hold(
            0,
            1,
            1,
            1,
            1
        ) != 0, "Hold → compare fade needs the outgoing Hold copy even under overflow with B armed")
        #expect(!(quantap_dsp_load_may_pack_diagnostic_hold(0, 0, 0, 0, 1) != 0))
        #expect(quantap_dsp_load_may_pack_diagnostic_hold(0, 0, 0, 0, 8) != 0)
    }

    @Test func dSPEnableGateComposesCapsModeAndResolvedL() {
        let allowed = DSPLive.allowedMultipliers
        #expect(allowed == [2, 4, 8, 16])
        #expect(allowed.first == DSPEnableGate.minLiveMultiplier)
        #expect(allowed.contains(DSPLastStage.noiseShapeAtMultiplier))
        #expect(DSPMultiplierMode.clamped(1) == .times1)
        #expect(DSPMultiplierMode.clamped(-1) == .auto)
        #expect(DSPMultiplierMode.clamped(3) == .auto)
        #expect(DSPMultiplierMode.clamped(32) == .auto)
        for L in allowed {
            #expect(DSPMultiplierMode.clamped(L) == DSPMultiplierMode.clamped(L))
        }

        func block(
            _ caps: RendererCapabilities,
            native: Double,
            mode _: Int
        ) -> DSPEnableBlock? {
            DSPEnableGate.block(pointless: caps.dspPointless(nativeRate: native, allowed: allowed))
        }

        #expect(block(.unknown, native: StreamFormat.cdRate, mode: 0) == nil)
        #expect(block(.unknown, native: StreamFormat.cdRate, mode: 2) == nil)
        #expect(block(.unknown, native: StreamFormat.cdRate, mode: 4) == nil)
        #expect(block(.unknown, native: StreamFormat.cdRate, mode: 16) == nil)
        #expect(block(.unknown, native: StreamFormat.cdRate, mode: 1) == nil)
        #expect(block(.none, native: StreamFormat.cdRate, mode: 0) == .pointless)
        #expect(block(.none, native: StreamFormat.cdRate, mode: 16) == .pointless)

        let dac48 = RendererCapabilities.make()
        #expect(block(dac48, native: StreamFormat.cdRate, mode: 0) == nil)
        #expect(block(dac48, native: StreamFormat.cdRate, mode: 2) == nil)
        #expect(block(dac48, native: StreamFormat.dvdRate, mode: 0) == nil)

        let dac16 = RendererCapabilities.make(rates: [StreamFormat.cdRate, StreamFormat.dvdRate, 88_200, 96_000, 176_400, 192_000], bits: [16])
        #expect(block(dac16, native: StreamFormat.cdRate, mode: 0) == .pointless)
        #expect(block(dac16, native: StreamFormat.cdRate, mode: 16) == .pointless)

        var open16 = RendererCapabilities(rates: [], bitDepths: [16], channels: 2)
        open16.pcmRateOpen = true
        #expect(block(open16, native: StreamFormat.cdRate, mode: 0) == .pointless)
        #expect(block(open16, native: StreamFormat.cdRate, mode: 2) == .pointless, "16-bit open grid is pointless even if manual L resolves to 2")

        var open24 = RendererCapabilities(rates: [], bitDepths: [16, 24], channels: 2)
        open24.pcmRateOpen = true
        #expect(block(open24, native: StreamFormat.cdRate, mode: 0) == nil)
        #expect(block(open24, native: StreamFormat.cdRate, mode: 2) == nil)

        let empty24 = RendererCapabilities(rates: [], bitDepths: [16, 24], channels: 2)
        #expect(block(empty24, native: StreamFormat.cdRate, mode: 0) == nil)
        #expect(block(empty24, native: StreamFormat.cdRate, mode: 4) == nil)

        let dac192 = RendererCapabilities.make(rates: [StreamFormat.cdRate, StreamFormat.dvdRate, 88_200, 96_000, 176_400, 192_000])
        #expect(block(dac192, native: StreamFormat.cdRate, mode: 0) == nil)
        #expect(block(dac192, native: StreamFormat.cdRate, mode: 2) == nil)
        #expect(block(dac192, native: StreamFormat.dvdRate, mode: 0) == nil)
        #expect(dac192.resolvedMultiplier(mode: 0, nativeRate: StreamFormat.cdRate, allowed: allowed) == 4)

        let tap24Only = RendererCapabilities.make()
        #expect(block(tap24Only, native: StreamFormat.cdRate, mode: 0) == nil, "24-bit at the source rate is a live 1× path")

        let twoX24 = RendererCapabilities.make(rates: [StreamFormat.cdRate, 88_200, 176_400], modes: [
            StreamFormat.live(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2),
            StreamFormat.live(sampleRate: 88_200, bitDepth: 24, channels: 2),
            StreamFormat.live(sampleRate: 176_400, bitDepth: 16, channels: 2),
        ])
        #expect(block(twoX24, native: StreamFormat.cdRate, mode: 0) == nil)
        #expect(twoX24.resolvedMultiplier(mode: 0, nativeRate: StreamFormat.cdRate, allowed: allowed) == 2)

        let fourX24 = RendererCapabilities.make(rates: [StreamFormat.cdRate, 88_200, 176_400], modes: [
            StreamFormat.live(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2),
            StreamFormat.live(sampleRate: 88_200, bitDepth: 16, channels: 2),
            StreamFormat.live(sampleRate: 176_400, bitDepth: 24, channels: 2),
        ])
        #expect(block(fourX24, native: StreamFormat.cdRate, mode: 0) == nil)
        #expect(fourX24.resolvedMultiplier(mode: 0, nativeRate: StreamFormat.cdRate, allowed: allowed) == 4)
    }

    @Test func dSPLastStagePathSentenceCoversEveryLiveLAndDepth() {
        #expect(DSPLastStage.dither(multiplier: 2) != DSPDither.default, "live 2× must not use DSPDither.default (NS)")
        #expect(DSPDither.default == .hpTPDFShaped)
        #expect(DSPLastStage.dither(multiplier: 4) == DSPDither.default)
        let ceilings = DSPLimitCeiling.allCases.map(\.pickerLabel) + ["−0.1 dBFS"]
        for L in DSPLive.allowedMultipliers + [1, 3] {
            for bits in [24, 32] {
                for ceiling in ceilings {
                    let sentence = DSPLastStage.pathSentence(multiplier: L, bits: bits, ceiling: ceiling)
                    #expect(sentence.contains("\(bits)-bit"), "L=\(L) bits=\(bits)")
                    #expect(sentence.contains(ceiling), "L=\(L) \(ceiling)")
                    #expect(sentence.contains("high-pass TPDF"), "\(sentence)")
                    if L >= DSPLastStage.noiseShapeAtMultiplier {
                        #expect(sentence.contains("plus 1st-order noise shaping"), "NS L=\(L) \(sentence)")
                        #expect(!(sentence.contains("too low")), "\(sentence)")
                    } else {
                        #expect(sentence.contains("no noise shaping"), "no NS L=\(L) \(sentence)")
                        #expect(sentence.contains("2× Nyquist is too low"), "\(sentence)")
                        #expect(!(sentence.contains("plus 1st-order")), "\(sentence)")
                    }
                }
            }
        }
    }
}

extension DSPLastStagePolicyTests {
    @Test func dSPComboCopyAndListeningStoryFollowLastStageForEveryAllowedL() {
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
                #expect(copy.headline.contains("\(bits)-bit \(label)"), "L=\(L) bits=\(bits) \(copy.headline)")
                #expect(copy.headline.contains("HP-TPDF+NS") == (L >= 4), "L=\(L) \(copy.headline)")
                let sentence = DSPLastStage.pathSentence(multiplier: L, bits: bits, ceiling: DSPLimitCeiling.standard.pickerLabel)
                #expect(copy.joined.contains(sentence), "L=\(L) \(copy.joined)")
                #expect(!(copy.joined.contains("DSP stays off")), "L=\(L)")
                #expect(!(copy.joined.contains("DSP still runs")), "L=\(L)")
            }
            let story = dspPaintStory(snap(L: L))
            #expect(!(story.headline.contains("DSP stays off")), "L=\(L)")
            #expect(!(story.ring.contains("packed bits")), "L=\(L) \(story.ring)")
            #expect(!(story.chips.contains("packed bits")), "L=\(L)")
        }

        let unityCopy = DSPComboCopy.make(snap(L: 1))
        #expect(unityCopy.headline.contains("upsampler bypassed"), "\(unityCopy.headline)")
        #expect(unityCopy.joined.contains("source rate"), "\(unityCopy.joined)")
        #expect(!(unityCopy.joined.contains("DSP stays off")), "\(unityCopy.joined)")
        #expect(!(unityCopy.headline.contains("HP-TPDF")), "\(unityCopy.headline)")
        #expect(!(unityCopy.joined.contains("DSP still runs")), "\(unityCopy.joined)")
        #expect(!(unityCopy.joined.contains("quiet hiss")), "\(unityCopy.joined)")

        let unityStory = dspPaintStory(snap(L: 1))
        #expect(unityStory.headline.contains("upsampler bypassed"), "\(unityStory.headline)")
        #expect(!(unityStory.headline.contains("DSP stays off")), "\(unityStory.headline)")
        #expect(unityStory.timing.contains("source rate"), "\(unityStory.timing)")
        #expect(unityStory.ring.contains("look-ahead"), "\(unityStory.ring)")
        #expect(unityStory.chips.contains("1×"))
        #expect(!(unityStory.chips.contains("packed bits")))
        #expect(!(unityStory.ring.contains("quiet hiss")), "\(unityStory.ring)")
        #expect(!(unityStory.headline.contains("DSP on")), "\(unityStory.headline)")
        #expect(!(unityStory.extra.contains("Parked:")), "\(unityStory.extra)")
    }

    @Test func dSPEnablePersistBlocksAutoClampWrite() {
        #expect(!(DSPEnablePersist.mayWriteEnabled(fromAutoClamp: true)))
        #expect(DSPEnablePersist.mayWriteEnabled(fromAutoClamp: false))
    }

    @Test func dSPColdLaunchOneReconcileGates() {
        #expect(!(quantap_dsp_cold_multiplier_before_reconcile() != 0))
        #expect(!(quantap_dsp_cold_reconfigure_before_first_handshake() != 0))
        #expect(quantap_dsp_cold_should_reconfigure_after_reconcile(1, 1) != 0)
        #expect(!(quantap_dsp_cold_should_reconfigure_after_reconcile(0, 1) != 0))
        #expect(!(quantap_dsp_cold_should_reconfigure_after_reconcile(1, 0) != 0))
    }

    @Test func storedDSPEnabledGlobalFalseWinsOverStaleRow() {
        let row = LocalDACEndpointRecord(dspEnabled: true)
        #expect(!(LocalDACEndpointRecord.storedDSPEnabled(record: row, global: false)), "global false (user toggled off) must win over stale per-UID true")
        #expect(LocalDACEndpointRecord.storedDSPEnabled(record: row, global: true))
        #expect(!(LocalDACEndpointRecord.storedDSPEnabled(record: row, global: false)))
    }
}
