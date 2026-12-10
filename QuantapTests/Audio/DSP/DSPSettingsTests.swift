@testable import Quantap
import XCTest

final class DSPSettingsTests: XCTestCase {
    func testStoredFieldsAreExactlyTheInterpolatorKnobs() {
        XCTAssertEqual(
            Mirror(reflecting: DSPSettings.default).children.compactMap(\.label),
            [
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
            ]
        )
        let labels = Set(Mirror(reflecting: DSPSettings.default).children.compactMap(\.label))
        XCTAssertFalse(labels.contains("always24BitPipe"))
        XCTAssertFalse(labels.contains("dspOutputBits"))
        XCTAssertFalse(labels.contains("dspTone"))
    }

    func testDefaultMatchesMQTPresetAndRestoredNilKnobs() {
        let missing = DSPPersistedKnobs.restored(
            isUpsamplingEnabled: nil,
            upsampleMultiplierMode: nil,
            upsampleFilterLength: nil,
            dspPhaseRaw: nil,
            dspPassbandRaw: nil,
            dspAllowImaging: nil,
            dspSoloDelta: nil
        )
        XCTAssertEqual(DSPSettings.default.knobs, missing)
        XCTAssertEqual(DSPSettings.default.upsampleMultiplier, 1)
        XCTAssertEqual(DSPSettings.default.limitCeiling, .default)
        XCTAssertEqual(DSPSettings.default.clamped(), DSPSettings.default)
        XCTAssertFalse(DSPSettings.default.isUpsamplingEnabled)
        var enabledDefault = DSPSettings.default
        enabledDefault.isUpsamplingEnabled = true
        XCTAssertTrue(enabledDefault.matchesPreset(DSPUserConfig.defaultPreset))
        XCTAssertEqual(DSPSettings.default.upsampleMultiplierMode, .auto)
        XCTAssertEqual(DSPSettings.default.upsampleFilterLength, DSPSincKernel.TapLength.default)
        XCTAssertEqual(DSPSettings.default.dspPhase, .hybridTransient)
        XCTAssertEqual(DSPSettings.default.dspPassband, .brickWall)
        XCTAssertFalse(DSPSettings.default.dspAllowImaging)
        XCTAssertFalse(DSPSettings.default.dspSoloDelta)
        XCTAssertEqual(DSPSettings.default.dspDither, .default)
        XCTAssertEqual(DSPSettings.default.advanced.prototype, .kaiser)
        XCTAssertEqual(DSPSettings.default.advanced.phaseMath, .soxLerp)
        XCTAssertEqual(DSPSettings.default.advanced.hybridSplit, .hpss)
        XCTAssertEqual(DSPSettings.default.advanced.convolve, .spectralMix)
        XCTAssertNotEqual(DSPSettings.default.advanced, DSPAdvancedKnobs.default)
        XCTAssertNotEqual(DSPSettings.default.upsampleMultiplier, DSPLive.defaultMultiplier)
    }

    func testInitFromKnobsPreservesAppliedLAndCeiling() {
        let knobs = DSPPersistedKnobs(
            isUpsamplingEnabled: true,
            upsampleMultiplierMode: .times8,
            upsampleFilterLength: DSPSincKernel.TapLength.k64,
            dspPhase: .gaussian,
            dspPassband: .sox,
            dspAllowImaging: true,
            dspSoloDelta: false,
            dspDither: .hpTPDF,
            advanced: DSPAdvancedKnobs(
                prototype: .kaiser,
                phaseMath: .cepstral,
                hybridSplit: .hpss,
                convolve: .polyphase
            )
        )
        let settings = DSPSettings(knobs: knobs, upsampleMultiplier: 8, limitCeiling: .tight)
        XCTAssertEqual(settings.knobs, knobs)
        XCTAssertEqual(settings.upsampleMultiplier, 8)
        XCTAssertEqual(settings.limitCeiling, .tight)
        XCTAssertEqual(settings.clamped(), settings)
    }

    func testClampedMultiplierModeStaysTypedAndInvalidLIsNotReResolved() {
        for mode in DSPMultiplierMode.allCases {
            var settings = DSPSettings.default
            settings.upsampleMultiplierMode = mode
            XCTAssertEqual(settings.clamped().upsampleMultiplierMode, mode)
        }
        for L in [1, 2, 3, 4, 8, 16, 32, Int.max] {
            var settings = DSPSettings.default
            settings.upsampleMultiplier = L
            XCTAssertEqual(settings.clamped().upsampleMultiplier, L, "legal-or-odd L \(L) is not a caps resolve")
        }
        for L in [Int.min, -8, -1, 0] {
            var settings = DSPSettings.default
            settings.upsampleMultiplier = L
            XCTAssertEqual(settings.clamped().upsampleMultiplier, 1, "\(L)")
        }
    }

    func testClampedTapLengthEveryAllowedAndEveryInvalidSnap() {
        for taps in DSPSincKernel.TapLength.allowed {
            var settings = DSPSettings.default
            settings.upsampleFilterLength = taps
            XCTAssertEqual(settings.clamped().upsampleFilterLength, taps)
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
            XCTAssertEqual(settings.clamped().upsampleFilterLength, want, "taps \(raw)")
        }
    }

    func testClampedConvolveAndSoloEveryPhaseAndStructure() {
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
                        XCTAssertEqual(next.advanced.convolve, expectConv, "\(phase) \(convolve)")
                        seenConvolve.insert(next.advanced.convolve)
                        let expectSolo = DSPCompatible.clampSoloDelta(
                            wantSolo,
                            phase: phase,
                            convolve: expectConv,
                            multiplier: settings.soloClampMultiplier
                        )
                        XCTAssertEqual(next.dspSoloDelta, expectSolo, "\(phase) \(convolve) L=\(L) solo=\(wantSolo)")
                        if expectSolo { seenSoloTrue = true } else { seenSoloFalse = true }
                    }
                }
            }
        }
        XCTAssertEqual(seenConvolve, Set(DSPConvolve.allCases))
        XCTAssertTrue(seenSoloTrue)
        XCTAssertTrue(seenSoloFalse)
        XCTAssertEqual(DSPCompatible.clampConvolve(.halfband, phase: .hybridBands), .polyphase)
        XCTAssertEqual(DSPCompatible.clampConvolve(.spectralMix, phase: .hybridTransient), .spectralMix)
        XCTAssertEqual(DSPCompatible.clampConvolve(.bandwidthMix, phase: .minimum), .bandwidthMix)
    }

    func testClampedCeilingEveryCaseAndNonFiniteRestore() {
        for ceiling in DSPLimitCeiling.allCases {
            var settings = DSPSettings.default
            settings.limitCeiling = ceiling
            XCTAssertEqual(settings.clamped().limitCeiling, ceiling)
            XCTAssertEqual(
                DSPSettings.fromRestore(
                    knobs: DSPSettings.default.knobs,
                    upsampleMultiplier: 1,
                    ceilingDb: ceiling.db
                ).limitCeiling,
                ceiling
            )
        }
        let nonFinite: [Double?] = [
            nil, .nan, .infinity, -.infinity,
        ]
        for raw in nonFinite {
            XCTAssertEqual(
                DSPSettings.fromRestore(
                    knobs: DSPSettings.default.knobs,
                    upsampleMultiplier: 1,
                    ceilingDb: raw
                ).limitCeiling,
                .default,
                "\(String(describing: raw))"
            )
        }
        XCTAssertEqual(DSPLimitCeiling.clamped(0), .tight)
        XCTAssertEqual(DSPLimitCeiling.clamped(-99), .dacMargin)
        XCTAssertEqual(DSPLimitCeiling.clamped(99), .tight)
        XCTAssertEqual(DSPLimitCeiling.allCases.count, 3)
        for other in DSPLimitCeiling.allCases where other != .standard {
            let mid = (DSPLimitCeiling.standard.db + other.db) / 2
            XCTAssertEqual(DSPLimitCeiling.clamped(mid), .standard, "stored-db midpoint with \(other) keeps the default start")
        }
        XCTAssertEqual(DSPLimitCeiling.clamped(-0.2), .standard, "IEEE −0.2 vs −0.1/−0.3 is a tie — keep default")
        XCTAssertEqual(DSPLimitCeiling.clamped(-0.075), .standard, "IEEE −0.075 vs −0.05/−0.1 is a tie — keep default")
        XCTAssertEqual(DSPLimitCeiling.clamped(-0.06), .tight)
        XCTAssertEqual(DSPLimitCeiling.clamped(-0.25), .dacMargin)
        let towardTight = (DSPLimitCeiling.standard.db + DSPLimitCeiling.tight.db) / 2 + 0.001
        XCTAssertEqual(DSPLimitCeiling.clamped(towardTight), .tight)
        let towardDAC = (DSPLimitCeiling.standard.db + DSPLimitCeiling.dacMargin.db) / 2 - 0.001
        XCTAssertEqual(DSPLimitCeiling.clamped(towardDAC), .dacMargin)
    }

    func testFromRestoreClampsLAndTapsTogether() {
        let dirty = DSPPersistedKnobs.restored(
            isUpsamplingEnabled: true,
            upsampleMultiplierMode: 1,
            upsampleFilterLength: 2_000_000,
            dspPhaseRaw: "hybridBands",
            dspPassbandRaw: "sox",
            dspAllowImaging: true,
            dspSoloDelta: true,
            dspConvolveRaw: "halfband"
        )
        let settings = DSPSettings.fromRestore(knobs: dirty, upsampleMultiplier: 0, ceilingDb: .nan)
        XCTAssertTrue(settings.isUpsamplingEnabled)
        XCTAssertEqual(settings.upsampleMultiplierMode, .auto)
        XCTAssertEqual(settings.upsampleFilterLength, DSPSincKernel.TapLength.k1M)
        XCTAssertEqual(settings.dspPhase, .hybridBands)
        XCTAssertEqual(settings.advanced.convolve, .polyphase)
        XCTAssertTrue(settings.dspSoloDelta, "hybridBands is dual-path — solo stays")
        XCTAssertEqual(settings.upsampleMultiplier, 1)
        XCTAssertEqual(settings.limitCeiling, .default)
        XCTAssertEqual(settings.dspDither, .default, "restore mapping ignores stored dither")
        XCTAssertEqual(settings.soloClampMultiplier, DSPLive.defaultMultiplier)
    }

    @MainActor
    func testFromRestoreKeepsBandwidthMixSoloWhenAppliedLIsStillOne() {
        let knobs = DSPPersistedKnobs.restored(
            isUpsamplingEnabled: true,
            upsampleMultiplierMode: 0,
            upsampleFilterLength: DSPSincKernel.TapLength.default,
            dspPhaseRaw: "minimum",
            dspPassbandRaw: "brickWall",
            dspAllowImaging: false,
            dspSoloDelta: true,
            dspConvolveRaw: "bandwidthMix"
        )
        XCTAssertEqual(knobs.upsampleMultiplierMode, .auto)
        XCTAssertEqual(knobs.advanced.convolve, .bandwidthMix)
        XCTAssertTrue(knobs.dspSoloDelta, "restored solo uses Auto design L=4")
        XCTAssertFalse(
            DSPCompatible.clampSoloDelta(
                true,
                phase: .minimum,
                convolve: .bandwidthMix,
                multiplier: 1
            ),
            "applied L=1 would drop bandwidth-mix solo — restore must not"
        )
        let settings = DSPSettings.fromRestore(knobs: knobs, upsampleMultiplier: 1, ceilingDb: nil)
        XCTAssertEqual(settings.upsampleMultiplier, 1)
        XCTAssertTrue(settings.dspSoloDelta)
        XCTAssertEqual(settings.soloClampMultiplier, DSPLive.defaultMultiplier)
        XCTAssertEqual(settings.advanced.convolve, .bandwidthMix)

        let session = StreamSession(preview: .idle)
        session.applyDSPSettings(settings)
        XCTAssertTrue(session.dsp.dspSoloDelta)
        XCTAssertEqual(session.dsp.upsampleMultiplier, 1)
        XCTAssertEqual(session.dsp.dspConvolve, .bandwidthMix)
    }

    func testSoloClampMultiplierUsesDesignLBelowLiveMinimumAndLiveLAtOrAbove() {
        XCTAssertEqual(DSPEnableGate.minLiveMultiplier, 2)
        for mode in DSPMultiplierMode.allCases {
            var settings = DSPSettings.default
            settings.upsampleMultiplierMode = mode
            settings.advanced.convolve = .bandwidthMix
            settings.dspPhase = .minimum
            settings.dspSoloDelta = true
            for L in [Int.min, -1, 0, 1] {
                settings.upsampleMultiplier = L
                XCTAssertEqual(settings.soloClampMultiplier, mode.designMultiplier, "\(mode) L=\(L)")
                XCTAssertTrue(settings.clamped().dspSoloDelta, "\(mode) L=\(L) bandwidth-mix picker solo")
            }
            for L in DSPLive.allowedMultipliers {
                settings.upsampleMultiplier = L
                XCTAssertEqual(settings.soloClampMultiplier, L, "\(mode) L=\(L)")
                XCTAssertTrue(settings.clamped().dspSoloDelta, "\(mode) live L=\(L)")
            }
            for L in [3, 5, 7, 32, Int.max] {
                settings.upsampleMultiplier = L
                XCTAssertEqual(settings.soloClampMultiplier, L, "\(mode) odd/unlisted live L=\(L) is the interpolator that will run")
            }
            settings.dspPhase = .gaussian
            settings.advanced.convolve = .polyphase
            settings.upsampleMultiplier = 1
            XCTAssertFalse(settings.clamped().dspSoloDelta, "\(mode) single-path still clamps solo off")
        }
    }
}
