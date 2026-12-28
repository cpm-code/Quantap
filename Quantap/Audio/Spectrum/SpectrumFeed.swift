import AudioToolbox
import AVFoundation
import CoreAudio
import Foundation
import Synchronization

/// Seqlock-published analyser sample ring with source-cursor stamps for TAP-to-DSP alignment.
final nonisolated class SpectrumSampleRing: Sendable {
    static let capacityFrames = SpectrumFFTSize.max.rawValue
    static let maxWriteFrames = 32_768

    private let cppHandle: SendableOpaquePointer
    private var cpp: OpaquePointer {
        cppHandle.pointer
    }

    var nativeRing: OpaquePointer {
        cpp
    }

    init(capacityFrames: Int = SpectrumSampleRing.capacityFrames) {
        let cap = max(capacityFrames, 64)
        cppHandle = SendableOpaquePointer(quantap_spectrum_ring_create(
            Int32(cap),
            Int32(Self.maxWriteFrames)
        )!)
    }

    deinit {
        quantap_spectrum_ring_destroy(cpp)
    }

    var isArmed: Bool {
        quantap_spectrum_ring_is_armed(cpp) != 0
    }

    func setArmed(_ on: Bool) {
        quantap_spectrum_ring_set_armed(cpp, on ? 1 : 0)
    }

    var publishedCount: UInt64 {
        quantap_spectrum_ring_published_count(cpp)
    }

    var publishedSourceCursor: UInt64 {
        quantap_spectrum_ring_published_source_cursor(cpp)
    }

    var publishedSampleRate: Double {
        quantap_spectrum_ring_published_sample_rate(cpp)
    }

    /// Advances the source cursor 1:1 by `frames` when `sourceCursorEnd` is nil.
    func writeInterleaved(
        _ src: UnsafePointer<Float>,
        frames: Int,
        sampleRate: Double,
        sourceCursorEnd: UInt64? = nil
    ) {
        quantap_spectrum_ring_write_interleaved(
            cpp,
            src,
            Int32(frames),
            sampleRate,
            sourceCursorEnd != nil ? 1 : 0,
            sourceCursorEnd ?? 0
        )
    }

    func writePlanarDouble(
        left: UnsafePointer<Double>,
        right: UnsafePointer<Double>,
        frames: Int,
        sampleRate: Double,
        sourceCursorEnd: UInt64? = nil
    ) {
        quantap_spectrum_ring_write_planar_double(
            cpp,
            left,
            right,
            Int32(frames),
            sampleRate,
            sourceCursorEnd != nil ? 1 : 0,
            sourceCursorEnd ?? 0
        )
    }

    /// Copies the window ending at `end`, clamping overwritten cursors to the oldest retained window.
    func copyEnding(
        at end: UInt64,
        into dest: UnsafeMutablePointer<Float>,
        maxFrames: Int,
        stride: Int = 1,
        phase: Int = 0
    ) -> (frames: Int, sampleRate: Double, seq: UInt64) {
        var rate = 0.0
        var seq: UInt64 = 0
        let n = Int(quantap_spectrum_ring_copy_ending(cpp, end, dest, Int32(maxFrames), Int32(stride), Int32(phase), &rate, &seq))
        return (n, rate, seq)
    }

    func sourceCursor(atFrames end: UInt64) -> UInt64 {
        quantap_spectrum_ring_source_cursor(cpp, end)
    }
}

typealias SpectrumWindow = QuantapSpectrumWindow

extension QuantapSpectrumWindow: CaseIterable, Equatable, SpectrumParameterPersisted {
    public static var allCases: [QuantapSpectrumWindow] {
        [.hann, .blackman, .rectangular]
    }

    static let `default`: QuantapSpectrumWindow = .hann

    static func spectrumParameterPresentation(_ code: Int32, _ out: UnsafeMutablePointer<QuantapSpectrumParameterPresentation>?) {
        quantap_spectrum_window_presentation(code, out)
    }

    static func spectrumParameterParse(_ raw: String) -> Int32 {
        quantap_spectrum_window_parse(raw)
    }

    var fftKernel: Int32 {
        spectrumParameterPresented.intNumeric
    }
}

enum SpectrumFFTSize: Int, CaseIterable, Equatable, Sendable {
    case n2048 = 2_048
    case n4096 = 4_096
    case n8192 = 8_192
    case n16384 = 16_384
    case n32768 = 32_768
    case n65536 = 65_536
    case n131072 = 131_072

    static let min: SpectrumFFTSize = .n2048
    static let `default`: SpectrumFFTSize = .n32768
    static let max: SpectrumFFTSize = .n131072

    var log2n: Int {
        rawValue.trailingZeroBitCount
    }

    var pickerLabel: String {
        switch self {
        case .n2048: "2048"
        case .n4096: "4096"
        case .n8192: "8192"
        case .n16384: "16384"
        case .n32768: "32768"
        case .n65536: "65536"
        case .n131072: "131072"
        }
    }

    static func clamped(_ raw: Int) -> SpectrumFFTSize {
        SpectrumFFTSize(rawValue: raw) ?? .default
    }
}

enum SpectrumExport {
    static let csvExtension = "csv"
    static let pngExtension = "png"
    static let csvHeader = "Hz,dB,dBMax"
    static let filenamePrefix = "Quantap-spectrum"
    static let pngFailTitle = String(localized: "Could not export PNG")
    static let pngFailMessage = String(localized: "Metal is required to capture the analyser.")

    private static let stampFormatter = Mutex({
        let fmt = DateFormatter()
        fmt.locale = Locale(identifier: "en_US_POSIX")
        fmt.timeZone = TimeZone(secondsFromGMT: 0)
        fmt.dateFormat = "yyyyMMdd-HHmmss"
        return fmt
    }())

    static func fileName(stamp: Date, ext: String) -> String {
        let formatted = stampFormatter.withLock { $0.string(from: stamp) }
        return "\(filenamePrefix)-\(formatted).\(ext)"
    }

    /// One block per shown, non-empty main-plot trace (`# trace=<label>`, then that lane's
    /// rows); the Source lane alone when nothing else is shown.
    static func csv(_ frame: SpectrumFrame, mode: SpectrumMode) -> String {
        let slope = mode.slope.dbPerOctave
        let traces = SpectrumLegendItem.allCases.compactMap { item -> SpectrumOverlayTrace? in
            guard let trace = item.overlayTrace, mode.shows(item), !frame.lane(trace).db.isEmpty else { return nil }
            return trace
        }
        guard !traces.isEmpty else { return frame.tap.csv(slopeDbPerOctave: slope) }
        return traces.map { "# trace=\($0.pickerLabel)\n" + frame.lane($0).csv(slopeDbPerOctave: slope) }
            .joined()
    }

    static func csvLine(hz: Double, db: Double, dbMax: Double) -> String {
        let h = hz.isFinite ? hz : 0
        let a = db.isFinite ? db : SpectrumMode.floorDb
        let b = dbMax.isFinite ? dbMax : SpectrumMode.floorDb
        return String(format: "%.6f,%.3f,%.3f", h, a, b)
    }
}
