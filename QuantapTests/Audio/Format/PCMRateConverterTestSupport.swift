@testable import Quantap
import XCTest

final class PCMRateConverter {
    struct CurrentTable {
        let raw: OpaquePointer
        func matches(inRate: Double, outRate: Double) -> Bool {
            quantap_src_converter_current_matches(raw, inRate, outRate) != 0
        }
    }

    struct Current {
        let raw: OpaquePointer
        var table: CurrentTable {
            CurrentTable(raw: raw)
        }
    }

    enum Result: Equatable {
        case frames(Int)
        case designing
        case unsupported
    }

    let ptr: OpaquePointer

    init() {
        ptr = quantap_src_converter_create()!
    }

    deinit { quantap_src_converter_destroy(ptr) }

    var designWaits: Int {
        Int(quantap_src_converter_design_waits(ptr))
    }

    var latencyInputFrames: Int {
        Int(quantap_src_converter_latency(ptr))
    }

    var current: Current? {
        quantap_src_converter_has_current(ptr) != 0 ? Current(raw: ptr) : nil
    }

    func reset() {
        quantap_src_converter_reset(ptr)
    }

    func prepare(inRate: Double, outRate: Double) {
        quantap_src_converter_prepare(ptr, inRate, outRate)
    }

    func waitForDesign() {
        quantap_src_converter_wait(ptr)
    }

    func resample(
        interleaved: UnsafePointer<Float>,
        inFrames: Int,
        inRate: Double,
        outRate: Double
    ) -> Result {
        var produced: Int32 = 0
        let code = quantap_src_converter_resample(ptr, interleaved, Int32(inFrames), inRate, outRate, &produced)
        if code == quantapSRCResultDesigning { return .designing }
        if code == quantapSRCResultFrames { return .frames(Int(produced)) }
        return .unsupported
    }

    func withOutput(_ body: (UnsafePointer<Double>) -> Void) {
        guard let out = quantap_src_converter_output(ptr) else { return }
        body(out)
    }
}

// Test-only names for the C API in PCMRateConverter.cpp. No arithmetic lives here.

enum SRCDesign {
    static var stopbandDB: Double {
        quantap_src_stopband_db()
    }

    static var passbandFraction: Double {
        quantap_src_passband_fraction()
    }

    static var phasesPerLobe: Int {
        Int(quantap_src_phases_per_lobe())
    }

    static var minPhases: Int {
        Int(quantap_src_min_phases())
    }

    static var maxPhases: Int {
        Int(quantap_src_max_phases())
    }

    static var maxHalfWidth: Int {
        Int(quantap_src_max_half_width())
    }

    static var minRate: Double {
        quantap_src_min_rate()
    }

    static var maxInputFrames: Int {
        Int(quantap_src_max_input_frames())
    }

    static var maxOutputFrames: Int {
        Int(quantap_src_max_output_frames())
    }

    static var beta: Double {
        quantap_src_beta()
    }

    static func supports(inRate: Double, outRate: Double) -> Bool {
        quantap_src_supports(inRate, outRate) != 0
    }

    static func sameRate(_ a: Double, _ b: Double) -> Bool {
        quantap_src_same_rate(a, b) != 0
    }

    static func lowerNyquist(inRate: Double, outRate: Double) -> Double {
        quantap_src_lower_nyquist(inRate, outRate)
    }

    static func cutoff(inRate: Double, outRate: Double) -> Double {
        quantap_src_cutoff(inRate, outRate)
    }

    static func transition(inRate: Double, outRate: Double) -> Double {
        quantap_src_transition(inRate, outRate)
    }

    static func halfWidth(inRate: Double, outRate: Double) -> Int {
        Int(quantap_src_half_width(inRate, outRate))
    }

    static func phases(cutoff: Double) -> Int {
        Int(quantap_src_phases(cutoff))
    }
}

enum SRCLagrange {
    static func weights(_ u: Double) -> (Double, Double, Double, Double) {
        var w0 = 0.0
        var w1 = 0.0
        var w2 = 0.0
        var w3 = 0.0
        quantap_src_lagrange_weights(u, &w0, &w1, &w2, &w3)
        return (w0, w1, w2, w3)
    }
}

// The non-Music TAP sample-rate converter: Kaiser-sinc design policy, the
// phase table (mirrored rows, Lagrange read-out error), the float64 stream
// (DC, passband, alias, image, block-size invariance, output cap, timeline),
// the design mailbox (unsupported / designing / frames, prepare, ratio
// change, reset), the float64 → pipe pack (`SRCPack`), and the ingest call
// site. Float32 input bounds the end-to-end tone tests near −120 dB; the
// kernel-level tests run in float64 and hold −190 dB.
