import Foundation
@testable import Quantap
import Testing

/// Goldens for Kaiser, Remez/WLS, cepstral lifter, HPSS, spectral mix, halfband, and bandwidth mix.
struct DSPAdvancedGoldenTests {
    @Test func dSPControlLabelsKeepPlainEnglishAndTechnicalNames() {
        #expect(DSPPhase.hybridTransient.hearingPickerLabel.contains("Hybrid: transients"))
        #expect(DSPPhase.hybridTransient.hearingPickerLabel.contains("Tones later"))
        #expect(DSPPhase.gaussian.hearingPickerLabel.contains("Gaussian"))
        #expect(DSPPassband.brickWall.hearingPickerLabel.contains("brick-wall"))
        #expect(DSPPrototype.kaiser.hearingPickerLabel.contains("Kaiser"))
        #expect(DSPPhaseMath.soxLerp.hearingPickerLabel.contains("SoX"))
        #expect(DSPHybridSplit.complementary.hearingPickerLabel.contains("envelope"))
        #expect(DSPConvolve.polyphase.hearingPickerLabel.lowercased().contains("polyphase"))
        #expect(DSPConvolve.bandwidthMix.hearingPickerLabel.contains("transient bandwidth"))
        #expect(DSPConvolve.spectralMix.hearingPickerLabel.contains("spectral mix"))
        var snap = DSPComboSnapshot(
            enabled: true,
            multiplierMode: .times4,
            multiplier: 4,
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
            delaySeconds: 0.01,
            delayRemainingSeconds: 0
        )
        #expect(snap.delayRemainingSeconds == 0)
        snap = snap.withLiveDelay(remaining: 0.4)
        #expect(abs((snap.delayRemainingSeconds) - 0.4) <= 0.0001)
    }

    @Test func defaultKnobsMatchHistoricalEngine() {
        #expect(DSPPrototype.default == .hann)
        #expect(DSPPhaseMath.default == .soxLerp)
        #expect(DSPHybridSplit.default == .complementary)
        #expect(DSPConvolve.default == .polyphase)
        #expect(DSPPrototype.allCases.count == 3)
        #expect(DSPPhaseMath.allCases.count == 2)
        #expect(DSPConvolve.allCases.count == 4)
        #expect(DSPHybridSplit.allCases.count == 2)
        #expect(!(DSPConvolve.bandwidthMix.pickerLabel.isEmpty))
        #expect(DSPConvolve.bandwidthMix.appliesBandwidthMix(phase: .minimum, multiplier: 4))
        #expect(!(DSPConvolve.bandwidthMix.appliesBandwidthMix(phase: .hybridTransient, multiplier: 4)))
        #expect(!(DSPConvolve.bandwidthMix.appliesBandwidthMix(phase: .minimum, multiplier: 1)))
        #expect(DSPConvolve.polyphase.showsSoloDelta(phase: .hybridBands, multiplier: 4))
        #expect(DSPConvolve.bandwidthMix.showsSoloDelta(phase: .linear, multiplier: 4))
        #expect(!(DSPConvolve.halfband.showsSoloDelta(phase: .minimum, multiplier: 4)))
        #expect(DSPCompatible.allowedConvolves(for: .hybridBands) == [.polyphase])
        #expect(DSPCompatible.allowedConvolves(for: .hybridTransient) == [.polyphase, .spectralMix])
        #expect(DSPCompatible.allowedConvolves(for: .minimum) == [.polyphase, .halfband, .bandwidthMix])
        #expect(DSPCompatible.clampConvolve(.halfband, phase: .hybridTransient) == .polyphase)
        #expect(DSPCompatible.clampConvolve(.bandwidthMix, phase: .hybridBands) == .polyphase)
        #expect(DSPCompatible.clampConvolve(.spectralMix, phase: .minimum) == .polyphase)
        #expect(DSPCompatible.clampConvolve(.spectralMix, phase: .hybridTransient) == .spectralMix)
        #expect(DSPCompatible.clampConvolve(.bandwidthMix, phase: .gaussian) == .bandwidthMix)
        for config in DSPUserConfig.factory {
            #expect(DSPCompatible.allows(config.convolve, phase: config.phase), "\(config.name)")
        }
        for phase in DSPPhase.allCases {
            #expect(DSPCompatible.allowedConvolves(for: phase).first == .polyphase)
            for conv in DSPConvolve.allCases {
                let clamped = DSPCompatible.clampConvolve(conv, phase: phase)
                #expect(DSPCompatible.allows(clamped, phase: phase), "\(phase) \(conv)")
            }
        }
    }

    @Test func dSPComboCopyFollowsLiveKnobs() {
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

        let off = DSPComboCopy.make(snap(enabled: false))
        #expect(off.headline.contains("Bypass"), "\(off.joined)")
        #expect(off.joined.contains("packed bits"), "\(off.joined)")
        #expect(off.joined.contains("Parked combination"), "\(off.joined)")
        #expect(off.joined.contains("tracks Music"), "\(off.joined)")

        let min = DSPComboCopy.make(snap())
        #expect(min.headline.contains("4×"), "\(min.joined)")
        #expect(min.headline.contains("min-phase"), "\(min.joined)")
        #expect(min.joined.contains("brick-wall"), "\(min.joined)")
        #expect(!(min.joined.contains("Imaging is on")), "\(min.joined)")
        #expect(!(min.joined.contains("Solo delta is on")), "\(min.joined)")

        let linearImg = DSPComboCopy.make(snap(
            phase: .linear,
            allowImaging: true,
            delaySeconds: 1.5
        ))
        #expect(linearImg.joined.contains("Imaging is on"), "\(linearImg.joined)")
        #expect(linearImg.joined.contains("first image"), "\(linearImg.joined)")
        #expect(linearImg.joined.contains("N/2"), "\(linearImg.joined)")
        #expect(!(linearImg.joined.contains("tracks Music")), "\(linearImg.joined)")

        let soxImg = DSPComboCopy.make(snap(passband: .sox, allowImaging: true))
        #expect(soxImg.joined.contains("95%"), "\(soxImg.joined)")
        #expect(soxImg.joined.contains("centered between"), "\(soxImg.joined)")

        let apod = DSPComboCopy.make(snap(phase: .apodizing, passband: .steep, allowImaging: true))
        #expect(apod.joined.contains("90%"), "\(apod.joined)")
        #expect(apod.joined.contains("do not apply"), "\(apod.joined)")
        #expect(!(apod.joined.contains("99%")), "\(apod.joined)")
        #expect(!(apod.joined.contains("Imaging is on")), "\(apod.joined)")

        let half = DSPComboCopy.make(snap(phase: .minimum, convolve: .halfband))
        #expect(half.headline.contains("halfband"), "\(half.joined)")
        #expect(half.joined.contains("Kernel phase does not apply"), "\(half.joined)")
        #expect(!(half.joined.contains("tracks Music")), "\(half.joined)")

        let bwSame = DSPComboCopy.make(snap(
            phase: .linear,
            passband: .relaxed,
            convolve: .bandwidthMix
        ))
        #expect(bwSame.joined.contains("both kernels match"), "\(bwSame.joined)")
        #expect(bwSame.joined.contains("Kernel phase does not apply"), "\(bwSame.joined)")

        let bwSplit = DSPComboCopy.make(snap(
            phase: .linear,
            passband: .brickWall,
            convolve: .bandwidthMix,
            soloDelta: true
        ))
        #expect(bwSplit.joined.contains("Tones use the Passband cutoff"), "\(bwSplit.joined)")
        #expect(bwSplit.joined.contains("Solo delta is on"), "\(bwSplit.joined)")

        let cep = DSPComboCopy.make(snap(phase: .intermediate, phaseMath: .cepstral))
        #expect(cep.joined.contains("cepstral lifter"), "\(cep.joined)")
        let lerp = DSPComboCopy.make(snap(phase: .intermediate, phaseMath: .soxLerp))
        #expect(lerp.joined.contains("half-blend"), "\(lerp.joined)")
        #expect(!(lerp.joined.contains("cepstral lifter")), "\(lerp.joined)")

        let mix = DSPComboCopy.make(snap(
            phase: .hybridTransient,
            hybridSplit: .hpss,
            convolve: .spectralMix
        ))
        #expect(mix.headline.contains("spectral mix"), "\(mix.joined)")
        #expect(mix.joined.contains("one Source FFT"), "\(mix.joined)")
        #expect(mix.joined.contains("HPSS"), "\(mix.joined)")

        let auto = DSPComboCopy.make(snap(multiplierMode: .auto, multiplier: 8))
        #expect(auto.headline.contains("Auto 8×"), "\(auto.joined)")

        let unity = DSPComboCopy.make(snap(multiplier: 1))
        #expect(unity.joined.contains("no upsample") || unity.headline.contains("1×"), "\(unity.joined)")
        #expect(unity.joined.contains("upsampler bypassed"), "\(unity.joined)")
        #expect(unity.joined.contains("source rate"), "\(unity.joined)")
        #expect(!(unity.joined.contains("DSP stays off")), "\(unity.joined)")
        #expect(!(unity.headline.contains("HP-TPDF")), "\(unity.headline)")

        let twoX = DSPComboCopy.make(snap(multiplier: 2))
        #expect(twoX.headline.contains("HP-TPDF"), "\(twoX.headline)")
        #expect(!(twoX.headline.contains("HP-TPDF+NS")), "\(twoX.headline)")
        #expect(twoX.joined.contains("no noise shaping"), "\(twoX.joined)")

        let fourX = DSPComboCopy.make(snap(multiplier: 4))
        #expect(fourX.headline.contains("HP-TPDF+NS"), "\(fourX.headline)")
        #expect(fourX.joined.contains("1st-order noise shaping"), "\(fourX.joined)")

        let eightX = DSPComboCopy.make(snap(multiplier: 8))
        #expect(eightX.headline.contains("HP-TPDF+NS"), "\(eightX.headline)")
        let sixteenX = DSPComboCopy.make(snap(multiplier: 16))
        #expect(sixteenX.headline.contains("HP-TPDF+NS"), "\(sixteenX.headline)")

        let kaiser = DSPComboCopy.make(snap(prototype: .kaiser))
        #expect(kaiser.headline.contains("Kaiser"), "\(kaiser.joined)")
        #expect(kaiser.joined.contains("deeper stopband"), "\(kaiser.joined)")
    }

    @Test func dSPSetupLiveHidesInactiveKnobs() {
        let off = DSPSetupLive.evaluate(enabled: false, phase: .minimum, convolve: .polyphase, multiplier: 4)
        #expect(!(off.kernel))
        #expect(!(off.passband))
        #expect(!(off.prototype))
        #expect(!(off.phaseMath))
        #expect(!(off.split))
        #expect(!(off.showStructure))
        #expect(!(off.showFilter))
        #expect(!(off.showHybrid))

        let min = DSPSetupLive.evaluate(enabled: true, phase: .minimum, convolve: .polyphase, multiplier: 4)
        #expect(min.kernel)
        #expect(min.passband)
        #expect(min.prototype)
        #expect(!(min.phaseMath))
        #expect(!(min.split))
        #expect(min.showStructure)
        #expect(min.showFilter)
        #expect(min.showHybrid)

        let intermediate = DSPSetupLive.evaluate(enabled: true, phase: .intermediate, convolve: .polyphase, multiplier: 4)
        #expect(intermediate.phaseMath)

        let half = DSPSetupLive.evaluate(enabled: true, phase: .minimum, convolve: .halfband, multiplier: 4)
        #expect(!(half.kernel))
        #expect(!(half.passband))
        #expect(half.prototype)
        #expect(!(half.phaseMath))
        #expect(half.showStructure)

        let apod = DSPSetupLive.evaluate(enabled: true, phase: .apodizing, convolve: .polyphase, multiplier: 4)
        #expect(apod.kernel)
        #expect(!(apod.passband))
        #expect(!(apod.prototype))

        let hybrid = DSPSetupLive.evaluate(enabled: true, phase: .hybridTransient, convolve: .spectralMix, multiplier: 4)
        #expect(hybrid.kernel)
        #expect(hybrid.split)
        #expect(hybrid.showHybrid)
        #expect(hybrid.showStructure)

        let bands = DSPSetupLive.evaluate(enabled: true, phase: .hybridBands, convolve: .polyphase, multiplier: 4)
        #expect(bands.split)
        #expect(!(bands.showStructure))
    }
}
