import AppKit
@testable import Quantap
import Testing

/// PNG export captures Metal traces (not the old CPU painter) and still includes the Core Graphics chrome.
@MainActor
struct SpectrumPlotExportTests {
    @Test func exportIncludesMetalTracesAndChrome() throws {
        let store = Self.publishedStore()
        var mode = SpectrumMode.default
        mode.legend = SpectrumLegend(hidden: Set(SpectrumLegendItem.allCases.filter { $0 != .tap }))

        let withTraces = try #require(
            SpectrumPlotNSView.exportPNG(store: store, mode: mode, kernel: .off),
            "Metal capture must succeed; a failure must not write a traces-less PNG"
        )
        let scale = Self.scale(withTraces)
        #expect(withTraces.pixelsWide == Int((SpectrumPlotNSView.exportWidth * scale).rounded()))
        #expect(withTraces.pixelsHigh == Int((SpectrumPlotPaint.spectrumTallHeight * scale).rounded()))

        var hidden = mode
        hidden.legend = SpectrumLegend(hidden: Set(SpectrumLegendItem.allCases))
        let chromeOnly = try #require(SpectrumPlotNSView.exportPNG(store: store, mode: hidden, kernel: .off))

        let plot = Self.pixelRect(Self.plotRect, scale: scale)
        let plotRange = mode.displayRange(tapNyquist: 24_000, dspNyquist: 0)
        let withRGBA = Self.rgba(withTraces)
        let chromeRGBA = Self.rgba(chromeOnly)
        let plotDelta = Self.count(in: plot, width: withTraces.pixelsWide, height: withTraces.pixelsHigh) { x, y in
            Self.manhattan(withRGBA, chromeRGBA, x: x, y: y, width: withTraces.pixelsWide) > 12
        }
        #expect(plotDelta > 800, "plot rect should show Metal traces over the chrome")

        let gutter = CGRect(x: 0, y: plot.minY, width: max(plot.minX, 0), height: plot.height)
        let gutterDelta = Self.count(in: gutter, width: withTraces.pixelsWide, height: withTraces.pixelsHigh) { x, y in
            Self.manhattan(withRGBA, chromeRGBA, x: x, y: y, width: withTraces.pixelsWide) > 12
        }
        #expect(gutterDelta == 0, "traces stay inside the plot, not the gutter")

        let traces = try #require(
            SpectrumPlotMetalPresenter.capture(
                SpectrumGPUPresent(
                    store: store,
                    hop: 0,
                    plotWidth: Double(plot.width),
                    plotHeight: Double(plot.height),
                    scale: Double(scale),
                    mode: mode,
                    deltaPlot: false,
                    fMin: plotRange.lo,
                    fMax: plotRange.hi
                )
            )
        )
        let traceRGBA = Self.rgba(traces)
        let blue = SpectrumGPUMesh.blue
        let system = NSColor.systemBlue.usingColorSpace(.sRGB) ?? .systemBlue
        let systemBlue = SIMD4<Float>(
            Float(system.redComponent), Float(system.greenComponent), Float(system.blueComponent), 1
        )
        var nearGPU = 0
        var nearerSystem = 0
        Self.visit(
            in: CGRect(x: 0, y: 0, width: traces.pixelsWide, height: traces.pixelsHigh),
            width: traces.pixelsWide,
            height: traces.pixelsHigh
        ) { x, y in
            let i = (y * traces.pixelsWide + x) * 4
            let a = traceRGBA[i + 3]
            guard a > 40 else { return }
            let color = SIMD4<Float>(
                Float(traceRGBA[i]) / Float(a),
                Float(traceRGBA[i + 1]) / Float(a),
                Float(traceRGBA[i + 2]) / Float(a),
                1
            )
            if Self.distance(color, blue) < Self.distance(color, systemBlue) {
                nearGPU += 1
            } else {
                nearerSystem += 1
            }
        }
        #expect(nearGPU > nearerSystem)
        #expect(nearGPU > 200, "the Metal capture follows the GPU palette, not systemBlue")

        let gutterMarks = Self.count(in: gutter, width: withTraces.pixelsWide, height: withTraces.pixelsHigh) { x, y in
            withRGBA[(y * withTraces.pixelsWide + x) * 4 + 3] > 10
        }
        #expect(gutterMarks > 40, "left gutter should still have scale ticks or labels")

        let labels = CGRect(x: plot.minX, y: plot.maxY, width: plot.width, height: CGFloat(withTraces.pixelsHigh) - plot.maxY)
        let labelMarks = Self.count(in: labels, width: withTraces.pixelsWide, height: withTraces.pixelsHigh) { x, y in
            withRGBA[(y * withTraces.pixelsWide + x) * 4 + 3] > 10
        }
        #expect(labelMarks > 40, "frequency labels should still sit under the plot")
    }

    @Test func silentExportKeepsChromeAndSucceeds() throws {
        let store = SpectrumStore()
        let image = try #require(
            SpectrumPlotNSView.exportPNG(store: store, mode: .default, kernel: .off)
        )
        let scale = Self.scale(image)
        #expect(image.pixelsWide == Int((SpectrumPlotNSView.exportWidth * scale).rounded()))
        #expect(image.pixelsHigh == Int((SpectrumPlotPaint.spectrumTallHeight * scale).rounded()))
        let rgba = Self.rgba(image)
        let plot = Self.pixelRect(Self.plotRect, scale: scale)
        let filled = Self.count(in: plot, width: image.pixelsWide, height: image.pixelsHigh) { x, y in
            rgba[(y * image.pixelsWide + x) * 4 + 3] > 4
        }
        #expect(filled > 1_000, "the plot fill and grid are present even with no traces")
    }

    private static var plotRect: CGRect {
        let content = SpectrumPlotPaint.plotContentRect(
            boundsWidth: Double(SpectrumPlotNSView.exportWidth),
            boundsHeight: Double(SpectrumPlotPaint.spectrumTallHeight),
            verticalInset: Double(SpectrumPlotPaint.verticalInset(isDelta: false))
        )
        return CGRect(x: content.x, y: content.y, width: content.width, height: content.height)
    }

    private static func scale(_ rep: NSBitmapImageRep) -> CGFloat {
        max(CGFloat(rep.pixelsWide) / SpectrumPlotNSView.exportWidth, 1)
    }

    private static func pixelRect(_ points: CGRect, scale: CGFloat) -> CGRect {
        CGRect(x: points.minX * scale, y: points.minY * scale, width: points.width * scale, height: points.height * scale)
    }

    private static func publishedStore() -> SpectrumStore {
        let store = SpectrumStore()
        var frame = SpectrumFrame.silent
        let bins = (0..<2_049).map { k -> Float in
            -18 - Float(k) / 2_049 * 20 + sin(Float(k) * 0.11) * 4
        }
        frame.tap = SpectrumLane(db: bins, dbSecondary: bins.map { $0 + 2 }, sampleRate: StreamFormat.dvdRate, fftSize: 4_096)
        frame.sourceOutBits = 24
        frame.hopSeq = 1
        store.publish(frame)
        return store
    }

    private static func rgba(_ rep: NSBitmapImageRep) -> [UInt8] {
        let width = rep.pixelsWide
        let height = rep.pixelsHigh
        var pixels = [UInt8](repeating: 0, count: width * height * 4)
        let space = CGColorSpace(name: CGColorSpace.sRGB)!
        let ctx = CGContext(
            data: &pixels,
            width: width,
            height: height,
            bitsPerComponent: 8,
            bytesPerRow: width * 4,
            space: space,
            bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue
        )!
        ctx.translateBy(x: 0, y: CGFloat(height))
        ctx.scaleBy(x: 1, y: -1)
        ctx.draw(rep.cgImage!, in: CGRect(x: 0, y: 0, width: width, height: height))
        return pixels
    }

    private static func manhattan(
        _ a: [UInt8],
        _ b: [UInt8],
        x: Int,
        y: Int,
        width: Int
    ) -> Int {
        let i = (y * width + x) * 4
        return abs(Int(a[i]) - Int(b[i]))
            + abs(Int(a[i + 1]) - Int(b[i + 1]))
            + abs(Int(a[i + 2]) - Int(b[i + 2]))
            + abs(Int(a[i + 3]) - Int(b[i + 3]))
    }

    private static func distance(_ a: SIMD4<Float>, _ b: SIMD4<Float>) -> Float {
        let d = a - b
        return d.x * d.x + d.y * d.y + d.z * d.z
    }

    private static func count(
        in rect: CGRect,
        width: Int,
        height: Int,
        want: (Int, Int) -> Bool
    ) -> Int {
        var n = 0
        visit(in: rect, width: width, height: height) { x, y in
            if want(x, y) { n += 1 }
        }
        return n
    }

    private static func visit(in rect: CGRect, width: Int, height: Int, body: (Int, Int) -> Void) {
        let minX = max(Int(rect.minX.rounded(.down)), 0)
        let minY = max(Int(rect.minY.rounded(.down)), 0)
        let maxX = min(Int(rect.maxX.rounded(.up)), width)
        let maxY = min(Int(rect.maxY.rounded(.up)), height)
        if minX < maxX, minY < maxY {
            for y in minY..<maxY {
                for x in minX..<maxX {
                    body(x, y)
                }
            }
        }
    }

    @Test func analyserChromeMetricsCachedChipWidthsMatchMeasuredLabels() {
        #expect(AnalyserChromeMetrics.channelChipWidth == AnalyserChromeMetrics.textWidth(
            SpectrumChannel.allCases.map(\.pickerLabel),
            fontSize: AnalyserChromeMetrics.chipFontSize
        ))
        for item in SpectrumLegendItem.allCases {
            let expected = AnalyserChromeMetrics.textWidth(
                item == .peak
                    ? SpectrumSecondary.allCases.map(\.pickerLabel) + [item.pickerLabel]
                    : [item.pickerLabel],
                fontSize: AnalyserChromeMetrics.chipFontSize
            )
            #expect(AnalyserChromeMetrics.legendChipWidth(item) == expected, "\(item)")
        }
    }

    @MainActor
    @Test func accessibilityValueAndOverlayNyquistPullFromStoreWithoutHover() {
        let store = Self.publishedStore()
        let view = SpectrumPlotNSView(frame: NSRect(x: 0, y: 0, width: 400, height: 200))
        view.store = store
        view.mode = .default
        view.role = .spectrum
        let value = view.accessibilityValue() as? String
        #expect(value?.contains("Active, up to 24.0 kHz") == true)

        var frame = store.snapshot()
        let bins = [Float](repeating: -20, count: 2_049)
        frame.dsp = SpectrumLane(db: bins, dbSecondary: bins, sampleRate: 192_000, fftSize: 4_096)
        frame.dspLive = true
        frame.hopSeq = 2
        store.publish(frame)
        view.scheduleMetalTrace(force: true, presentHop: 2)
        #expect(view.currentRange().hi >= 96_000)
    }
}
