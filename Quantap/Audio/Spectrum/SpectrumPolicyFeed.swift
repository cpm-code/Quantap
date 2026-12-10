import Dispatch
import Foundation

typealias SpectrumSmoothing = QuantapSpectrumSmoothing

extension QuantapSpectrumSmoothing: CaseIterable, Equatable, SpectrumKnobPersisted {
    public static var allCases: [QuantapSpectrumSmoothing] {
        [.none, .twelfth, .sixth, .third, .octave]
    }

    static let `default`: QuantapSpectrumSmoothing = .none

    static func spectrumKnobPaint(_ code: Int32, _ out: UnsafeMutablePointer<QuantapSpectrumKnobPaint>?) {
        quantap_spectrum_smoothing_paint(code, out)
    }

    static func spectrumKnobParse(_ raw: String) -> Int32 {
        quantap_spectrum_smoothing_parse(raw)
    }

    var fractionOfOctave: Double {
        spectrumKnobPainted.numeric
    }
}

typealias SpectrumChannel = QuantapSpectrumChannel

extension QuantapSpectrumChannel: CaseIterable, Equatable, SpectrumKnobPersisted {
    public static var allCases: [QuantapSpectrumChannel] {
        [.sum, .left, .right, .both, .difference]
    }

    static let `default`: QuantapSpectrumChannel = .sum

    static func spectrumKnobPaint(_ code: Int32, _ out: UnsafeMutablePointer<QuantapSpectrumKnobPaint>?) {
        quantap_spectrum_channel_paint(code, out)
    }

    static func spectrumKnobParse(_ raw: String) -> Int32 {
        quantap_spectrum_channel_parse(raw)
    }

    /// L&R: the complement (Right) is drawn underneath the primary.
    var drawsUnderlay: Bool {
        spectrumKnobPainted.flagB != 0
    }

    var complement: SpectrumChannel {
        SpectrumChannel(rawValue: QuantapSpectrumChannel.RawValue(spectrumKnobPainted.flagA)) ?? .right
    }

    var fftKernel: Int32 {
        spectrumKnobPainted.intNumeric
    }
}

extension SpectrumMode {
    /// Channel chip click: L+R → L → R → L&R → L−R → L+R.
    func cyclingChannel() -> SpectrumMode {
        let all = SpectrumChannel.allCases
        let i = all.firstIndex(of: channel) ?? 0
        var next = self
        next.channel = all[(i + 1) % all.count]
        next.hold = false
        return next.clamped()
    }
}

typealias SpectrumSecondary = QuantapSpectrumSecondary

extension QuantapSpectrumSecondary: CaseIterable, Equatable, SpectrumKnobPersisted {
    public static var allCases: [QuantapSpectrumSecondary] {
        [.none, .realtimeMax, .allTimeMax]
    }

    static let `default`: QuantapSpectrumSecondary = .none

    static func spectrumKnobPaint(_ code: Int32, _ out: UnsafeMutablePointer<QuantapSpectrumKnobPaint>?) {
        quantap_spectrum_secondary_paint(code, out)
    }

    static func spectrumKnobParse(_ raw: String) -> Int32 {
        quantap_spectrum_secondary_parse(raw)
    }
}

typealias SpectrumMetering = QuantapSpectrumMetering

extension QuantapSpectrumMetering: CaseIterable, Equatable, SpectrumKnobPersisted {
    public static var allCases: [QuantapSpectrumMetering] {
        [.dbfs, .dbfs30, .dbfs15, .k20, .k14, .k12, .lufsML, .lufsSL]
    }

    static let `default`: QuantapSpectrumMetering = .dbfs

    static func spectrumKnobPaint(_ code: Int32, _ out: UnsafeMutablePointer<QuantapSpectrumKnobPaint>?) {
        quantap_spectrum_metering_paint(code, out)
    }

    static func spectrumKnobParse(_ raw: String) -> Int32 {
        quantap_spectrum_metering_parse(raw)
    }

    var floorDb: Double {
        spectrumKnobPainted.numeric
    }

    var ceilingDb: Double {
        Double(spectrumKnobPainted.intNumeric)
    }

    var rmsBiasDb: Double {
        spectrumKnobPainted.flagA != 0 ? Double(spectrumKnobPainted.intNumeric) : 0
    }

    var usesKSystemRMS: Bool {
        spectrumKnobPainted.flagA != 0
    }

    var usesLUFS: Bool {
        spectrumKnobPainted.flagB != 0
    }

    var rmsTauSeconds: Double {
        usesKSystemRMS ? 0.600 : 0.300
    }

    static func gridLevels(floor: Double, ceiling: Double, step: Double = 6) -> [Double] {
        var buf = [Double](repeating: 0, count: 65)
        let n = buf.withUnsafeMutableBufferPointer { dst in
            Int(quantap_spectrum_metering_grid_levels(floor, ceiling, step, dst.baseAddress, Int32(dst.count)))
        }
        return Array(buf.prefix(n))
    }
}

typealias SpectrumPushWork = QuantapSpectrumPushWork

extension QuantapSpectrumPushWork: CaseIterable, Equatable {
    public static var allCases: [QuantapSpectrumPushWork] {
        [.metersAndFFT, .fftOnly, .metersOnly]
    }

    static func paint(code: Int32) -> QuantapSpectrumKnobPaint {
        var out = QuantapSpectrumKnobPaint()
        quantap_spectrum_push_work_paint(code, &out)
        return out
    }

    var runsMeters: Bool {
        Self.paint(code: Int32(rawValue)).flagA != 0
    }

    var runsFFT: Bool {
        Self.paint(code: Int32(rawValue)).flagB != 0
    }
}

typealias SpectrumFFTJob = QuantapSpectrumFFTJob

extension QuantapSpectrumFFTJob: CaseIterable, Equatable, SpectrumKnobPersisted {
    public static var allCases: [QuantapSpectrumFFTJob] {
        [.tap, .dsp, .shaped, .compare, .hold, .tone, .solo]
    }

    static let `default`: SpectrumFFTJob = .tap

    static func spectrumKnobPaint(_ code: Int32, _ out: UnsafeMutablePointer<QuantapSpectrumKnobPaint>?) {
        quantap_spectrum_fft_job_paint(code, out)
    }

    static func spectrumKnobParse(_ raw: String) -> Int32 {
        quantap_spectrum_fft_job_parse(raw)
    }

    var help: String {
        let painted = SpectrumPolicyKnobs.decodeField(spectrumKnobPainted.helpBuf)
        if spectrumKnobPainted.flagA != 0 {
            return CaptureChrome.GridVoteHop.spectrumSourceShortHelp + painted
        }
        return painted
    }
}

typealias SpectrumFFTFanout = QuantapSpectrumFFTFanout

extension QuantapSpectrumFFTFanout: CaseIterable, Equatable, SpectrumKnobPersisted {
    public static var allCases: [QuantapSpectrumFFTFanout] {
        [.serial, .concurrent]
    }

    static let `default`: SpectrumFFTFanout = .concurrent

    static func spectrumKnobPaint(_ code: Int32, _ out: UnsafeMutablePointer<QuantapSpectrumKnobPaint>?) {
        quantap_spectrum_fft_fanout_paint(code, out)
    }

    static func spectrumKnobParse(_ raw: String) -> Int32 {
        quantap_spectrum_fft_fanout_parse(raw)
    }

    var usesConcurrentPerform: Bool {
        spectrumKnobPainted.flagA != 0
    }

    static func plan(readyHops: Int) -> SpectrumFFTFanout {
        policyFromCode(quantap_spectrum_fft_fanout_plan(Int32(readyHops)), unknown: .serial)
    }

    static func workerCap(readyHops: Int) -> Int {
        min(max(readyHops, 1), SpectrumFFTJob.allCases.count)
    }

    func apply(count: Int, body: (Int) -> Void) {
        let n = max(count, 0)
        if n == 0 { return }
        if usesConcurrentPerform {
            withoutActuallyEscaping(body) { execute in
                struct Work: @unchecked Sendable {
                    let body: (Int) -> Void
                }
                let work = Work(body: execute)
                DispatchQueue.concurrentPerform(iterations: n) { i in
                    work.body(i)
                }
            }
        } else {
            for i in 0..<n {
                body(i)
            }
        }
    }

    static func run(count: Int, body: (Int) -> Void) {
        plan(readyHops: count).apply(count: count, body: body)
    }
}

enum SpectrumShapedPCM {
    static func decode(
        packed: UnsafePointer<UInt8>,
        frames: Int,
        outputBits: Int,
        dest: UnsafeMutablePointer<Float>
    ) -> Int {
        Int(quantap_dsp_shaped_pcm_decode(packed, Int32(frames), Int32(outputBits), dest))
    }
}

typealias SpectrumPumpCadence = QuantapSpectrumPumpCadence

extension QuantapSpectrumPumpCadence: CaseIterable, Equatable {
    public static let allCases: [QuantapSpectrumPumpCadence] = [.tapVU, .fft]

    var hertz: Double {
        quantap_analyser_utility_pump_cadence_hz()
    }

    var seconds: Double {
        1.0 / hertz
    }
}

typealias SpectrumPumpLane = QuantapSpectrumPumpLane

extension QuantapSpectrumPumpLane: CaseIterable, Equatable {
    public static let allCases: [QuantapSpectrumPumpLane] = [.tapVU, .fft]

    var queueLabel: String {
        switch self {
        case .tapVU: AnalyserUtilityPump.vuQueueLabel
        case .fft: AnalyserUtilityPump.spectrumQueueLabel
        default: ""
        }
    }

    var sharesTapVUQueue: Bool {
        quantap_spectrum_pump_shares_tap_vu(self == .tapVU ? 1 : 0) != 0
    }
}
