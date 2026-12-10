@testable import Quantap
import XCTest

/// PEQ SOS / GraphicEQ timings. Bit-identity goldens live in `DSPParametricEQTests`.
///
/// Debug is Swift `-Onone` / C++ `-O3` (file COMPILER_FLAGS). Release is `-O`.
/// One Source-rate DSP block at 176.4 kHz is 4096 frames ≈ 23.2 ms.
final class DSPToneEQPerfTests: XCTestCase {
    private let frames = DSPLive.blockFrames
    private let taps = DSPToneGraphicKernel.tapCount
    private let repeats = 8

    func testGraphicScalarVsAccelerateIsFaster() {
        var ir = [Double](repeating: 0, count: taps)
        ir[0] = 1
        for i in 1..<taps {
            ir[i] = 0.15 * pow(0.92, Double(i)) * (i % 2 == 0 ? 1 : -1)
        }
        var src = [Double](repeating: 0, count: frames)
        for i in 0..<frames {
            src[i] = 0.05 * sin(Double(i) * 0.031)
        }

        let graphic = ir.withUnsafeBufferPointer { quantap_dsp_tone_graphic_fft_create($0.baseAddress!, Int32(taps), Int32(frames)) }
        XCTAssertNotNil(graphic)
        defer { quantap_dsp_tone_graphic_fft_destroy(graphic) }

        var scalarSink = 0.0
        var convSink = 0.0
        var fftSink = 0.0
        let scalarNs = time(repeat: repeats) {
            var l = src
            var r = src
            var hL = [Double](repeating: 0, count: taps)
            var hR = [Double](repeating: 0, count: taps)
            var w: Int32 = 0
            ir.withUnsafeBufferPointer { irBuf in
                hL.withUnsafeMutableBufferPointer { hl in
                    hR.withUnsafeMutableBufferPointer { hr in
                        l.withUnsafeMutableBufferPointer { lp in
                            r.withUnsafeMutableBufferPointer { rp in
                                quantap_dsp_tone_eq_process_graphic_scalar(
                                    irBuf.baseAddress!,
                                    Int32(taps),
                                    hl.baseAddress!,
                                    hr.baseAddress!,
                                    &w,
                                    lp.baseAddress!,
                                    rp.baseAddress!,
                                    Int32(frames)
                                )
                            }
                        }
                    }
                }
            }
            scalarSink += l[20]
        }
        let convNs = time(repeat: repeats) {
            var l = src
            var r = src
            var hL = [Double](repeating: 0, count: taps - 1)
            var hR = [Double](repeating: 0, count: taps - 1)
            var wL = [Double](repeating: 0, count: taps - 1 + frames)
            var wR = [Double](repeating: 0, count: taps - 1 + frames)
            ir.withUnsafeBufferPointer { irBuf in
                hL.withUnsafeMutableBufferPointer { hl in
                    wL.withUnsafeMutableBufferPointer { wl in
                        l.withUnsafeMutableBufferPointer { lp in
                            quantap_dsp_tone_eq_process_graphic(
                                irBuf.baseAddress!,
                                Int32(taps),
                                hl.baseAddress!,
                                wl.baseAddress!,
                                lp.baseAddress!,
                                Int32(frames)
                            )
                        }
                    }
                }
                hR.withUnsafeMutableBufferPointer { hr in
                    wR.withUnsafeMutableBufferPointer { wr in
                        r.withUnsafeMutableBufferPointer { rp in
                            quantap_dsp_tone_eq_process_graphic(
                                irBuf.baseAddress!,
                                Int32(taps),
                                hr.baseAddress!,
                                wr.baseAddress!,
                                rp.baseAddress!,
                                Int32(frames)
                            )
                        }
                    }
                }
            }
            convSink += l[20]
        }
        let fftNs = time(repeat: repeats) {
            var l = src
            var r = src
            quantap_dsp_tone_graphic_fft_reset(graphic)
            l.withUnsafeMutableBufferPointer { lp in
                r.withUnsafeMutableBufferPointer { rp in
                    quantap_dsp_tone_graphic_fft_process(graphic, lp.baseAddress!, rp.baseAddress!, Int32(frames))
                }
            }
            fftSink += l[20]
        }
        // Timing sink must stay finite; bit-identity is DSPParametricEQTests.
        XCTAssertTrue(scalarSink.isFinite && convSink.isFinite && fftSink.isFinite)

        #if DEBUG
        let opt = "Debug -Onone Swift / -O3 C++"
        #else
        let opt = "Release -O"
        #endif
        report(
            "GraphicEQ \(taps) taps × \(frames) TAP (176.4 kHz block ≈ 23.2 ms) (\(opt))",
            names: ["scalar circular FIR", "vDSP_convD -O3", "FFT overlap-add -O3"],
            nanos: [scalarNs, convNs, fftNs]
        )
        // Debug IO is Swift -Onone; C++ -O3 + Accelerate must win there.
        #if DEBUG
        XCTAssertLessThan(convNs, scalarNs)
        #endif
        // 8.4 M MACs per channel per block against two 8192-point real FFTs
        // and a 4096-bin complex multiply: the live engine must beat convD
        // at any optimisation level.
        XCTAssertLessThan(fftNs, convNs, "FFT overlap-add is the live GraphicEQ because it is cheaper")
        let convMs = Double(convNs) / Double(repeats) / 1_000_000
        let fftMs = Double(fftNs) / Double(repeats) / 1_000_000
        XCTAssertLessThan(
            convMs,
            DSPLive.blockBudgetNs(tapRate: 176_400) / 1_000_000,
            "GraphicEQ fallback alone must fit in a 176.4 kHz Source block"
        )
        XCTAssertLessThan(
            fftMs,
            DSPLive.blockBudgetNs(tapRate: 176_400) / 1_000_000 / 4,
            "live GraphicEQ must leave the block to the interpolator"
        )
    }

    private func time(repeat n: Int, _ body: () -> Void) -> UInt64 {
        for _ in 0..<2 {
            body()
        }
        var best = UInt64.max
        for _ in 0..<4 {
            let t0 = DispatchTime.now().uptimeNanoseconds
            for _ in 0..<n {
                body()
            }
            let dt = DispatchTime.now().uptimeNanoseconds &- t0
            if dt < best { best = dt }
        }
        return best
    }

    private func report(_ title: String, names: [String], nanos: [UInt64]) {
        var body = "\n[DSPToneEQPerf] \(title)\n"
        let budgetMs = DSPLive.blockBudgetNs(tapRate: 176_400) / 1_000_000
        for i in 0..<names.count {
            let ms = Double(nanos[i]) / 1_000_000
            let per = Double(nanos[i]) / Double(repeats) / 1_000_000
            let label = names[i].padding(toLength: 28, withPad: " ", startingAt: 0)
            body += "  \(label) \(String(format: "%8.2f", ms)) ms  (\(String(format: "%5.2f", per)) ms/block vs \(String(format: "%.1f", budgetMs)) ms budget)\n"
        }
        print(body)
        let url = URL(fileURLWithPath: "/tmp/dsp-tone-eq-perf.txt")
        if let existing = try? String(contentsOf: url, encoding: .utf8) {
            try? (existing + body).write(to: url, atomically: true, encoding: .utf8)
        } else {
            try? body.write(to: url, atomically: true, encoding: .utf8)
        }
    }
}
