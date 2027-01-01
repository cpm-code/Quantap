@testable import Quantap
import Testing

/// Goldens for apodizing, main-lobe, and Gaussian kernels (ringing-reduced interpolators).
struct DSPKernelGoldenTests {
    @Test func dSPPhaseCaseCountIsEightSinglePlusTwoHybrid() {
        #expect(DSPPhase.singleKernelCases.count == 8)
        #expect(DSPPhase.allCases.count == 10)
        #expect(DSPPhase.default == .minimum)
        #expect(DSPPassband.default == .brickWall)
        #expect(DSPPassband.allCases.count == 4)
        #expect(DSPDither.default == .hpTPDFShaped)
        #expect(DSPDither.allCases.count == 6)
        #expect(DSPLimitCeiling.default == .standard)
        #expect(DSPLimitCeiling.allCases.map(\.db) == [-0.05, -0.1, -0.3])
        #expect(DSPLimitCeiling.clamped(nil) == .standard)
        #expect(DSPLimitCeiling.clamped(-0.05) == .tight)
        #expect(DSPLimitCeiling.clamped(-0.1) == .standard)
        #expect(DSPLimitCeiling.clamped(-0.3) == .dacMargin)
        #expect(DSPLimitCeiling.clamped(-1.0) == .dacMargin)
        #expect(DSPLimitCeiling.clamped(0) == .tight)
        #expect(DSPLimitCeiling.standard.pickerLabel == "−0.1 dBFS")
        #expect(DSPUserConfig.maxCount == 40)
        #expect(DSPUserConfig.sanitizeName("  Night  ") == "Night")
        #expect(DSPUserConfig.sanitizeName("") == "")
        #expect(DSPUserConfig.factory.count == 7)
    }

    @Test func factoryMatchesNamedBuildersForEveryPhase() {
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
                Issue.record("hybrid should not be in singleKernelCases")
                continue
            @unknown default:
                Issue.record("phase \(phase)")
                continue
            }
            #expect(viaFactory.count == named.count, "\(phase)")
            for i in viaFactory.indices {
                #expect(abs(viaFactory[i] - named[i]) <= 1e-15, "factory mismatch \(phase) at \(i)")
            }
        }
    }

    @Test func everyKernelMatchesLinearDCGain() {
        let n = 63
        let m = 4
        let linear = DSPSincKernel.make(length: n, multiplier: m)
        let want = linear.reduce(0, +)
        for phase in DSPPhase.singleKernelCases {
            let h = DSPSincKernel.make(length: n, multiplier: m, phase: phase)
            #expect(abs((h.reduce(0, +)) - want) <= 1e-9, "DC \(phase)")
        }
    }

    @Test func everyKernelIsOddLengthSymmetricOrMinPhaseFrontLoaded() {
        let n = 31
        let m = 2
        for phase in DSPPhase.singleKernelCases {
            let h = DSPSincKernel.make(length: n, multiplier: m, phase: phase)
            #expect(h.count == n)
            switch phase {
            case .minimum, .passbandLinear, .intermediate:
                #expect(DSPSincKernel.peakIndex(h) != (n - 1) / 2, "\(phase) should not peak at N/2")
            case .maximum:
                #expect(DSPSincKernel.peakIndex(h) > (n - 1) / 2, "max-phase peak should sit after N/2")
            case .linear, .apodizing:
                #expect(DSPSincKernel.peakIndex(h) == (n - 1) / 2, "\(phase) should be linear-phase centered")
                for i in 0..<n {
                    #expect(abs(h[i] - h[n - 1 - i]) <= 1e-12, "\(phase) symmetry at \(i)")
                }
            case .mainLobe:
                #expect(DSPSincKernel.peakIndex(h) == m - 1, "main-lobe peak at L-1")
                #expect(DSPSincKernel.peakIndex(h) != (n - 1) / 2, "main-lobe must not sit at N/2")
            case .gaussian:
                #expect(DSPSincKernel.peakIndex(h) == 0, "gaussian peak at t=0")
            case .hybridBands, .hybridTransient:
                break
            @unknown default:
                Issue.record("phase \(phase)")
            }
        }
    }

    /// The Hann interpolating sinc is filled from the outside in like the
    /// Kaiser: `h[i]` and `h[N−1−i]` are one computed value (linear phase to
    /// the bit), the lower half and the centre tap are exactly the pointwise
    /// `sin(f_c x)/x · ½(1 − cos 2πi/(N−1)) · L` the full pass computed, and
    /// odd / even lengths, non-brick cutoffs, and every live multiplier hold.
    @Test func hannSincIsSymmetricToTheBitAndKeepsThePointwiseHalf() {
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
            #expect(h.count == length)
            let half = length / 2
            for i in 0..<half {
                #expect(h[i].bitPattern == pointwise(i, length: length, multiplier: multiplier, cutoff: cutoff).bitPattern, "lower half \(i) of \(length)")
                #expect(h[i].bitPattern == h[length - 1 - i].bitPattern, "mirror \(i) of \(length)")
            }
            if length & 1 != 0 {
                #expect(h[half].bitPattern == pointwise(half, length: length, multiplier: multiplier, cutoff: cutoff).bitPattern, "centre of \(length)")
                #expect(h[half] == cutoff * Double(multiplier), "centre is the sinc limit under a unit window")
                #expect(DSPSincKernel.peakIndex(h) == half)
            }
            let allSatisfyKeyPath1 = h.allSatisfy(\.isFinite)
            #expect(allSatisfyKeyPath1)
        }
        // `make` (brick wall) is this function at cutoff 1/L.
        let brick = DSPSincKernel.make(length: 63, multiplier: 4)
        #expect(brick == DSPSincKernel.interpolatingSinc(length: 63, multiplier: 4, cutoff: 0.25))
    }

    @Test func apodizingCutoffIsMidpointBetweenTwentyKHzAndNyquist() {
        let n = 31
        let m = 2
        let center = (n - 1) / 2
        let expectedFraction = (20.0 / 22.05 + 1.0) * 0.5
        let brick = DSPSincKernel.interpolatingSinc(length: n, multiplier: m, cutoff: 1.0 / Double(m))
        let apod = DSPSincKernel.interpolatingSinc(
            length: n,
            multiplier: m,
            cutoff: DSPSincKernel.apodizingNyquistFraction / Double(m)
        )
        #expect(abs((DSPSincKernel.apodizingNyquistFraction) - expectedFraction) <= 1e-15)
        #expect(abs(brick[center] - 1.0) <= 1e-15)
        #expect(abs(apod[center] - expectedFraction) <= 1e-15)
        #expect(abs((apod[center] / brick[center]) - expectedFraction) <= 1e-15)
    }

    @Test func apodizingAttenuatesAtOriginalNyquistWhileStayingFlatAtTwentyKHz() {
        let n = 255
        let m = 2
        let linear = DSPSincKernel.make(length: n, multiplier: m)
        let apod = DSPSincKernel.makeApodizing(length: n, multiplier: m)
        let fftN = 2_048
        let fNyquist = 0.5 / Double(m)
        let bin20k = Int(((20.0 / 22.05) * fNyquist) * Double(fftN))
        let binNyquist = Int(fNyquist * Double(fftN))
        let h20k = dftMag(apod, k: bin20k, fftN: fftN)
        let hLinNyq = dftMag(linear, k: binNyquist, fftN: fftN)
        let hApodNyq = dftMag(apod, k: binNyquist, fftN: fftN)
        #expect(abs(h20k - Double(m)) / Double(m) < 0.05, "apodizing should stay flat through 20 kHz")
        #expect(hApodNyq < hLinNyq, "apodizing should attenuate at original Nyquist")
        #expect(hLinNyq / max(hApodNyq, 1e-12) > 10.0)
    }

    @Test func mainLobeHasNoSidelobesAndNoNegativeTaps() {
        let n = 63
        let m = 4
        let h = DSPSincKernel.makeMainLobe(length: n, multiplier: m)
        let peak = m - 1
        for i in 0..<n {
            let dist = abs(i - peak)
            if dist >= m {
                #expect(abs(h[i] - 0.0) <= 1e-15, "sidelobe at \(i)")
            } else {
                #expect(h[i] > 0.0, "main lobe should be positive at \(i)")
            }
        }
        #expect(signChanges(h) == 0)
        #expect(DSPSincKernel.peakIndex(h) == peak)
        #expect(h.suffix(n - (2 * m - 1)).allSatisfy { abs($0) < 1e-15 })
    }

    @Test func mainLobeRaisedCosineWindowGolden() {
        let n = 9
        let m = 2
        let peak = m - 1
        let h = DSPSincKernel.makeMainLobe(length: n, multiplier: m)
        #expect(DSPSincKernel.peakIndex(h) == peak)
        #expect(abs(h[peak + 2] - 0) <= 1e-15)
        let cutoff = 1.0 / Double(m)
        let nOff = 1.0
        let sinc = sin(cutoff * Double.pi * nOff) / (Double.pi * nOff)
        let w = 0.5 * (1.0 + cos(Double.pi * nOff / Double(m)))
        var unscaled = [Double](repeating: 0.0, count: n)
        unscaled[peak] = cutoff * Double(m)
        unscaled[peak - 1] = sinc * w * Double(m)
        unscaled[peak + 1] = sinc * w * Double(m)
        let matched = DSPSincKernel.dcMatch(unscaled, to: DSPSincKernel.make(length: n, multiplier: m))
        #expect(abs(h[peak] - matched[peak]) <= 1e-15)
        #expect(abs(h[peak - 1] - matched[peak - 1]) <= 1e-15)
        #expect(abs(h[peak + 1] - matched[peak + 1]) <= 1e-15)
    }

    @Test func gaussianTapsAreNonNegativeCausalAndMatchSigmaRatio() {
        let n = 31
        let m = 2
        let h = DSPSincKernel.makeGaussian(length: n, multiplier: m)
        #expect(abs((DSPSincKernel.gaussianSigmaPerMultiplier) - 0.28) <= 1e-15)
        #expect(DSPSincKernel.peakIndex(h) == 0)
        for v in h {
            #expect(v >= -1e-18)
        }
        #expect(signChanges(h) == 0)
        let sigma = DSPSincKernel.gaussianSigmaPerMultiplier * Double(m)
        let expectedRatio = exp(-1.0 / (2.0 * sigma * sigma))
        #expect(abs((h[1] / h[0]) - expectedRatio) <= 1e-12)
        for i in 1..<n {
            #expect(h[i] <= h[i - 1] + 1e-15)
        }
    }

    @Test func tapLengthClampsLegacyTwoAndFourMillionToOneMillion() {
        #expect(DSPSincKernel.TapLength.allowed == [16_384, 32_768, 65_536, 131_072, 262_144, 1_048_576])
        #expect(DSPSincKernel.TapLength.default == 1_048_576)
        #expect(DSPSincKernel.TapLength.clamped(16_384) == 16_384)
        #expect(DSPSincKernel.TapLength.clamped(32_768) == 32_768)
        #expect(DSPSincKernel.TapLength.clamped(65_536) == 65_536)
        #expect(DSPSincKernel.TapLength.clamped(131_072) == 131_072)
        #expect(DSPSincKernel.TapLength.clamped(262_144) == 262_144)
        #expect(DSPSincKernel.TapLength.clamped(1_048_576) == 1_048_576)
        #expect(DSPSincKernel.TapLength.clamped(250_000) == 262_144)
        #expect(DSPSincKernel.TapLength.clamped(1_000_000) == 1_048_576)
        #expect(DSPSincKernel.TapLength.clamped(2_000_000) == 1_048_576)
        #expect(DSPSincKernel.TapLength.clamped(4_000_000) == 1_048_576)
        #expect(DSPSincKernel.TapLength.clamped(0) == 1_048_576)
        #expect(DSPSincKernel.TapLength.clamped(-1) == 1_048_576)
    }

    @Test func multiplierModeClampsInvalidStoredValuesToAuto() {
        #expect(DSPLive.allowedMultipliers == [2, 4, 8, 16])
        #expect(DSPMultiplierMode.clamped(0) == .auto)
        for mode in DSPLive.allowedMultipliers {
            #expect(DSPMultiplierMode.clamped(mode).storedInt == mode)
        }
        #expect(DSPMultiplierMode.clamped(1) == .times1)
        #expect(DSPMultiplierMode.clamped(3) == .auto)
        #expect(DSPMultiplierMode.clamped(32) == .auto)
        #expect(DSPMultiplierMode.clamped(-1) == .auto)
    }

    @Test func dSPPersistRestoreMapping() {
        let missing = DSPPersistedParameters.restored(
            isUpsamplingEnabled: nil,
            upsampleMultiplierMode: nil,
            upsampleFilterLength: nil,
            dspPhaseRaw: nil,
            dspPassbandRaw: nil,
            dspAllowImaging: nil,
            dspSoloDelta: nil
        )
        #expect(missing == DSPSettings.default.parameters)
        #expect(missing.dspPhase == .hybridTransient)
        #expect(missing.advanced.prototype == .kaiser)
        #expect(missing.advanced.hybridSplit == .hpss)
        #expect(missing.advanced.convolve == .spectralMix)

        let kept = DSPPersistedParameters.restored(
            isUpsamplingEnabled: true,
            upsampleMultiplierMode: 8,
            upsampleFilterLength: 65_536,
            dspPhaseRaw: "gaussian",
            dspPassbandRaw: "sox",
            dspAllowImaging: true,
            dspSoloDelta: true
        )
        #expect(kept == DSPPersistedParameters(
            isUpsamplingEnabled: true,
            upsampleMultiplierMode: .times8,
            upsampleFilterLength: 65_536,
            dspPhase: .gaussian,
            dspPassband: .sox,
            dspAllowImaging: true,
            dspSoloDelta: false,
            dspDither: .hpTPDFShaped,
            advanced: DSPAdvancedParameters(
                prototype: DSPUserConfig.defaultPreset.prototype,
                phaseMath: DSPUserConfig.defaultPreset.phaseMath,
                hybridSplit: DSPUserConfig.defaultPreset.hybridSplit,
                convolve: DSPCompatible.clampConvolve(
                    DSPUserConfig.defaultPreset.convolve,
                    phase: .gaussian
                )
            )
        ))

        let clamped = DSPPersistedParameters.restored(
            isUpsamplingEnabled: true,
            upsampleMultiplierMode: 3,
            upsampleFilterLength: 2_000_000,
            dspPhaseRaw: "not-a-kernel",
            dspPassbandRaw: "nope",
            dspAllowImaging: nil,
            dspSoloDelta: nil
        )
        #expect(clamped.isUpsamplingEnabled == true)
        #expect(clamped.upsampleMultiplierMode == .auto)
        #expect(clamped.upsampleFilterLength == 1_048_576)
        #expect(clamped.dspPhase == DSPUserConfig.defaultPreset.phase)
        #expect(clamped.dspPassband == DSPUserConfig.defaultPreset.passband)
        #expect(clamped.dspAllowImaging == DSPUserConfig.defaultPreset.allowImaging)
        #expect(clamped.dspSoloDelta == false)
        #expect(clamped.dspDither == .default)

        #expect(DSPPersistedParameters.restored(
            isUpsamplingEnabled: true,
            upsampleMultiplierMode: 4,
            upsampleFilterLength: 4_000_000,
            dspPhaseRaw: "hybridTransient",
            dspPassbandRaw: "steep",
            dspAllowImaging: false,
            dspSoloDelta: false
        ).upsampleFilterLength == 1_048_576)
        #expect(DSPPhase(rawValue: "minimum") == .minimum)
        #expect(DSPPhase(rawValue: "intermediate") == .intermediate)
        #expect(DSPPhase(rawValue: "maximum") == .maximum)
        #expect(DSPPhase(rawValue: "nope") == nil)
        #expect(DSPPassband(rawValue: "sox") == .sox)
        #expect(DSPPassband(rawValue: "nope") == nil)
        #expect(DSPDither(rawValue: "tpdf") == .tpdf)
        #expect(DSPDither(rawValue: "truncate") == .truncate)
        #expect(DSPDither(rawValue: "nope") == nil)
    }

    @Test func dSPDitherModesMapToCConstants() {
        #expect(DSPDither.hpTPDFShaped.cMode == Int32(quantapDitherModeHPTPDFShaped))
        #expect(DSPDither.hpTPDF.cMode == Int32(quantapDitherModeHPTPDF))
        #expect(DSPDither.tpdf.cMode == Int32(quantapDitherModeTPDF))
        #expect(DSPDither.rpdf.cMode == Int32(quantapDitherModeRPDF))
        #expect(DSPDither.truncate.cMode == Int32(quantapDitherModeTruncate))
    }
}
