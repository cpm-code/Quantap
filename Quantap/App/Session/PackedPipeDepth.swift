import AudioToolbox
import AVFoundation
import CoreAudio
import Foundation

enum PackedPipe {
    static let always24Name = "Always-24"

    static let always24Help = QuantapCString.decode(quantap_always24_help())

    static func packedNativeBits(musicBits: Int, tapBits: Int = 24) -> Int {
        Int(quantap_packed_native_bits(pipeInt(musicBits), pipeInt(tapBits)))
    }

    static func packedContentDepth(_ inputs: PackedPipeDepthInputs) -> Int {
        Int(quantap_packed_content_depth(inputs.musicBitsValue, inputs.dspOnFlag, inputs.always24Flag, inputs.rendererMaxValue, inputs.dspOutputBitsValue))
    }

    static func packedContentDepth(musicBits: Int, dspOn: Bool, always24: Bool, rendererMax: Int, dspOutputBits: Int = DSPOutputDepth.default) -> Int {
        packedContentDepth(PackedPipeDepthInputs(musicBits: musicBits, dspOn: dspOn, always24: always24, rendererMax: rendererMax, dspOutputBits: dspOutputBits))
    }

    static func sinkContentDepth(_ inputs: PackedPipeDepthInputs) -> Int {
        Int(quantap_sink_content_depth(inputs.musicBitsValue, inputs.dspOnFlag, inputs.always24Flag, inputs.rendererMaxValue, inputs.dspOutputBitsValue, inputs.always32Flag))
    }

    static func sinkContentDepth(musicBits: Int, dspOn: Bool, always24: Bool, rendererMax: Int, dspOutputBits: Int = DSPOutputDepth.default, always32: Bool = false) -> Int {
        sinkContentDepth(PackedPipeDepthInputs(musicBits: musicBits, dspOn: dspOn, always24: always24, rendererMax: rendererMax, dspOutputBits: dspOutputBits, always32: always32))
    }

    static func packedDepth(_ inputs: PackedPipeDepthInputs) -> Int {
        Int(quantap_packed_depth(inputs.musicBitsValue, inputs.dspOnFlag, inputs.always24Flag, inputs.rendererMaxValue, inputs.dspOutputBitsValue))
    }

    static func packedDepth(musicBits: Int, dspOn: Bool, always24: Bool, rendererMax: Int, dspOutputBits: Int = DSPOutputDepth.default) -> Int {
        packedDepth(PackedPipeDepthInputs(musicBits: musicBits, dspOn: dspOn, always24: always24, rendererMax: rendererMax, dspOutputBits: dspOutputBits))
    }

    static func handoffDepth(_ inputs: PackedPipeDepthInputs) -> Int {
        packedDepth(inputs)
    }

    static func handoffDepth(nativeBits: Int, dspOn: Bool, lock24: Bool, rendererMax: Int, dspOutputBits: Int = DSPOutputDepth.default) -> Int {
        packedDepth(musicBits: nativeBits, dspOn: dspOn, always24: lock24, rendererMax: rendererMax, dspOutputBits: dspOutputBits)
    }

    static func packedHopWidth(nativeBits: Int, dspOn: Bool, lock24: Bool, rendererMax: Int, dspOutputBits: Int = DSPOutputDepth.default) -> HopWidth {
        switch quantap_packed_hop_code(pipeInt(nativeBits), dspOn ? 1 : 0, lock24 ? 1 : 0, pipeInt(rendererMax), pipeInt(dspOutputBits)) {
        case 0: .int16
        case 2: .int32
        case 3: .int16in24
        case 4: .int16in32
        case 5: .int24in32
        default: .int24
        }
    }

    static func hopNativeBits(kind: TapPayloadKind, tapConfirmed: Bool, tapModified: Bool, musicBits: Int) -> Int {
        kind.hopNativeBits(confirmed: tapConfirmed, modified: tapModified, musicBits: musicBits)
    }

    static func hopNativeBits(tapBadge: String?, tapConfirmed: Bool, tapModified: Bool, musicBits: Int) -> Int {
        hopNativeBits(kind: TapPayloadKind(badge: tapBadge), tapConfirmed: tapConfirmed, tapModified: tapModified, musicBits: musicBits)
    }

    static func nativeMatchesPipe(_ native: StreamFormat, _ pipe: StreamFormat, always24: Bool) -> Bool {
        quantap_packed_native_matches_pipe(native.sampleRate, pipeInt(native.bitDepth), pipeInt(native.channels), pipe.sampleRate, pipeInt(pipe.bitDepth), pipeInt(pipe.channels), always24 ? 1 : 0) != 0
    }

    static func playRate(capture: Double, dspL: Int) -> Double {
        quantap_packed_play_rate(capture, pipeInt(dspL))
    }

    enum DACMatch: Equatable, Sendable {
        case match, src, mismatch
    }

    static func dacMatch(packed: StreamFormat?, caps: RendererCapabilities, deviceHz: Double) -> DACMatch? {
        guard let packed else { return nil }
        let code: Int32 = caps.formatArrays { ratesPtr, rateCount, modeRates, modeDepths, modeCount, depths, depthCount in
            quantap_packed_dac_match(1, packed.sampleRate, pipeInt(packed.bitDepth), pipeInt(packed.channels), deviceHz, caps.isUnknown ? 1 : 0, caps.noSharedModes ? 1 : 0, caps.pcmRateOpen ? 1 : 0, pipeInt(caps.channels), ratesPtr, rateCount, depths, depthCount, modeRates, modeDepths, modeCount)
        }
        switch Int(code) {
        case quantapDACMatchMatch: return .match
        case quantapDACMatchSrc: return .src
        case quantapDACMatchMismatch: return .mismatch
        default: return nil
        }
    }

    static func always24Help(dspOn: Bool) -> String {
        QuantapCString.decode(quantap_always24_help_for_dsp(dspOn ? 1 : 0))
    }

    static let always32Name = "Always-32"

    static let always32Help = QuantapCString.decode(quantap_always32_help())

    static func always32Help(dspOn: Bool) -> String {
        QuantapCString.decode(quantap_always32_help_for_dsp(dspOn ? 1 : 0))
    }

    static func always32Allowed(rendererMax: Int) -> Bool {
        quantap_packed_always32_allowed(pipeInt(rendererMax)) != 0
    }
}

extension HopWidth {
    var fromNativeCode: Int32 {
        rawValue
    }
}

typealias PackedPipeDepthInputs = QuantapPackedPipeDepthInputs; extension QuantapPackedPipeDepthInputs {
    init(musicBits: Int, dspOn: Bool, always24: Bool, rendererMax: Int, dspOutputBits: Int = DSPOutputDepth.default, always32: Bool = false) {
        self.init()
        musicBitsValue = Int32(musicBits)
        dspOnFlag = dspOn ? 1 : 0
        always24Flag = always24 ? 1 : 0
        always32Flag = always32 ? 1 : 0
        rendererMaxValue = Int32(rendererMax)
        dspOutputBitsValue = Int32(dspOutputBits)
    }

    var packedDepth: Int {
        PackedPipe.packedDepth(self)
    }

    var packedContentDepth: Int {
        PackedPipe.packedContentDepth(self)
    }

    var sinkContentDepth: Int {
        PackedPipe.sinkContentDepth(self)
    }

    var handoffDepth: Int {
        PackedPipe.handoffDepth(self)
    }
}

struct MixClockSessionSnapshot: Equatable, Sendable {
    var gridPhase: GridSessionPhase
    var reclockPhase: ReclockPhase
    var holdCause: LocalDACHoldCause
    var playingMode: GridPlayingMode
    var huntCadence: MixHuntCadenceSnapshot
}

extension StreamSession {
    func noteMusicPaused(_ paused: Bool) {
        music.tapMusicPaused = paused
    }
}

extension StreamSession {
    private func huntEgressDSPGateFlushedRead() -> Bool {
        quantap_hunt_egress_dsp_gate_flushed() != 0
    }

    private func huntEgressDSPGateFlushedWrite(_ value: Bool) {
        quantap_hunt_egress_set_dsp_gate_flushed(value ? 1 : 0)
    }

    private func huntEgressPendingOpenRead() -> Bool {
        quantap_hunt_egress_pending_open() != 0
    }

    private func huntEgressPendingOpenWrite(_ value: Bool) {
        quantap_hunt_egress_set_pending_open(value ? 1 : 0)
    }

    private func huntEgressPreserveLockPendingRead() -> Bool {
        quantap_hunt_egress_preserve_lock_pending() != 0
    }

    private func huntEgressPreserveLockPendingWrite(_ value: Bool) {
        quantap_hunt_egress_set_preserve_lock_pending(value ? 1 : 0)
    }

    var gridDSPEgressGateFlushed: Bool {
        get { huntEgressDSPGateFlushedRead() }
        set { huntEgressDSPGateFlushedWrite(newValue) }
    }

    var gridKeepEgressPendingOpen: Bool {
        get { huntEgressPendingOpenRead() }
        set { huntEgressPendingOpenWrite(newValue) }
    }

    var gridPreserveLockEgressPending: Bool {
        get { huntEgressPreserveLockPendingRead() }
        set { huntEgressPreserveLockPendingWrite(newValue) }
    }
}

private func localDACClockHz(_ rate: Double) -> String {
    let rounded = rate.rounded()
    guard rate.isFinite, rounded < Double(Int.max), rounded > Double(Int.min) else { return "non-finite" }
    return String(Int(rounded))
}

enum LocalDACClockDiag {
    static func writeLine(
        rate: Double,
        wrote: Bool,
        already: Bool,
        isMusicMixDump: Bool
    ) -> String {
        let hz = localDACClockHz(rate)
        if isMusicMixDump {
            return "localDAC-clock skip mix-dump \(hz) Hz"
        }
        if already {
            return "localDAC-clock already \(hz) Hz"
        }
        if wrote {
            return "localDAC-clock Set \(hz) Hz"
        }
        return "localDAC-clock skip \(hz) Hz"
    }

    static func physicalLine(rate: Double, wrote: Bool) -> String {
        let hz = localDACClockHz(rate)
        return wrote
            ? "localDAC-clock physical \(hz) Hz"
            : "localDAC-clock physical skip \(hz) Hz"
    }

    static func nominalLine(rate: Double, wrote: Bool) -> String {
        let hz = localDACClockHz(rate)
        return wrote
            ? "localDAC-clock Nominal \(hz) Hz"
            : "localDAC-clock Nominal skip \(hz) Hz"
    }
}

extension StreamSession {
    func softRideLeavePreferredHz() -> Double? {
        TrackRateRace.softRideLeavePreferredHz(
            parkSeedHz: gridHunt.parkSeedHz,
            track: music.track,
            historyEnabled: gridHunt.useTrackSampleRateHistory,
            identity: gridHunt.trackIdentity
        )
    }
}
