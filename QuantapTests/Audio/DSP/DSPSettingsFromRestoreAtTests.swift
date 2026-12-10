@testable import Quantap
import XCTest

extension DSPSettingsTests {
    func testFromRestoreAtL1DoesNotDropRestoredSoloOrConvolveForEveryPhaseMode() {
        for mode in DSPMultiplierMode.allCases {
            for phase in DSPPhase.allCases {
                for convolve in DSPConvolve.allCases {
                    let knobs = DSPPersistedKnobs.restored(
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
                    let settings = DSPSettings.fromRestore(knobs: knobs, upsampleMultiplier: 1, ceilingDb: DSPLimitCeiling.tight.db)
                    XCTAssertEqual(settings.dspSoloDelta, knobs.dspSoloDelta, "\(mode) \(phase) \(convolve) solo")
                    XCTAssertEqual(settings.advanced.convolve, knobs.advanced.convolve, "\(mode) \(phase) \(convolve) convolve")
                    XCTAssertEqual(settings.dspPhase, knobs.dspPhase)
                    XCTAssertEqual(settings.dspPassband, knobs.dspPassband)
                    XCTAssertTrue(settings.dspAllowImaging)
                    XCTAssertEqual(settings.advanced.prototype, knobs.advanced.prototype)
                    XCTAssertEqual(settings.advanced.phaseMath, knobs.advanced.phaseMath)
                    XCTAssertEqual(settings.advanced.hybridSplit, knobs.advanced.hybridSplit)
                    XCTAssertEqual(settings.upsampleMultiplierMode, mode)
                    XCTAssertEqual(settings.upsampleMultiplier, 1)
                    XCTAssertEqual(settings.limitCeiling, .tight)
                    XCTAssertEqual(settings.dspDither, .default, "restored() ignores stored dither")
                }
            }
        }
    }

    @MainActor
    func testFromRestoreKeepsHalfbandAtUnresolvedL() {
        let knobs = DSPPersistedKnobs.restored(
            isUpsamplingEnabled: true,
            upsampleMultiplierMode: Int(DSPMultiplierMode.times2.rawValue),
            upsampleFilterLength: DSPSincKernel.TapLength.default,
            dspPhaseRaw: DSPPhase.minimum.persistName,
            dspPassbandRaw: nil,
            dspAllowImaging: false,
            dspSoloDelta: false,
            dspConvolveRaw: DSPConvolve.halfband.persistName
        )
        XCTAssertEqual(knobs.advanced.convolve, .halfband)
        let settings = DSPSettings.fromRestore(knobs: knobs, upsampleMultiplier: 1, ceilingDb: nil)
        XCTAssertEqual(settings.advanced.convolve, .halfband)
        XCTAssertFalse(settings.dspSoloDelta)
        let session = StreamSession(preview: .idle)
        session.applyDSPSettings(settings)
        XCTAssertEqual(session.dsp.dspConvolve, .halfband)
    }

    @MainActor
    func testFromRestoreKeepsSpectralMixSoloAtUnresolvedL() {
        let knobs = DSPPersistedKnobs.restored(
            isUpsamplingEnabled: true,
            upsampleMultiplierMode: Int(DSPMultiplierMode.auto.rawValue),
            upsampleFilterLength: DSPSincKernel.TapLength.default,
            dspPhaseRaw: DSPPhase.hybridTransient.persistName,
            dspPassbandRaw: nil,
            dspAllowImaging: false,
            dspSoloDelta: true,
            dspConvolveRaw: DSPConvolve.spectralMix.persistName
        )
        XCTAssertEqual(knobs.advanced.convolve, .spectralMix)
        XCTAssertTrue(knobs.dspSoloDelta)
        let settings = DSPSettings.fromRestore(knobs: knobs, upsampleMultiplier: 1, ceilingDb: nil)
        XCTAssertEqual(settings.advanced.convolve, .spectralMix)
        XCTAssertTrue(settings.dspSoloDelta)
        let session = StreamSession(preview: .idle)
        session.applyDSPSettings(settings)
        XCTAssertTrue(session.dsp.dspSoloDelta)
        XCTAssertEqual(session.dsp.dspConvolve, .spectralMix)
    }

    func testLivePhaseConvolveSoloPickersAtUnresolvedLFollowClampedPolicy() {
        XCTAssertFalse(
            DSPCompatible.clampSoloDelta(
                true,
                phase: .minimum,
                convolve: .bandwidthMix,
                multiplier: 1
            ),
            "applied L=1 would wipe bandwidth-mix solo — live pickers must not"
        )
        for mode in DSPMultiplierMode.allCases {
            var live = DSPSettings.default
            live.upsampleMultiplierMode = mode
            live.upsampleMultiplier = 1
            live.dspPhase = .minimum
            live.advanced.convolve = .bandwidthMix
            live.dspSoloDelta = true
            XCTAssertTrue(live.clamped().dspSoloDelta, "\(mode)")
            XCTAssertTrue(live.applyingSoloDelta(true).dspSoloDelta, "\(mode) solo on")
            XCTAssertFalse(live.applyingSoloDelta(false).dspSoloDelta, "\(mode) solo off")
            let samePhase = live.applyingPhase(.minimum)
            XCTAssertTrue(samePhase.dspSoloDelta, "\(mode) same-phase must not wipe solo")
            XCTAssertEqual(samePhase.advanced.convolve, .bandwidthMix)
            XCTAssertEqual(samePhase, live.clamped())
            let gauss = live.applyingPhase(.gaussian)
            XCTAssertTrue(gauss.dspSoloDelta, "\(mode) gaussian keeps bandwidth-mix solo")
            XCTAssertEqual(gauss.advanced.convolve, .bandwidthMix)
            XCTAssertFalse(gauss.applyingConvolve(.polyphase).dspSoloDelta, "\(mode) gaussian polyphase is single-path")
            let bands = live.applyingPhase(.hybridBands)
            XCTAssertTrue(bands.dspSoloDelta, "\(mode) hybridBands is dual-path")
            XCTAssertEqual(bands.advanced.convolve, .polyphase)
            for convolve in DSPConvolve.allCases {
                var mutated = live
                mutated.advanced.convolve = convolve
                XCTAssertEqual(live.applyingConvolve(convolve), mutated.clamped(), "\(mode) \(convolve)")
            }
            for phase in DSPPhase.allCases {
                var mutated = live
                mutated.dspPhase = phase
                XCTAssertEqual(live.applyingPhase(phase), mutated.clamped(), "\(mode) \(phase)")
            }
        }
    }

    @MainActor
    func testTapLengthMutationAtUnresolvedLPreservesBandwidthMixSolo() {
        var live = DSPSettings.default
        live.upsampleMultiplier = 1
        live.advanced.convolve = .bandwidthMix
        live.dspPhase = .minimum
        live.dspSoloDelta = true
        var next = live
        next.upsampleFilterLength = DSPSincKernel.TapLength.k32
        next = next.clamped()
        XCTAssertTrue(next.dspSoloDelta)
        XCTAssertEqual(next.upsampleFilterLength, DSPSincKernel.TapLength.k32)
        XCTAssertEqual(next.advanced.convolve, .bandwidthMix)
        let session = StreamSession(preview: .idle)
        session.applyDSPSettings(next)
        XCTAssertTrue(session.dsp.dspSoloDelta)
        XCTAssertEqual(session.dsp.upsampleFilterLength, DSPSincKernel.TapLength.k32)
    }
}
