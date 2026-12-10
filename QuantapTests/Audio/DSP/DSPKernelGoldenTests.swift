@testable import Quantap
import XCTest

/// Goldens for apodizing, main-lobe, and Gaussian kernels (ringing-reduced interpolators).
final class DSPKernelGoldenTests: XCTestCase {
    func testDSPPhaseCaseCountIsEightSinglePlusTwoHybrid() {
        XCTAssertEqual(DSPPhase.singleKernelCases.count, 8)
        XCTAssertEqual(DSPPhase.allCases.count, 10)
        XCTAssertEqual(DSPPhase.default, .minimum)
        XCTAssertEqual(DSPPassband.default, .brickWall)
        XCTAssertEqual(DSPPassband.allCases.count, 4)
        XCTAssertEqual(DSPDither.default, .hpTPDFShaped)
        XCTAssertEqual(DSPDither.allCases.count, 5)
        XCTAssertEqual(DSPLimitCeiling.default, .standard)
        XCTAssertEqual(DSPLimitCeiling.allCases.map(\.db), [-0.05, -0.1, -0.3])
        XCTAssertEqual(DSPLimitCeiling.clamped(nil), .standard)
        XCTAssertEqual(DSPLimitCeiling.clamped(-0.05), .tight)
        XCTAssertEqual(DSPLimitCeiling.clamped(-0.1), .standard)
        XCTAssertEqual(DSPLimitCeiling.clamped(-0.3), .dacMargin)
        XCTAssertEqual(DSPLimitCeiling.clamped(-1.0), .dacMargin)
        XCTAssertEqual(DSPLimitCeiling.clamped(0), .tight)
        XCTAssertEqual(DSPLimitCeiling.standard.pickerLabel, "−0.1 dBFS")
        XCTAssertEqual(DSPUserConfig.maxCount, 40)
        XCTAssertEqual(DSPUserConfig.sanitizeName("  Night  "), "Night")
        XCTAssertEqual(DSPUserConfig.sanitizeName(""), "")
        XCTAssertEqual(DSPUserConfig.factory.count, 6)
    }

    func testFactoryMatchesNamedBuildersForEveryPhase() {
        let n = 31
        let m = 2
        for phase in DSPPhase.singleKernelCases {
            let viaFactory = DSPSincKernel.make(length: n, multiplier: m, phase: phase)
            let named: [Double]
            switch phase {
            case .linear:
                named = DSPSincKernel.make(length: n, multiplier: m)
            case .passbandLinear:
                named = DSPSincKernel.makePassbandLinear(length: n, multiplier: m)
            case .intermediate:
                named = DSPSincKernel.makeIntermediate(length: n, multiplier: m)
            case .minimum:
                named = DSPSincKernel.makeLive(length: n, multiplier: m)
            case .maximum:
                named = DSPSincKernel.makeMaximum(length: n, multiplier: m)
            case .apodizing:
                named = DSPSincKernel.makeApodizing(length: n, multiplier: m)
            case .mainLobe:
                named = DSPSincKernel.makeMainLobe(length: n, multiplier: m)
            case .gaussian:
                named = DSPSincKernel.makeGaussian(length: n, multiplier: m)
            case .hybridBands, .hybridTransient:
                XCTFail("hybrid should not be in singleKernelCases")
                continue
            @unknown default:
                XCTFail("phase \(phase)")
                continue
            }
            XCTAssertEqual(viaFactory.count, named.count, "\(phase)")
            for i in viaFactory.indices {
                XCTAssertEqual(viaFactory[i], named[i], accuracy: 1e-15, "factory mismatch \(phase) at \(i)")
            }
        }
    }

    func testEveryKernelMatchesLinearDCGain() {
        let n = 63
        let m = 4
        let linear = DSPSincKernel.make(length: n, multiplier: m)
        let want = linear.reduce(0, +)
        for phase in DSPPhase.singleKernelCases {
            let h = DSPSincKernel.make(length: n, multiplier: m, phase: phase)
            XCTAssertEqual(h.reduce(0, +), want, accuracy: 1e-9, "DC \(phase)")
        }
    }

    func testEveryKernelIsOddLengthSymmetricOrMinPhaseFrontLoaded() {
        let n = 31
        let m = 2
        for phase in DSPPhase.singleKernelCases {
            let h = DSPSincKernel.make(length: n, multiplier: m, phase: phase)
            XCTAssertEqual(h.count, n)
            switch phase {
            case .minimum, .passbandLinear, .intermediate:
                XCTAssertNotEqual(DSPSincKernel.peakIndex(h), (n - 1) / 2, "\(phase) should not peak at N/2")
            case .maximum:
                XCTAssertGreaterThan(DSPSincKernel.peakIndex(h), (n - 1) / 2, "max-phase peak should sit after N/2")
            case .linear, .apodizing:
                XCTAssertEqual(DSPSincKernel.peakIndex(h), (n - 1) / 2, "\(phase) should be linear-phase centered")
                for i in 0..<n {
                    XCTAssertEqual(h[i], h[n - 1 - i], accuracy: 1e-12, "\(phase) symmetry at \(i)")
                }
            case .mainLobe:
                XCTAssertEqual(DSPSincKernel.peakIndex(h), m - 1, "main-lobe peak at L-1")
                XCTAssertNotEqual(DSPSincKernel.peakIndex(h), (n - 1) / 2, "main-lobe must not sit at N/2")
            case .gaussian:
                XCTAssertEqual(DSPSincKernel.peakIndex(h), 0, "gaussian peak at t=0")
            case .hybridBands, .hybridTransient:
                break
            @unknown default:
                XCTFail("phase \(phase)")
            }
        }
    }

    /// The Hann interpolating sinc is filled from the outside in like the
    /// Kaiser: `h[i]` and `h[N−1−i]` are one computed value (linear phase to
    /// the bit), the lower half and the centre tap are exactly the pointwise
    /// `sin(f_c x)/x · ½(1 − cos 2πi/(N−1)) · L` the full pass computed, and
    /// odd / even lengths, non-brick cutoffs, and every live multiplier hold.
    func testHannSincIsSymmetricToTheBitAndKeepsThePointwiseHalf() {
        func pointwise(_ i: Int, length: Int, multiplier: Int, cutoff: Double) -> Double {
            let center = Double(length - 1) / 2.0
            let denom = Double(length - 1)
            let val: Double
            if Double(i) == center {
                val = cutoff
            } else {
                let x = Double.pi * (Double(i) - center)
                val = sin(cutoff * x) / x
            }
            let w = 0.5 * (1.0 - cos(2.0 * Double.pi * Double(i) / denom))
            return val * w * Double(multiplier)
        }
        for (length, multiplier, cutoff) in [
            (3, 1, 1.0), (4, 2, 0.5), (31, 2, 0.5), (32, 2, 0.45), (63, 4, 0.25),
            (255, 8, 0.125 * 0.9), (256, 8, 0.125), (4_095, 16, 0.0625), (16_384, 4, 0.25),
        ] {
            let h = DSPSincKernel.interpolatingSinc(length: length, multiplier: multiplier, cutoff: cutoff)
            XCTAssertEqual(h.count, length)
            let half = length / 2
            for i in 0..<half {
                XCTAssertEqual(
                    h[i].bitPattern,
                    pointwise(i, length: length, multiplier: multiplier, cutoff: cutoff).bitPattern,
                    "lower half \(i) of \(length)"
                )
                XCTAssertEqual(h[i].bitPattern, h[length - 1 - i].bitPattern, "mirror \(i) of \(length)")
            }
            if length & 1 != 0 {
                XCTAssertEqual(
                    h[half].bitPattern,
                    pointwise(half, length: length, multiplier: multiplier, cutoff: cutoff).bitPattern,
                    "centre of \(length)"
                )
                XCTAssertEqual(h[half], cutoff * Double(multiplier), "centre is the sinc limit under a unit window")
                XCTAssertEqual(DSPSincKernel.peakIndex(h), half)
            }
            XCTAssertTrue(h.allSatisfy(\.isFinite))
        }
        // `make` (brick wall) is this function at cutoff 1/L.
        let brick = DSPSincKernel.make(length: 63, multiplier: 4)
        XCTAssertEqual(brick, DSPSincKernel.interpolatingSinc(length: 63, multiplier: 4, cutoff: 0.25))
    }

    func testApodizingUnscaledCenterTapIsNinetyPercentOfBrickWall() {
        let n = 31
        let m = 2
        let center = (n - 1) / 2
        let brick = DSPSincKernel.interpolatingSinc(length: n, multiplier: m, cutoff: 1.0 / Double(m))
        let apod = DSPSincKernel.interpolatingSinc(
            length: n,
            multiplier: m,
            cutoff: DSPSincKernel.apodizingNyquistFraction / Double(m)
        )
        XCTAssertEqual(DSPSincKernel.apodizingNyquistFraction, 0.90, accuracy: 1e-15)
        XCTAssertEqual(brick[center], 1.0, accuracy: 1e-15)
        XCTAssertEqual(apod[center], 0.90, accuracy: 1e-15)
        XCTAssertEqual(apod[center] / brick[center], 0.90, accuracy: 1e-15)
    }

    func testApodizingAttenuatesNearOriginalNyquistMoreThanBrickWall() {
        let n = 255
        let m = 2
        let linear = DSPSincKernel.make(length: n, multiplier: m)
        let apod = DSPSincKernel.makeApodizing(length: n, multiplier: m)
        let fftN = 2_048
        let fNyquist = 0.5 / Double(m)
        let k = Int((0.95 * fNyquist) * Double(fftN))
        let hLin = dftMag(linear, k: k, fftN: fftN)
        let hApod = dftMag(apod, k: k, fftN: fftN)
        XCTAssertLessThan(hApod, hLin, "apodizing should be lower near original Nyquist")
        XCTAssertGreaterThan(hLin / hApod, 1.5)
    }

    func testMainLobeHasNoSidelobesAndNoNegativeTaps() {
        let n = 63
        let m = 4
        let h = DSPSincKernel.makeMainLobe(length: n, multiplier: m)
        let peak = m - 1
        for i in 0..<n {
            let dist = abs(i - peak)
            if dist >= m {
                XCTAssertEqual(h[i], 0.0, accuracy: 1e-15, "sidelobe at \(i)")
            } else {
                XCTAssertGreaterThan(h[i], 0.0, "main lobe should be positive at \(i)")
            }
        }
        XCTAssertEqual(signChanges(h), 0)
        XCTAssertEqual(DSPSincKernel.peakIndex(h), peak)
        XCTAssertTrue(h.suffix(n - (2 * m - 1)).allSatisfy { abs($0) < 1e-15 })
    }

    func testMainLobeRaisedCosineWindowGolden() {
        let n = 9
        let m = 2
        let peak = m - 1
        let h = DSPSincKernel.makeMainLobe(length: n, multiplier: m)
        XCTAssertEqual(DSPSincKernel.peakIndex(h), peak)
        XCTAssertEqual(h[peak + 2], 0, accuracy: 1e-15)
        let cutoff = 1.0 / Double(m)
        let nOff = 1.0
        let sinc = sin(cutoff * Double.pi * nOff) / (Double.pi * nOff)
        let w = 0.5 * (1.0 + cos(Double.pi * nOff / Double(m)))
        var unscaled = [Double](repeating: 0.0, count: n)
        unscaled[peak] = cutoff * Double(m)
        unscaled[peak - 1] = sinc * w * Double(m)
        unscaled[peak + 1] = sinc * w * Double(m)
        let matched = DSPSincKernel.dcMatch(unscaled, to: DSPSincKernel.make(length: n, multiplier: m))
        XCTAssertEqual(h[peak], matched[peak], accuracy: 1e-15)
        XCTAssertEqual(h[peak - 1], matched[peak - 1], accuracy: 1e-15)
        XCTAssertEqual(h[peak + 1], matched[peak + 1], accuracy: 1e-15)
    }

    func testGaussianTapsAreNonNegativeCausalAndMatchSigmaRatio() {
        let n = 31
        let m = 2
        let h = DSPSincKernel.makeGaussian(length: n, multiplier: m)
        XCTAssertEqual(DSPSincKernel.gaussianSigmaPerMultiplier, 0.28, accuracy: 1e-15)
        XCTAssertEqual(DSPSincKernel.peakIndex(h), 0)
        for v in h {
            XCTAssertGreaterThanOrEqual(v, -1e-18)
        }
        XCTAssertEqual(signChanges(h), 0)
        let sigma = DSPSincKernel.gaussianSigmaPerMultiplier * Double(m)
        let expectedRatio = exp(-1.0 / (2.0 * sigma * sigma))
        XCTAssertEqual(h[1] / h[0], expectedRatio, accuracy: 1e-12)
        for i in 1..<n {
            XCTAssertLessThanOrEqual(h[i], h[i - 1] + 1e-15)
        }
    }

    func testTapLengthClampsLegacyTwoAndFourMillionToOneMillion() {
        XCTAssertEqual(DSPSincKernel.TapLength.allowed, [16_384, 32_768, 65_536, 131_072, 262_144, 1_048_576])
        XCTAssertEqual(DSPSincKernel.TapLength.default, 1_048_576)
        XCTAssertEqual(DSPSincKernel.TapLength.clamped(16_384), 16_384)
        XCTAssertEqual(DSPSincKernel.TapLength.clamped(32_768), 32_768)
        XCTAssertEqual(DSPSincKernel.TapLength.clamped(65_536), 65_536)
        XCTAssertEqual(DSPSincKernel.TapLength.clamped(131_072), 131_072)
        XCTAssertEqual(DSPSincKernel.TapLength.clamped(262_144), 262_144)
        XCTAssertEqual(DSPSincKernel.TapLength.clamped(1_048_576), 1_048_576)
        XCTAssertEqual(DSPSincKernel.TapLength.clamped(250_000), 262_144)
        XCTAssertEqual(DSPSincKernel.TapLength.clamped(1_000_000), 1_048_576)
        XCTAssertEqual(DSPSincKernel.TapLength.clamped(2_000_000), 1_048_576)
        XCTAssertEqual(DSPSincKernel.TapLength.clamped(4_000_000), 1_048_576)
        XCTAssertEqual(DSPSincKernel.TapLength.clamped(0), 1_048_576)
        XCTAssertEqual(DSPSincKernel.TapLength.clamped(-1), 1_048_576)
    }

    func testMultiplierModeClampsInvalidStoredValuesToAuto() {
        XCTAssertEqual(DSPLive.allowedMultipliers, [2, 4, 8, 16])
        XCTAssertEqual(DSPMultiplierMode.clamped(0), .auto)
        for mode in DSPLive.allowedMultipliers {
            XCTAssertEqual(DSPMultiplierMode.clamped(mode), DSPMultiplierMode.clamped(mode))
        }
        XCTAssertEqual(DSPMultiplierMode.clamped(1), .auto)
        XCTAssertEqual(DSPMultiplierMode.clamped(3), .auto)
        XCTAssertEqual(DSPMultiplierMode.clamped(32), .auto)
        XCTAssertEqual(DSPMultiplierMode.clamped(-1), .auto)
    }

    func testDSPPersistRestoreMapping() {
        let missing = DSPPersistedKnobs.restored(
            isUpsamplingEnabled: nil,
            upsampleMultiplierMode: nil,
            upsampleFilterLength: nil,
            dspPhaseRaw: nil,
            dspPassbandRaw: nil,
            dspAllowImaging: nil,
            dspSoloDelta: nil
        )
        XCTAssertEqual(missing, DSPSettings.default.knobs)
        XCTAssertEqual(missing.dspPhase, .hybridTransient)
        XCTAssertEqual(missing.advanced.prototype, .kaiser)
        XCTAssertEqual(missing.advanced.hybridSplit, .hpss)
        XCTAssertEqual(missing.advanced.convolve, .spectralMix)

        let kept = DSPPersistedKnobs.restored(
            isUpsamplingEnabled: true,
            upsampleMultiplierMode: 8,
            upsampleFilterLength: 65_536,
            dspPhaseRaw: "gaussian",
            dspPassbandRaw: "sox",
            dspAllowImaging: true,
            dspSoloDelta: true
        )
        XCTAssertEqual(
            kept,
            DSPPersistedKnobs(
                isUpsamplingEnabled: true,
                upsampleMultiplierMode: .times8,
                upsampleFilterLength: 65_536,
                dspPhase: .gaussian,
                dspPassband: .sox,
                dspAllowImaging: true,
                dspSoloDelta: false,
                dspDither: .hpTPDFShaped,
                advanced: DSPAdvancedKnobs(
                    prototype: DSPUserConfig.defaultPreset.prototype,
                    phaseMath: DSPUserConfig.defaultPreset.phaseMath,
                    hybridSplit: DSPUserConfig.defaultPreset.hybridSplit,
                    convolve: DSPCompatible.clampConvolve(
                        DSPUserConfig.defaultPreset.convolve,
                        phase: .gaussian
                    )
                )
            )
        )

        let clamped = DSPPersistedKnobs.restored(
            isUpsamplingEnabled: true,
            upsampleMultiplierMode: 1,
            upsampleFilterLength: 2_000_000,
            dspPhaseRaw: "not-a-kernel",
            dspPassbandRaw: "nope",
            dspAllowImaging: nil,
            dspSoloDelta: nil
        )
        XCTAssertEqual(clamped.isUpsamplingEnabled, true)
        XCTAssertEqual(clamped.upsampleMultiplierMode, .auto)
        XCTAssertEqual(clamped.upsampleFilterLength, 1_048_576)
        XCTAssertEqual(clamped.dspPhase, DSPUserConfig.defaultPreset.phase)
        XCTAssertEqual(clamped.dspPassband, DSPUserConfig.defaultPreset.passband)
        XCTAssertEqual(clamped.dspAllowImaging, DSPUserConfig.defaultPreset.allowImaging)
        XCTAssertEqual(clamped.dspSoloDelta, false)
        XCTAssertEqual(clamped.dspDither, .default)

        XCTAssertEqual(
            DSPPersistedKnobs.restored(
                isUpsamplingEnabled: true,
                upsampleMultiplierMode: 4,
                upsampleFilterLength: 4_000_000,
                dspPhaseRaw: "hybridTransient",
                dspPassbandRaw: "steep",
                dspAllowImaging: false,
                dspSoloDelta: false
            ).upsampleFilterLength,
            1_048_576
        )
        XCTAssertEqual(DSPPhase(rawValue: "minimum"), .minimum)
        XCTAssertEqual(DSPPhase(rawValue: "intermediate"), .intermediate)
        XCTAssertEqual(DSPPhase(rawValue: "maximum"), .maximum)
        XCTAssertNil(DSPPhase(rawValue: "nope"))
        XCTAssertEqual(DSPPassband(rawValue: "sox"), .sox)
        XCTAssertNil(DSPPassband(rawValue: "nope"))
        XCTAssertEqual(DSPDither(rawValue: "tpdf"), .tpdf)
        XCTAssertEqual(DSPDither(rawValue: "truncate"), .truncate)
        XCTAssertNil(DSPDither(rawValue: "nope"))
    }

    func testDSPDitherModesMapToCConstants() {
        XCTAssertEqual(DSPDither.hpTPDFShaped.cMode, Int32(quantapDitherModeHPTPDFShaped))
        XCTAssertEqual(DSPDither.hpTPDF.cMode, Int32(quantapDitherModeHPTPDF))
        XCTAssertEqual(DSPDither.tpdf.cMode, Int32(quantapDitherModeTPDF))
        XCTAssertEqual(DSPDither.rpdf.cMode, Int32(quantapDitherModeRPDF))
        XCTAssertEqual(DSPDither.truncate.cMode, Int32(quantapDitherModeTruncate))
    }
}
