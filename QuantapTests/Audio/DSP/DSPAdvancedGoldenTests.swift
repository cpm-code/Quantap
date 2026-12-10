import Foundation
@testable import Quantap
import XCTest

/// Goldens for Kaiser, Remez/WLS, cepstral lifter, HPSS, spectral mix, halfband, and bandwidth mix.
final class DSPAdvancedGoldenTests: XCTestCase {
    func testDSPControlLabelsKeepPlainEnglishAndTechnicalNames() {
        XCTAssertTrue(DSPPhase.hybridTransient.hearingPickerLabel.contains("Hybrid: transients"))
        XCTAssertTrue(DSPPhase.hybridTransient.hearingPickerLabel.contains("Tones later"))
        XCTAssertTrue(DSPPhase.gaussian.hearingPickerLabel.contains("Gaussian"))
        XCTAssertTrue(DSPPassband.brickWall.hearingPickerLabel.contains("brick-wall"))
        XCTAssertTrue(DSPPrototype.kaiser.hearingPickerLabel.contains("Kaiser"))
        XCTAssertTrue(DSPPhaseMath.soxLerp.hearingPickerLabel.contains("SoX"))
        XCTAssertTrue(DSPHybridSplit.complementary.hearingPickerLabel.contains("envelope"))
        XCTAssertTrue(DSPConvolve.polyphase.hearingPickerLabel.lowercased().contains("polyphase"))
        XCTAssertTrue(DSPConvolve.bandwidthMix.hearingPickerLabel.contains("transient bandwidth"))
        XCTAssertTrue(DSPConvolve.spectralMix.hearingPickerLabel.contains("spectral mix"))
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
        XCTAssertEqual(snap.delayRemainingSeconds, 0)
        snap = snap.withLiveDelay(remaining: 0.4)
        XCTAssertEqual(snap.delayRemainingSeconds, 0.4, accuracy: 0.0001)
    }

    func testDefaultKnobsMatchHistoricalEngine() {
        XCTAssertEqual(DSPPrototype.default, .hann)
        XCTAssertEqual(DSPPhaseMath.default, .soxLerp)
        XCTAssertEqual(DSPHybridSplit.default, .complementary)
        XCTAssertEqual(DSPConvolve.default, .polyphase)
        XCTAssertEqual(DSPPrototype.allCases.count, 3)
        XCTAssertEqual(DSPPhaseMath.allCases.count, 2)
        XCTAssertEqual(DSPConvolve.allCases.count, 4)
        XCTAssertEqual(DSPHybridSplit.allCases.count, 2)
        XCTAssertFalse(DSPConvolve.bandwidthMix.pickerLabel.isEmpty)
        XCTAssertTrue(DSPConvolve.bandwidthMix.appliesBandwidthMix(phase: .minimum, multiplier: 4))
        XCTAssertFalse(DSPConvolve.bandwidthMix.appliesBandwidthMix(phase: .hybridTransient, multiplier: 4))
        XCTAssertFalse(DSPConvolve.bandwidthMix.appliesBandwidthMix(phase: .minimum, multiplier: 1))
        XCTAssertTrue(DSPConvolve.polyphase.showsSoloDelta(phase: .hybridBands, multiplier: 4))
        XCTAssertTrue(DSPConvolve.bandwidthMix.showsSoloDelta(phase: .linear, multiplier: 4))
        XCTAssertFalse(DSPConvolve.halfband.showsSoloDelta(phase: .minimum, multiplier: 4))
        XCTAssertEqual(DSPCompatible.allowedConvolves(for: .hybridBands), [.polyphase])
        XCTAssertEqual(DSPCompatible.allowedConvolves(for: .hybridTransient), [.polyphase, .spectralMix])
        XCTAssertEqual(DSPCompatible.allowedConvolves(for: .minimum), [.polyphase, .halfband, .bandwidthMix])
        XCTAssertEqual(DSPCompatible.clampConvolve(.halfband, phase: .hybridTransient), .polyphase)
        XCTAssertEqual(DSPCompatible.clampConvolve(.bandwidthMix, phase: .hybridBands), .polyphase)
        XCTAssertEqual(DSPCompatible.clampConvolve(.spectralMix, phase: .minimum), .polyphase)
        XCTAssertEqual(DSPCompatible.clampConvolve(.spectralMix, phase: .hybridTransient), .spectralMix)
        XCTAssertEqual(DSPCompatible.clampConvolve(.bandwidthMix, phase: .gaussian), .bandwidthMix)
        for config in DSPUserConfig.factory {
            XCTAssertTrue(DSPCompatible.allows(config.convolve, phase: config.phase), config.name)
        }
        for phase in DSPPhase.allCases {
            XCTAssertEqual(DSPCompatible.allowedConvolves(for: phase).first, .polyphase)
            for conv in DSPConvolve.allCases {
                let clamped = DSPCompatible.clampConvolve(conv, phase: phase)
                XCTAssertTrue(DSPCompatible.allows(clamped, phase: phase), "\(phase) \(conv)")
            }
        }
    }

    func testDSPComboCopyFollowsLiveKnobs() {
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
        XCTAssertTrue(off.headline.contains("Bypass"), off.joined)
        XCTAssertTrue(off.joined.contains("packed bits"), off.joined)
        XCTAssertTrue(off.joined.contains("Parked combination"), off.joined)
        XCTAssertTrue(off.joined.contains("tracks Music"), off.joined)

        let min = DSPComboCopy.make(snap())
        XCTAssertTrue(min.headline.contains("4×"), min.joined)
        XCTAssertTrue(min.headline.contains("min-phase"), min.joined)
        XCTAssertTrue(min.joined.contains("brick-wall"), min.joined)
        XCTAssertFalse(min.joined.contains("Imaging is on"), min.joined)
        XCTAssertFalse(min.joined.contains("Solo delta is on"), min.joined)

        let linearImg = DSPComboCopy.make(snap(
            phase: .linear,
            allowImaging: true,
            delaySeconds: 1.5
        ))
        XCTAssertTrue(linearImg.joined.contains("Imaging is on"), linearImg.joined)
        XCTAssertTrue(linearImg.joined.contains("first image"), linearImg.joined)
        XCTAssertTrue(linearImg.joined.contains("N/2"), linearImg.joined)
        XCTAssertFalse(linearImg.joined.contains("tracks Music"), linearImg.joined)

        let soxImg = DSPComboCopy.make(snap(passband: .sox, allowImaging: true))
        XCTAssertTrue(soxImg.joined.contains("95%"), soxImg.joined)
        XCTAssertTrue(soxImg.joined.contains("centered between"), soxImg.joined)

        let apod = DSPComboCopy.make(snap(phase: .apodizing, passband: .steep, allowImaging: true))
        XCTAssertTrue(apod.joined.contains("90%"), apod.joined)
        XCTAssertTrue(apod.joined.contains("do not apply"), apod.joined)
        XCTAssertFalse(apod.joined.contains("99%"), apod.joined)
        XCTAssertFalse(apod.joined.contains("Imaging is on"), apod.joined)

        let half = DSPComboCopy.make(snap(phase: .minimum, convolve: .halfband))
        XCTAssertTrue(half.headline.contains("halfband"), half.joined)
        XCTAssertTrue(half.joined.contains("Kernel phase does not apply"), half.joined)
        XCTAssertFalse(half.joined.contains("tracks Music"), half.joined)

        let bwSame = DSPComboCopy.make(snap(
            phase: .linear,
            passband: .relaxed,
            convolve: .bandwidthMix
        ))
        XCTAssertTrue(bwSame.joined.contains("both kernels match"), bwSame.joined)
        XCTAssertTrue(bwSame.joined.contains("Kernel phase does not apply"), bwSame.joined)

        let bwSplit = DSPComboCopy.make(snap(
            phase: .linear,
            passband: .brickWall,
            convolve: .bandwidthMix,
            soloDelta: true
        ))
        XCTAssertTrue(bwSplit.joined.contains("Tones use the Passband cutoff"), bwSplit.joined)
        XCTAssertTrue(bwSplit.joined.contains("Solo delta is on"), bwSplit.joined)

        let cep = DSPComboCopy.make(snap(phase: .intermediate, phaseMath: .cepstral))
        XCTAssertTrue(cep.joined.contains("cepstral lifter"), cep.joined)
        let lerp = DSPComboCopy.make(snap(phase: .intermediate, phaseMath: .soxLerp))
        XCTAssertTrue(lerp.joined.contains("half-blend"), lerp.joined)
        XCTAssertFalse(lerp.joined.contains("cepstral lifter"), lerp.joined)

        let mix = DSPComboCopy.make(snap(
            phase: .hybridTransient,
            hybridSplit: .hpss,
            convolve: .spectralMix
        ))
        XCTAssertTrue(mix.headline.contains("spectral mix"), mix.joined)
        XCTAssertTrue(mix.joined.contains("one Source FFT"), mix.joined)
        XCTAssertTrue(mix.joined.contains("HPSS"), mix.joined)

        let auto = DSPComboCopy.make(snap(multiplierMode: .auto, multiplier: 8))
        XCTAssertTrue(auto.headline.contains("Auto 8×"), auto.joined)

        let unity = DSPComboCopy.make(snap(multiplier: 1))
        XCTAssertTrue(unity.joined.contains("no upsample") || unity.headline.contains("1×"), unity.joined)
        XCTAssertTrue(unity.joined.contains("upsampler bypassed"), unity.joined)
        XCTAssertTrue(unity.joined.contains("source rate"), unity.joined)
        XCTAssertFalse(unity.joined.contains("DSP stays off"), unity.joined)
        XCTAssertFalse(unity.headline.contains("HP-TPDF"), unity.headline)

        let twoX = DSPComboCopy.make(snap(multiplier: 2))
        XCTAssertTrue(twoX.headline.contains("HP-TPDF"), twoX.headline)
        XCTAssertFalse(twoX.headline.contains("HP-TPDF+NS"), twoX.headline)
        XCTAssertTrue(twoX.joined.contains("no noise shaping"), twoX.joined)

        let fourX = DSPComboCopy.make(snap(multiplier: 4))
        XCTAssertTrue(fourX.headline.contains("HP-TPDF+NS"), fourX.headline)
        XCTAssertTrue(fourX.joined.contains("1st-order noise shaping"), fourX.joined)

        let eightX = DSPComboCopy.make(snap(multiplier: 8))
        XCTAssertTrue(eightX.headline.contains("HP-TPDF+NS"), eightX.headline)
        let sixteenX = DSPComboCopy.make(snap(multiplier: 16))
        XCTAssertTrue(sixteenX.headline.contains("HP-TPDF+NS"), sixteenX.headline)

        let kaiser = DSPComboCopy.make(snap(prototype: .kaiser))
        XCTAssertTrue(kaiser.headline.contains("Kaiser"), kaiser.joined)
        XCTAssertTrue(kaiser.joined.contains("deeper stopband"), kaiser.joined)
    }

    func testDSPSetupLiveHidesInactiveKnobs() {
        let off = DSPSetupLive.evaluate(enabled: false, phase: .minimum, convolve: .polyphase, multiplier: 4)
        XCTAssertFalse(off.kernel)
        XCTAssertFalse(off.passband)
        XCTAssertFalse(off.prototype)
        XCTAssertFalse(off.phaseMath)
        XCTAssertFalse(off.split)
        XCTAssertFalse(off.showStructure)
        XCTAssertFalse(off.showFilter)
        XCTAssertFalse(off.showHybrid)

        let min = DSPSetupLive.evaluate(enabled: true, phase: .minimum, convolve: .polyphase, multiplier: 4)
        XCTAssertTrue(min.kernel)
        XCTAssertTrue(min.passband)
        XCTAssertTrue(min.prototype)
        XCTAssertFalse(min.phaseMath)
        XCTAssertFalse(min.split)
        XCTAssertTrue(min.showStructure)
        XCTAssertTrue(min.showFilter)
        XCTAssertTrue(min.showHybrid)

        let intermediate = DSPSetupLive.evaluate(enabled: true, phase: .intermediate, convolve: .polyphase, multiplier: 4)
        XCTAssertTrue(intermediate.phaseMath)

        let half = DSPSetupLive.evaluate(enabled: true, phase: .minimum, convolve: .halfband, multiplier: 4)
        XCTAssertFalse(half.kernel)
        XCTAssertFalse(half.passband)
        XCTAssertTrue(half.prototype)
        XCTAssertFalse(half.phaseMath)
        XCTAssertTrue(half.showStructure)

        let apod = DSPSetupLive.evaluate(enabled: true, phase: .apodizing, convolve: .polyphase, multiplier: 4)
        XCTAssertTrue(apod.kernel)
        XCTAssertFalse(apod.passband)
        XCTAssertFalse(apod.prototype)

        let hybrid = DSPSetupLive.evaluate(enabled: true, phase: .hybridTransient, convolve: .spectralMix, multiplier: 4)
        XCTAssertTrue(hybrid.kernel)
        XCTAssertTrue(hybrid.split)
        XCTAssertTrue(hybrid.showHybrid)
        XCTAssertTrue(hybrid.showStructure)

        let bands = DSPSetupLive.evaluate(enabled: true, phase: .hybridBands, convolve: .polyphase, multiplier: 4)
        XCTAssertTrue(bands.split)
        XCTAssertFalse(bands.showStructure)
    }
}
