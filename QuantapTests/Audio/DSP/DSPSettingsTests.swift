@testable import Quantap
import Testing

struct DSPSettingsTests {
    @Test func storedFieldsAreExactlyTheInterpolatorParameters() {
        #expect(Mirror(reflecting: DSPSettings.default).children.compactMap(\.label) == [
            "isUpsamplingEnabled",
            "upsampleMultiplierMode",
            "upsampleMultiplier",
            "upsampleFilterLength",
            "dspPhase",
            "dspPassband",
            "dspAllowImaging",
            "dspSoloDelta",
            "dspDither",
            "advanced",
            "limitCeiling",
        ])
        let labels = Set(Mirror(reflecting: DSPSettings.default).children.compactMap(\.label))
        #expect(!(labels.contains("always24BitPipe")))
        #expect(!(labels.contains("dspOutputBits")))
        #expect(!(labels.contains("dspTone")))
    }

    @Test func defaultMatchesMQTPresetAndRestoredNilParameters() {
        let missing = DSPPersistedParameters.restored(
            isUpsamplingEnabled: nil,
            upsampleMultiplierMode: nil,
            upsampleFilterLength: nil,
            dspPhaseRaw: nil,
            dspPassbandRaw: nil,
            dspAllowImaging: nil,
            dspSoloDelta: nil
        )
        #expect(DSPSettings.default.parameters == missing)
        #expect(DSPSettings.default.upsampleMultiplier == 1)
        #expect(DSPSettings.default.limitCeiling == .default)
        #expect(DSPSettings.default.clamped() == DSPSettings.default)
        #expect(!(DSPSettings.default.isUpsamplingEnabled))
        var enabledDefault = DSPSettings.default
        enabledDefault.isUpsamplingEnabled = true
        #expect(enabledDefault.matchesPreset(DSPUserConfig.defaultPreset))
        #expect(DSPSettings.default.upsampleMultiplierMode == .auto)
        #expect(DSPSettings.default.upsampleFilterLength == DSPSincKernel.TapLength.default)
        #expect(DSPSettings.default.dspPhase == .hybridTransient)
        #expect(DSPSettings.default.dspPassband == .brickWall)
        #expect(!(DSPSettings.default.dspAllowImaging))
        #expect(!(DSPSettings.default.dspSoloDelta))
        #expect(DSPSettings.default.dspDither == .default)
        #expect(DSPSettings.default.advanced.prototype == .kaiser)
        #expect(DSPSettings.default.advanced.phaseMath == .soxLerp)
        #expect(DSPSettings.default.advanced.hybridSplit == .hpss)
        #expect(DSPSettings.default.advanced.convolve == .spectralMix)
        #expect(DSPSettings.default.advanced != DSPAdvancedParameters.default)
        #expect(DSPSettings.default.upsampleMultiplier != DSPLive.defaultMultiplier)
    }

    @Test func initFromParametersPreservesAppliedLAndCeiling() {
        let parameters = DSPPersistedParameters(
            isUpsamplingEnabled: true,
            upsampleMultiplierMode: .times8,
            upsampleFilterLength: DSPSincKernel.TapLength.k64,
            dspPhase: .gaussian,
            dspPassband: .sox,
            dspAllowImaging: true,
            dspSoloDelta: false,
            dspDither: .hpTPDF,
            advanced: DSPAdvancedParameters(
                prototype: .kaiser,
                phaseMath: .cepstral,
                hybridSplit: .hpss,
                convolve: .polyphase
            )
        )
        let settings = DSPSettings(parameters: parameters, upsampleMultiplier: 8, limitCeiling: .tight)
        #expect(settings.parameters == parameters)
        #expect(settings.upsampleMultiplier == 8)
        #expect(settings.limitCeiling == .tight)
        #expect(settings.clamped() == settings)
    }

    @Test func clampedMultiplierModeStaysTypedAndInvalidLIsNotReResolved() {
        for mode in DSPMultiplierMode.allCases {
            var settings = DSPSettings.default
            settings.upsampleMultiplierMode = mode
            #expect(settings.clamped().upsampleMultiplierMode == mode)
        }
        for L in [1, 2, 3, 4, 8, 16, 32, Int.max] {
            var settings = DSPSettings.default
            settings.upsampleMultiplier = L
            #expect(settings.clamped().upsampleMultiplier == L, "legal-or-odd L \(L) is not a caps resolve")
        }
        for L in [Int.min, -8, -1, 0] {
            var settings = DSPSettings.default
            settings.upsampleMultiplier = L
            #expect(settings.clamped().upsampleMultiplier == 1, "\(L)")
        }
    }

    @Test func clampedTapLengthEveryAllowedAndEveryInvalidSnap() {
        for taps in DSPSincKernel.TapLength.allowed {
            var settings = DSPSettings.default
            settings.upsampleFilterLength = taps
            #expect(settings.clamped().upsampleFilterLength == taps)
        }
        let invalid: [(Int, Int)] = [
            (0, DSPSincKernel.TapLength.default),
            (-1, DSPSincKernel.TapLength.default),
            (Int.min, DSPSincKernel.TapLength.default),
            (250_000, DSPSincKernel.TapLength.k256),
            (1_000_000, DSPSincKernel.TapLength.k1M),
            (2_000_000, DSPSincKernel.TapLength.k1M),
            (4_000_000, DSPSincKernel.TapLength.k1M),
            (Int.max, DSPSincKernel.TapLength.k1M),
        ]
        for (raw, want) in invalid {
            var settings = DSPSettings.default
            settings.upsampleFilterLength = raw
            #expect(settings.clamped().upsampleFilterLength == want, "taps \(raw)")
        }
    }

    @Test func clampedConvolveAndSoloEveryPhaseAndStructure() {
        var seenConvolve = Set<DSPConvolve>()
        var seenSoloTrue = false
        var seenSoloFalse = false
        for phase in DSPPhase.allCases {
            for convolve in DSPConvolve.allCases {
                for L in [1, 2, 4, 8, 16] {
                    for wantSolo in [false, true] {
                        var settings = DSPSettings.default
                        settings.dspPhase = phase
                        settings.advanced.convolve = convolve
                        settings.upsampleMultiplier = L
                        settings.dspSoloDelta = wantSolo
                        let next = settings.clamped()
                        let expectConv = DSPCompatible.clampConvolve(convolve, phase: phase)
                        #expect(next.advanced.convolve == expectConv, "\(phase) \(convolve)")
                        seenConvolve.insert(next.advanced.convolve)
                        let expectSolo = DSPCompatible.clampSoloDelta(
                            wantSolo,
                            phase: phase,
                            convolve: expectConv,
                            multiplier: settings.soloClampMultiplier
                        )
                        #expect(next.dspSoloDelta == expectSolo, "\(phase) \(convolve) L=\(L) solo=\(wantSolo)")
                        if expectSolo { seenSoloTrue = true } else { seenSoloFalse = true }
                    }
                }
            }
        }
        #expect(seenConvolve == Set(DSPConvolve.allCases))
        #expect(seenSoloTrue)
        #expect(seenSoloFalse)
        #expect(DSPCompatible.clampConvolve(.halfband, phase: .hybridBands) == .polyphase)
        #expect(DSPCompatible.clampConvolve(.spectralMix, phase: .hybridTransient) == .spectralMix)
        #expect(DSPCompatible.clampConvolve(.bandwidthMix, phase: .minimum) == .bandwidthMix)
    }

    @Test func clampedCeilingEveryCaseAndNonFiniteRestore() {
        for ceiling in DSPLimitCeiling.allCases {
            var settings = DSPSettings.default
            settings.limitCeiling = ceiling
            #expect(settings.clamped().limitCeiling == ceiling)
            #expect(DSPSettings.fromRestore(
                parameters: DSPSettings.default.parameters,
                upsampleMultiplier: 1,
                ceilingDb: ceiling.db
            ).limitCeiling == ceiling)
        }
        let nonFinite: [Double?] = [
            nil, .nan, .infinity, -.infinity,
        ]
        for raw in nonFinite {
            #expect(DSPSettings.fromRestore(
                parameters: DSPSettings.default.parameters,
                upsampleMultiplier: 1,
                ceilingDb: raw
            ).limitCeiling == .default, "\(String(describing: raw))")
        }
        #expect(DSPLimitCeiling.clamped(0) == .tight)
        #expect(DSPLimitCeiling.clamped(-99) == .dacMargin)
        #expect(DSPLimitCeiling.clamped(99) == .tight)
        #expect(DSPLimitCeiling.allCases.count == 3)
        for other in DSPLimitCeiling.allCases where other != .standard {
            let mid = (DSPLimitCeiling.standard.db + other.db) / 2
            #expect(DSPLimitCeiling.clamped(mid) == .standard, "stored-db midpoint with \(other) keeps the default start")
        }
        #expect(DSPLimitCeiling.clamped(-0.2) == .standard, "IEEE −0.2 vs −0.1/−0.3 is a tie — keep default")
        #expect(DSPLimitCeiling.clamped(-0.075) == .standard, "IEEE −0.075 vs −0.05/−0.1 is a tie — keep default")
        #expect(DSPLimitCeiling.clamped(-0.06) == .tight)
        #expect(DSPLimitCeiling.clamped(-0.25) == .dacMargin)
        let towardTight = (DSPLimitCeiling.standard.db + DSPLimitCeiling.tight.db) / 2 + 0.001
        #expect(DSPLimitCeiling.clamped(towardTight) == .tight)
        let towardDAC = (DSPLimitCeiling.standard.db + DSPLimitCeiling.dacMargin.db) / 2 - 0.001
        #expect(DSPLimitCeiling.clamped(towardDAC) == .dacMargin)
    }

    @Test func fromRestoreClampsLAndTapsTogether() {
        let dirty = DSPPersistedParameters.restored(
            isUpsamplingEnabled: true,
            upsampleMultiplierMode: 3,
            upsampleFilterLength: 2_000_000,
            dspPhaseRaw: "hybridBands",
            dspPassbandRaw: "sox",
            dspAllowImaging: true,
            dspSoloDelta: true,
            dspConvolveRaw: "halfband"
        )
        let settings = DSPSettings.fromRestore(parameters: dirty, upsampleMultiplier: 0, ceilingDb: .nan)
        #expect(settings.isUpsamplingEnabled)
        #expect(settings.upsampleMultiplierMode == .auto)
        #expect(settings.upsampleFilterLength == DSPSincKernel.TapLength.k1M)
        #expect(settings.dspPhase == .hybridBands)
        #expect(settings.advanced.convolve == .polyphase)
        #expect(settings.dspSoloDelta, "hybridBands is dual-path — solo stays")
        #expect(settings.upsampleMultiplier == 1)
        #expect(settings.limitCeiling == .default)
        #expect(settings.dspDither == .default, "restore mapping ignores stored dither")
        #expect(settings.soloClampMultiplier == DSPLive.defaultMultiplier)
    }

    @MainActor
    @Test func fromRestoreKeepsBandwidthMixSoloWhenAppliedLIsStillOne() {
        let parameters = DSPPersistedParameters.restored(
            isUpsamplingEnabled: true,
            upsampleMultiplierMode: 0,
            upsampleFilterLength: DSPSincKernel.TapLength.default,
            dspPhaseRaw: "minimum",
            dspPassbandRaw: "brickWall",
            dspAllowImaging: false,
            dspSoloDelta: true,
            dspConvolveRaw: "bandwidthMix"
        )
        #expect(parameters.upsampleMultiplierMode == .auto)
        #expect(parameters.advanced.convolve == .bandwidthMix)
        #expect(parameters.dspSoloDelta, "restored solo uses Auto design L=4")
        #expect(!(DSPCompatible.clampSoloDelta(
            true,
            phase: .minimum,
            convolve: .bandwidthMix,
            multiplier: 1
        )), "applied L=1 would drop bandwidth-mix solo — restore must not")
        let settings = DSPSettings.fromRestore(parameters: parameters, upsampleMultiplier: 1, ceilingDb: nil)
        #expect(settings.upsampleMultiplier == 1)
        #expect(settings.dspSoloDelta)
        #expect(settings.soloClampMultiplier == DSPLive.defaultMultiplier)
        #expect(settings.advanced.convolve == .bandwidthMix)

        let session = StreamSession(preview: .idle)
        session.applyDSPSettings(settings)
        #expect(session.dsp.dspSoloDelta)
        #expect(session.dsp.upsampleMultiplier == 1)
        #expect(session.dsp.dspConvolve == .bandwidthMix)
    }

    @Test func soloClampMultiplierUsesDesignLBelowLiveMinimumAndLiveLAtOrAbove() {
        #expect(DSPEnableGate.minLiveMultiplier == 2)
        for mode in DSPMultiplierMode.allCases {
            var settings = DSPSettings.default
            settings.upsampleMultiplierMode = mode
            settings.advanced.convolve = .bandwidthMix
            settings.dspPhase = .minimum
            settings.dspSoloDelta = true
            for L in [Int.min, -1, 0, 1] {
                settings.upsampleMultiplier = L
                #expect(settings.soloClampMultiplier == mode.designMultiplier, "\(mode) L=\(L)")
                #expect(settings.clamped().dspSoloDelta == (mode != .times1), "\(mode) L=\(L) bandwidth-mix picker solo")
            }
            for L in DSPLive.allowedMultipliers {
                settings.upsampleMultiplier = L
                #expect(settings.soloClampMultiplier == L, "\(mode) L=\(L)")
                #expect(settings.clamped().dspSoloDelta, "\(mode) live L=\(L)")
            }
            for L in [3, 5, 7, 32, Int.max] {
                settings.upsampleMultiplier = L
                #expect(settings.soloClampMultiplier == L, "\(mode) odd/unlisted live L=\(L) is the interpolator that will run")
            }
            settings.dspPhase = .gaussian
            settings.advanced.convolve = .polyphase
            settings.upsampleMultiplier = 1
            #expect(!(settings.clamped().dspSoloDelta), "\(mode) single-path still clamps solo off")
        }
    }
}
