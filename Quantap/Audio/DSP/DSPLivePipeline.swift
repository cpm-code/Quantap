import Foundation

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
        let widenNs = processed.nanos.widen
        let peqNs = processed.nanos.peq
        let renderNs = processed.nanos.render
        let limitNs = processed.nanos.limit
        let packNs = processed.nanos.pack
        let peakL = processed.peakL
        let peakR = processed.peakR
        if let nanos {
            nanos.pointee = DSPBlockNanos(
                widen: widenNs,
                peq: peqNs,
                render: renderNs,
                limit: limitNs,
                pack: packNs
            )
        }
        return (peakL, peakR)
    }
}

extension DSPLivePipeline {
    /// Designs on the caller thread; prefer adoptTone(_ design:) on the DSP thread.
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

    /// Clears FDL/OLS state; not safe to call concurrently with processWords.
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
