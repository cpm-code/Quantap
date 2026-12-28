@testable import Quantap
import Testing

extension DSPSettingsTests {
    @Test func fromRestoreAtL1DoesNotDropRestoredSoloOrConvolveForEveryPhaseMode() {
        for mode in DSPMultiplierMode.allCases where mode != .times1 {
            for phase in DSPPhase.allCases {
                for convolve in DSPConvolve.allCases {
                    let parameters = DSPPersistedParameters.restored(
                        isUpsamplingEnabled: true,
                        upsampleMultiplierMode: Int(mode.rawValue),
                        upsampleFilterLength: DSPSincKernel.TapLength.default,
                        dspPhaseRaw: phase.persistName,
                        dspPassbandRaw: DSPPassband.steep.persistName,
                        dspAllowImaging: true,
                        dspSoloDelta: true,
                        dspPrototypeRaw: DSPPrototype.kaiser.persistName,
                        dspPhaseMathRaw: DSPPhaseMath.cepstral.persistName,
                        dspHybridSplitRaw: DSPHybridSplit.hpss.persistName,
                        dspConvolveRaw: convolve.persistName
                    )
                    let settings = DSPSettings.fromRestore(parameters: parameters, upsampleMultiplier: 1, ceilingDb: DSPLimitCeiling.tight.db)
                    #expect(settings.dspSoloDelta == parameters.dspSoloDelta, "\(mode) \(phase) \(convolve) solo")
                    #expect(settings.advanced.convolve == parameters.advanced.convolve, "\(mode) \(phase) \(convolve) convolve")
                    #expect(settings.dspPhase == parameters.dspPhase)
                    #expect(settings.dspPassband == parameters.dspPassband)
                    #expect(settings.dspAllowImaging)
                    #expect(settings.advanced.prototype == parameters.advanced.prototype)
                    #expect(settings.advanced.phaseMath == parameters.advanced.phaseMath)
                    #expect(settings.advanced.hybridSplit == parameters.advanced.hybridSplit)
                    #expect(settings.upsampleMultiplierMode == mode)
                    #expect(settings.upsampleMultiplier == 1)
                    #expect(settings.limitCeiling == .tight)
                    #expect(settings.dspDither == .default, "restored() ignores stored dither")
                }
            }
        }
    }

    @MainActor
    @Test func fromRestoreKeepsHalfbandAtUnresolvedL() {
        let parameters = DSPPersistedParameters.restored(
            isUpsamplingEnabled: true,
            upsampleMultiplierMode: Int(DSPMultiplierMode.times2.rawValue),
            upsampleFilterLength: DSPSincKernel.TapLength.default,
            dspPhaseRaw: DSPPhase.minimum.persistName,
            dspPassbandRaw: nil,
            dspAllowImaging: false,
            dspSoloDelta: false,
            dspConvolveRaw: DSPConvolve.halfband.persistName
        )
        #expect(parameters.advanced.convolve == .halfband)
        let settings = DSPSettings.fromRestore(parameters: parameters, upsampleMultiplier: 1, ceilingDb: nil)
        #expect(settings.advanced.convolve == .halfband)
        #expect(!(settings.dspSoloDelta))
        let session = StreamSession(preview: .idle)
        session.applyDSPSettings(settings)
        #expect(session.dsp.dspConvolve == .halfband)
    }

    @MainActor
    @Test func fromRestoreKeepsSpectralMixSoloAtUnresolvedL() {
        let parameters = DSPPersistedParameters.restored(
            isUpsamplingEnabled: true,
            upsampleMultiplierMode: Int(DSPMultiplierMode.auto.rawValue),
            upsampleFilterLength: DSPSincKernel.TapLength.default,
            dspPhaseRaw: DSPPhase.hybridTransient.persistName,
            dspPassbandRaw: nil,
            dspAllowImaging: false,
            dspSoloDelta: true,
            dspConvolveRaw: DSPConvolve.spectralMix.persistName
        )
        #expect(parameters.advanced.convolve == .spectralMix)
        #expect(parameters.dspSoloDelta)
        let settings = DSPSettings.fromRestore(parameters: parameters, upsampleMultiplier: 1, ceilingDb: nil)
        #expect(settings.advanced.convolve == .spectralMix)
        #expect(settings.dspSoloDelta)
        let session = StreamSession(preview: .idle)
        session.applyDSPSettings(settings)
        #expect(session.dsp.dspSoloDelta)
        #expect(session.dsp.dspConvolve == .spectralMix)
    }

    @Test func livePhaseConvolveSoloPickersAtUnresolvedLFollowClampedPolicy() {
        #expect(!(DSPCompatible.clampSoloDelta(
            true,
            phase: .minimum,
            convolve: .bandwidthMix,
            multiplier: 1
        )), "applied L=1 would wipe bandwidth-mix solo — live pickers must not")
        for mode in DSPMultiplierMode.allCases where mode != .times1 {
            var live = DSPSettings.default
            live.upsampleMultiplierMode = mode
            live.upsampleMultiplier = 1
            live.dspPhase = .minimum
            live.advanced.convolve = .bandwidthMix
            live.dspSoloDelta = true
            #expect(live.clamped().dspSoloDelta, "\(mode)")
            #expect(live.applyingSoloDelta(true).dspSoloDelta, "\(mode) solo on")
            #expect(!(live.applyingSoloDelta(false).dspSoloDelta), "\(mode) solo off")
            let samePhase = live.applyingPhase(.minimum)
            #expect(samePhase.dspSoloDelta, "\(mode) same-phase must not wipe solo")
            #expect(samePhase.advanced.convolve == .bandwidthMix)
            #expect(samePhase == live.clamped())
            let gauss = live.applyingPhase(.gaussian)
            #expect(gauss.dspSoloDelta, "\(mode) gaussian keeps bandwidth-mix solo")
            #expect(gauss.advanced.convolve == .bandwidthMix)
            #expect(!(gauss.applyingConvolve(.polyphase).dspSoloDelta), "\(mode) gaussian polyphase is single-path")
            let bands = live.applyingPhase(.hybridBands)
            #expect(bands.dspSoloDelta, "\(mode) hybridBands is dual-path")
            #expect(bands.advanced.convolve == .polyphase)
            for convolve in DSPConvolve.allCases {
                var mutated = live
                mutated.advanced.convolve = convolve
                #expect(live.applyingConvolve(convolve) == mutated.clamped(), "\(mode) \(convolve)")
            }
            for phase in DSPPhase.allCases {
                var mutated = live
                mutated.dspPhase = phase
                #expect(live.applyingPhase(phase) == mutated.clamped(), "\(mode) \(phase)")
            }
        }
    }

    @MainActor
    @Test func tapLengthMutationAtUnresolvedLPreservesBandwidthMixSolo() {
        var live = DSPSettings.default
        live.upsampleMultiplier = 1
        live.advanced.convolve = .bandwidthMix
        live.dspPhase = .minimum
        live.dspSoloDelta = true
        var next = live
        next.upsampleFilterLength = DSPSincKernel.TapLength.k32
        next = next.clamped()
        #expect(next.dspSoloDelta)
        #expect(next.upsampleFilterLength == DSPSincKernel.TapLength.k32)
        #expect(next.advanced.convolve == .bandwidthMix)
        let session = StreamSession(preview: .idle)
        session.applyDSPSettings(next)
        #expect(session.dsp.dspSoloDelta)
        #expect(session.dsp.upsampleFilterLength == DSPSincKernel.TapLength.k32)
    }
}
