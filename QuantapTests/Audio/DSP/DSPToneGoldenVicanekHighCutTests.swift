@testable import Quantap
import XCTest

extension DSPToneGoldenTests {
    func testVicanekHighCutLowQDoesNotZeroNyquist() {
        let cookbook = sos(.highCut, hz: 16_000, gainDb: 0, q: 0.4, .cookbook)
        let matched = sos(.highCut, hz: 16_000, gainDb: 0, q: 0.4, .analogMatched)
        XCTAssertNotEqual(matched, cookbook)
        assertSOS(matched, (0.56158957463762871, 0.11140868078066957, 0, -0.33035094282473743, 0.0033491982430356492))
        XCTAssertEqual(matched.b2, 0, accuracy: 1e-15, "Vicanek §4.1 sets b2 = 0")
        XCTAssertEqual(matched.magnitude(atHz: fs / 2, sampleRate: fs), 0.33754281040754786, accuracy: 1e-12)
        XCTAssertEqual(cookbook.magnitude(atHz: fs / 2, sampleRate: fs), 0, accuracy: 1e-15)
        XCTAssertEqual(matched.magnitude(atHz: 16_000, sampleRate: fs), 0.4, accuracy: 1e-12)
        XCTAssertEqual(matched.magnitude(atHz: 1, sampleRate: fs), 1, accuracy: 1e-8)
        let analog = DSPToneSOS.analogLowpassMag(omega: .pi, omega0: 2 * .pi * 16_000 / fs, q: 0.4)
        XCTAssertEqual(analog, 0.28084137661998015, accuracy: 1e-12)
        XCTAssertNotEqual(
            matched.magnitude(atHz: fs / 2, sampleRate: fs),
            analog,
            accuracy: 0.01,
            "Vicanek LPF locks |H|(ω0)=Q and b2=0, not analog Nyquist"
        )
    }

    func testMassbergHighCutButterworthSixteenKilohertzKnownVector() {
        let cookbook = sos(.highCut, hz: 16_000, gainDb: 0, q: 0.707, .cookbook)
        let matched = sos(.highCut, hz: 16_000, gainDb: 0, q: 0.707, .analogMatched)
        XCTAssertNotEqual(matched, cookbook)
        assertSOS(
            matched,
            (0.79960517839492773, 0.31719514619701472, -0.050203268929895822,
             0.069394656123795653, -0.0027976004617490070)
        )
        XCTAssertEqual(cookbook.magnitude(atHz: fs / 2, sampleRate: fs), 0, accuracy: 1e-15)
        XCTAssertEqual(matched.magnitude(atHz: fs / 2, sampleRate: fs), 0.46583655540256558, accuracy: 1e-12)
        let analog = DSPToneSOS.analogLowpassMag(omega: .pi, omega0: 2 * .pi * 16_000 / fs, q: 0.707)
        XCTAssertEqual(matched.magnitude(atHz: fs / 2, sampleRate: fs), analog, accuracy: 1e-12)
        XCTAssertEqual(matched.magnitude(atHz: 1, sampleRate: fs), 1, accuracy: 1e-8)
    }

    func testMassbergHighCutNinetySixKilohertzKnownVector() {
        let cookbook = sos(.highCut, hz: 16_000, gainDb: 0, q: 1.2, .cookbook, sampleRate: 96_000)
        let matched = sos(.highCut, hz: 16_000, gainDb: 0, q: 1.2, .analogMatched, sampleRate: 96_000)
        assertSOS(cookbook, (0.18370953248090552, 0.36741906496181104, 0.18370953248090552, -0.73483812992362230, 0.46967625984724437))
        assertSOS(
            matched,
            (0.48577273590684134, 0.20395422568867558, -0.025592848459736361,
             -0.74171413383870766, 0.40584824697448818)
        )
        XCTAssertEqual(cookbook.magnitude(atHz: StreamFormat.dvdRate, sampleRate: 96_000), 0, accuracy: 1e-15)
        XCTAssertEqual(matched.magnitude(atHz: StreamFormat.dvdRate, sampleRate: 96_000), 0.11930999725437870, accuracy: 1e-12)
        let analog = DSPToneSOS.analogLowpassMag(omega: .pi, omega0: 2 * .pi * 16_000 / 96_000, q: 1.2)
        XCTAssertEqual(analog, 0.11930999725437871, accuracy: 1e-12)
        XCTAssertEqual(matched.magnitude(atHz: StreamFormat.dvdRate, sampleRate: 96_000), analog, accuracy: 1e-12)
        XCTAssertNotEqual(matched, cookbook)
    }

    func testAnalogMatchedPeakSixteenKilohertzAtNinetySixKilohertzIsCookbook() {
        let cookbook = sos(.peak, hz: 16_000, gainDb: 6, q: 1, .cookbook, sampleRate: 96_000)
        let matched = sos(.peak, hz: 16_000, gainDb: 6, q: 1, .analogMatched, sampleRate: 96_000)
        assertSOS(cookbook, (1.2335136769697717, -0.76537474245965720, 0.29723580794954246, -0.76537474245965720, 0.53074948491931395))
        assertSOS(matched, (cookbook.b0, cookbook.b1, cookbook.b2, cookbook.a1, cookbook.a2))
        XCTAssertEqual(matched.magnitude(atHz: StreamFormat.dvdRate, sampleRate: 96_000), 1, accuracy: 1e-12)
        let analog = DSPToneSOS.analogPeakMag(omega: .pi, omega0: 2 * .pi * 16_000 / 96_000, q: 1, gainLinear: pow(10, 6.0 / 20))
        XCTAssertEqual(analog, 1.0937418432910113, accuracy: 1e-12)
    }

    func testSameNormalizedFrequencyFortyEightEqualsNinetySix() {
        let at48 = sos(.highCut, hz: 8_000, gainDb: 0, q: 1.2, .analogMatched, sampleRate: StreamFormat.dvdRate)
        let at96 = sos(.highCut, hz: 16_000, gainDb: 0, q: 1.2, .analogMatched, sampleRate: 96_000)
        assertSOS(at48, (at96.b0, at96.b1, at96.b2, at96.a1, at96.a2))
    }

    func testNotchCookbookKnownVectorAndAnalogMatchedIsIdentical() {
        let cookbook = sos(.notch, hz: 60, gainDb: 0, q: 10, .cookbook)
        let matched = sos(.notch, hz: 60, gainDb: 0, q: 10, .analogMatched)
        assertSOS(cookbook, (0.99957276024579689, -1.9990724744264503, 0.99957276024579689, -1.9990724744264503, 0.99914552049159377))
        assertSOS(matched, (cookbook.b0, cookbook.b1, cookbook.b2, cookbook.a1, cookbook.a2))
        // Notch null floats across hosts; widen this assert only.
        XCTAssertEqual(cookbook.magnitude(atHz: 60, sampleRate: fs), 0, accuracy: 1e-10)
        XCTAssertEqual(cookbook.magnitude(atHz: fs / 2, sampleRate: fs), 1, accuracy: 1e-12)
    }

    func testAnalogMatchedPeakImpulseEightTaps() {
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

    func testOrfanidisPeakImpulseEightTaps() {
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

    func testMassbergImpulseEightTaps() {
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

    func testVicanekLowpassImpulseEightTaps() {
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

    func testVicanekHighpassImpulseEightTaps() {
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

    func testTrimIsExactLinearGainOnAnalogMatchedPeak() {
        var curve = DSPToneCurve.default
        curve.on = true
        curve.trimDb = -6
        curve.bands[5] = DSPToneBand(
            enabled: true, kind: .peak, frequency: 1_000, gainDb: 6, q: 1, topology: .analogMatched
        )
        let first = processImpulse(curve, frames: 4)
        let trim = pow(10.0, -6.0 / 20)
        XCTAssertEqual(first, 1.0476300262002127 * trim, accuracy: 1e-12)
    }

    func testTrimIsExactLinearGainOnMassberg() {
        var curve = DSPToneCurve.default
        curve.on = true
        curve.trimDb = -6
        curve.bands[5] = DSPToneBand(
            enabled: true, kind: .highCut, frequency: 16_000, gainDb: 0, q: 1.2, topology: .analogMatched
        )
        let first = processImpulse(curve, frames: 4)
        XCTAssertEqual(first, 1.0759173362038419 * pow(10.0, -6.0 / 20), accuracy: 1e-12)
    }

    func testCascadeFirstTapIsProductOfB0() {
        var curve = DSPToneCurve.default
        curve.on = true
        curve.bands[4] = DSPToneBand(
            enabled: true, kind: .highCut, frequency: 16_000, gainDb: 0, q: 1.2, topology: .analogMatched
        )
        curve.bands[5] = DSPToneBand(
            enabled: true, kind: .peak, frequency: 16_000, gainDb: 6, q: 1, topology: .analogMatched
        )
        let first = processImpulse(curve, frames: 4)
        XCTAssertEqual(first, 1.0759173362038419 * 1.8378283936689059, accuracy: 1e-12)
    }

    func testLiveToneTapCookbookVersusAnalogMatchedSixteenKilohertzPeak() {
        let cook = liveToneTap0(DSPToneBand(enabled: true, kind: .peak, frequency: 16_000, gainDb: 6, q: 1, topology: .cookbook))
        let match = liveToneTap0(DSPToneBand(enabled: true, kind: .peak, frequency: 16_000, gainDb: 6, q: 1, topology: .analogMatched))
        XCTAssertEqual(Double(cook), 1.2107957542807388, accuracy: 1e-5)
        XCTAssertEqual(Double(match), 1.8378283936689059, accuracy: 1e-5)
        XCTAssertNotEqual(cook, match, accuracy: 1e-4)
    }

    /// Default slope 12 must keep analog-matched Massberg (OPRA multi-slope cascades stay Cookbook), not fall back to Cookbook@0.707.
    func testMakeAllTwelveDbOctPreservesAnalogMatchedHighCut() throws {
        let band = DSPToneBand(enabled: true, kind: .highCut, frequency: 16_000, gainDb: 0, q: 1.2, topology: .analogMatched)
        let direct = try XCTUnwrap(DSPToneSOS.make(band: band, sampleRate: fs))
        var clamped = band
        clamped.slope = 12
        let all = DSPToneSOS.makeAll(band: clamped, sampleRate: fs)
        XCTAssertEqual(all.count, 1)
        XCTAssertEqual(all[0].b0, direct.b0, accuracy: 1e-15)
        XCTAssertEqual(all[0].b0, 1.0759173362038419, accuracy: 1e-12)
    }

    func testLiveToneTapMassbergVicanekOrfanidisCutAndHighpass() {
        XCTAssertEqual(
            Double(liveToneTap0(
                DSPToneBand(
                    enabled: true, kind: .highCut, frequency: 16_000, gainDb: 0, q: 1.2, topology: .analogMatched
                )
            )),
            1.0759173362038419,
            accuracy: 1e-5
        )
        XCTAssertEqual(
            Double(liveToneTap0(
                DSPToneBand(
                    enabled: true, kind: .highCut, frequency: 16_000, gainDb: 0, q: 0.4, topology: .analogMatched
                )
            )),
            0.56158957463762871,
            accuracy: 1e-5
        )
        XCTAssertEqual(
            Double(liveToneTap0(
                DSPToneBand(
                    enabled: true, kind: .peak, frequency: 16_000, gainDb: -6, q: 1, topology: .analogMatched
                )
            )),
            0.53045873745276095,
            accuracy: 1e-5
        )
        XCTAssertEqual(
            Double(liveToneTap0(
                DSPToneBand(
                    enabled: true, kind: .lowCut, frequency: 16_000, gainDb: 0, q: 0.707, topology: .analogMatched
                )
            )),
            0.21062748346362328,
            accuracy: 1e-5
        )
    }
}

extension DSPToneGoldenTests {
    func testZeroGainAndDisabledYieldNoSOS() {
        XCTAssertNil(
            DSPToneSOS.make(
                band: DSPToneBand(
                    enabled: false, kind: .peak, frequency: 1_000, gainDb: 6, q: 1, topology: .analogMatched
                ),
                sampleRate: fs
            )
        )
        XCTAssertNil(
            DSPToneSOS.make(
                band: DSPToneBand(
                    enabled: true, kind: .peak, frequency: 1_000, gainDb: 0, q: 1, topology: .analogMatched
                ),
                sampleRate: fs
            )
        )
        XCTAssertNil(
            DSPToneSOS.make(
                band: DSPToneBand(
                    enabled: true, kind: .peak, frequency: 1_000, gainDb: 0.04, q: 1, topology: .analogMatched
                ),
                sampleRate: fs
            )
        )
        XCTAssertNotNil(
            DSPToneSOS.make(
                band: DSPToneBand(
                    enabled: true, kind: .peak, frequency: 1_000, gainDb: 0.05, q: 1, topology: .analogMatched
                ),
                sampleRate: fs
            )
        )
    }

    func testHighCutIgnoresGain() {
        let zero = sos(.highCut, hz: 16_000, gainDb: 0, q: 1.2, .analogMatched)
        let loud = sos(.highCut, hz: 16_000, gainDb: 12, q: 1.2, .analogMatched)
        assertSOS(loud, (zero.b0, zero.b1, zero.b2, zero.a1, zero.a2))
    }

    func testFrequencyClampIsNinetyPercentNyquist() throws {
        let raw = DSPToneBand(enabled: true, kind: .highCut, frequency: 30_000, gainDb: 0, q: 1.2, topology: .analogMatched)
        let clamped = DSPToneBand(enabled: true, kind: .highCut, frequency: 0.90 * fs / 2, gainDb: 0, q: 1.2, topology: .analogMatched)
        let a = try XCTUnwrap(DSPToneSOS.make(band: raw, sampleRate: fs))
        let b = try XCTUnwrap(DSPToneSOS.make(band: clamped, sampleRate: fs))
        assertSOS(a, (b.b0, b.b1, b.b2, b.a1, b.a2))
    }

    func testAnalogPrototypeNyquistLocks() {
        let w16k = 2 * Double.pi * 16_000 / fs
        XCTAssertEqual(DSPToneSOS.analogLowpassMag(omega: .pi, omega0: w16k, q: 1.2), 0.68558784864772793, accuracy: 1e-15)
        XCTAssertEqual(DSPToneSOS.analogLowpassMag(omega: .pi, omega0: w16k, q: 0.707), 0.46583655540256558, accuracy: 1e-15)
        XCTAssertEqual(DSPToneSOS.analogLowpassMag(omega: .pi, omega0: w16k, q: 0.4), 0.28084137661998015, accuracy: 1e-15)
        XCTAssertEqual(
            DSPToneSOS.analogPeakMag(omega: .pi, omega0: w16k, q: 1, gainLinear: pow(10, 6.0 / 20)),
            1.6161146406377196,
            accuracy: 1e-15
        )
        XCTAssertEqual(
            DSPToneSOS.analogPeakMag(omega: .pi, omega0: w16k, q: 1, gainLinear: pow(10, -6.0 / 20)),
            0.61876798517548193,
            accuracy: 1e-15
        )
        XCTAssertEqual(
            DSPToneSOS.analogPeakMag(
                omega: .pi,
                omega0: 2 * .pi * 1_000 / fs,
                q: 1,
                gainLinear: pow(10, 6.0 / 20)
            ),
            1.0015400328165271,
            accuracy: 1e-15
        )
        XCTAssertEqual(DSPToneSOS.analogHighpassMag(omega: .pi, omega0: 2 * .pi * 20 / fs, q: 0.707), 1, accuracy: 1e-6)
        XCTAssertEqual(DSPToneSOS.analogHighpassMag(omega: .pi, omega0: w16k, q: 0.707), 0.88473006964107770, accuracy: 1e-15)
        XCTAssertEqual(
            DSPToneSOS.analogLowShelfMag(
                omega: 0,
                omega0: 2 * .pi * 105 / fs,
                q: 0.70,
                gainLinear: pow(10, 6.4 / 20)
            ),
            pow(10, 6.4 / 20),
            accuracy: 1e-15
        )
        XCTAssertEqual(
            DSPToneSOS.analogHighShelfMag(
                omega: .pi,
                omega0: 2 * .pi * 10_000 / fs,
                q: 0.70,
                gainLinear: pow(10, -2.1 / 20)
            ),
            0.79585099527681520,
            accuracy: 1e-15
        )
        XCTAssertEqual(
            DSPToneSOS.analogHighShelfMag(
                omega: .pi,
                omega0: 2 * .pi * 10_000 / fs,
                q: 0.70,
                gainLinear: pow(10, 6.0 / 20)
            ),
            1.9609139445136459,
            accuracy: 1e-15
        )
        XCTAssertEqual(
            DSPToneSOS.analogHighShelfMag(
                omega: 0,
                omega0: 2 * .pi * 10_000 / fs,
                q: 0.70,
                gainLinear: pow(10, 6.0 / 20)
            ),
            1,
            accuracy: 1e-15
        )
        XCTAssertEqual(
            DSPToneSOS.analogLowpassMag(omega: .pi, omega0: 2 * .pi * 16_000 / 96_000, q: 1.2),
            0.11930999725437871,
            accuracy: 1e-15
        )
        XCTAssertEqual(
            DSPToneSOS.analogPeakMag(
                omega: .pi,
                omega0: 2 * .pi * 16_000 / 96_000,
                q: 1,
                gainLinear: pow(10, 6.0 / 20)
            ),
            1.0937418432910113,
            accuracy: 1e-15
        )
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
            XCTFail("sos \(kind) \(topology) \(hz) @ \(rate)")
            return .identity
        }
        return sos
    }

    func assertSOS(
        _ got: DSPToneSOS,
        _ want: (Double, Double, Double, Double, Double),
        accuracy: Double = 1e-12,
        file: StaticString = #filePath,
        line: UInt = #line
    ) {
        XCTAssertEqual(got.b0, want.0, accuracy: accuracy, "b0", file: file, line: line)
        XCTAssertEqual(got.b1, want.1, accuracy: accuracy, "b1", file: file, line: line)
        XCTAssertEqual(got.b2, want.2, accuracy: accuracy, "b2", file: file, line: line)
        XCTAssertEqual(got.a1, want.3, accuracy: accuracy, "a1", file: file, line: line)
        XCTAssertEqual(got.a2, want.4, accuracy: accuracy, "a2", file: file, line: line)
        assertStable(got, file: file, line: line)
    }

    func assertStable(
        _ sos: DSPToneSOS,
        file: StaticString = #filePath,
        line: UInt = #line
    ) {
        XCTAssertTrue(sos.b0.isFinite && sos.b1.isFinite && sos.b2.isFinite, file: file, line: line)
        XCTAssertTrue(sos.a1.isFinite && sos.a2.isFinite, file: file, line: line)
        XCTAssertLessThan(abs(sos.a2), 1, "|a2|<1", file: file, line: line)
        XCTAssertLessThan(abs(sos.a1), 1 + sos.a2, "|a1|<1+a2", file: file, line: line)
        XCTAssertGreaterThanOrEqual(abs(sos.b0) + 1e-12, abs(sos.b2), "min-phase |b0|≥|b2|", file: file, line: line)
        XCTAssertGreaterThanOrEqual(sos.b0 + sos.b2 + 1e-12, abs(sos.b1), "min-phase b0+b2≥|b1|", file: file, line: line)
    }

    /// Eight-tap analog-matched rows on live DF1 (`quantap_dsp_tone_eq_process_sos`).
    /// The published edges stay ≤1e-12. Dyadic DF1 samples in
    /// `DSPParametricEQTests` do not replace these.
    func assertImpulse(
        _ sos: DSPToneSOS,
        _ want: [Double],
        file: StaticString = #filePath,
        line: UInt = #line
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
            XCTAssertEqual(left[i], want[i], accuracy: 1e-12, "ir[\(i)]", file: file, line: line)
            XCTAssertEqual(right[i], left[i], "R ir[\(i)]", file: file, line: line)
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
        XCTAssertEqual(right[0], left[0], accuracy: 1e-15)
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
            XCTFail("pipeline")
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
