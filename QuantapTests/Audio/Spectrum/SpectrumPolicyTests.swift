import Metal
@testable import Quantap
import XCTest

/// CaseIterable chrome, clamps, slope/axis/export, and no-HAL lock.
final class SpectrumPolicyTests: XCTestCase {
    func testFFTSizeAllCasesArePowersOfTwo() {
        XCTAssertEqual(SpectrumFFTSize.allCases, [.n2048, .n4096, .n8192, .n16384, .n32768, .n65536, .n131072])
        for size in SpectrumFFTSize.allCases {
            XCTAssertEqual(size.rawValue & (size.rawValue - 1), 0)
            XCTAssertEqual(1 << size.log2n, size.rawValue)
            XCTAssertFalse(size.pickerLabel.isEmpty)
            XCTAssertEqual(SpectrumFFTSize.clamped(size.rawValue), size)
        }
        XCTAssertEqual(SpectrumFFTSize.min, .n2048)
        XCTAssertEqual(SpectrumFFTSize.default, .n32768)
        XCTAssertEqual(SpectrumFFTSize.max, .n131072)
        XCTAssertEqual(SpectrumFFTSize.allCases.first, SpectrumFFTSize.min)
        XCTAssertEqual(SpectrumFFTSize.allCases.last, SpectrumFFTSize.max)
        XCTAssertEqual(SpectrumFFTSize.clamped(0), .default)
        XCTAssertEqual(SpectrumFFTSize.clamped(3), .default)
        XCTAssertEqual(SpectrumFFTSize.clamped(Int.max), .default)
        XCTAssertEqual(SpectrumFFTSize.clamped(Int.min), .default)
        XCTAssertEqual(Set(SpectrumFFTSize.allCases.map(\.rawValue)).count, SpectrumFFTSize.allCases.count)
    }

    func testWindowAllCasesCoherentGainAndClamp() {
        XCTAssertEqual(SpectrumWindow.allCases, [.hann, .blackman, .rectangular])
        let kernel = quantap_spectrum_fft_create()
        defer { quantap_spectrum_fft_kernel_destroy(kernel) }
        let n = 2_048
        let bin = n / 4
        func forward(_ interleaved: [Float]) -> [Double] {
            var samples = interleaved
            var mag = [Double](repeating: -1, count: n / 2 + 1)
            quantap_spectrum_fft_kernel_forward(kernel, &samples, Int32(quantapSpectrumFFTChannelLeft), &mag)
            return mag
        }
        for window in SpectrumWindow.allCases {
            XCTAssertFalse(window.pickerLabel.isEmpty)
            XCTAssertFalse(window.help.isEmpty)
            XCTAssertEqual(SpectrumWindow.clamped(window.persistName), window)
            switch window {
            case .hann:
                XCTAssertEqual(window.fftKernel, Int32(quantapSpectrumFFTWindowHann))
                XCTAssertEqual(window.help, "Low leakage. Coherent gain 0.5. ENBW 1.5 bins. Default.")
            case .blackman:
                XCTAssertEqual(window.fftKernel, Int32(quantapSpectrumFFTWindowBlackman))
                XCTAssertEqual(window.help, "Lowest leakage, widest main lobe. Coherent gain 0.42. ENBW ≈ 1.73 bins.")
            case .rectangular:
                XCTAssertEqual(window.fftKernel, Int32(quantapSpectrumFFTWindowRectangular))
                XCTAssertEqual(window.help, "No taper. Highest leakage. Coherent gain 1. ENBW 1 bin.")
            @unknown default:
                XCTFail("window \(window)")
            }
            quantap_spectrum_fft_kernel_set_size(kernel, Int32(n), window.fftKernel)
            var tone = [Float](repeating: 0, count: n * 2)
            var dc = [Float](repeating: 0, count: n * 2)
            var nyquist = [Float](repeating: 0, count: n * 2)
            for i in 0..<n {
                let sine: Float = (i & 2) == 0 ? Float(i & 1) : -Float(i & 1)
                tone[i * 2] = sine
                tone[i * 2 + 1] = sine
                dc[i * 2] = 1
                dc[i * 2 + 1] = 1
                let alt: Float = (i & 1) == 0 ? 1 : -1
                nyquist[i * 2] = alt
                nyquist[i * 2 + 1] = alt
            }
            let toneMag = forward(tone)
            XCTAssertEqual(toneMag[bin], 1, accuracy: 1e-6, "\(window) bin-centered sine")
            XCTAssertGreaterThan(toneMag[bin], toneMag[bin - 1], "\(window)")
            XCTAssertGreaterThan(toneMag[bin], toneMag[bin + 1], "\(window)")
            XCTAssertEqual(toneMag[0], 0, accuracy: 1e-6, "\(window) sine DC")
            XCTAssertEqual(toneMag[n / 2], 0, accuracy: 1e-6, "\(window) sine Nyquist")
            XCTAssertEqual(forward(dc)[0], 1, accuracy: 1e-6, "\(window) DC scale")
            XCTAssertEqual(forward(nyquist)[n / 2], 1, accuracy: 1e-6, "\(window) Nyquist scale")
        }
        XCTAssertEqual(SpectrumWindow.clamped(""), .default)
        XCTAssertEqual(SpectrumWindow.clamped("Hann"), .default)
        XCTAssertEqual(SpectrumWindow.default, .hann)
        XCTAssertEqual(Set(SpectrumWindow.allCases.map(\.persistName)).count, SpectrumWindow.allCases.count)
    }

    func testWindowAndChannelFFTKernelsMatchTheNamedMaps() {
        XCTAssertEqual(SpectrumWindow.hann.fftKernel, Int32(quantapSpectrumFFTWindowHann))
        XCTAssertEqual(SpectrumWindow.blackman.fftKernel, Int32(quantapSpectrumFFTWindowBlackman))
        XCTAssertEqual(SpectrumWindow.rectangular.fftKernel, Int32(quantapSpectrumFFTWindowRectangular))
        XCTAssertEqual(Set(SpectrumWindow.allCases.map(\.fftKernel)).count, SpectrumWindow.allCases.count)
        XCTAssertEqual(SpectrumChannel.sum.fftKernel, Int32(quantapSpectrumFFTChannelSum))
        XCTAssertEqual(SpectrumChannel.left.fftKernel, Int32(quantapSpectrumFFTChannelLeft))
        XCTAssertEqual(SpectrumChannel.right.fftKernel, Int32(quantapSpectrumFFTChannelRight))
        XCTAssertEqual(SpectrumChannel.both.fftKernel, Int32(quantapSpectrumFFTChannelLeft), "L&R follows Left")
        XCTAssertEqual(SpectrumChannel.difference.fftKernel, Int32(quantapSpectrumFFTChannelDifference))
        XCTAssertNotEqual(SpectrumChannel.sum.fftKernel, SpectrumChannel.left.fftKernel, "picker 0 is L+R, FFT 0 is Left")
    }

    func testDefaultFFTSizeMatchesRatePlan() {
        XCTAssertEqual(SpectrumFFTSize.default, .n32768)
        let binHz = StreamFormat.cdRate / Double(SpectrumFFTSize.default.rawValue)
        XCTAssertLessThan(binHz, 1.4)
        let at441 = SpectrumUsagePlan.resolve(sampleRate: StreamFormat.cdRate)
        XCTAssertEqual(at441.fftSize, .n32768)
        XCTAssertEqual(at441.hopFrames, 32_768 / 128)
        XCTAssertLessThan(
            Double(at441.hopFrames) / StreamFormat.cdRate,
            SpectrumPumpCadence.fft.seconds,
            "default hop must be ready within one 120 Hz tick at 44.1 kHz"
        )
    }
}

extension SpectrumPolicyTests {
    func testPlotLineStrokeSkipsEmptyWideLineBatches() {
        XCTAssertEqual(PlotLineStroke.minLength, 0.5)
        XCTAssertTrue(PlotLineStroke.runs(x0: .nan, y0: 0, x1: 10, y1: 0).isEmpty)
        XCTAssertTrue(PlotLineStroke.runs(x0: 0, y0: .nan, x1: 10, y1: 0).isEmpty)
        XCTAssertTrue(PlotLineStroke.runs(x0: 0, y0: 0, x1: .infinity, y1: 1).isEmpty)
        XCTAssertTrue(PlotLineStroke.runs(x0: 0, y0: 0, x1: 0, y1: -.infinity).isEmpty)
        XCTAssertTrue(PlotLineStroke.runs(x0: 0, y0: 0, x1: 0, y1: 0).isEmpty)
        XCTAssertTrue(PlotLineStroke.runs(x0: 0, y0: 0, x1: 0.4, y1: 0).isEmpty)
        XCTAssertTrue(PlotLineStroke.runs(points: []).isEmpty)
        XCTAssertTrue(PlotLineStroke.runs(points: [(0, 0)]).isEmpty)
        XCTAssertTrue(PlotLineStroke.runs(points: [(0, 0), (.nan, 1)]).isEmpty)
        XCTAssertTrue(PlotLineStroke.runs(points: [(.nan, 0), (4, 0)]).isEmpty)

        let solid = PlotLineStroke.runs(x0: 0, y0: 1, x1: 10, y1: 1)
        XCTAssertEqual(solid, [PlotLineStroke.Run(x0: 0, y0: 1, x1: 10, y1: 1)])
        XCTAssertEqual(PlotLineStroke.runs(x0: 0, y0: 0, x1: 8, y1: 0, dashOn: 0, dashOff: 3).count, 1)
        XCTAssertEqual(PlotLineStroke.runs(x0: 0, y0: 0, x1: 8, y1: 0, dashOn: 2, dashOff: 0).count, 1)
        XCTAssertEqual(PlotLineStroke.runs(x0: 0, y0: 0, x1: 8, y1: 0, dashOn: -1, dashOff: 3).count, 1)
        XCTAssertEqual(PlotLineStroke.runs(x0: 0, y0: 0, x1: 8, y1: 0, dashOn: .nan, dashOff: 3).count, 1)
        XCTAssertEqual(PlotLineStroke.runs(x0: 0, y0: 0, x1: 8, y1: 0, dashOn: 2, dashOff: .infinity).count, 1)

        let dashes = PlotLineStroke.runs(x0: 0, y0: 0, x1: 12, y1: 0, dashOn: 2, dashOff: 3)
        XCTAssertEqual(dashes.map(\.x0), [0, 5, 10])
        XCTAssertEqual(dashes.map(\.x1), [2, 7, 12])
        XCTAssertTrue(dashes.allSatisfy { $0.y0 == 0 && $0.y1 == 0 })

        let shorterThanDash = PlotLineStroke.runs(x0: 0, y0: 0, x1: 2, y1: 0, dashOn: 4, dashOff: 3)
        XCTAssertEqual(shorterThanDash, [PlotLineStroke.Run(x0: 0, y0: 0, x1: 2, y1: 0)])

        let remainder = PlotLineStroke.runs(x0: 0, y0: 0, x1: 2.4, y1: 0, dashOn: 2, dashOff: 3)
        XCTAssertEqual(remainder, [PlotLineStroke.Run(x0: 0, y0: 0, x1: 2, y1: 0)])
        let shortTail = PlotLineStroke.runs(x0: 0, y0: 0, x1: 5.4, y1: 0, dashOn: 3, dashOff: 2)
        XCTAssertEqual(shortTail.count, 1)
        XCTAssertEqual(shortTail[0].x0, 0)
        XCTAssertEqual(shortTail[0].x1, 3, accuracy: 1e-9)
        XCTAssertEqual(shortTail[0].y0, 0)
        XCTAssertEqual(shortTail[0].y1, 0)
        XCTAssertTrue(PlotLineStroke.runs(x0: 0, y0: 0, x1: 4, y1: 0, dashOn: 0.4, dashOff: 0.4).isEmpty)

        let vertical = PlotLineStroke.runs(x0: 4, y0: 0, x1: 4, y1: 10, dashOn: 3, dashOff: 3)
        XCTAssertEqual(vertical.map(\.y0), [0, 6])
        XCTAssertEqual(vertical.map(\.y1), [3, 9])
        XCTAssertTrue(vertical.allSatisfy { $0.x0 == 4 && $0.x1 == 4 })

        let across = PlotLineStroke.runs(points: [(0, 0), (4, 0), (4, 4)], dashOn: 3, dashOff: 1)
        XCTAssertEqual(across, [PlotLineStroke.Run(x0: 0, y0: 0, x1: 3, y1: 0), PlotLineStroke.Run(x0: 4, y0: 0, x1: 4, y1: 3)])

        let duplicate = PlotLineStroke.runs(points: [(0, 0), (0, 0), (5, 0)])
        XCTAssertEqual(duplicate, [PlotLineStroke.Run(x0: 0, y0: 0, x1: 5, y1: 0)])

        let gap = PlotLineStroke.runs(points: [(0, 0), (3, 0), (.nan, 0), (8, 0), (12, 0)])
        XCTAssertEqual(gap, [PlotLineStroke.Run(x0: 0, y0: 0, x1: 3, y1: 0), PlotLineStroke.Run(x0: 8, y0: 0, x1: 12, y1: 0)])

        XCTAssertNil(PlotLineStroke.inside(.nan, lo: 0, hi: 100))
        XCTAssertNil(PlotLineStroke.inside(10, lo: .nan, hi: 100))
        XCTAssertNil(PlotLineStroke.inside(10, lo: 0, hi: .infinity))
        XCTAssertNil(PlotLineStroke.inside(10, lo: 0, hi: 100, inset: .nan))
        XCTAssertNil(PlotLineStroke.inside(10, lo: 0, hi: 100, inset: -1))
        XCTAssertNil(PlotLineStroke.inside(1, lo: 0, hi: 2, inset: 1))
        XCTAssertEqual(PlotLineStroke.inside(0, lo: 0, hi: 100), 1)
        XCTAssertEqual(PlotLineStroke.inside(100, lo: 0, hi: 100), 99)
        XCTAssertEqual(PlotLineStroke.inside(40, lo: 0, hi: 100), 40)
        XCTAssertEqual(PlotLineStroke.inside(-5, lo: 0, hi: 100), 1)
        XCTAssertEqual(PlotLineStroke.inside(150, lo: 0, hi: 100), 99)
        XCTAssertEqual(PlotLineStroke.inside(-5, lo: 0, hi: 100, inset: 0), 0)
        XCTAssertEqual(PlotLineStroke.inside(40, lo: 0, hi: 100, inset: 0), 40)
    }
}
