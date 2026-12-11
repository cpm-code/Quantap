import Metal
@testable import Quantap
import Testing

/// CaseIterable chrome, clamps, slope/axis/export, and no-HAL lock.
struct SpectrumPolicyTests {
    @Test func fFTSizeAllCasesArePowersOfTwo() {
        #expect(SpectrumFFTSize.allCases == [.n2048, .n4096, .n8192, .n16384, .n32768, .n65536, .n131072])
        for size in SpectrumFFTSize.allCases {
            #expect(size.rawValue & (size.rawValue - 1) == 0)
            #expect(1 << size.log2n == size.rawValue)
            #expect(!(size.pickerLabel.isEmpty))
            #expect(SpectrumFFTSize.clamped(size.rawValue) == size)
        }
        #expect(SpectrumFFTSize.min == .n2048)
        #expect(SpectrumFFTSize.default == .n32768)
        #expect(SpectrumFFTSize.max == .n131072)
        #expect(SpectrumFFTSize.allCases.first == SpectrumFFTSize.min)
        #expect(SpectrumFFTSize.allCases.last == SpectrumFFTSize.max)
        #expect(SpectrumFFTSize.clamped(0) == .default)
        #expect(SpectrumFFTSize.clamped(3) == .default)
        #expect(SpectrumFFTSize.clamped(Int.max) == .default)
        #expect(SpectrumFFTSize.clamped(Int.min) == .default)
        #expect(Set(SpectrumFFTSize.allCases.map(\.rawValue)).count == SpectrumFFTSize.allCases.count)
    }

    @Test func windowAllCasesCoherentGainAndClamp() {
        #expect(SpectrumWindow.allCases == [.hann, .blackman, .rectangular])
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
            #expect(!(window.pickerLabel.isEmpty))
            #expect(!(window.help.isEmpty))
            #expect(SpectrumWindow.clamped(window.persistName) == window)
            switch window {
            case .hann:
                #expect(window.fftKernel == Int32(quantapSpectrumFFTWindowHann))
                #expect(window.help == "Low leakage. Coherent gain 0.5. ENBW 1.5 bins. Default.")
            case .blackman:
                #expect(window.fftKernel == Int32(quantapSpectrumFFTWindowBlackman))
                #expect(window.help == "Lowest leakage, widest main lobe. Coherent gain 0.42. ENBW ≈ 1.73 bins.")
            case .rectangular:
                #expect(window.fftKernel == Int32(quantapSpectrumFFTWindowRectangular))
                #expect(window.help == "No taper. Highest leakage. Coherent gain 1. ENBW 1 bin.")
            @unknown default:
                Issue.record("window \(window)")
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
            #expect(abs(toneMag[bin] - 1) <= 1e-6, "\(window) bin-centered sine")
            #expect(toneMag[bin] > toneMag[bin - 1], "\(window)")
            #expect(toneMag[bin] > toneMag[bin + 1], "\(window)")
            #expect(abs(toneMag[0] - 0) <= 1e-6, "\(window) sine DC")
            #expect(abs(toneMag[n / 2] - 0) <= 1e-6, "\(window) sine Nyquist")
            #expect(abs(forward(dc)[0] - 1) <= 1e-6, "\(window) DC scale")
            #expect(abs(forward(nyquist)[n / 2] - 1) <= 1e-6, "\(window) Nyquist scale")
        }
        #expect(SpectrumWindow.clamped("") == .default)
        #expect(SpectrumWindow.clamped("Hann") == .default)
        #expect(SpectrumWindow.default == .hann)
        #expect(Set(SpectrumWindow.allCases.map(\.persistName)).count == SpectrumWindow.allCases.count)
    }

    @Test func windowAndChannelFFTKernelsMatchTheNamedMaps() {
        #expect(SpectrumWindow.hann.fftKernel == Int32(quantapSpectrumFFTWindowHann))
        #expect(SpectrumWindow.blackman.fftKernel == Int32(quantapSpectrumFFTWindowBlackman))
        #expect(SpectrumWindow.rectangular.fftKernel == Int32(quantapSpectrumFFTWindowRectangular))
        #expect(Set(SpectrumWindow.allCases.map(\.fftKernel)).count == SpectrumWindow.allCases.count)
        #expect(SpectrumChannel.sum.fftKernel == Int32(quantapSpectrumFFTChannelSum))
        #expect(SpectrumChannel.left.fftKernel == Int32(quantapSpectrumFFTChannelLeft))
        #expect(SpectrumChannel.right.fftKernel == Int32(quantapSpectrumFFTChannelRight))
        #expect(SpectrumChannel.both.fftKernel == Int32(quantapSpectrumFFTChannelLeft), "L&R follows Left")
        #expect(SpectrumChannel.difference.fftKernel == Int32(quantapSpectrumFFTChannelDifference))
        #expect(SpectrumChannel.sum.fftKernel != SpectrumChannel.left.fftKernel, "picker 0 is L+R, FFT 0 is Left")
    }

    @Test func defaultFFTSizeMatchesRatePlan() {
        #expect(SpectrumFFTSize.default == .n32768)
        let binHz = StreamFormat.cdRate / Double(SpectrumFFTSize.default.rawValue)
        #expect(binHz < 1.4)
        let at441 = SpectrumUsagePlan.resolve(sampleRate: StreamFormat.cdRate)
        #expect(at441.fftSize == .n32768)
        #expect(at441.hopFrames == 32_768 / 128)
        #expect(Double(at441.hopFrames) / StreamFormat.cdRate < SpectrumPumpCadence.fft.seconds, "default hop must be ready within one 120 Hz tick at 44.1 kHz")
    }
}

extension SpectrumPolicyTests {
    @Test func plotLineStrokeSkipsEmptyWideLineBatches() {
        #expect(PlotLineStroke.minLength == 0.5)
        #expect(PlotLineStroke.runs(x0: .nan, y0: 0, x1: 10, y1: 0).isEmpty)
        #expect(PlotLineStroke.runs(x0: 0, y0: .nan, x1: 10, y1: 0).isEmpty)
        #expect(PlotLineStroke.runs(x0: 0, y0: 0, x1: .infinity, y1: 1).isEmpty)
        #expect(PlotLineStroke.runs(x0: 0, y0: 0, x1: 0, y1: -.infinity).isEmpty)
        #expect(PlotLineStroke.runs(x0: 0, y0: 0, x1: 0, y1: 0).isEmpty)
        #expect(PlotLineStroke.runs(x0: 0, y0: 0, x1: 0.4, y1: 0).isEmpty)
        #expect(PlotLineStroke.runs(points: []).isEmpty)
        #expect(PlotLineStroke.runs(points: [(0, 0)]).isEmpty)
        #expect(PlotLineStroke.runs(points: [(0, 0), (.nan, 1)]).isEmpty)
        #expect(PlotLineStroke.runs(points: [(.nan, 0), (4, 0)]).isEmpty)

        let solid = PlotLineStroke.runs(x0: 0, y0: 1, x1: 10, y1: 1)
        #expect(solid == [PlotLineStroke.Run(x0: 0, y0: 1, x1: 10, y1: 1)])
        #expect(PlotLineStroke.runs(x0: 0, y0: 0, x1: 8, y1: 0, dashOn: 0, dashOff: 3).count == 1)
        #expect(PlotLineStroke.runs(x0: 0, y0: 0, x1: 8, y1: 0, dashOn: 2, dashOff: 0).count == 1)
        #expect(PlotLineStroke.runs(x0: 0, y0: 0, x1: 8, y1: 0, dashOn: -1, dashOff: 3).count == 1)
        #expect(PlotLineStroke.runs(x0: 0, y0: 0, x1: 8, y1: 0, dashOn: .nan, dashOff: 3).count == 1)
        #expect(PlotLineStroke.runs(x0: 0, y0: 0, x1: 8, y1: 0, dashOn: 2, dashOff: .infinity).count == 1)

        let dashes = PlotLineStroke.runs(x0: 0, y0: 0, x1: 12, y1: 0, dashOn: 2, dashOff: 3)
        #expect(dashes.map(\.x0) == [0, 5, 10])
        #expect(dashes.map(\.x1) == [2, 7, 12])
        #expect(dashes.allSatisfy { $0.y0 == 0 && $0.y1 == 0 })

        let shorterThanDash = PlotLineStroke.runs(x0: 0, y0: 0, x1: 2, y1: 0, dashOn: 4, dashOff: 3)
        #expect(shorterThanDash == [PlotLineStroke.Run(x0: 0, y0: 0, x1: 2, y1: 0)])

        let remainder = PlotLineStroke.runs(x0: 0, y0: 0, x1: 2.4, y1: 0, dashOn: 2, dashOff: 3)
        #expect(remainder == [PlotLineStroke.Run(x0: 0, y0: 0, x1: 2, y1: 0)])
        let shortTail = PlotLineStroke.runs(x0: 0, y0: 0, x1: 5.4, y1: 0, dashOn: 3, dashOff: 2)
        #expect(shortTail.count == 1)
        #expect(shortTail[0].x0 == 0)
        #expect(abs((shortTail[0].x1) - 3) <= 1e-9)
        #expect(shortTail[0].y0 == 0)
        #expect(shortTail[0].y1 == 0)
        #expect(PlotLineStroke.runs(x0: 0, y0: 0, x1: 4, y1: 0, dashOn: 0.4, dashOff: 0.4).isEmpty)

        let vertical = PlotLineStroke.runs(x0: 4, y0: 0, x1: 4, y1: 10, dashOn: 3, dashOff: 3)
        #expect(vertical.map(\.y0) == [0, 6])
        #expect(vertical.map(\.y1) == [3, 9])
        #expect(vertical.allSatisfy { $0.x0 == 4 && $0.x1 == 4 })

        let across = PlotLineStroke.runs(points: [(0, 0), (4, 0), (4, 4)], dashOn: 3, dashOff: 1)
        #expect(across == [PlotLineStroke.Run(x0: 0, y0: 0, x1: 3, y1: 0), PlotLineStroke.Run(x0: 4, y0: 0, x1: 4, y1: 3)])

        let duplicate = PlotLineStroke.runs(points: [(0, 0), (0, 0), (5, 0)])
        #expect(duplicate == [PlotLineStroke.Run(x0: 0, y0: 0, x1: 5, y1: 0)])

        let gap = PlotLineStroke.runs(points: [(0, 0), (3, 0), (.nan, 0), (8, 0), (12, 0)])
        #expect(gap == [PlotLineStroke.Run(x0: 0, y0: 0, x1: 3, y1: 0), PlotLineStroke.Run(x0: 8, y0: 0, x1: 12, y1: 0)])

        #expect(PlotLineStroke.inside(.nan, lo: 0, hi: 100) == nil)
        #expect(PlotLineStroke.inside(10, lo: .nan, hi: 100) == nil)
        #expect(PlotLineStroke.inside(10, lo: 0, hi: .infinity) == nil)
        #expect(PlotLineStroke.inside(10, lo: 0, hi: 100, inset: .nan) == nil)
        #expect(PlotLineStroke.inside(10, lo: 0, hi: 100, inset: -1) == nil)
        #expect(PlotLineStroke.inside(1, lo: 0, hi: 2, inset: 1) == nil)
        #expect(PlotLineStroke.inside(0, lo: 0, hi: 100) == 1)
        #expect(PlotLineStroke.inside(100, lo: 0, hi: 100) == 99)
        #expect(PlotLineStroke.inside(40, lo: 0, hi: 100) == 40)
        #expect(PlotLineStroke.inside(-5, lo: 0, hi: 100) == 1)
        #expect(PlotLineStroke.inside(150, lo: 0, hi: 100) == 99)
        #expect(PlotLineStroke.inside(-5, lo: 0, hi: 100, inset: 0) == 0)
        #expect(PlotLineStroke.inside(40, lo: 0, hi: 100, inset: 0) == 40)
    }
}
