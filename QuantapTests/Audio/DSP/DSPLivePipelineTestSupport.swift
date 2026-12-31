import AudioToolbox
import CoreAudio
import Foundation
@testable import Quantap

final class DSPLivePipeline: Sendable {
    private func graphInfo() -> QuantapDSPLiveGraphInfo {
        var info = QuantapDSPLiveGraphInfo()
        quantap_dsp_live_graph_read(graph, &info)
        return info
    }

    var phase: DSPPhase {
        QuantapLivePipelineKernelSnap.phase(graphInfo().snap.phase)
    }

    var passband: DSPPassband {
        QuantapLivePipelineKernelSnap.passband(graphInfo().snap.passband)
    }

    var allowImaging: Bool {
        graphInfo().snap.allowImaging != 0
    }

    var filterLength: Int {
        Int(graphInfo().snap.filterLength)
    }

    var blockFrames: Int {
        Int(graphInfo().snap.blockFrames)
    }

    var multiplier: Int {
        Int(graphInfo().snap.multiplier)
    }

    var sampleRate: Double {
        graphInfo().sampleRate
    }

    var parameters: DSPAdvancedParameters {
        QuantapLivePipelineKernelSnap.parameters(graphInfo().snap)
    }

    var truePeakLimit: Bool {
        graphInfo().truePeak != 0
    }

    var limitCeilingDb: Double {
        graphInfo().limitCeilingDb
    }

    var soloDelta: Bool {
        get { graphInfo().solo != 0 }
        set { applySolo(newValue) }
    }

    var dither: DSPDither {
        get {
            let mode = graphInfo().ditherMode
            return DSPDither.allCases.first { $0.cMode == mode } ?? .default
        }
        set { applyDither(newValue) }
    }

    func applyDither(_ mode: DSPDither) {
        quantap_dsp_live_graph_set_dither(graph, mode.cMode)
    }

    func applyOutputBits(_ bits: Int) {
        quantap_dsp_live_graph_set_bits(graph, Int32(bits))
    }

    func applySolo(_ solo: Bool) {
        quantap_dsp_live_graph_set_solo(graph, solo ? 1 : 0)
    }

    var outFrames: Int {
        blockFrames * max(multiplier, 1)
    }

    var outputBits: Int {
        get { Int(graphInfo().outputBits) }
        set { applyOutputBits(newValue) }
    }

    private let graphHandle: SendableOpaquePointer
    var graph: OpaquePointer {
        graphHandle.pointer
    }

    let toneEQ: DSPParametricEQ

    init?(
        phase: DSPPhase,
        filterLength: Int,
        multiplier: Int,
        sampleRate: Double,
        soloDelta: Bool = false,
        passband: DSPPassband = .brickWall,
        allowImaging: Bool = false,
        dither: DSPDither = .default,
        blockFrames: Int = DSPLive.blockFrames,
        parameters: DSPAdvancedParameters = .default,
        truePeakLimit: Bool = true,
        limitCeilingDb: Double = DSPLimitCeiling.default.db
    ) {
        let taps = DSPSincKernel.TapLength.clamped(filterLength)
        let frames = max(blockFrames, 1)
        let L = max(multiplier, 1)
        let ceiling = DSPLimitCeiling.clamped(limitCeilingDb).db
        let tone = DSPParametricEQ(sampleRate: sampleRate)
        var snap = QuantapLivePipelineKernelSnap()
        snap.phase = phase.bridgeCode
        snap.filterLength = Int32(taps)
        snap.multiplier = Int32(L)
        snap.passband = passband.designCode
        snap.allowImaging = allowImaging ? 1 : 0
        snap.prototype = parameters.prototype.designCode
        snap.phaseMath = parameters.phaseMath.bridgeCode
        snap.hybridSplit = parameters.hybridSplit.bridgeCode
        snap.convolve = parameters.convolve.bridgeCode
        snap.blockFrames = Int32(frames)
        var opened: OpaquePointer?
        guard quantap_dsp_live_open(
            &snap,
            tone.runtime,
            sampleRate,
            dither.cMode,
            truePeakLimit ? 1 : 0,
            ceiling,
            DSPLive.quantizerSeed,
            &opened
        ) != 0, let opened else { return nil }
        graphHandle = SendableOpaquePointer(opened)
        toneEQ = tone
        if soloDelta {
            applySolo(true)
        }
    }

    deinit {
        destroyNativeResources()
    }
}

extension DSPLivePipeline {
    var packedBytes: Int {
        outFrames * (outputBits >= 32 ? 8 : 6)
    }

    var blockHandle: OpaquePointer? {
        quantap_dsp_live_graph_block(graph)
    }

    func destroyNativeResources() {
        quantap_dsp_live_graph_destroy(graph)
    }
}

extension DSPLivePipeline {
    @discardableResult
    func processWords(
        _ src: UnsafePointer<Int32>,
        packed24: UnsafeMutablePointer<UInt8>,
        toneTap: UnsafeMutablePointer<Float>? = nil,
        toneABBypass: Bool = false,
        nanos: UnsafeMutablePointer<DSPBlockNanos>? = nil
    ) -> (peakL: Float, peakR: Float) {
        var processed = QuantapDSPLiveProcessResult()
        quantap_dsp_live_graph_process_words(graph, src, packed24, toneTap, toneABBypass ? 1 : 0, -1, -1, &processed)
        if let nanos {
            nanos.pointee = DSPBlockNanos(
                widen: processed.nanos.widen,
                peq: processed.nanos.peq,
                render: processed.nanos.render,
                limit: processed.nanos.limit,
                pack: processed.nanos.pack
            )
        }
        return (processed.peakL, processed.peakR)
    }
}

extension DSPLivePipeline {
    func adoptTone(_ curve: DSPToneCurve) {
        toneEQ.adopt(curve: curve, sampleRate: sampleRate)
    }

    func adoptTone(_ design: DSPToneDesign) {
        toneEQ.adopt(design: design)
    }

    func notePublishedRate(_ design: DSPToneDesign) {
        quantap_dsp_live_graph_note_sample_rate(graph, design.sampleRate)
        toneEQ.notePublishedRate(design)
    }

    func designTone(_ curve: DSPToneCurve) -> DSPToneDesign {
        DSPToneDesign.make(curve: curve, sampleRate: sampleRate)
    }

    func adoptCeilingDb(_ db: Double) {
        guard truePeakLimit else { return }
        quantap_dsp_live_graph_set_ceiling(graph, DSPLimitCeiling.clamped(db).db)
    }

    func resetRuntime() {
        quantap_dsp_live_graph_reset(graph)
        toneEQ.reset()
    }

    @discardableResult
    func render(
        inL: UnsafePointer<Double>,
        inR: UnsafePointer<Double>,
        outL: UnsafeMutablePointer<Double>,
        outR: UnsafeMutablePointer<Double>
    ) -> Float {
        quantap_dsp_live_graph_render(graph, inL, inR, outL, outR, -1)
    }

    var limiterTapDelayFrames: Int {
        truePeakLimit ? Int(quantap_dsp_live_graph_look_ahead_tap_frames(graph)) : 0
    }

    var limiterLastGain: Float {
        truePeakLimit ? quantap_dsp_live_graph_limiter_last_gain(graph) : 1
    }

    var toneProcessKind: String {
        toneEQ.processKind
    }
}

extension DSPLivePipeline {
    convenience init?(cloning other: DSPLivePipeline, limitCeilingDb: Double? = nil) {
        self.init(
            phase: other.phase,
            filterLength: other.filterLength,
            multiplier: other.multiplier,
            sampleRate: other.sampleRate,
            soloDelta: other.soloDelta,
            passband: other.passband,
            allowImaging: other.allowImaging,
            dither: other.dither,
            blockFrames: other.blockFrames,
            parameters: other.parameters,
            truePeakLimit: other.truePeakLimit,
            limitCeilingDb: limitCeilingDb ?? other.limitCeilingDb
        )
    }
}

extension DSPLivePipeline {
    @discardableResult
    func packHoldInterleavedFloat32(
        _ src: UnsafePointer<Float>,
        packed24: UnsafeMutablePointer<UInt8>
    ) -> (peakL: Float, peakR: Float) {
        if DSPLive.packHoldBits(outputBits) >= 32 {
            return Self.packHold32(interleavedTap: src, tapFrames: blockFrames, multiplier: multiplier, packed: packed24)
        }
        return Self.packHold24(interleavedTap: src, tapFrames: blockFrames, multiplier: multiplier, packed24: packed24)
    }

    static func packHold(
        interleavedTap: UnsafePointer<Float>,
        tapFrames: Int,
        multiplier: Int,
        bits: Int32,
        packed: UnsafeMutablePointer<UInt8>
    ) -> (peakL: Float, peakR: Float) {
        var peakL: Float = 0
        var peakR: Float = 0
        quantap_dsp_pack_hold(interleavedTap, Int32(tapFrames), Int32(multiplier), bits, packed, &peakL, &peakR)
        return (peakL, peakR)
    }

    static func packHold24(
        interleavedTap: UnsafePointer<Float>,
        tapFrames: Int,
        multiplier: Int,
        packed24: UnsafeMutablePointer<UInt8>
    ) -> (peakL: Float, peakR: Float) {
        packHold(interleavedTap: interleavedTap, tapFrames: tapFrames, multiplier: multiplier, bits: 24, packed: packed24)
    }

    /// Uses the 2^23 scale (not 2^23 - 1) to match Tap int24 recovery.
    static func floatToInt24(_ x: Float) -> Int32 {
        AudioFormatAnalyzer.recoveredInt24(x)
    }

    static func packHold32(
        interleavedTap: UnsafePointer<Float>,
        tapFrames: Int,
        multiplier: Int,
        packed: UnsafeMutablePointer<UInt8>
    ) -> (peakL: Float, peakR: Float) {
        packHold(interleavedTap: interleavedTap, tapFrames: tapFrames, multiplier: multiplier, bits: 32, packed: packed)
    }

    private static func packedMaxAbsDeltaC(
        _ fir: UnsafePointer<UInt8>,
        _ hold: UnsafePointer<UInt8>,
        frames: Int,
        bits: Int32
    ) -> Float {
        quantap_dsp_packed_max_abs_delta(fir, hold, Int32(frames), bits)
    }

    static func packed24MaxAbsDelta(
        _ fir: UnsafePointer<UInt8>,
        _ hold: UnsafePointer<UInt8>,
        frames: Int
    ) -> Float {
        packedMaxAbsDeltaC(fir, hold, frames: frames, bits: 24)
    }

    static func packedHoldTapDelta(
        _ packedHold: UnsafePointer<UInt8>,
        interleavedTap: UnsafePointer<Float>,
        tapFrames: Int,
        multiplier: Int,
        bits: Int32
    ) -> Float {
        quantap_dsp_packed_hold_tap_delta(packedHold, interleavedTap, Int32(tapFrames), Int32(multiplier), bits)
    }

    static func packed24HoldTapDelta(
        _ packedHold: UnsafePointer<UInt8>,
        interleavedTap: UnsafePointer<Float>,
        tapFrames: Int,
        multiplier: Int
    ) -> Float {
        packedHoldTapDelta(packedHold, interleavedTap: interleavedTap, tapFrames: tapFrames, multiplier: multiplier, bits: 24)
    }

    private static func packedFIRTapDeltaC(
        _ packedFIR: UnsafePointer<UInt8>,
        interleavedTap: UnsafePointer<Float>,
        tapFrames: Int,
        multiplier: Int,
        tapPhase: Int,
        bits: Int32
    ) -> Float {
        quantap_dsp_packed_fir_tap_delta(packedFIR, interleavedTap, Int32(tapFrames), Int32(multiplier), Int32(tapPhase), bits)
    }

    /// `tapPhase` is `peakIndex % multiplier`.
    static func packed24FIRTapDelta(
        _ packedFIR: UnsafePointer<UInt8>,
        interleavedTap: UnsafePointer<Float>,
        tapFrames: Int,
        multiplier: Int,
        tapPhase: Int
    ) -> Float {
        packedFIRTapDeltaC(
            packedFIR,
            interleavedTap: interleavedTap,
            tapFrames: tapFrames,
            multiplier: multiplier,
            tapPhase: tapPhase,
            bits: 24
        )
    }

    static func packed32MaxAbsDelta(
        _ fir: UnsafePointer<UInt8>,
        _ hold: UnsafePointer<UInt8>,
        frames: Int
    ) -> Float {
        packedMaxAbsDeltaC(fir, hold, frames: frames, bits: 32)
    }

    static func packed32HoldTapDelta(
        _ packedHold: UnsafePointer<UInt8>,
        interleavedTap: UnsafePointer<Float>,
        tapFrames: Int,
        multiplier: Int
    ) -> Float {
        packedHoldTapDelta(packedHold, interleavedTap: interleavedTap, tapFrames: tapFrames, multiplier: multiplier, bits: 32)
    }

    static func packedMaxAbsDelta(
        _ fir: UnsafePointer<UInt8>,
        _ hold: UnsafePointer<UInt8>,
        frames: Int,
        outputBits: Int
    ) -> Float {
        if DSPLive.packHoldBits(outputBits) >= 32 {
            return packed32MaxAbsDelta(fir, hold, frames: frames)
        }
        return packed24MaxAbsDelta(fir, hold, frames: frames)
    }
}

extension QuantapLivePipelineKernelSnap {
    static func phase(_ code: Int32) -> DSPPhase {
        DSPPhase(rawValue: DSPPhase.RawValue(code)) ?? .linear
    }

    static func passband(_ code: Int32) -> DSPPassband {
        switch Int(code) {
        case 1: .steep
        case 2: .sox
        case 3: .relaxed
        default: .brickWall
        }
    }

    static func prototype(_ code: Int32) -> DSPPrototype {
        switch Int(code) {
        case 1: .kaiser
        case 2: .remez
        default: .hann
        }
    }

    static func phaseMath(_ code: Int32) -> DSPPhaseMath {
        DSPPhaseMath(rawValue: DSPPhaseMath.RawValue(code)) ?? .soxLerp
    }

    static func hybridSplit(_ code: Int32) -> DSPHybridSplit {
        DSPHybridSplit(rawValue: DSPHybridSplit.RawValue(code)) ?? .complementary
    }

    static func parameters(_ snap: QuantapLivePipelineKernelSnap) -> DSPAdvancedParameters {
        DSPAdvancedParameters(
            prototype: prototype(snap.prototype),
            phaseMath: phaseMath(snap.phaseMath),
            hybridSplit: hybridSplit(snap.hybridSplit),
            convolve: DSPConvolve.fromBridgeCode(snap.convolve) ?? .polyphase
        )
    }
}
