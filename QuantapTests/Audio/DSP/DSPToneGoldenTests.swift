@testable import Quantap
import Testing

/// Locked SOS / |H| / impulse / C++ / live TAP goldens for Cookbook RBJ and
/// Analog-matched (Massberg both branches, Vicanek LPF/HPF, Orfanidis peak,
/// Orfanidis/HPF-mix shelves). 44.1 kHz unless a test names another rate.
struct DSPToneGoldenTests {
    let fs = StreamFormat.cdRate

    @Test func cookbookPeakOneKilohertzKnownVector() {
        let sos = sos(.peak, hz: 1_000, gainDb: 6, q: 1, .cookbook)
        assertSOS(sos, (1.0476300262002127, -1.8849912524567818, 0.85665646092212566, -1.8849912524567818, 0.90428648712233828))
        #expect(abs((sos.magnitude(atHz: 1_000, sampleRate: fs)) - pow(10, 6.0 / 20)) <= 1e-12)
        #expect(abs((sos.magnitude(atHz: 1, sampleRate: fs)) - 1) <= 1e-5)
        #expect(abs((sos.magnitude(atHz: fs / 2, sampleRate: fs)) - 1) <= 1e-12)
    }

    @Test func orfanidisPeakOneKilohertzKnownVector() {
        let cookbook = sos(.peak, hz: 1_000, gainDb: 6, q: 1, .cookbook)
        let matched = sos(.peak, hz: 1_000, gainDb: 6, q: 1, .analogMatched)
        #expect(matched != cookbook)
        assertSOS(matched, (1.0492490527555356, -1.8875993530670583, 0.85763234209041517, -1.8846820333983512, 0.90396407517724342))
        #expect(abs((matched.magnitude(atHz: 1_000, sampleRate: fs)) - pow(10, 6.0 / 20)) <= 1e-12)
        let analog = DSPToneSOS.analogPeakMag(omega: .pi, omega0: 2 * .pi * 1_000 / fs, q: 1, gainLinear: pow(10, 6.0 / 20))
        #expect(abs((matched.magnitude(atHz: fs / 2, sampleRate: fs)) - analog) <= 1e-12)
    }

    @Test func orfanidisPeakOneKilohertzCutKnownVector() {
        let cookbook = sos(.peak, hz: 1_000, gainDb: -6, q: 1, .cookbook)
        let matched = sos(.peak, hz: 1_000, gainDb: -6, q: 1, .analogMatched)
        assertSOS(cookbook, (0.95453545143893181, -1.7992909761222717, 0.86317351021544697, -1.7992909761222717, 0.81770896165437890))
        #expect(matched != cookbook)
        assertSOS(matched, (0.95306257115391479, -1.7962199045582203, 0.86153432571919419, -1.7990002927425561, 0.81737728505744456))
        #expect(abs((matched.magnitude(atHz: 1_000, sampleRate: fs)) - pow(10, -6.0 / 20)) <= 1e-12)
        let analog = DSPToneSOS.analogPeakMag(omega: .pi, omega0: 2 * .pi * 1_000 / fs, q: 1, gainLinear: pow(10, -6.0 / 20))
        #expect(abs((matched.magnitude(atHz: fs / 2, sampleRate: fs)) - analog) <= 1e-12)
        #expect(abs((cookbook.magnitude(atHz: fs / 2, sampleRate: fs)) - 1) <= 1e-12)
    }

    @Test func orfanidisPeakSixteenKilohertzKnownVector() {
        let cookbook = sos(.peak, hz: 16_000, gainDb: 6, q: 1, .cookbook)
        let matched = sos(.peak, hz: 16_000, gainDb: 6, q: 1, .analogMatched)
        assertSOS(cookbook, (1.2107957542807388, 1.0261373016932014, 0.36560586143334495, 1.0261373016932014, 0.57640161571408388))
        assertSOS(matched, (1.4838790523800924, 0.43356452183367888, -0.16853919100757372, 0.60164501649116153, 0.14725936671503614))
        #expect(abs((cookbook.magnitude(atHz: fs / 2, sampleRate: fs)) - 1) <= 1e-12)
        #expect(abs((matched.magnitude(atHz: fs / 2, sampleRate: fs)) - 1.6161146406377196) <= 1e-12)
        let analog = DSPToneSOS.analogPeakMag(omega: .pi, omega0: 2 * .pi * 16_000 / fs, q: 1, gainLinear: pow(10, 6.0 / 20))
        #expect(abs(analog - 1.6161146406377196) <= 1e-12)
        #expect(abs((matched.magnitude(atHz: fs / 2, sampleRate: fs)) - analog) <= 1e-12)
        #expect(abs((matched.magnitude(atHz: 16_000, sampleRate: fs)) - pow(10, 6.0 / 20)) <= 1e-12)
    }

    @Test func orfanidisPeakSixteenKilohertzCutKnownVector() {
        let cookbook = sos(.peak, hz: 16_000, gainDb: -6, q: 1, .cookbook)
        let matched = sos(.peak, hz: 16_000, gainDb: -6, q: 1, .analogMatched)
        assertSOS(cookbook, (0.82590312731484605, 0.84749000652283268, 0.47605189700759204, 0.84749000652283268, 0.30195502432243793))
        assertSOS(
            matched,
            (0.67390937178878108, 0.40545421510340957, 0.099239467312943794,
             0.29218319453883784, -0.11358014033370341)
        )
        #expect(abs((cookbook.magnitude(atHz: fs / 2, sampleRate: fs)) - 1) <= 1e-12)
        #expect(abs((matched.magnitude(atHz: fs / 2, sampleRate: fs)) - 0.61876798517548193) <= 1e-12)
        let analog = DSPToneSOS.analogPeakMag(omega: .pi, omega0: 2 * .pi * 16_000 / fs, q: 1, gainLinear: pow(10, -6.0 / 20))
        #expect(abs(analog - 0.61876798517548193) <= 1e-12)
        #expect(abs((matched.magnitude(atHz: fs / 2, sampleRate: fs)) - analog) <= 1e-12)
        #expect(abs((matched.magnitude(atHz: 16_000, sampleRate: fs)) - pow(10, -6.0 / 20)) <= 1e-12)
        #expect(matched != cookbook)
    }

    @Test func cookbookLowShelfAutoEQKnownVector() {
        let sos = sos(.lowShelf, hz: 105, gainDb: 6.4, q: 0.70, .cookbook)
        assertSOS(sos, (1.0039658920014898, -1.9821439580173703, 0.97849870599968347, -1.9822275440367469, 0.98238101198179728))
        #expect(abs((sos.magnitude(atHz: 1, sampleRate: fs)) - pow(10, 6.4 / 20)) <= 1e-3)
        #expect(abs((sos.magnitude(atHz: fs / 2, sampleRate: fs)) - 1) <= 1e-12)
    }

    @Test func analogMatchedLowShelfKnownVector() {
        let matched = sos(.lowShelf, hz: 105, gainDb: 6.4, q: 0.70, .analogMatched)
        assertSOS(matched, (1.0115775006259138, -1.9785149940228552, 0.96740010932894704, -1.9786339492187139, 0.97885537112495957))
        #expect(abs((matched.magnitude(atHz: fs / 2, sampleRate: fs)) - 1) <= 1e-5)
    }

    @Test func cookbookLowShelfCutKnownVector() {
        let sos = sos(.lowShelf, hz: 105, gainDb: -6.4, q: 0.70, .cookbook)
        assertSOS(sos, (0.99604977416754303, -1.9743972975864854, 0.97850038513095128, -1.9743140417507621, 0.97463341513421797))
        #expect(abs((sos.magnitude(atHz: 1, sampleRate: fs)) - pow(10, -6.4 / 20)) <= 1e-3)
        #expect(abs((sos.magnitude(atHz: fs / 2, sampleRate: fs)) - 1) <= 1e-12)
    }

    @Test func analogMatchedLowShelfCutKnownVector() {
        let matched = sos(.lowShelf, hz: 105, gainDb: -6.4, q: 0.70, .analogMatched)
        assertSOS(matched, (0.99445865980655346, -1.9786908847550899, 0.98433820413596496, -1.9786339492187139, 0.97885537112495957))
        #expect(abs((matched.magnitude(atHz: 1, sampleRate: fs)) - 0.47858280700022671) <= 1e-12)
        #expect(abs((matched.magnitude(atHz: fs / 2, sampleRate: fs)) - 1) <= 1e-5)
        let analogDC = DSPToneSOS.analogLowShelfMag(omega: 0, omega0: 2 * .pi * 105 / fs, q: 0.70, gainLinear: pow(10, -6.4 / 20))
        #expect(abs((matched.magnitude(atHz: 1, sampleRate: fs)) - analogDC) <= 1e-4)
    }

    @Test func cookbookHighShelfKnownVector() {
        let sos = sos(.highShelf, hz: 10_000, gainDb: -2.1, q: 0.70, .cookbook)
        assertSOS(sos, (0.87705260910876315, -0.088035509480928309, 0.14775390402345531, -0.24021837041568292, 0.17698937406697307))
        #expect(abs((sos.magnitude(atHz: 1, sampleRate: fs)) - 1) <= 1e-10)
        #expect(abs((sos.magnitude(atHz: fs / 2, sampleRate: fs)) - 0.78523563461007184) <= 1e-12)
    }

    @Test func analogMatchedHighShelfKnownVector() {
        let matched = sos(.highShelf, hz: 10_000, gainDb: -2.1, q: 0.70, .analogMatched)
        assertSOS(
            matched,
            (0.92172861213744350, -0.23576919804298307, 0.052360831481985698,
             -0.39231197376809618, 0.13063221934454225)
        )
        #expect(abs((matched.magnitude(atHz: 1, sampleRate: fs)) - 1) <= 1e-8)
        #expect(abs((matched.magnitude(atHz: fs / 2, sampleRate: fs)) - 0.79442086396459954) <= 1e-12)
        let analog = DSPToneSOS.analogHighShelfMag(omega: .pi, omega0: 2 * .pi * 10_000 / fs, q: 0.70, gainLinear: pow(10, -2.1 / 20))
        #expect(abs(analog - 0.79585099527681520) <= 1e-12)
        #expect(abs((matched.magnitude(atHz: fs / 2, sampleRate: fs)) - analog) <= 0.02)
    }

    @Test func cookbookHighShelfBoostKnownVector() {
        let sos = sos(.highShelf, hz: 10_000, gainDb: 6, q: 0.70, .cookbook)
        assertSOS(sos, (1.4545968180634197, -0.53499346592275787, 0.27771665491568126, 0.030487357282100870, 0.16683264977424220))
        #expect(abs((sos.magnitude(atHz: 1, sampleRate: fs)) - 1) <= 1e-10)
        #expect(abs((sos.magnitude(atHz: fs / 2, sampleRate: fs)) - 1.9952623149688795) <= 1e-12)
    }

    @Test func analogMatchedHighShelfBoostKnownVector() {
        let cookbook = sos(.highShelf, hz: 10_000, gainDb: 6, q: 0.70, .cookbook)
        let matched = sos(.highShelf, hz: 10_000, gainDb: 6, q: 0.70, .analogMatched)
        assertSOS(matched, (1.3627257368254648, -1.1177634474190259, 0.49335795617000711, -0.39231197376809618, 0.13063221934454225))
        #expect(matched != cookbook)
        #expect(abs((matched.magnitude(atHz: 1, sampleRate: fs)) - 1) <= 1e-8)
        #expect(abs((matched.magnitude(atHz: fs / 2, sampleRate: fs)) - 1.9526960697991573) <= 1e-12)
        let analog = DSPToneSOS.analogHighShelfMag(omega: .pi, omega0: 2 * .pi * 10_000 / fs, q: 0.70, gainLinear: pow(10, 6.0 / 20))
        #expect(abs(analog - 1.9609139445136459) <= 1e-12)
        #expect(abs((matched.magnitude(atHz: fs / 2, sampleRate: fs)) - analog) <= 0.02)
    }

    @Test func cookbookHighpassTwentyHertzKnownVector() {
        let sos = sos(.lowCut, hz: 20, gainDb: 0, q: 0.707, .cookbook)
        assertSOS(sos, (0.99798681257812016, -1.9959736251562403, 0.99798681257812016, -1.9959695734500613, 0.99597767686241923))
        #expect(abs((sos.magnitude(atHz: 20, sampleRate: fs)) - 0.707) <= 1e-9)
        #expect(abs((sos.magnitude(atHz: fs / 2, sampleRate: fs)) - 1) <= 1e-12)
    }

    @Test func analogMatchedHighpassTwentyHertzKnownVector() {
        let cookbook = sos(.lowCut, hz: 20, gainDb: 0, q: 0.707, .cookbook)
        let matched = sos(.lowCut, hz: 20, gainDb: 0, q: 0.707, .analogMatched)
        // Float drift across hosts ~1.3e-11 on b1; keep golden, widen this assert only.
        assertSOS(
            matched,
            (0.99798681214422547, -1.9959736242884509, 0.99798681214422547,
             -1.9959695734626655, 0.99597767686405381),
            accuracy: 1e-10
        )
        #expect(abs((matched.b0) - (cookbook.b0)) <= 1e-9)
        #expect(abs((matched.magnitude(atHz: 20, sampleRate: fs)) - 0.707) <= 1e-9)
    }

    @Test func cookbookHighpassEightyHertzKnownVector() {
        let sos = sos(.lowCut, hz: 80, gainDb: 0, q: 0.707, .cookbook)
        assertSOS(sos, (0.99197154197241422, -1.9839430839448284, 0.99197154197241422, -1.9838786460782998, 0.98400752181135731))
        #expect(abs((sos.magnitude(atHz: 80, sampleRate: fs)) - 0.707) <= 1e-12)
        #expect(abs((sos.magnitude(atHz: fs / 2, sampleRate: fs)) - 1) <= 1e-12)
    }

    @Test func analogMatchedHighpassEightyHertzKnownVector() {
        let cookbook = sos(.lowCut, hz: 80, gainDb: 0, q: 0.707, .cookbook)
        let matched = sos(.lowCut, hz: 80, gainDb: 0, q: 0.707, .analogMatched)
        assertSOS(matched, (0.99197153606731914, -1.9839430721346383, 0.99197153606731914, -1.9838786489666347, 0.98400752190843166))
        #expect(abs((matched.b0) - (cookbook.b0)) <= 1e-8)
        #expect(abs((matched.magnitude(atHz: 80, sampleRate: fs)) - 0.707) <= 1e-12)
    }

    @Test func cookbookHighpassSixteenKilohertzKnownVector() {
        let sos = sos(.lowCut, hz: 16_000, gainDb: 0, q: 0.707, .cookbook)
        assertSOS(sos, (0.11356323150104224, -0.22712646300208447, 0.11356323150104224, 0.84709449604335052, 0.30134742204751952))
        #expect(abs((sos.magnitude(atHz: 16_000, sampleRate: fs)) - 0.707) <= 1e-12)
        #expect(abs((sos.magnitude(atHz: fs / 2, sampleRate: fs)) - 1) <= 1e-12)
    }

    @Test func vicanekHighpassSixteenKilohertzKnownVector() {
        let cookbook = sos(.lowCut, hz: 16_000, gainDb: 0, q: 0.707, .cookbook)
        let matched = sos(.lowCut, hz: 16_000, gainDb: 0, q: 0.707, .analogMatched)
        assertSOS(
            matched,
            (0.21062748346362328, -0.42125496692724657, 0.21062748346362328,
             0.016306966674025640, 0.039781728753577113)
        )
        #expect(matched != cookbook)
        #expect(abs((matched.magnitude(atHz: 16_000, sampleRate: fs)) - 0.707) <= 1e-12)
        #expect(abs((matched.magnitude(atHz: fs / 2, sampleRate: fs)) - 0.82318584206476753) <= 1e-12)
        #expect(abs((cookbook.magnitude(atHz: fs / 2, sampleRate: fs)) - 1) <= 1e-12)
        let analog = DSPToneSOS.analogHighpassMag(omega: .pi, omega0: 2 * .pi * 16_000 / fs, q: 0.707)
        #expect(abs(analog - 0.88473006964107770) <= 1e-12)
        #expect(abs(matched.magnitude(atHz: fs / 2, sampleRate: fs) - analog) < abs(cookbook.magnitude(atHz: fs / 2, sampleRate: fs) - analog))
    }

    struct HighCutNyquistCase: Sendable {
        let q: Double
        let coeffs: (Double, Double, Double, Double, Double)
    }

    private static let highCutNyquistCases: [HighCutNyquistCase] = [
        HighCutNyquistCase(q: 1.2, coeffs: (0.62711011471657496, 1.2542202294331499, 0.62711011471657496, 0.98903586290398626, 0.51940459596231336)),
        HighCutNyquistCase(q: 0.707, coeffs: (0.53711047952271751, 1.0742209590454350, 0.53711047952271751, 0.84709449604335052, 0.30134742204751952)),
        HighCutNyquistCase(q: 0.4, coeffs: (0.42355265524018382, 0.84710531048036763, 0.42355265524018382, 0.66799873902540607, 0.026211881935329133)),
    ]

    @Test(arguments: highCutNyquistCases)
    func cookbookHighCutZerosNyquist(_ c: HighCutNyquistCase) {
        let sos = sos(.highCut, hz: 16_000, gainDb: 0, q: c.q, .cookbook)
        assertSOS(sos, c.coeffs)
        #expect(abs((sos.magnitude(atHz: fs / 2, sampleRate: fs)) - 0) <= 1e-15)
        #expect(abs((sos.magnitude(atHz: 16_000, sampleRate: fs)) - c.q) <= 1e-12)
    }

    @Test func massbergHighCutSixteenKilohertzKnownVector() {
        let matched = sos(.highCut, hz: 16_000, gainDb: 0, q: 1.2, .analogMatched)
        assertSOS(matched, (1.0759173362038419, 0.54400660335025819, -0.059996855964013454, 0.43579621311471012, 0.12413087047537660))
        #expect(abs((matched.magnitude(atHz: fs / 2, sampleRate: fs)) - 0.68558784864772793) <= 1e-12)
        let analog = DSPToneSOS.analogLowpassMag(omega: .pi, omega0: 2 * .pi * 16_000 / fs, q: 1.2)
        #expect(abs(analog - 0.68558784864772793) <= 1e-12)
        #expect(abs((matched.magnitude(atHz: fs / 2, sampleRate: fs)) - analog) <= 1e-12)
        #expect(abs((matched.magnitude(atHz: 1, sampleRate: fs)) - 1) <= 1e-8)
    }
}
