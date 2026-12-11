@testable import Quantap
import Testing

extension DSPToneGoldenTests {
    @Test func vicanekHighCutLowQDoesNotZeroNyquist() {
        let cookbook = sos(.highCut, hz: 16_000, gainDb: 0, q: 0.4, .cookbook)
        let matched = sos(.highCut, hz: 16_000, gainDb: 0, q: 0.4, .analogMatched)
        #expect(matched != cookbook)
        assertSOS(matched, (0.56158957463762871, 0.11140868078066957, 0, -0.33035094282473743, 0.0033491982430356492))
        #expect(abs((matched.b2) - 0) <= 1e-15, "Vicanek §4.1 sets b2 = 0")
        #expect(abs((matched.magnitude(atHz: fs / 2, sampleRate: fs)) - 0.33754281040754786) <= 1e-12)
        #expect(abs((cookbook.magnitude(atHz: fs / 2, sampleRate: fs)) - 0) <= 1e-15)
        #expect(abs((matched.magnitude(atHz: 16_000, sampleRate: fs)) - 0.4) <= 1e-12)
        #expect(abs((matched.magnitude(atHz: 1, sampleRate: fs)) - 1) <= 1e-8)
        let analog = DSPToneSOS.analogLowpassMag(omega: .pi, omega0: 2 * .pi * 16_000 / fs, q: 0.4)
        #expect(abs(analog - 0.28084137661998015) <= 1e-12)
        #expect(abs((matched.magnitude(atHz: fs / 2, sampleRate: fs)) - analog) > 0.01, "Vicanek LPF locks |H|(ω0)=Q and b2=0, not analog Nyquist")
    }

    @Test func massbergHighCutButterworthSixteenKilohertzKnownVector() {
        let cookbook = sos(.highCut, hz: 16_000, gainDb: 0, q: 0.707, .cookbook)
        let matched = sos(.highCut, hz: 16_000, gainDb: 0, q: 0.707, .analogMatched)
        #expect(matched != cookbook)
        assertSOS(
            matched,
            (0.79960517839492773, 0.31719514619701472, -0.050203268929895822,
             0.069394656123795653, -0.0027976004617490070)
        )
        #expect(abs((cookbook.magnitude(atHz: fs / 2, sampleRate: fs)) - 0) <= 1e-15)
        #expect(abs((matched.magnitude(atHz: fs / 2, sampleRate: fs)) - 0.46583655540256558) <= 1e-12)
        let analog = DSPToneSOS.analogLowpassMag(omega: .pi, omega0: 2 * .pi * 16_000 / fs, q: 0.707)
        #expect(abs((matched.magnitude(atHz: fs / 2, sampleRate: fs)) - analog) <= 1e-12)
        #expect(abs((matched.magnitude(atHz: 1, sampleRate: fs)) - 1) <= 1e-8)
    }

    @Test func massbergHighCutNinetySixKilohertzKnownVector() {
        let cookbook = sos(.highCut, hz: 16_000, gainDb: 0, q: 1.2, .cookbook, sampleRate: 96_000)
        let matched = sos(.highCut, hz: 16_000, gainDb: 0, q: 1.2, .analogMatched, sampleRate: 96_000)
        assertSOS(cookbook, (0.18370953248090552, 0.36741906496181104, 0.18370953248090552, -0.73483812992362230, 0.46967625984724437))
        assertSOS(
            matched,
            (0.48577273590684134, 0.20395422568867558, -0.025592848459736361,
             -0.74171413383870766, 0.40584824697448818)
        )
        #expect(abs((cookbook.magnitude(atHz: StreamFormat.dvdRate, sampleRate: 96_000)) - 0) <= 1e-15)
        #expect(abs((matched.magnitude(atHz: StreamFormat.dvdRate, sampleRate: 96_000)) - 0.11930999725437870) <= 1e-12)
        let analog = DSPToneSOS.analogLowpassMag(omega: .pi, omega0: 2 * .pi * 16_000 / 96_000, q: 1.2)
        #expect(abs(analog - 0.11930999725437871) <= 1e-12)
        #expect(abs((matched.magnitude(atHz: StreamFormat.dvdRate, sampleRate: 96_000)) - analog) <= 1e-12)
        #expect(matched != cookbook)
    }

    @Test func analogMatchedPeakSixteenKilohertzAtNinetySixKilohertzIsCookbook() {
        let cookbook = sos(.peak, hz: 16_000, gainDb: 6, q: 1, .cookbook, sampleRate: 96_000)
        let matched = sos(.peak, hz: 16_000, gainDb: 6, q: 1, .analogMatched, sampleRate: 96_000)
        assertSOS(cookbook, (1.2335136769697717, -0.76537474245965720, 0.29723580794954246, -0.76537474245965720, 0.53074948491931395))
        assertSOS(matched, (cookbook.b0, cookbook.b1, cookbook.b2, cookbook.a1, cookbook.a2))
        #expect(abs((matched.magnitude(atHz: StreamFormat.dvdRate, sampleRate: 96_000)) - 1) <= 1e-12)
        let analog = DSPToneSOS.analogPeakMag(omega: .pi, omega0: 2 * .pi * 16_000 / 96_000, q: 1, gainLinear: pow(10, 6.0 / 20))
        #expect(abs(analog - 1.0937418432910113) <= 1e-12)
    }

    @Test func sameNormalizedFrequencyFortyEightEqualsNinetySix() {
        let at48 = sos(.highCut, hz: 8_000, gainDb: 0, q: 1.2, .analogMatched, sampleRate: StreamFormat.dvdRate)
        let at96 = sos(.highCut, hz: 16_000, gainDb: 0, q: 1.2, .analogMatched, sampleRate: 96_000)
        assertSOS(at48, (at96.b0, at96.b1, at96.b2, at96.a1, at96.a2))
    }

    @Test func notchCookbookKnownVectorAndAnalogMatchedIsIdentical() {
        let cookbook = sos(.notch, hz: 60, gainDb: 0, q: 10, .cookbook)
        let matched = sos(.notch, hz: 60, gainDb: 0, q: 10, .analogMatched)
        assertSOS(cookbook, (0.99957276024579689, -1.9990724744264503, 0.99957276024579689, -1.9990724744264503, 0.99914552049159377))
        assertSOS(matched, (cookbook.b0, cookbook.b1, cookbook.b2, cookbook.a1, cookbook.a2))
        // Notch null floats across hosts; widen this assert only.
        #expect(abs((cookbook.magnitude(atHz: 60, sampleRate: fs)) - 0) <= 1e-10)
        #expect(abs((cookbook.magnitude(atHz: fs / 2, sampleRate: fs)) - 1) <= 1e-12)
    }

    @Test func analogMatchedPeakImpulseEightTaps() {
        assertImpulse(
            sos(.peak, hz: 1_000, gainDb: 6, q: 1, .analogMatched),
            [
                1.0476300262002127,
                0.089782182741688255,
                0.078537413820210678,
                0.066853523404018400,
                0.054997984761337715,
                0.043215982347102146,
                0.031727814251976273,
                0.020727023460346904,
            ]
        )
    }

    @Test func orfanidisPeakImpulseEightTaps() {
        assertImpulse(
            sos(.peak, hz: 16_000, gainDb: 6, q: 1, .analogMatched),
            [
                1.8378283936689059e+00,
                -1.8707094682694791e-01,
                -2.1330060980885635e-01,
                -8.8345298977086470e-02,
                -1.2198167404275234e-01,
                -3.8805871475703441e-02,
                -7.1366190188000639e-02,
                -1.4605158460577567e-02,
            ]
        )
    }

    @Test func massbergImpulseEightTaps() {
        assertImpulse(
            sos(.highCut, hz: 16_000, gainDb: 0, q: 1.2, .analogMatched),
            [
                1.0759173362038419e+00,
                7.5125902608157491e-02,
                -2.2629099533000430e-01,
                8.9291315140775471e-02,
                -1.0823118771329316e-02,
                -6.3671344996795833e-03,
                4.1182562576958836e-03,
                -1.0043625338607958e-03,
            ]
        )
    }

    @Test func vicanekLowpassImpulseEightTaps() {
        assertImpulse(
            sos(.highCut, hz: 16_000, gainDb: 0, q: 0.4, .analogMatched),
            [
                5.6158957463762871e-01,
                2.9693032624275345e-01,
                9.6210338410866986e-02,
                3.0788697476560729e-02,
                9.8488477433599109e-03,
                3.1504586862623808e-03,
                1.0077712537791745e-03,
                3.2236667314083163e-04,
            ]
        )
    }

    @Test func vicanekHighpassImpulseEightTaps() {
        assertImpulse(
            sos(.lowCut, hz: 16_000, gainDb: 0, q: 0.707, .analogMatched),
            [
                2.1062748346362328e-01,
                -4.2468966228072175e-01,
                2.0917375821803980e-01,
                1.3483899444957669e-02,
                -8.5411752106812188e-03,
                -3.9713217074222246e-04,
                3.4625873654157399e-04,
                1.0152174618412696e-05,
            ]
        )
    }

    @Test func trimIsExactLinearGainOnAnalogMatchedPeak() {
        var curve = DSPToneCurve.default
        curve.on = true
        curve.trimDb = -6
        curve.bands[5] = DSPToneBand(
            enabled: true, kind: .peak, frequency: 1_000, gainDb: 6, q: 1, topology: .analogMatched
        )
        let first = processImpulse(curve, frames: 4)
        let trim = pow(10.0, -6.0 / 20)
        #expect(abs(first - (1.0476300262002127 * trim)) <= 1e-12)
    }

    @Test func trimIsExactLinearGainOnMassberg() {
        var curve = DSPToneCurve.default
        curve.on = true
        curve.trimDb = -6
        curve.bands[5] = DSPToneBand(
            enabled: true, kind: .highCut, frequency: 16_000, gainDb: 0, q: 1.2, topology: .analogMatched
        )
        let first = processImpulse(curve, frames: 4)
        #expect(abs(first - (1.0759173362038419 * pow(10.0, -6.0 / 20))) <= 1e-12)
    }

    @Test func cascadeFirstTapIsProductOfB0() {
        var curve = DSPToneCurve.default
        curve.on = true
        curve.bands[4] = DSPToneBand(
            enabled: true, kind: .highCut, frequency: 16_000, gainDb: 0, q: 1.2, topology: .analogMatched
        )
        curve.bands[5] = DSPToneBand(
            enabled: true, kind: .peak, frequency: 16_000, gainDb: 6, q: 1, topology: .analogMatched
        )
        let first = processImpulse(curve, frames: 4)
        #expect(abs(first - (1.0759173362038419 * 1.8378283936689059)) <= 1e-12)
    }

    @Test func liveToneTapCookbookVersusAnalogMatchedSixteenKilohertzPeak() {
        let cook = liveToneTap0(DSPToneBand(enabled: true, kind: .peak, frequency: 16_000, gainDb: 6, q: 1, topology: .cookbook))
        let match = liveToneTap0(DSPToneBand(enabled: true, kind: .peak, frequency: 16_000, gainDb: 6, q: 1, topology: .analogMatched))
        #expect(abs(Double(cook) - 1.2107957542807388) <= 1e-5)
        #expect(abs(Double(match) - 1.8378283936689059) <= 1e-5)
        #expect(abs(cook - match) > 1e-4)
    }

    /// Default slope 12 must keep analog-matched Massberg (OPRA multi-slope cascades stay Cookbook), not fall back to Cookbook@0.707.
    @Test func makeAllTwelveDbOctPreservesAnalogMatchedHighCut() throws {
        let band = DSPToneBand(enabled: true, kind: .highCut, frequency: 16_000, gainDb: 0, q: 1.2, topology: .analogMatched)
        let direct = try #require(DSPToneSOS.make(band: band, sampleRate: fs))
        var clamped = band
        clamped.slope = 12
        let all = DSPToneSOS.makeAll(band: clamped, sampleRate: fs)
        #expect(all.count == 1)
        #expect(abs((all[0].b0) - (direct.b0)) <= 1e-15)
        #expect(abs((all[0].b0) - 1.0759173362038419) <= 1e-12)
    }

    @Test func liveToneTapMassbergVicanekOrfanidisCutAndHighpass() {
        #expect(abs(Double(liveToneTap0(
            DSPToneBand(
                enabled: true, kind: .highCut, frequency: 16_000, gainDb: 0, q: 1.2, topology: .analogMatched
            )
        )) - 1.0759173362038419) <= 1e-5)
        #expect(abs(Double(liveToneTap0(
            DSPToneBand(
                enabled: true, kind: .highCut, frequency: 16_000, gainDb: 0, q: 0.4, topology: .analogMatched
            )
        )) - 0.56158957463762871) <= 1e-5)
        #expect(abs(Double(liveToneTap0(
            DSPToneBand(
                enabled: true, kind: .peak, frequency: 16_000, gainDb: -6, q: 1, topology: .analogMatched
            )
        )) - 0.53045873745276095) <= 1e-5)
        #expect(abs(Double(liveToneTap0(
            DSPToneBand(
                enabled: true, kind: .lowCut, frequency: 16_000, gainDb: 0, q: 0.707, topology: .analogMatched
            )
        )) - 0.21062748346362328) <= 1e-5)
    }
}

extension DSPToneGoldenTests {
    @Test func zeroGainAndDisabledYieldNoSOS() {
        #expect(DSPToneSOS.make(
            band: DSPToneBand(
                enabled: false, kind: .peak, frequency: 1_000, gainDb: 6, q: 1, topology: .analogMatched
            ),
            sampleRate: fs
        ) == nil)
        #expect(DSPToneSOS.make(
            band: DSPToneBand(
                enabled: true, kind: .peak, frequency: 1_000, gainDb: 0, q: 1, topology: .analogMatched
            ),
            sampleRate: fs
        ) == nil)
        #expect(DSPToneSOS.make(
            band: DSPToneBand(
                enabled: true, kind: .peak, frequency: 1_000, gainDb: 0.04, q: 1, topology: .analogMatched
            ),
            sampleRate: fs
        ) == nil)
        #expect(DSPToneSOS.make(
            band: DSPToneBand(
                enabled: true, kind: .peak, frequency: 1_000, gainDb: 0.05, q: 1, topology: .analogMatched
            ),
            sampleRate: fs
        ) != nil)
    }

    @Test func highCutIgnoresGain() {
        let zero = sos(.highCut, hz: 16_000, gainDb: 0, q: 1.2, .analogMatched)
        let loud = sos(.highCut, hz: 16_000, gainDb: 12, q: 1.2, .analogMatched)
        assertSOS(loud, (zero.b0, zero.b1, zero.b2, zero.a1, zero.a2))
    }

    @Test func frequencyClampIsNinetyPercentNyquist() throws {
        let raw = DSPToneBand(enabled: true, kind: .highCut, frequency: 30_000, gainDb: 0, q: 1.2, topology: .analogMatched)
        let clamped = DSPToneBand(enabled: true, kind: .highCut, frequency: 0.90 * fs / 2, gainDb: 0, q: 1.2, topology: .analogMatched)
        let a = try #require(DSPToneSOS.make(band: raw, sampleRate: fs))
        let b = try #require(DSPToneSOS.make(band: clamped, sampleRate: fs))
        assertSOS(a, (b.b0, b.b1, b.b2, b.a1, b.a2))
    }

    @Test func analogPrototypeNyquistLocks() {
        let w16k = 2 * Double.pi * 16_000 / fs
        #expect(abs((DSPToneSOS.analogLowpassMag(omega: .pi, omega0: w16k, q: 1.2)) - 0.68558784864772793) <= 1e-15)
        #expect(abs((DSPToneSOS.analogLowpassMag(omega: .pi, omega0: w16k, q: 0.707)) - 0.46583655540256558) <= 1e-15)
        #expect(abs((DSPToneSOS.analogLowpassMag(omega: .pi, omega0: w16k, q: 0.4)) - 0.28084137661998015) <= 1e-15)
        #expect(abs((DSPToneSOS.analogPeakMag(omega: .pi, omega0: w16k, q: 1, gainLinear: pow(10, 6.0 / 20))) - 1.6161146406377196) <= 1e-15)
        #expect(abs((DSPToneSOS.analogPeakMag(omega: .pi, omega0: w16k, q: 1, gainLinear: pow(10, -6.0 / 20))) - 0.61876798517548193) <= 1e-15)
        #expect(abs((DSPToneSOS.analogPeakMag(
            omega: .pi,
            omega0: 2 * .pi * 1_000 / fs,
            q: 1,
            gainLinear: pow(10, 6.0 / 20)
        )) - 1.0015400328165271) <= 1e-15)
        #expect(abs((DSPToneSOS.analogHighpassMag(omega: .pi, omega0: 2 * .pi * 20 / fs, q: 0.707)) - 1) <= 1e-6)
        #expect(abs((DSPToneSOS.analogHighpassMag(omega: .pi, omega0: w16k, q: 0.707)) - 0.88473006964107770) <= 1e-15)
        #expect(abs((DSPToneSOS.analogLowShelfMag(
            omega: 0,
            omega0: 2 * .pi * 105 / fs,
            q: 0.70,
            gainLinear: pow(10, 6.4 / 20)
        )) - pow(10, 6.4 / 20)) <= 1e-15)
        #expect(abs((DSPToneSOS.analogHighShelfMag(
            omega: .pi,
            omega0: 2 * .pi * 10_000 / fs,
            q: 0.70,
            gainLinear: pow(10, -2.1 / 20)
        )) - 0.79585099527681520) <= 1e-15)
        #expect(abs((DSPToneSOS.analogHighShelfMag(
            omega: .pi,
            omega0: 2 * .pi * 10_000 / fs,
            q: 0.70,
            gainLinear: pow(10, 6.0 / 20)
        )) - 1.9609139445136459) <= 1e-15)
        #expect(abs((DSPToneSOS.analogHighShelfMag(
            omega: 0,
            omega0: 2 * .pi * 10_000 / fs,
            q: 0.70,
            gainLinear: pow(10, 6.0 / 20)
        )) - 1) <= 1e-15)
        #expect(abs((DSPToneSOS.analogLowpassMag(omega: .pi, omega0: 2 * .pi * 16_000 / 96_000, q: 1.2)) - 0.11930999725437871) <= 1e-15)
        #expect(abs((DSPToneSOS.analogPeakMag(
            omega: .pi,
            omega0: 2 * .pi * 16_000 / 96_000,
            q: 1,
            gainLinear: pow(10, 6.0 / 20)
        )) - 1.0937418432910113) <= 1e-15)
    }

    func sos(
        _ kind: DSPToneKind,
        hz: Double,
        gainDb: Double,
        q: Double,
        _ topology: DSPToneTopology,
        sampleRate: Double? = nil
    ) -> DSPToneSOS {
        let rate = sampleRate ?? fs
        let band = DSPToneBand(enabled: true, kind: kind, frequency: hz, gainDb: gainDb, q: q, topology: topology)
        guard let sos = DSPToneSOS.make(band: band, sampleRate: rate) else {
            Issue.record("sos \(kind) \(topology) \(hz) @ \(rate)")
            return .identity
        }
        return sos
    }

    func assertSOS(
        _ got: DSPToneSOS,
        _ want: (Double, Double, Double, Double, Double),
        accuracy: Double = 1e-12,
        sourceLocation: SourceLocation = #_sourceLocation
    ) {
        #expect(abs((got.b0) - (want.0)) <= accuracy, "b0", sourceLocation: sourceLocation)
        #expect(abs((got.b1) - (want.1)) <= accuracy, "b1", sourceLocation: sourceLocation)
        #expect(abs((got.b2) - (want.2)) <= accuracy, "b2", sourceLocation: sourceLocation)
        #expect(abs((got.a1) - (want.3)) <= accuracy, "a1", sourceLocation: sourceLocation)
        #expect(abs((got.a2) - (want.4)) <= accuracy, "a2", sourceLocation: sourceLocation)
        assertStable(got, sourceLocation: sourceLocation)
    }

    func assertStable(
        _ sos: DSPToneSOS,
        sourceLocation: SourceLocation = #_sourceLocation
    ) {
        #expect(sos.b0.isFinite && sos.b1.isFinite && sos.b2.isFinite, sourceLocation: sourceLocation)
        #expect(sos.a1.isFinite && sos.a2.isFinite, sourceLocation: sourceLocation)
        #expect(abs(sos.a2) < 1, "|a2|<1", sourceLocation: sourceLocation)
        #expect(abs(sos.a1) < 1 + sos.a2, "|a1|<1+a2", sourceLocation: sourceLocation)
        #expect(abs(sos.b0) + 1e-12 >= abs(sos.b2), "min-phase |b0|≥|b2|", sourceLocation: sourceLocation)
        #expect(sos.b0 + sos.b2 + 1e-12 >= abs(sos.b1), "min-phase b0+b2≥|b1|", sourceLocation: sourceLocation)
    }

    /// Eight-tap analog-matched rows on live DF1 (`quantap_dsp_tone_eq_process_sos`).
    /// The published edges stay ≤1e-12. Dyadic DF1 samples in
    /// `DSPParametricEQTests` do not replace these.
    func assertImpulse(
        _ sos: DSPToneSOS,
        _ want: [Double],
        sourceLocation: SourceLocation = #_sourceLocation
    ) {
        let frames = want.count
        var left = [Double](repeating: 0, count: frames)
        var right = [Double](repeating: 0, count: frames)
        left[0] = 1
        right[0] = 1
        let coeffs = [sos.b0, sos.b1, sos.b2, sos.a1, sos.a2]
        var stateL = [Double](repeating: 0, count: 4)
        var stateR = [Double](repeating: 0, count: 4)
        coeffs.withUnsafeBufferPointer { c in
            stateL.withUnsafeMutableBufferPointer { sl in
                stateR.withUnsafeMutableBufferPointer { sr in
                    left.withUnsafeMutableBufferPointer { l in
                        right.withUnsafeMutableBufferPointer { r in
                            quantap_dsp_tone_eq_process_sos(
                                c.baseAddress!,
                                1,
                                sl.baseAddress!,
                                sr.baseAddress!,
                                l.baseAddress!,
                                r.baseAddress!,
                                Int32(frames)
                            )
                        }
                    }
                }
            }
        }
        for i in 0..<want.count {
            #expect(abs(left[i] - want[i]) <= 1e-12, "ir[\(i)]", sourceLocation: sourceLocation)
            #expect(right[i] == left[i], "R ir[\(i)]", sourceLocation: sourceLocation)
        }
    }

    func processImpulse(_ curve: DSPToneCurve, frames: Int) -> Double {
        let eq = DSPParametricEQ(sampleRate: fs, curve: curve)
        var left = [Double](repeating: 0, count: frames)
        var right = [Double](repeating: 0, count: frames)
        left[0] = 1
        right[0] = 1
        left.withUnsafeMutableBufferPointer { l in
            right.withUnsafeMutableBufferPointer { r in
                eq.process(left: l.baseAddress!, right: r.baseAddress!, frames: frames)
            }
        }
        #expect(abs(right[0] - left[0]) <= 1e-15)
        return left[0]
    }

    func liveToneTap0(_ band: DSPToneBand) -> Float {
        guard let pipe = DSPLivePipeline(
            phase: .minimum,
            filterLength: DSPSincKernel.TapLength.allowed[0],
            multiplier: 2,
            sampleRate: fs,
            blockFrames: 256,
            truePeakLimit: false
        ) else {
            Issue.record("pipeline")
            return .nan
        }
        var curve = DSPToneCurve.default
        curve.on = true
        curve.bands[5] = band
        pipe.adoptTone(curve)
        pipe.resetRuntime()
        var src = [Float](repeating: 0, count: 512)
        src[0] = 1
        src[1] = 1
        let words = DSPLiveWordFixtures.words(fromFloat: src, frames: 256)
        var packed = [UInt8](repeating: 0, count: pipe.packedBytes)
        var tap = [Float](repeating: 0, count: 512)
        words.withUnsafeBufferPointer { s in
            packed.withUnsafeMutableBufferPointer { d in
                tap.withUnsafeMutableBufferPointer { t in
                    _ = pipe.processWords(s.baseAddress!, packed24: d.baseAddress!, toneTap: t.baseAddress!)
                }
            }
        }
        return tap[0]
    }
}
