import CoreAudio
@testable import Quantap
import Testing

final class SpectrumPumpHarness {
    var fftN: Int {
        SpectrumUsagePlan.resolve(sampleRate: tapRate).fftSize.rawValue
    }

    let tapRate = StreamFormat.cdRate
    let store = SpectrumStore()
    let utilityPump: OpaquePointer
    let pump: SpectrumPump
    let mode: SpectrumMode
    private var dsp = QuantapSourceToSinkDSPChrome()
    private var source: QuantapSourceToSinkSourceChrome?
    /// Pipe-rate frames written per lane, and the Source rate they run ×L over.
    private var pipeFrames: [Lane: Int] = [:]
    private var sourceRate = StreamFormat.cdRate

    var hop: Int {
        SpectrumUsagePlan.resolve(sampleRate: tapRate).hopFrames
    }

    func frames(for rate: Double) -> Int {
        SpectrumUsagePlan.resolve(sampleRate: rate).fftSize.rawValue
    }

    var feeds: [SpectrumSampleRing] {
        [
            pump.spectrumTapFeed,
            pump.spectrumDSPFeed,
            pump.spectrumDSPBFeed,
            pump.spectrumHoldFeed,
            pump.spectrumToneFeed,
            pump.spectrumShapedFeed,
        ]
    }

    init() {
        utilityPump = AnalyserUtilityPump.create()
        pump = SpectrumPump(store: store, utilityPump: utilityPump)
        pump.setSpectrumEnable(.on)
        let next = SpectrumMode.default
        mode = next
        pump.setSpectrumMode(next)
        pump.finishSpectrumQueue()
        for feed in feeds {
            feed.setArmed(true)
        }
        // Pin DSP off so the pump never reads the process-wide Source→Sink slot,
        // which an earlier test's session may have left with DSP on.
        pushChrome()
    }

    enum Lane {
        case tap, dsp, compare, hold, tone, shaped
    }

    func ring(_ lane: Lane) -> SpectrumSampleRing {
        switch lane {
        case .tap: pump.spectrumTapFeed
        case .dsp: pump.spectrumDSPFeed
        case .compare: pump.spectrumDSPBFeed
        case .hold: pump.spectrumHoldFeed
        case .tone: pump.spectrumToneFeed
        case .shaped: pump.spectrumShapedFeed
        }
    }

    func write(_ lane: Lane, frames: Int, rate: Double, amplitude: Float) {
        let ring = ring(lane)
        var samples = [Float](repeating: 0, count: frames * 2)
        let step = 2 * Double.pi * 1_000 / rate
        for i in 0..<frames {
            let sample = amplitude * Float(sin(step * Double(i)))
            samples[i * 2] = sample
            samples[i * 2 + 1] = sample * 0.5
        }
        samples.withUnsafeBufferPointer { buf in
            guard let pointer = buf.baseAddress else { return }
            ring.writeInterleaved(pointer, frames: frames, sampleRate: rate, sourceCursorEnd: stamp(lane, frames, rate))
        }
    }

    /// Like the DSP chrome drain: pipe-rate lanes carry the Source-frame stamp
    /// (pipe frames ÷ L); Source-rate lanes advance 1:1 unstamped.
    private func stamp(_ lane: Lane, _ frames: Int, _ rate: Double) -> UInt64? {
        switch lane {
        case .tap, .hold:
            sourceRate = rate
            return nil
        case .tone:
            return nil
        case .dsp, .compare, .shaped:
            let total = (pipeFrames[lane] ?? 0) + frames
            pipeFrames[lane] = total
            let L = max(Int((rate / sourceRate).rounded()), 1)
            return L > 1 ? UInt64(total / L) : nil
        }
    }

    /// Full-scale DC on both channels: every frame counts as one sample clip.
    func writeClipped(_ lane: Lane, frames: Int, rate: Double) {
        let ring = ring(lane)
        let samples = [Float](repeating: 1, count: frames * 2)
        samples.withUnsafeBufferPointer { buf in
            guard let pointer = buf.baseAddress else { return }
            ring.writeInterleaved(pointer, frames: frames, sampleRate: rate, sourceCursorEnd: stamp(lane, frames, rate))
        }
    }

    /// Source→Sink DSP chrome the pump reads (overrides the host app slot).
    func setDSP(on: Bool, multiplier: Int = 1, hold: Bool = false, compare: Bool = false) {
        dsp = QuantapSourceToSinkDSPChrome()
        dsp.dspOn = on ? 1 : 0
        dsp.dspLive = on ? 1 : 0
        dsp.multiplier = Int32(multiplier)
        dsp.laneHold = hold ? 1 : 0
        dsp.laneCompare = compare ? 1 : 0
        dsp.compareReady = compare ? 1 : 0
        pushChrome()
    }

    /// Source→Sink Source chrome (payload depth / confirm) for Source Out bits.
    func setSource(payloadBits: Int, confirmWindows: Int, musicBits: Int) {
        var next = QuantapSourceToSinkSourceChrome()
        next.rate = tapRate
        next.payloadKind = Int32(payloadBits)
        next.confirmWindows = Int32(confirmWindows)
        next.bits = Int32(musicBits)
        source = next
        pushChrome()
    }

    private func pushChrome() {
        withUnsafePointer(to: &dsp) { dspPtr in
            if var source {
                withUnsafePointer(to: &source) { quantap_source_to_sink_test_set_chrome(dspPtr, $0) }
            } else {
                quantap_source_to_sink_test_set_chrome(dspPtr, nil)
            }
        }
    }

    func shutdown() {
        quantap_source_to_sink_test_set_chrome(nil, nil)
        pump.notePumpWanted(false)
        pump.setSpectrumEnable(.off)
        pump.finishSpectrumQueue()
        AnalyserUtilityPump.destroy(utilityPump)
    }
}
