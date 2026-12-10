@testable import Quantap
import XCTest

extension DSPSettingsTests {
    func testApplyingEveryFactoryPresetAndMismatchOnEachPicker() {
        var live = DSPSettings.default
        live.upsampleMultiplier = 16
        live.dspDither = .hpTPDF
        live.limitCeiling = .tight
        XCTAssertFalse(DSPUserConfig.factory.isEmpty)
        for preset in DSPUserConfig.factory {
            let next = live.applying(preset: preset)
            XCTAssertTrue(next.matchesPreset(preset), preset.name)
            XCTAssertEqual(next.upsampleMultiplier, 16, preset.name)
            XCTAssertEqual(next.dspDither, .hpTPDF, preset.name)
            XCTAssertEqual(next.limitCeiling, .tight, preset.name)
            XCTAssertTrue(next.isUpsamplingEnabled)
        }

        let night = DSPUserConfig.make(taps: DSPSincKernel.TapLength.k16)
        let matched = DSPSettings.default.applying(preset: night)
        XCTAssertTrue(matched.matchesPreset(night))
        var enabled = matched
        enabled.isUpsamplingEnabled = false
        XCTAssertFalse(enabled.matchesPreset(night))
        var mode = matched
        mode.upsampleMultiplierMode = .auto
        XCTAssertFalse(mode.matchesPreset(night))
        var taps = matched
        taps.upsampleFilterLength = DSPSincKernel.TapLength.k64
        XCTAssertFalse(taps.matchesPreset(night))
        var phase = matched
        phase.dspPhase = .linear
        XCTAssertFalse(phase.matchesPreset(night))
        var passband = matched
        passband.dspPassband = .brickWall
        XCTAssertFalse(passband.matchesPreset(night))
        var imaging = matched
        imaging.dspAllowImaging = true
        XCTAssertFalse(imaging.matchesPreset(night))
        var prototype = matched
        prototype.advanced.prototype = .kaiser
        XCTAssertFalse(prototype.matchesPreset(night))
        var math = matched
        math.advanced.phaseMath = .cepstral
        XCTAssertFalse(math.matchesPreset(night))
        var split = matched
        split.advanced.hybridSplit = .hpss
        XCTAssertFalse(split.matchesPreset(night))
        var conv = matched
        conv.advanced.convolve = .bandwidthMix
        XCTAssertFalse(conv.matchesPreset(night))
        var liveOnly = matched
        liveOnly.upsampleMultiplier = 16
        liveOnly.dspDither = .truncate
        liveOnly.dspSoloDelta = true
        liveOnly.limitCeiling = .dacMargin
        XCTAssertTrue(liveOnly.matchesPreset(night), "L / dither / solo / ceiling are not preset fields")
    }

    @MainActor
    func testEngineApplyCopiesEveryKnobAndLeavesModeOffTheEngine() {
        let session = makeSession()
        var settings = DSPSettings.default
        settings.isUpsamplingEnabled = true
        settings.upsampleMultiplierMode = .times16
        settings.upsampleMultiplier = 16
        settings.upsampleFilterLength = DSPSincKernel.TapLength.k32
        settings.dspPhase = .gaussian
        settings.dspPassband = .relaxed
        settings.dspAllowImaging = true
        settings.dspSoloDelta = true
        settings.dspDither = .hpTPDF
        settings.advanced = DSPAdvancedKnobs(
            prototype: .kaiser,
            phaseMath: .cepstral,
            hybridSplit: .hpss,
            convolve: .polyphase
        )
        settings.limitCeiling = .dacMargin

        let kind = session.captureModel.tapPayloadKind
        let handoff = session.captureModel.tapHandoff
        let tone = session.dsp.dspTone
        let bypass = session.dspAB.dspABBypass

        session.applyDSPSettings(settings)

        XCTAssertTrue(settings.clamped() == session.dspSettings)
        XCTAssertTrue(session.dsp.isUpsamplingEnabled)
        XCTAssertEqual(session.dsp.upsampleMultiplier, 16)
        XCTAssertEqual(session.dsp.upsampleFilterLength, DSPSincKernel.TapLength.k32)
        XCTAssertEqual(session.dsp.dspPhase, .gaussian)
        XCTAssertEqual(session.dsp.dspPassband, .relaxed)
        XCTAssertTrue(session.dsp.dspAllowImaging)
        XCTAssertFalse(session.dsp.dspSoloDelta, "gaussian polyphase clamps solo off")
        XCTAssertEqual(session.dsp.dspDither, .hpTPDF)
        XCTAssertEqual(session.dsp.dspPrototype, .kaiser)
        XCTAssertEqual(session.dsp.dspPhaseMath, .cepstral)
        XCTAssertEqual(session.dsp.dspHybridSplit, .hpss)
        XCTAssertEqual(session.dsp.dspConvolve, .polyphase)
        XCTAssertEqual(session.dsp.dspLimitCeiling.db, DSPLimitCeiling.dacMargin.db, accuracy: 1e-12)
        XCTAssertEqual(session.captureModel.tapPayloadKind, kind)
        XCTAssertEqual(session.captureModel.tapHandoff, handoff)
        XCTAssertEqual(session.dsp.dspTone, tone)
        XCTAssertEqual(session.dspAB.dspABBypass, bypass)
    }

    @MainActor
    func testEngineApplyDefaultUnifiesLeftoverDesignLAndSkipsCeilingPending() {
        let session = makeSession()
        XCTAssertEqual(session.dsp.dspLimitCeiling.db, DSPLimitCeiling.default.db, accuracy: 1e-12)
        session.applyDSPSettings(.default)
        XCTAssertEqual(session.dsp.upsampleMultiplier, 1)
        XCTAssertFalse(session.dsp.isUpsamplingEnabled)
        XCTAssertEqual(session.dsp.dspPhase, .hybridTransient)
        XCTAssertEqual(session.dsp.dspPrototype, .kaiser)
        XCTAssertEqual(session.dsp.dspHybridSplit, .hpss)
        XCTAssertEqual(session.dsp.dspConvolve, .spectralMix)
        XCTAssertTrue(DSPSettings.default.clamped() == session.dspSettings)
        session.applyDSPSettings(.default)
    }

    @MainActor
    func testEngineApplyClampsDirtySnapshotAndIsIdempotent() {
        let session = makeSession()
        var dirty = DSPSettings.default
        dirty.isUpsamplingEnabled = true
        dirty.upsampleMultiplier = 0
        dirty.upsampleFilterLength = 2_000_000
        dirty.dspPhase = .hybridBands
        dirty.advanced.convolve = .halfband
        dirty.dspSoloDelta = true
        dirty.limitCeiling = .tight
        session.applyDSPSettings(dirty)
        let want = dirty.clamped()
        XCTAssertTrue(want.clamped() == session.dspSettings)
        XCTAssertEqual(session.dsp.upsampleMultiplier, 1)
        XCTAssertEqual(session.dsp.upsampleFilterLength, DSPSincKernel.TapLength.k1M)
        XCTAssertEqual(session.dsp.dspConvolve, .polyphase)
        XCTAssertTrue(session.dsp.dspSoloDelta, "hybridBands is dual-path — solo stays")
        XCTAssertTrue(want.dspSoloDelta)
        session.applyDSPSettings(want)
        XCTAssertTrue(want.clamped() == session.dspSettings)
    }

    @MainActor
    func testEngineApplyEveryCeilingThenUnchangedSkipAndEveryDither() {
        for ceiling in DSPLimitCeiling.allCases {
            let session = makeSession()
            var settings = DSPSettings.default
            settings.limitCeiling = ceiling
            session.applyDSPSettings(settings)
            XCTAssertEqual(session.dsp.dspLimitCeiling.db, ceiling.db, accuracy: 1e-12)
            session.applyDSPSettings(settings)
        }
        let session = makeSession()
        for dither in DSPDither.allCases {
            var settings = DSPSettings.default
            settings.dspDither = dither
            settings.limitCeiling = .dacMargin
            session.applyDSPSettings(settings)
            XCTAssertEqual(session.dsp.dspDither, dither)
        }
        for enabled in [false, true] {
            for L in [1, 2, 4, 8, 16] {
                var settings = DSPSettings.default
                settings.isUpsamplingEnabled = enabled
                settings.upsampleMultiplier = L
                session.applyDSPSettings(settings)
                XCTAssertEqual(session.dsp.isUpsamplingEnabled, enabled)
                XCTAssertEqual(session.dsp.upsampleMultiplier, L)
            }
        }
    }

    @MainActor
    func testMatchesEngineFailsWhenAnyEngineKnobDrifts() {
        let session = makeSession()
        var settings = DSPSettings.default
        settings.isUpsamplingEnabled = true
        settings.upsampleMultiplier = 4
        settings.upsampleFilterLength = DSPSincKernel.TapLength.k64
        settings.dspPhase = .minimum
        settings.dspPassband = .steep
        settings.dspAllowImaging = true
        settings.dspDither = .tpdf
        settings.advanced.prototype = .remez
        settings.limitCeiling = .tight
        session.applyDSPSettings(settings)
        XCTAssertTrue(settings.clamped() == session.dspSettings)
        session.dsp.isUpsamplingEnabled = false
        XCTAssertFalse(settings.clamped() == session.dspSettings)
        session.applyDSPSettings(settings)
        session.dsp.upsampleMultiplier = 8
        XCTAssertFalse(settings.clamped() == session.dspSettings)
        session.applyDSPSettings(settings)
        session.dsp.upsampleFilterLength = DSPSincKernel.TapLength.k16
        XCTAssertFalse(settings.clamped() == session.dspSettings)
        session.applyDSPSettings(settings)
        session.dsp.dspPhase = .linear
        XCTAssertFalse(settings.clamped() == session.dspSettings)
        session.applyDSPSettings(settings)
        session.dsp.dspPassband = .brickWall
        XCTAssertFalse(settings.clamped() == session.dspSettings)
        session.applyDSPSettings(settings)
        session.dsp.dspAllowImaging = false
        XCTAssertFalse(settings.clamped() == session.dspSettings)
        session.applyDSPSettings(settings)
        session.dsp.dspDither = .truncate
        XCTAssertFalse(settings.clamped() == session.dspSettings)
        session.applyDSPSettings(settings)
        session.dsp.dspPrototype = .hann
        XCTAssertFalse(settings.clamped() == session.dspSettings)
        session.applyDSPSettings(settings)
        session.dsp.dspLimitCeiling = .dacMargin
        XCTAssertFalse(settings.clamped() == session.dspSettings)
        session.applyDSPSettings(settings)
        session.dsp.dspSoloDelta = true
        XCTAssertFalse(settings.clamped() == session.dspSettings)
        session.applyDSPSettings(settings)
        session.dsp.dspPhaseMath = .cepstral
        XCTAssertFalse(settings.clamped() == session.dspSettings)
        session.applyDSPSettings(settings)
        session.dsp.dspHybridSplit = .complementary
        XCTAssertFalse(settings.clamped() == session.dspSettings)
        session.applyDSPSettings(settings)
        session.dsp.dspConvolve = .halfband
        XCTAssertFalse(settings.clamped() == session.dspSettings)
    }

    @MainActor
    func testSessionSettingsCarryMultiplierMode() {
        let session = makeSession()
        var auto = DSPSettings.default
        auto.upsampleMultiplier = 4
        auto.upsampleMultiplierMode = .auto
        session.applyDSPSettings(auto)
        XCTAssertTrue(auto.clamped() == session.dspSettings)
        var manual = auto
        manual.upsampleMultiplierMode = .times4
        XCTAssertNotEqual(auto, manual)
        XCTAssertFalse(manual.clamped() == session.dspSettings, "session settings carry multiplier mode")
        var times2 = auto
        times2.upsampleMultiplierMode = .times2
        times2.upsampleMultiplier = 2
        XCTAssertFalse(times2.clamped() == session.dspSettings)
    }

    @MainActor
    func testEngineApplyEveryPassbandPrototypePhaseMathSplitAndTapLength() {
        let session = makeSession()
        for passband in DSPPassband.allCases {
            var settings = DSPSettings.default
            settings.dspPassband = passband
            session.applyDSPSettings(settings)
            XCTAssertEqual(session.dsp.dspPassband, passband)
        }
        for prototype in DSPPrototype.allCases {
            var settings = DSPSettings.default
            settings.advanced.prototype = prototype
            session.applyDSPSettings(settings)
            XCTAssertEqual(session.dsp.dspPrototype, prototype)
        }
        for math in DSPPhaseMath.allCases {
            var settings = DSPSettings.default
            settings.advanced.phaseMath = math
            session.applyDSPSettings(settings)
            XCTAssertEqual(session.dsp.dspPhaseMath, math)
        }
        for split in DSPHybridSplit.allCases {
            var settings = DSPSettings.default
            settings.advanced.hybridSplit = split
            session.applyDSPSettings(settings)
            XCTAssertEqual(session.dsp.dspHybridSplit, split)
        }
        for taps in DSPSincKernel.TapLength.allowed {
            var settings = DSPSettings.default
            settings.upsampleFilterLength = taps
            session.applyDSPSettings(settings)
            XCTAssertEqual(session.dsp.upsampleFilterLength, taps)
        }
        for phase in DSPPhase.allCases {
            var settings = DSPSettings.default
            settings.dspPhase = phase
            session.applyDSPSettings(settings)
            XCTAssertEqual(session.dsp.dspPhase, phase)
        }
        for convolve in DSPConvolve.allCases {
            var settings = DSPSettings.default
            settings.dspPhase = .minimum
            settings.advanced.convolve = convolve
            session.applyDSPSettings(settings)
            XCTAssertEqual(session.dsp.dspConvolve, DSPCompatible.clampConvolve(convolve, phase: .minimum))
        }
        for imaging in [false, true] {
            var settings = DSPSettings.default
            settings.dspAllowImaging = imaging
            session.applyDSPSettings(settings)
            XCTAssertEqual(session.dsp.dspAllowImaging, imaging)
        }
    }

    @MainActor
    func makeSession() -> StreamSession {
        StreamSession(preview: .idle)
    }
}

extension DSPSettingsTests {
    func testEveryDitherPassbandPrototypePhaseMathSplitRoundTrip() {
        for dither in DSPDither.allCases {
            var settings = DSPSettings.default
            settings.dspDither = dither
            XCTAssertEqual(settings.clamped().dspDither, dither)
        }
        for passband in DSPPassband.allCases {
            var settings = DSPSettings.default
            settings.dspPassband = passband
            XCTAssertEqual(settings.clamped().dspPassband, passband)
        }
        for prototype in DSPPrototype.allCases {
            var settings = DSPSettings.default
            settings.advanced.prototype = prototype
            XCTAssertEqual(settings.clamped().advanced.prototype, prototype)
        }
        for math in DSPPhaseMath.allCases {
            var settings = DSPSettings.default
            settings.advanced.phaseMath = math
            XCTAssertEqual(settings.clamped().advanced.phaseMath, math)
        }
        for split in DSPHybridSplit.allCases {
            var settings = DSPSettings.default
            settings.advanced.hybridSplit = split
            XCTAssertEqual(settings.clamped().advanced.hybridSplit, split)
        }
        for imaging in [false, true] {
            var settings = DSPSettings.default
            settings.dspAllowImaging = imaging
            XCTAssertEqual(settings.clamped().dspAllowImaging, imaging)
        }
        for enabled in [false, true] {
            var settings = DSPSettings.default
            settings.isUpsamplingEnabled = enabled
            XCTAssertEqual(settings.clamped().isUpsamplingEnabled, enabled)
        }
    }

    func testEquatableDiffersOnEveryStoredField() {
        let labels = Mirror(reflecting: DSPSettings.default).children.compactMap(\.label)
        let mutations: [String: (inout DSPSettings) -> Void] = [
            "isUpsamplingEnabled": { $0.isUpsamplingEnabled.toggle() },
            "upsampleMultiplierMode": { $0.upsampleMultiplierMode = .times4 },
            "upsampleMultiplier": { $0.upsampleMultiplier = 4 },
            "upsampleFilterLength": { $0.upsampleFilterLength = DSPSincKernel.TapLength.k16 },
            "dspPhase": { $0.dspPhase = .linear },
            "dspPassband": { $0.dspPassband = .sox },
            "dspAllowImaging": { $0.dspAllowImaging = true },
            "dspSoloDelta": { $0.dspSoloDelta = true },
            "dspDither": { $0.dspDither = .truncate },
            "advanced": { $0.advanced.prototype = .hann },
            "limitCeiling": { $0.limitCeiling = .dacMargin },
        ]
        XCTAssertEqual(Set(labels), Set(mutations.keys), "new DSPSettings field needs an Equatable mutation")
        let baseline = DSPSettings.default
        for (name, mutate) in mutations {
            var next = baseline
            mutate(&next)
            XCTAssertNotEqual(next, baseline, name)
        }
        let advancedLabels = Mirror(reflecting: DSPAdvancedKnobs.default).children.compactMap(\.label)
        let advancedMutations: [String: (inout DSPAdvancedKnobs) -> Void] = [
            "prototype": { $0.prototype = .kaiser },
            "phaseMath": { $0.phaseMath = .cepstral },
            "hybridSplit": { $0.hybridSplit = .hpss },
            "convolve": { $0.convolve = .halfband },
        ]
        XCTAssertEqual(Set(advancedLabels), Set(advancedMutations.keys), "new DSPAdvancedKnobs field needs an Equatable mutation")
        for (name, mutate) in advancedMutations {
            var next = DSPAdvancedKnobs.default
            mutate(&next)
            XCTAssertNotEqual(next, DSPAdvancedKnobs.default, name)
        }
    }

    func testApplyingPresetPreservesLiveLDitherSoloCeilingWhenLegal() {
        var live = DSPSettings.default
        live.isUpsamplingEnabled = true
        live.upsampleMultiplierMode = .times2
        live.upsampleMultiplier = 8
        live.dspDither = .truncate
        live.dspSoloDelta = true
        live.limitCeiling = .tight
        live.dspPhase = .hybridTransient
        live.advanced.convolve = .spectralMix
        XCTAssertTrue(live.clamped().dspSoloDelta, "hybrid transients show solo")

        let preset = DSPUserConfig(
            id: UUID(),
            name: "Night",
            isUpsamplingEnabled: true,
            upsampleMultiplierMode: .times4,
            taps: DSPSincKernel.TapLength.k32,
            phase: .hybridTransient,
            passband: .steep,
            allowImaging: true,
            prototype: .remez,
            phaseMath: .cepstral,
            hybridSplit: .hpss,
            convolve: .spectralMix
        )
        let next = live.applying(preset: preset)
        XCTAssertTrue(next.matchesPreset(preset))
        XCTAssertEqual(next.upsampleMultiplier, 8)
        XCTAssertEqual(next.dspDither, .truncate)
        XCTAssertTrue(next.dspSoloDelta)
        XCTAssertEqual(next.limitCeiling, .tight)
        XCTAssertEqual(next.upsampleMultiplierMode, .times4)
        XCTAssertEqual(next.upsampleFilterLength, DSPSincKernel.TapLength.k32)
        XCTAssertEqual(next.dspPassband, .steep)
        XCTAssertTrue(next.dspAllowImaging)
        XCTAssertEqual(next.advanced.prototype, .remez)
        XCTAssertEqual(next.advanced.phaseMath, .cepstral)
        XCTAssertEqual(next.advanced.hybridSplit, .hpss)
    }

    func testApplyingPresetClampsIllegalConvolveAndSolo() {
        var live = DSPSettings.default
        live.upsampleMultiplier = 4
        live.dspSoloDelta = true
        live.dspDither = .rpdf
        live.limitCeiling = .dacMargin
        let preset = DSPUserConfig(
            id: UUID(),
            name: "Bands",
            isUpsamplingEnabled: true,
            upsampleMultiplierMode: DSPMultiplierMode.clamped(1),
            taps: 2_000_000,
            phase: .hybridBands,
            passband: .relaxed,
            allowImaging: false,
            convolve: .halfband
        )
        XCTAssertEqual(preset.upsampleMultiplierMode, .auto)
        let next = live.applying(preset: preset)
        XCTAssertEqual(next.advanced.convolve, .polyphase)
        XCTAssertTrue(next.dspSoloDelta, "hybridBands is dual-path — solo stays")
        XCTAssertEqual(next.upsampleFilterLength, DSPSincKernel.TapLength.k1M)
        XCTAssertEqual(next.upsampleMultiplierMode, .auto)
        XCTAssertEqual(next.upsampleMultiplier, 4)
        XCTAssertEqual(next.dspDither, .rpdf)
        XCTAssertEqual(next.limitCeiling, .dacMargin)
        XCTAssertTrue(next.matchesPreset(preset))
        var unclamped = next
        unclamped.upsampleFilterLength = 2_000_000
        unclamped.advanced.convolve = .halfband
        XCTAssertFalse(unclamped.matchesPreset(preset), "unclamped stored taps/convolve must still apply")

        var gaussianLive = live
        gaussianLive.dspSoloDelta = true
        let gaussian = DSPUserConfig.make(name: "Gauss", taps: DSPSincKernel.TapLength.k16, phase: .gaussian, passband: .brickWall)
        let gauss = gaussianLive.applying(preset: gaussian)
        XCTAssertFalse(gauss.dspSoloDelta, "single-path gaussian clamps solo off")
        XCTAssertEqual(gauss.upsampleMultiplier, 4)
        XCTAssertEqual(gauss.dspDither, .rpdf)
    }

    func testApplyingPresetAtUnresolvedLKeepsBandwidthMixSolo() {
        var live = DSPSettings.default
        live.upsampleMultiplier = 1
        live.dspSoloDelta = true
        live.dspDither = .truncate
        live.limitCeiling = .tight
        let preset = DSPUserConfig(
            id: UUID(),
            name: "BW",
            isUpsamplingEnabled: true,
            upsampleMultiplierMode: .auto,
            taps: DSPSincKernel.TapLength.default,
            phase: .minimum,
            passband: .brickWall,
            allowImaging: false,
            convolve: .bandwidthMix
        )
        let next = live.applying(preset: preset)
        XCTAssertEqual(next.upsampleMultiplier, 1)
        XCTAssertTrue(next.dspSoloDelta, "preset clamp must not use unresolved L=1")
        XCTAssertEqual(next.advanced.convolve, .bandwidthMix)
        XCTAssertEqual(next.dspDither, .truncate)
        XCTAssertEqual(next.limitCeiling, .tight)
        XCTAssertEqual(next.soloClampMultiplier, DSPLive.defaultMultiplier)
        XCTAssertTrue(next.matchesPreset(preset))
    }

    @MainActor
    func testApplyingPresetThenResolvingLiveLKeepsBandwidthMixSolo() {
        var live = DSPSettings.default
        live.upsampleMultiplier = 1
        live.dspSoloDelta = true
        live.dspDither = .truncate
        live.limitCeiling = .tight
        let preset = DSPUserConfig(
            id: UUID(),
            name: "BW",
            isUpsamplingEnabled: true,
            upsampleMultiplierMode: .auto,
            taps: DSPSincKernel.TapLength.k32,
            phase: .minimum,
            passband: .steep,
            allowImaging: false,
            convolve: .bandwidthMix
        )
        let applied = live.applying(preset: preset)
        XCTAssertEqual(applied.upsampleMultiplier, 1)
        XCTAssertTrue(applied.dspSoloDelta)
        XCTAssertEqual(applied.advanced.convolve, .bandwidthMix)
        var resolved = applied
        resolved.upsampleMultiplier = 4
        resolved = resolved.clamped()
        XCTAssertTrue(resolved.dspSoloDelta, "computeAndApply L must not drop preset solo")
        XCTAssertEqual(resolved.advanced.convolve, .bandwidthMix)
        XCTAssertEqual(resolved.dspDither, .truncate)
        XCTAssertEqual(resolved.limitCeiling, .tight)
        let session = StreamSession(preview: .idle)
        session.applyDSPSettings(applied)
        XCTAssertTrue(session.dsp.dspSoloDelta)
        session.applyDSPSettings(resolved)
        XCTAssertTrue(session.dsp.dspSoloDelta)
        XCTAssertEqual(session.dsp.upsampleMultiplier, 4)
        XCTAssertEqual(session.dsp.dspConvolve, .bandwidthMix)
    }

    func testKernelGuideSoloAtUnresolvedLMustNotForceHybridTransient() {
        var live = DSPSettings.default
        live.upsampleMultiplier = 1
        live.upsampleMultiplierMode = .auto
        live.dspPhase = .minimum
        live.advanced.convolve = .bandwidthMix
        live.dspSoloDelta = true
        XCTAssertFalse(
            live.advanced.convolve.showsSoloDelta(
                phase: live.dspPhase,
                multiplier: live.upsampleMultiplier
            ),
            "applied L=1 hides dual-path — Guide must not use it"
        )
        XCTAssertTrue(live.advanced.convolve.showsSoloDelta(phase: live.dspPhase, multiplier: live.soloClampMultiplier))
        let forced = live.applyingPhase(.hybridTransient)
        XCTAssertEqual(forced.advanced.convolve, .polyphase, "Guide setDSPPhase(.hybridTransient) would drop bandwidth-mix")
        XCTAssertNotEqual(forced.dspPhase, .minimum)
        XCTAssertTrue(live.applyingSoloDelta(true).dspSoloDelta)
        XCTAssertEqual(live.applyingSoloDelta(true).advanced.convolve, .bandwidthMix)
        XCTAssertEqual(live.applyingSoloDelta(true).dspPhase, .minimum)
        let enabled = live.enablingSoloDelta()
        XCTAssertTrue(enabled.dspSoloDelta)
        XCTAssertEqual(enabled.advanced.convolve, .bandwidthMix)
        XCTAssertEqual(enabled.dspPhase, .minimum)
    }

    func testEnablingSoloDeltaPicksHybridTransientOnlyOnSinglePath() {
        var poly = DSPSettings.default
        poly.upsampleMultiplier = 4
        poly.dspPhase = .gaussian
        poly.advanced.convolve = .polyphase
        poly.dspSoloDelta = false
        XCTAssertFalse(poly.advanced.convolve.showsSoloDelta(phase: poly.dspPhase, multiplier: poly.soloClampMultiplier))
        let picked = poly.enablingSoloDelta()
        XCTAssertEqual(picked.dspPhase, .hybridTransient)
        XCTAssertTrue(picked.dspSoloDelta)
        XCTAssertTrue(picked.advanced.convolve.showsSoloDelta(phase: picked.dspPhase, multiplier: picked.soloClampMultiplier))

        var bands = poly
        bands.dspPhase = .hybridBands
        XCTAssertTrue(bands.advanced.convolve.showsSoloDelta(phase: bands.dspPhase, multiplier: bands.soloClampMultiplier))
        let kept = bands.enablingSoloDelta()
        XCTAssertEqual(kept.dspPhase, .hybridBands)
        XCTAssertTrue(kept.dspSoloDelta)
        XCTAssertFalse(poly.applyingSoloDelta(false).dspSoloDelta)
        XCTAssertEqual(poly.applyingSoloDelta(false).dspPhase, .gaussian)
    }
}
