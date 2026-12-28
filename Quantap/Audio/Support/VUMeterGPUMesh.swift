import Darwin
import Foundation
import os

enum VUMeterGPUMesh {
    typealias Track = QuantapMeterTrack

    /// Writes both channels' fill and hold triangles straight into `out` (a Metal buffer in
    /// production). Returns the vertex count, at most `quantapVUMeterBarsMaxVertices`.
    static func write(_ input: QuantapVUMeterBarsIn, into out: UnsafeMutableRawPointer, byteCapacity: Int) -> Int {
        var input = input
        let cap = byteCapacity / MemoryLayout<VUMeterGPUVertex>.stride
        let verts = out.bindMemory(to: VUMeterGPUVertex.self, capacity: max(cap, 0))
        return Int(quantap_vu_meter_build_bars(&input, verts, Int32(clamping: cap)))
    }
}

extension VUMeterGPUMesh {
    static var meterMaxFrameHertz: Double {
        quantap_live_meter_max_frame_hertz()
    }

    static var meterSilence: Float {
        quantap_live_meter_silence()
    }

    static var meterPaintQuantum: Float {
        quantap_live_meter_presentation_quantum()
    }

    static func preferredMeterFrameHertz(screenMaximum: Int, choice: DisplayPaintRate = .auto) -> Float {
        quantap_live_meter_preferred_frame_hertz(Int32(screenMaximum), choice.rawValue)
    }

    static func meterIsAudible(_ level: Float) -> Bool {
        quantap_live_meter_is_audible(level) != 0
    }

    static func maySkipMeterFrame(
        instantL: Float,
        instantR: Float,
        left: Float,
        right: Float,
        holdL: Float,
        holdR: Float
    ) -> Bool {
        quantap_live_meter_may_skip_frame(instantL, instantR, left, right, holdL, holdR) != 0
    }

    /// Seconds between two display-link targets, clamped to 1/240…0.04.
    static func frameSeconds(previousTarget: Double, target: Double, duration: Double) -> Double {
        quantap_live_meter_frame_seconds(previousTarget, target, duration)
    }

    /// Advances one meter channel's level and peak hold by `dt` seconds.
    static func ballisticsStep(_ channel: inout QuantapLiveMeterChannel, instant: Float, dt: Double, now: Double) {
        quantap_live_meter_ballistics_step(&channel, instant, dt, now)
    }

    static func meterPaintKey(_ level: Float) -> Float {
        quantap_live_meter_presentation_key(level)
    }

    static func meterLabelBucket(_ db: Double) -> Int {
        Int(quantap_live_meter_label_bucket(db))
    }

    static var minDB: Double {
        quantap_vu_gpu_min_db()
    }
}

typealias VUMeterGPUTone = QuantapVUMeterGPUTone

extension QuantapVUMeterGPUTone: CaseIterable, Equatable {
    public static var allCases: [QuantapVUMeterGPUTone] {
        [.green, .orange, .red]
    }

    static func tone(db: Double) -> VUMeterGPUTone {
        let code = quantap_vu_meter_gpu_tone_from_db(db)
        return VUMeterGPUTone(rawValue: QuantapVUMeterGPUTone.RawValue(code)) ?? .green
    }
}

extension QuantapDMRTransportState: Equatable, Hashable {
    public static func == (lhs: QuantapDMRTransportState, rhs: QuantapDMRTransportState) -> Bool {
        lhs.kind == rhs.kind && lhs.otherRaw == rhs.otherRaw
    }

    public func hash(into hasher: inout Hasher) {
        hasher.combine(kind)
        hasher.combine(otherRaw)
    }

    var otherRaw: String {
        kind == Int32(quantapDMRStateOther) ? quantapBridgedFixedCString(otherBuf) : ""
    }

    private static func make(_ kind: Int32) -> QuantapDMRTransportState {
        var state = QuantapDMRTransportState()
        state.kind = kind
        return state
    }

    static let stopped = make(Int32(quantapDMRStateStopped))
    static let playing = make(Int32(quantapDMRStatePlaying))
    static let pausedPlayback = make(Int32(quantapDMRStatePausedPlayback))
    static let transitioning = make(Int32(quantapDMRStateTransitioning))
    static let noMediaPresent = make(Int32(quantapDMRStateNoMediaPresent))

    static func other(_ raw: String) -> QuantapDMRTransportState {
        var state = make(Int32(quantapDMRStateOther))
        quantapBridgedCopyFixedCString(&state.otherBuf, raw, maxLen: 128)
        return state
    }

    static let soapCases: [QuantapDMRTransportState] = [
        .stopped, .playing, .pausedPlayback, .transitioning, .noMediaPresent,
    ]

    var soap: String {
        QuantapCString.fill(128) { buf, cap in
            _ = otherRaw.withCString { raw in
                quantap_dmr_transport_state_soap(kind, raw, buf, cap)
            }
        }
    }

    var isPlaying: Bool {
        quantap_dmr_transport_state_is_playing(kind) != 0
    }

    static func parse(_ raw: String) -> QuantapDMRTransportState {
        let code = raw.withCString { quantap_dmr_transport_state_parse($0) }
        if code == Int32(quantapDMRStateOther) { return .other(raw) }
        return make(code)
    }

    func chromeSOAPRow() -> String {
        QuantapCString.fill(128) { buf, cap in
            _ = otherRaw.withCString { raw in
                quantap_dmr_transport_chrome_soap_row(kind, raw, buf, cap)
            }
        }
    }

    func httpInIsPlaying(rxBytesPerSecond: Double) -> Bool {
        quantap_dmr_http_in_is_playing(rxBytesPerSecond, kind) != 0
    }

    func httpInStatus(rxBytesPerSecond: Double, clientCount: Int) -> String {
        var code: Int32 = 0
        let decoded = QuantapCString.fill(128) { buf, cap in
            code = otherRaw.withCString { raw in
                quantap_dmr_http_in_status(rxBytesPerSecond, Int32(clientCount), kind, raw, buf, cap)
            }
        }
        switch code {
        case Int32(quantapDMRHTTPInPlaying): return "Playing"
        case Int32(quantapDMRHTTPInWaitingPCM): return "Waiting PCM"
        case Int32(quantapDMRHTTPInIdle): return "Idle"
        default: return decoded.capitalized
        }
    }
}

struct VUMeterFrame: Sendable {
    var tap: VUMeterLane
    var dsp: VUMeterLane
    var httpTx: VUMeterLane
    var httpRx: VUMeterLane
    var dac: VUMeterLane
    var fill: Double
    var seconds: Double
    var holding: Bool

    static let silent = VUMeterFrame(
        tap: .silent, dsp: .silent, httpTx: .silent, httpRx: .silent, dac: .silent,
        fill: 0, seconds: 0, holding: false
    )
}

/// Meter vertex in drawable pixels; laid out for the `vu_bar_vertex` shader.
typealias VUMeterGPUVertex = QuantapMeterVertex

extension QuantapMeterVertex: Equatable {
    public static func == (lhs: QuantapMeterVertex, rhs: QuantapMeterVertex) -> Bool {
        lhs.x == rhs.x && lhs.y == rhs.y && lhs.r == rhs.r && lhs.g == rhs.g && lhs.b == rhs.b && lhs.a == rhs.a
    }
}

extension QuantapMeterTrack: Equatable {
    public static func == (lhs: QuantapMeterTrack, rhs: QuantapMeterTrack) -> Bool {
        lhs.x == rhs.x && lhs.y == rhs.y && lhs.width == rhs.width && lhs.height == rhs.height
    }
}
