@testable import Quantap
import Testing

extension DSPSettingsTests {
    @Test func applyingEveryFactoryPresetAndMismatchOnEachPicker() {
        var live = DSPSettings.default
        live.upsampleMultiplier = 16
        live.dspDither = .hpTPDF
        live.limitCeiling = .tight
        #expect(!(DSPUserConfig.factory.isEmpty))
        for preset in DSPUserConfig.factory {
            let next = live.applying(preset: preset)
            #expect(next.matchesPreset(preset), "\(preset.name)")
            #expect(next.upsampleMultiplier == 16, "\(preset.name)")
            #expect(next.dspDither == .hpTPDF, "\(preset.name)")
            #expect(next.limitCeiling == .tight, "\(preset.name)")
            #expect(next.isUpsamplingEnabled)
        }

        if let bypass = DSPUserConfig.factory.first(where: { $0.name == "Bypass" }) {
            var bypassWithOtherParameters = live.applying(preset: bypass)
            bypassWithOtherParameters.dspPhase = .linear
            bypassWithOtherParameters.upsampleFilterLength = DSPSincKernel.TapLength.k64
            #expect(bypassWithOtherParameters.matchesPreset(bypass))
            bypassWithOtherParameters.isUpsamplingEnabled = false
            #expect(!(bypassWithOtherParameters.matchesPreset(bypass)))
            bypassWithOtherParameters.isUpsamplingEnabled = true
            bypassWithOtherParameters.upsampleMultiplierMode = .auto
            #expect(!(bypassWithOtherParameters.matchesPreset(bypass)))
        }

        let night = DSPUserConfig.make(taps: DSPSincKernel.TapLength.k16)
        let matched = DSPSettings.default.applying(preset: night)
        #expect(matched.matchesPreset(night))
        var enabled = matched
        enabled.isUpsamplingEnabled = false
        #expect(!(enabled.matchesPreset(night)))
        var mode = matched
        mode.upsampleMultiplierMode = .auto
        #expect(!(mode.matchesPreset(night)))
        var taps = matched
        taps.upsampleFilterLength = DSPSincKernel.TapLength.k64
        #expect(!(taps.matchesPreset(night)))
        var phase = matched
        phase.dspPhase = .linear
        #expect(!(phase.matchesPreset(night)))
        var passband = matched
        passband.dspPassband = .brickWall
        #expect(!(passband.matchesPreset(night)))
        var imaging = matched
        imaging.dspAllowImaging = true
        #expect(!(imaging.matchesPreset(night)))
        var prototype = matched
        prototype.advanced.prototype = .kaiser
        #expect(!(prototype.matchesPreset(night)))
        var math = matched
        math.advanced.phaseMath = .cepstral
        #expect(!(math.matchesPreset(night)))
        var split = matched
        split.advanced.hybridSplit = .hpss
        #expect(!(split.matchesPreset(night)))
        var conv = matched
        conv.advanced.convolve = .bandwidthMix
        #expect(!(conv.matchesPreset(night)))
        var liveOnly = matched
        liveOnly.upsampleMultiplier = 16
        liveOnly.dspDither = .truncate
        liveOnly.dspSoloDelta = true
        liveOnly.limitCeiling = .dacMargin
        #expect(liveOnly.matchesPreset(night), "L / dither / solo / ceiling are not preset fields")
    }

    @MainActor
    @Test func engineApplyCopiesEveryParameterAndLeavesModeOffTheEngine() {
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
        settings.advanced = DSPAdvancedParameters(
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

        #expect(settings.clamped() == session.dspSettings)
        #expect(session.dsp.isUpsamplingEnabled)
        #expect(session.dsp.upsampleMultiplier == 16)
        #expect(session.dsp.upsampleFilterLength == DSPSincKernel.TapLength.k32)
        #expect(session.dsp.dspPhase == .gaussian)
        #expect(session.dsp.dspPassband == .relaxed)
        #expect(session.dsp.dspAllowImaging)
        #expect(!(session.dsp.dspSoloDelta), "gaussian polyphase clamps solo off")
        #expect(session.dsp.dspDither == .hpTPDF)
        #expect(session.dsp.dspPrototype == .kaiser)
        #expect(session.dsp.dspPhaseMath == .cepstral)
        #expect(session.dsp.dspHybridSplit == .hpss)
        #expect(session.dsp.dspConvolve == .polyphase)
        #expect(abs((session.dsp.dspLimitCeiling.db) - (DSPLimitCeiling.dacMargin.db)) <= 1e-12)
        #expect(session.captureModel.tapPayloadKind == kind)
        #expect(session.captureModel.tapHandoff == handoff)
        #expect(session.dsp.dspTone == tone)
        #expect(session.dspAB.dspABBypass == bypass)
    }

    @MainActor
    @Test func engineApplyDefaultUnifiesLeftoverDesignLAndSkipsCeilingPending() {
        let session = makeSession()
        #expect(abs((session.dsp.dspLimitCeiling.db) - (DSPLimitCeiling.default.db)) <= 1e-12)
        session.applyDSPSettings(.default)
        #expect(session.dsp.upsampleMultiplier == 1)
        #expect(!(session.dsp.isUpsamplingEnabled))
        #expect(session.dsp.dspPhase == .hybridTransient)
        #expect(session.dsp.dspPrototype == .kaiser)
        #expect(session.dsp.dspHybridSplit == .hpss)
        #expect(session.dsp.dspConvolve == .spectralMix)
        #expect(DSPSettings.default.clamped() == session.dspSettings)
        session.applyDSPSettings(.default)
    }

    @MainActor
    @Test func engineApplyClampsDirtySnapshotAndIsIdempotent() {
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
        #expect(want.clamped() == session.dspSettings)
        #expect(session.dsp.upsampleMultiplier == 1)
        #expect(session.dsp.upsampleFilterLength == DSPSincKernel.TapLength.k1M)
        #expect(session.dsp.dspConvolve == .polyphase)
        #expect(session.dsp.dspSoloDelta, "hybridBands is dual-path — solo stays")
        #expect(want.dspSoloDelta)
        session.applyDSPSettings(want)
        #expect(want.clamped() == session.dspSettings)
    }

    @MainActor
    @Test func engineApplyEveryCeilingThenUnchangedSkipAndEveryDither() {
        for ceiling in DSPLimitCeiling.allCases {
            let session = makeSession()
            var settings = DSPSettings.default
            settings.limitCeiling = ceiling
            session.applyDSPSettings(settings)
            #expect(abs((session.dsp.dspLimitCeiling.db) - (ceiling.db)) <= 1e-12)
            session.applyDSPSettings(settings)
        }
        let session = makeSession()
        for dither in DSPDither.allCases {
            var settings = DSPSettings.default
            settings.dspDither = dither
            settings.limitCeiling = .dacMargin
            session.applyDSPSettings(settings)
            #expect(session.dsp.dspDither == dither)
        }
        for enabled in [false, true] {
            for L in [1, 2, 4, 8, 16] {
                var settings = DSPSettings.default
                settings.isUpsamplingEnabled = enabled
                settings.upsampleMultiplier = L
                session.applyDSPSettings(settings)
                #expect(session.dsp.isUpsamplingEnabled == enabled)
                #expect(session.dsp.upsampleMultiplier == L)
            }
        }
    }

    @MainActor
    @Test func matchesEngineFailsWhenAnyEngineParameterDrifts() {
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
        #expect(settings.clamped() == session.dspSettings)
        session.dsp.setIsUpsamplingEnabled(false)
        #expect(!(settings.clamped() == session.dspSettings))
        session.applyDSPSettings(settings)
        session.dsp.setUpsampleMultiplier(8)
        #expect(!(settings.clamped() == session.dspSettings))
        session.applyDSPSettings(settings)
        session.dsp.upsampleFilterLength = DSPSincKernel.TapLength.k16
        #expect(!(settings.clamped() == session.dspSettings))
        session.applyDSPSettings(settings)
        session.dsp.dspPhase = .linear
        #expect(!(settings.clamped() == session.dspSettings))
        session.applyDSPSettings(settings)
        session.dsp.dspPassband = .brickWall
        #expect(!(settings.clamped() == session.dspSettings))
        session.applyDSPSettings(settings)
        session.dsp.dspAllowImaging = false
        #expect(!(settings.clamped() == session.dspSettings))
        session.applyDSPSettings(settings)
        session.dsp.dspDither = .truncate
        #expect(!(settings.clamped() == session.dspSettings))
        session.applyDSPSettings(settings)
        session.dsp.dspPrototype = .hann
        #expect(!(settings.clamped() == session.dspSettings))
        session.applyDSPSettings(settings)
        session.dsp.dspLimitCeiling = .dacMargin
        #expect(!(settings.clamped() == session.dspSettings))
        session.applyDSPSettings(settings)
        session.dsp.dspSoloDelta = true
        #expect(!(settings.clamped() == session.dspSettings))
        session.applyDSPSettings(settings)
        session.dsp.dspPhaseMath = .cepstral
        #expect(!(settings.clamped() == session.dspSettings))
        session.applyDSPSettings(settings)
        session.dsp.dspHybridSplit = .complementary
        #expect(!(settings.clamped() == session.dspSettings))
        session.applyDSPSettings(settings)
        session.dsp.dspConvolve = .halfband
        #expect(!(settings.clamped() == session.dspSettings))
    }

    @MainActor
    @Test func sessionSettingsCarryMultiplierMode() {
        let session = makeSession()
        var auto = DSPSettings.default
        auto.upsampleMultiplier = 4
        auto.upsampleMultiplierMode = .auto
        session.applyDSPSettings(auto)
        #expect(auto.clamped() == session.dspSettings)
        var manual = auto
        manual.upsampleMultiplierMode = .times4
        #expect(auto != manual)
        #expect(!(manual.clamped() == session.dspSettings), "session settings carry multiplier mode")
        var times2 = auto
        times2.upsampleMultiplierMode = .times2
        times2.upsampleMultiplier = 2
        #expect(!(times2.clamped() == session.dspSettings))
    }

    @MainActor
    @Test func engineApplyEveryPassbandPrototypePhaseMathSplitAndTapLength() {
        let session = makeSession()
        for passband in DSPPassband.allCases {
            var settings = DSPSettings.default
            settings.dspPassband = passband
            session.applyDSPSettings(settings)
            #expect(session.dsp.dspPassband == passband)
        }
        for prototype in DSPPrototype.allCases {
            var settings = DSPSettings.default
            settings.advanced.prototype = prototype
            session.applyDSPSettings(settings)
            #expect(session.dsp.dspPrototype == prototype)
        }
        for math in DSPPhaseMath.allCases {
            var settings = DSPSettings.default
            settings.advanced.phaseMath = math
            session.applyDSPSettings(settings)
            #expect(session.dsp.dspPhaseMath == math)
        }
        for split in DSPHybridSplit.allCases {
            var settings = DSPSettings.default
            settings.advanced.hybridSplit = split
            session.applyDSPSettings(settings)
            #expect(session.dsp.dspHybridSplit == split)
        }
        for taps in DSPSincKernel.TapLength.allowed {
            var settings = DSPSettings.default
            settings.upsampleFilterLength = taps
            session.applyDSPSettings(settings)
            #expect(session.dsp.upsampleFilterLength == taps)
        }
        for phase in DSPPhase.allCases {
            var settings = DSPSettings.default
            settings.dspPhase = phase
            session.applyDSPSettings(settings)
            #expect(session.dsp.dspPhase == phase)
        }
        for convolve in DSPConvolve.allCases {
            var settings = DSPSettings.default
            settings.dspPhase = .minimum
            settings.advanced.convolve = convolve
            session.applyDSPSettings(settings)
            #expect(session.dsp.dspConvolve == DSPCompatible.clampConvolve(convolve, phase: .minimum))
        }
        for imaging in [false, true] {
            var settings = DSPSettings.default
            settings.dspAllowImaging = imaging
            session.applyDSPSettings(settings)
            #expect(session.dsp.dspAllowImaging == imaging)
        }
    }

    @MainActor
    func makeSession() -> StreamSession {
        StreamSession(preview: .idle)
    }
}

extension DSPSettingsTests {
    @Test func everyDitherPassbandPrototypePhaseMathSplitRoundTrip() {
        for dither in DSPDither.allCases {
            var settings = DSPSettings.default
            settings.dspDither = dither
            #expect(settings.clamped().dspDither == dither)
        }
        for passband in DSPPassband.allCases {
            var settings = DSPSettings.default
            settings.dspPassband = passband
            #expect(settings.clamped().dspPassband == passband)
        }
        for prototype in DSPPrototype.allCases {
            var settings = DSPSettings.default
            settings.advanced.prototype = prototype
            #expect(settings.clamped().advanced.prototype == prototype)
        }
        for math in DSPPhaseMath.allCases {
            var settings = DSPSettings.default
            settings.advanced.phaseMath = math
            #expect(settings.clamped().advanced.phaseMath == math)
        }
        for split in DSPHybridSplit.allCases {
            var settings = DSPSettings.default
            settings.advanced.hybridSplit = split
            #expect(settings.clamped().advanced.hybridSplit == split)
        }
        for imaging in [false, true] {
            var settings = DSPSettings.default
            settings.dspAllowImaging = imaging
            #expect(settings.clamped().dspAllowImaging == imaging)
        }
        for enabled in [false, true] {
            var settings = DSPSettings.default
            settings.isUpsamplingEnabled = enabled
            #expect(settings.clamped().isUpsamplingEnabled == enabled)
        }
    }

    @Test func equatableDiffersOnEveryStoredField() {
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
        #expect(Set(labels) == Set(mutations.keys), "new DSPSettings field needs an Equatable mutation")
        let baseline = DSPSettings.default
        for (name, mutate) in mutations {
            var next = baseline
            mutate(&next)
            #expect(next != baseline, "\(name)")
        }
        let advancedLabels = Mirror(reflecting: DSPAdvancedParameters.default).children.compactMap(\.label)
        let advancedMutations: [String: (inout DSPAdvancedParameters) -> Void] = [
            "prototype": { $0.prototype = .kaiser },
            "phaseMath": { $0.phaseMath = .cepstral },
            "hybridSplit": { $0.hybridSplit = .hpss },
            "convolve": { $0.convolve = .halfband },
        ]
        #expect(Set(advancedLabels) == Set(advancedMutations.keys), "new DSPAdvancedParameters field needs an Equatable mutation")
        for (name, mutate) in advancedMutations {
            var next = DSPAdvancedParameters.default
            mutate(&next)
            #expect(next != DSPAdvancedParameters.default, "\(name)")
        }
    }

    @Test func applyingPresetPreservesLiveLDitherSoloCeilingWhenLegal() {
        var live = DSPSettings.default
        live.isUpsamplingEnabled = true
        live.upsampleMultiplierMode = .times2
        live.upsampleMultiplier = 8
        live.dspDither = .truncate
        live.dspSoloDelta = true
        live.limitCeiling = .tight
        live.dspPhase = .hybridTransient
        live.advanced.convolve = .spectralMix
        #expect(live.clamped().dspSoloDelta, "hybrid transients show solo")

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
        #expect(next.matchesPreset(preset))
        #expect(next.upsampleMultiplier == 8)
        #expect(next.dspDither == .truncate)
        #expect(next.dspSoloDelta)
        #expect(next.limitCeiling == .tight)
        #expect(next.upsampleMultiplierMode == .times4)
        #expect(next.upsampleFilterLength == DSPSincKernel.TapLength.k32)
        #expect(next.dspPassband == .steep)
        #expect(next.dspAllowImaging)
        #expect(next.advanced.prototype == .remez)
        #expect(next.advanced.phaseMath == .cepstral)
        #expect(next.advanced.hybridSplit == .hpss)
    }

    @Test func applyingPresetClampsIllegalConvolveAndSolo() {
        var live = DSPSettings.default
        live.upsampleMultiplier = 4
        live.dspSoloDelta = true
        live.dspDither = .rpdf
        live.limitCeiling = .dacMargin
        let preset = DSPUserConfig(
            id: UUID(),
            name: "Bands",
            isUpsamplingEnabled: true,
            upsampleMultiplierMode: DSPMultiplierMode.clamped(3),
            taps: 2_000_000,
            phase: .hybridBands,
            passband: .relaxed,
            allowImaging: false,
            convolve: .halfband
        )
        #expect(preset.upsampleMultiplierMode == .auto)
        let next = live.applying(preset: preset)
        #expect(next.advanced.convolve == .polyphase)
        #expect(next.dspSoloDelta, "hybridBands is dual-path — solo stays")
        #expect(next.upsampleFilterLength == DSPSincKernel.TapLength.k1M)
        #expect(next.upsampleMultiplierMode == .auto)
        #expect(next.upsampleMultiplier == 4)
        #expect(next.dspDither == .rpdf)
        #expect(next.limitCeiling == .dacMargin)
        #expect(next.matchesPreset(preset))
        var unclamped = next
        unclamped.upsampleFilterLength = 2_000_000
        unclamped.advanced.convolve = .halfband
        #expect(!(unclamped.matchesPreset(preset)), "unclamped stored taps/convolve must still apply")

        var gaussianLive = live
        gaussianLive.dspSoloDelta = true
        let gaussian = DSPUserConfig.make(name: "Gauss", taps: DSPSincKernel.TapLength.k16, phase: .gaussian, passband: .brickWall)
        let gauss = gaussianLive.applying(preset: gaussian)
        #expect(!(gauss.dspSoloDelta), "single-path gaussian clamps solo off")
        #expect(gauss.upsampleMultiplier == 4)
        #expect(gauss.dspDither == .rpdf)
    }

    @Test func applyingPresetAtUnresolvedLKeepsBandwidthMixSolo() {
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
        #expect(next.upsampleMultiplier == 1)
        #expect(next.dspSoloDelta, "preset clamp must not use unresolved L=1")
        #expect(next.advanced.convolve == .bandwidthMix)
        #expect(next.dspDither == .truncate)
        #expect(next.limitCeiling == .tight)
        #expect(next.soloClampMultiplier == DSPLive.defaultMultiplier)
        #expect(next.matchesPreset(preset))
    }

    @MainActor
    @Test func applyingPresetThenResolvingLiveLKeepsBandwidthMixSolo() {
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
        #expect(applied.upsampleMultiplier == 1)
        #expect(applied.dspSoloDelta)
        #expect(applied.advanced.convolve == .bandwidthMix)
        var resolved = applied
        resolved.upsampleMultiplier = 4
        resolved = resolved.clamped()
        #expect(resolved.dspSoloDelta, "computeAndApply L must not drop preset solo")
        #expect(resolved.advanced.convolve == .bandwidthMix)
        #expect(resolved.dspDither == .truncate)
        #expect(resolved.limitCeiling == .tight)
        let session = StreamSession(preview: .idle)
        session.applyDSPSettings(applied)
        #expect(session.dsp.dspSoloDelta)
        session.applyDSPSettings(resolved)
        #expect(session.dsp.dspSoloDelta)
        #expect(session.dsp.upsampleMultiplier == 4)
        #expect(session.dsp.dspConvolve == .bandwidthMix)
    }

    @Test func kernelGuideSoloAtUnresolvedLMustNotForceHybridTransient() {
        var live = DSPSettings.default
        live.upsampleMultiplier = 1
        live.upsampleMultiplierMode = .auto
        live.dspPhase = .minimum
        live.advanced.convolve = .bandwidthMix
        live.dspSoloDelta = true
        #expect(!(live.advanced.convolve.showsSoloDelta(
            phase: live.dspPhase,
            multiplier: live.upsampleMultiplier
        )), "applied L=1 hides dual-path — Guide must not use it")
        #expect(live.advanced.convolve.showsSoloDelta(phase: live.dspPhase, multiplier: live.soloClampMultiplier))
        let forced = live.applyingPhase(.hybridTransient)
        #expect(forced.advanced.convolve == .polyphase, "Guide setDSPPhase(.hybridTransient) would drop bandwidth-mix")
        #expect(forced.dspPhase != .minimum)
        #expect(live.applyingSoloDelta(true).dspSoloDelta)
        #expect(live.applyingSoloDelta(true).advanced.convolve == .bandwidthMix)
        #expect(live.applyingSoloDelta(true).dspPhase == .minimum)
        let enabled = live.enablingSoloDelta()
        #expect(enabled.dspSoloDelta)
        #expect(enabled.advanced.convolve == .bandwidthMix)
        #expect(enabled.dspPhase == .minimum)
    }

    @Test func enablingSoloDeltaPicksHybridTransientOnlyOnSinglePath() {
        var poly = DSPSettings.default
        poly.upsampleMultiplier = 4
        poly.dspPhase = .gaussian
        poly.advanced.convolve = .polyphase
        poly.dspSoloDelta = false
        #expect(!(poly.advanced.convolve.showsSoloDelta(phase: poly.dspPhase, multiplier: poly.soloClampMultiplier)))
        let picked = poly.enablingSoloDelta()
        #expect(picked.dspPhase == .hybridTransient)
        #expect(picked.dspSoloDelta)
        #expect(picked.advanced.convolve.showsSoloDelta(phase: picked.dspPhase, multiplier: picked.soloClampMultiplier))

        var bands = poly
        bands.dspPhase = .hybridBands
        #expect(bands.advanced.convolve.showsSoloDelta(phase: bands.dspPhase, multiplier: bands.soloClampMultiplier))
        let kept = bands.enablingSoloDelta()
        #expect(kept.dspPhase == .hybridBands)
        #expect(kept.dspSoloDelta)
        #expect(!(poly.applyingSoloDelta(false).dspSoloDelta))
        #expect(poly.applyingSoloDelta(false).dspPhase == .gaussian)
    }
}
