import Foundation
@testable import Quantap
import Testing

extension DSPLivePipeline {
    func matchesLiveKernels(
        phase: DSPPhase,
        filterLength: Int,
        multiplier: Int,
        passband: DSPPassband,
        allowImaging: Bool,
        knobs: DSPAdvancedKnobs,
        blockFrames: Int
    ) -> Bool {
        var proposed = QuantapLivePipelineKernelSnap()
        proposed.phase = phase.doorCode
        proposed.filterLength = Int32(filterLength)
        proposed.multiplier = Int32(multiplier)
        proposed.passband = passband.designCode
        proposed.allowImaging = allowImaging ? 1 : 0
        proposed.prototype = knobs.prototype.designCode
        proposed.phaseMath = knobs.phaseMath.doorCode
        proposed.hybridSplit = knobs.hybridSplit.doorCode
        proposed.convolve = knobs.convolve.doorCode
        proposed.blockFrames = Int32(blockFrames)
        return quantap_dsp_live_graph_matches(graph, &proposed) != 0
    }
}

extension DSPAdvancedGoldenTests {
    @Test func dSPListeningStoryIsPlain() {
        func snap(
            enabled: Bool = true,
            multiplierMode: DSPMultiplierMode = .times4,
            multiplier: Int = 4,
            taps: Int = 1_048_576,
            phase: DSPPhase = .minimum,
            passband: DSPPassband = .brickWall,
            allowImaging: Bool = false,
            prototype: DSPPrototype = .hann,
            phaseMath: DSPPhaseMath = .soxLerp,
            hybridSplit: DSPHybridSplit = .complementary,
            convolve: DSPConvolve = .polyphase,
            soloDelta: Bool = false,
            delaySeconds: Double = 0.002,
            delayRemainingSeconds: Double = 0
        ) -> DSPComboSnapshot {
            DSPComboSnapshot(
                enabled: enabled,
                multiplierMode: multiplierMode,
                multiplier: multiplier,
                taps: taps,
                phase: phase,
                passband: passband,
                allowImaging: allowImaging,
                prototype: prototype,
                phaseMath: phaseMath,
                hybridSplit: hybridSplit,
                convolve: convolve,
                soloDelta: soloDelta,
                outputRateLabel: "176.4 kHz",
                delaySeconds: delaySeconds,
                delayRemainingSeconds: delayRemainingSeconds
            )
        }

        let off = dspPaintStory(snap(enabled: false))
        #expect(off.headline == "As Music decoded")
        #expect(off.timing.contains("No extra wait"), "\(off.timing)")
        #expect(!(off.headline.contains("HP-TPDF")), "\(off.headline)")
        #expect(off.extra.contains("Parked:"), "\(off.extra)")

        let unity = dspPaintStory(snap(multiplier: 1))
        #expect(unity.headline.contains("upsampler bypassed"), "\(unity.headline)")
        #expect(!(unity.headline.contains("DSP stays off")), "\(unity.headline)")
        #expect(!(unity.ring.contains("quiet hiss")), "\(unity.ring)")
        #expect(unity.chips.contains("1×"))
        #expect(!(unity.chips.contains("packed bits")))

        let min = dspPaintStory(snap())
        #expect(min.headline.contains("With Music"), "\(min.headline)")
        #expect(min.ring.lowercased().contains("after"), "\(min.ring)")
        #expect(!(min.headline.contains("HP-TPDF")), "\(min.headline)")
        #expect(min.pipelineFilter.contains("with Music"), "\(min.pipelineFilter)")
        #expect(min.chips.contains("176.4 kHz"))
        #expect(min.chips.contains("Limit −0.1 dBFS"))
        #expect(min.extra.contains("−0.1 dBFS"), "\(min.extra)")
        #expect(min.extra.contains("\(DSPOutputDepth.default)-bit \(DSPOutputDepth.cardLabel)"), "\(min.extra)")
        #expect(!(min.extra.contains("-bit out")), "\(min.extra)")

        var tight = snap()
        tight.limitCeilingDb = -0.05
        #expect(dspPaintStory(tight).chips.contains("Limit −0.05 dBFS"))
        var margin = snap()
        margin.limitCeilingDb = -0.3
        #expect(dspPaintStory(margin).chips.contains("Limit −0.3 dBFS"))

        let linear = dspPaintStory(snap(phase: .linear, delaySeconds: 1.5))
        #expect(linear.headline.contains("Later than Music"), "\(linear.headline)")
        #expect(linear.ring.lowercased().contains("before"), "\(linear.ring)")
        #expect(linear.chips.contains("Wait 1.50 s"), "\(linear.chips.joined(separator: ","))")

        let filling = dspPaintStory(snap(delayRemainingSeconds: 0.4))
        #expect(filling.fillCaption.contains("Filling"), "\(filling.fillCaption)")
        #expect(filling.chips.contains("Filling"))

        #expect(snap().setupLive.kernel)
        #expect(!(snap(enabled: false).setupLive.kernel))
        #expect(DSPPhase.minimum.hearingPickerLabel.contains("With Music"))
        #expect(DSPPhase.minimum.hearingPickerLabel.contains("min-phase"))
        #expect(DSPPhaseMenuSection.allCases.count == 3)
        let hearing: [DSPPhaseMenuSection: String] = [
            .phase: "Timing (phase)",
            .ringing: "Less ring",
            .hybrid: "Two paths (hybrid)",
        ]
        for section in DSPPhaseMenuSection.allCases {
            #expect(section.hearingLabel == hearing[section], "\(section)")
        }
    }

    @Test func kaiserIsNotHannAndMatchesDC() {
        let n = 63
        let m = 4
        let hann = DSPSincKernel.make(length: n, multiplier: m)
        #expect(abs((DSPSincKernel.hannInterpolatorDC(length: n, multiplier: m)) - (hann.reduce(0, +))) <= 1e-12)
        let kaiser = DSPSincKernel.make(length: n, multiplier: m, phase: .linear, prototype: .kaiser)
        #expect(abs((kaiser.reduce(0, +)) - (hann.reduce(0, +))) <= 1e-9)
        var differ = false
        for i in 0..<n {
            if abs(hann[i] - kaiser[i]) > 1e-12 {
                differ = true
                break
            }
        }
        #expect(differ, "Kaiser window should change taps vs Hann")
    }

    @Test func kaiserMakeLiveIsCachedAndIdentical() {
        let n = 63
        let m = 2
        let a = DSPSincKernel.makeLive(length: n, multiplier: m, prototype: .kaiser)
        let b = DSPSincKernel.makeLive(length: n, multiplier: m, prototype: .kaiser)
        let viaMake = DSPSincKernel.make(length: n, multiplier: m, phase: .minimum, prototype: .kaiser)
        #expect(a == b)
        #expect(a == viaMake)
        let allSatisfyKeyPath1 = a.allSatisfy(\.isFinite)
        #expect(allSatisfyKeyPath1)
        #expect(DSPSincKernel.peakIndex(a) < 8)
    }
}

func dspPaintStory(_ snap: DSPComboSnapshot) -> QuantapDSPHearingStoryPaint {
    var facts = snap.hearingFacts()
    var paint = QuantapDSPHearingStoryPaint()
    quantap_dsp_hearing_story_paint(&facts, &paint)
    return paint
}

func dspPaintHold(
    multiplier: Int,
    outputRateLabel: String,
    toneShaping: Bool = false
) -> QuantapDSPHearingStoryPaint {
    var facts = QuantapDSPHearingFacts()
    facts.mode = Int32(quantapDSPHearingStoryHold)
    facts.enabled = 1
    facts.multiplier = Int32(max(multiplier, 1))
    facts.toneShaping = toneShaping ? 1 : 0
    quantapBridgedCopyFixedCString(&facts.outputRateLabel, outputRateLabel)
    var paint = QuantapDSPHearingStoryPaint()
    quantap_dsp_hearing_story_paint(&facts, &paint)
    return paint
}

func dspPaintCompare(
    name: String,
    multiplier: Int,
    outputRateLabel: String,
    peqOff: Bool,
    filling: Bool = false
) -> QuantapDSPHearingStoryPaint {
    var facts = QuantapDSPHearingFacts()
    facts.mode = Int32(quantapDSPHearingStoryCompare)
    facts.enabled = 1
    facts.multiplier = Int32(max(multiplier, 1))
    facts.abPEQOff = peqOff ? 1 : 0
    facts.abFilling = filling ? 1 : 0
    quantapBridgedCopyFixedCString(&facts.outputRateLabel, outputRateLabel)
    quantapBridgedCopyFixedCString(&facts.abName, name)
    var paint = QuantapDSPHearingStoryPaint()
    quantap_dsp_hearing_story_paint(&facts, &paint)
    return paint
}

extension DSPAdvancedGoldenTests {
    func kernelsDiffer(_ a: [Double], _ b: [Double], tol: Double = 1e-12) -> Bool {
        guard a.count == b.count else { return true }
        for i in a.indices where abs(a[i] - b[i]) > tol {
            return true
        }
        return false
    }

    func renderHybrid(
        _ rt: DSPHybridRuntime,
        _ input: [Double],
        _ outL: inout [Double],
        _ outR: inout [Double],
        soloDelta: Bool
    ) {
        input.withUnsafeBufferPointer { l in
            input.withUnsafeBufferPointer { r in
                outL.withUnsafeMutableBufferPointer { ol in
                    outR.withUnsafeMutableBufferPointer { orr in
                        _ = rt.render(
                            inL: l.baseAddress!,
                            inR: r.baseAddress!,
                            outL: ol.baseAddress!,
                            outR: orr.baseAddress!,
                            soloDelta: soloDelta
                        )
                    }
                }
            }
        }
    }

    func renderBandwidth(
        _ rt: DSPBandwidthMixRuntime,
        _ input: [Double],
        _ outL: inout [Double],
        _ outR: inout [Double],
        mix: [Double]?
    ) {
        input.withUnsafeBufferPointer { l in
            input.withUnsafeBufferPointer { r in
                outL.withUnsafeMutableBufferPointer { ol in
                    outR.withUnsafeMutableBufferPointer { orr in
                        if let mix {
                            mix.withUnsafeBufferPointer { mBuf in
                                _ = rt.render(
                                    inL: l.baseAddress!,
                                    inR: r.baseAddress!,
                                    outL: ol.baseAddress!,
                                    outR: orr.baseAddress!,
                                    soloDelta: false,
                                    mixTapOverride: mBuf.baseAddress
                                )
                            }
                        } else {
                            _ = rt.render(
                                inL: l.baseAddress!,
                                inR: r.baseAddress!,
                                outL: ol.baseAddress!,
                                outR: orr.baseAddress!,
                                soloDelta: false
                            )
                        }
                    }
                }
            }
        }
    }

    func dftMag(_ h: [Double], k: Int, fftN: Int) -> Double {
        var re = 0.0
        var im = 0.0
        let w = 2.0 * Double.pi * Double(k) / Double(fftN)
        for (n, v) in h.enumerated() {
            re += v * cos(w * Double(n))
            im += v * sin(w * Double(n))
        }
        return hypot(re, im)
    }
}
