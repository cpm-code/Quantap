import AppKit
import Metal
import QuartzCore
import SwiftUI

extension SpectrumPlotNSView {
    static let exportWidth: CGFloat = 900

    /// Chrome from Core Graphics plus traces from the Metal pipeline. `cacheDisplay` of an offscreen
    /// view follows the main screen's backing scale (2× on a Retina display), so the Metal capture
    /// uses that same scale. The point size stays 900 × `spectrumTallHeight`.
    static func exportPNG(
        store: SpectrumStore,
        mode: SpectrumMode,
        kernel: SpectrumKernelChrome
    ) -> NSBitmapImageRep? {
        let view = SpectrumPlotNSView(frame: NSRect(x: 0, y: 0, width: exportWidth, height: SpectrumPlotPaint.spectrumTallHeight))
        view.store = store
        view.mode = mode
        view.tall = true
        view.role = .spectrum
        view.kernel = kernel
        view.metalHost.isHidden = true
        view.applyFrame(store.snapshot())
        view.layoutSubtreeIfNeeded()
        guard let chrome = view.bitmapImageRepForCachingDisplay(in: view.bounds) else { return nil }
        view.cacheDisplay(in: view.bounds, to: chrome)
        let scale = max(CGFloat(chrome.pixelsWide) / max(view.bounds.width, 1), 1)
        let plot = view.plotRect
        let range = view.currentRange()
        let traces = SpectrumPlotMetalPresenter.capture(
            SpectrumGPUPresent(
                store: store,
                hop: 0,
                plotWidth: Double(plot.width),
                plotHeight: Double(plot.height),
                scale: Double(scale),
                mode: mode,
                deltaPlot: false,
                fMin: range.lo,
                fMax: range.hi
            )
        )
        guard let traces else { return nil }
        return composite(chrome: chrome, traces: traces, plot: plot, scale: scale)
    }

    nonisolated static func traceBitmap(from texture: MTLTexture, width: Int, height: Int) -> NSBitmapImageRep? {
        let row = width * 4
        var pixels = [UInt8](repeating: 0, count: row * height)
        return pixels.withUnsafeMutableBytes { raw in
            guard let base = raw.baseAddress else { return nil }
            texture.getBytes(base, bytesPerRow: row, from: MTLRegionMake2D(0, 0, width, height), mipmapLevel: 0)
            guard let space = CGColorSpace(name: CGColorSpace.sRGB),
                  let ctx = CGContext(
                      data: base,
                      width: width,
                      height: height,
                      bitsPerComponent: 8,
                      bytesPerRow: row,
                      space: space,
                      bitmapInfo: CGBitmapInfo.byteOrder32Little.rawValue
                          | CGImageAlphaInfo.premultipliedFirst.rawValue
                  ),
                  let image = ctx.makeImage() else { return nil }
            return NSBitmapImageRep(cgImage: image)
        }
    }

    static func composite(
        chrome: NSBitmapImageRep,
        traces: NSBitmapImageRep,
        plot: CGRect,
        scale: CGFloat
    ) -> NSBitmapImageRep? {
        guard let chromeImage = chrome.cgImage, let traceImage = traces.cgImage else { return nil }
        let width = chrome.pixelsWide
        let height = chrome.pixelsHigh
        guard let colorSpace = chromeImage.colorSpace ?? CGColorSpace(name: CGColorSpace.sRGB), let ctx = CGContext(
            data: nil,
            width: width,
            height: height,
            bitsPerComponent: 8,
            bytesPerRow: 0,
            space: colorSpace,
            bitmapInfo: CGBitmapInfo.byteOrder32Little.rawValue | CGImageAlphaInfo.premultipliedFirst.rawValue
        ) else { return nil }
        ctx.translateBy(x: 0, y: CGFloat(height))
        ctx.scaleBy(x: 1, y: -1)
        ctx.draw(chromeImage, in: CGRect(x: 0, y: 0, width: width, height: height))
        ctx.draw(
            traceImage,
            in: CGRect(
                x: plot.minX * scale,
                y: plot.minY * scale,
                width: plot.width * scale,
                height: plot.height * scale
            )
        )
        guard let image = ctx.makeImage() else { return nil }
        return NSBitmapImageRep(cgImage: image)
    }

    func drawNyquist(hz: Double, plot: CGRect, fMin: Double, fMax: Double, dashed: Bool) {
        guard hz.isFinite, hz > fMin, hz <= fMax else { return }
        let raw = plot.minX + CGFloat(SpectrumAxis.t(hz: hz, fMin: fMin, fMax: fMax)) * plot.width
        guard let x = PlotLineStroke.inside(Double(raw), lo: Double(plot.minX), hi: Double(plot.maxX)) else {
            return
        }
        if dashed {
            NSColor.systemTeal.withAlphaComponent(0.7).setStroke()
        } else {
            NSColor.systemYellow.withAlphaComponent(0.7).setStroke()
        }
        strokePlotLine(
            from: CGPoint(x: x, y: Double(plot.minY)),
            to: CGPoint(x: x, y: Double(plot.maxY)),
            width: 1,
            dashOn: dashed ? 3 : 0,
            dashOff: dashed ? 3 : 0
        )
    }

    func drawLabels(plot: CGRect, fMin: Double, fMax: Double, floorDb: Double, ceilDb: Double) {
        let span = max(ceilDb - floorDb, 1)
        if role == .delta {
            let axisWidth = SpectrumCopy.plotAxisDbLabelWidth
            for db in [ceilDb, 0.0, floorDb] where db <= ceilDb && db >= floorDb {
                let y = plot.maxY - CGFloat((db - floorDb) / span) * plot.height - 6
                drawText(
                    SpectrumCopy.plotAxisDbLabel(db),
                    in: CGRect(x: 2, y: y, width: axisWidth, height: 12),
                    size: 9,
                    color: .secondaryLabelColor,
                    align: .right
                )
            }
        } else {
            drawDenseGutterScale(plot: plot, floorDb: floorDb, ceilDb: ceilDb, span: span, gridBits: frameSnapshot.sourceOutBits)
        }
        for hz in SpectrumAxis.frequencyMarks where hz >= fMin && hz <= fMax {
            let x = plot.minX + CGFloat(SpectrumAxis.t(hz: hz, fMin: fMin, fMax: fMax)) * plot.width - 12
            drawText(
                SpectrumCopy.hzLabel(hz),
                in: CGRect(x: x, y: plot.maxY + 2, width: 28, height: 12),
                size: 9,
                color: .secondaryLabelColor,
                align: .center
            )
        }
    }

    func drawDenseGutterScale(
        plot: CGRect,
        floorDb: Double,
        ceilDb: Double,
        span: Double,
        gridBits: Int
    ) {
        let levels = SpectrumBitFloor.gutterAxisLevels(floor: floorDb, ceiling: ceilDb, plotHeight: Double(plot.height))
        let bitMajors = SpectrumBitFloor.visibleScaleMarks(floor: floorDb, ceiling: ceilDb)
        let minorColor = NSColor.tertiaryLabelColor
        let majorColor = NSColor.secondaryLabelColor
        let activeBits = gridBits == 16 || gridBits == 24 ? gridBits : 0

        for db in levels {
            if SpectrumBitFloor.isGutterBitMajor(
                levelDb: db,
                floor: floorDb,
                ceiling: ceilDb
            ) {
                continue
            }
            let y = plot.maxY - CGFloat((db - floorDb) / span) * plot.height
            guard y >= plot.minY - 0.5, y <= plot.maxY + 0.5 else { continue }
            let tick = CGFloat(SpectrumBitFloor.gutterMinorTickLength)
            minorColor.withAlphaComponent(0.18).setStroke()
            strokePlotLine(from: CGPoint(x: plot.minX, y: y), to: CGPoint(x: plot.minX + tick, y: y), width: 1)
        }

        for mark in bitMajors {
            let y = plot.maxY - CGFloat((mark.levelDb - floorDb) / span) * plot.height
            guard y >= plot.minY - 0.5, y <= plot.maxY + 0.5 else { continue }
            let isActive = activeBits != 0 && mark.bits == activeBits
            let tick = CGFloat(isActive ? SpectrumBitFloor.gutterActiveMajorTickLength : SpectrumBitFloor.gutterMajorTickLength)
            let labelAlpha = isActive
                ? SpectrumBitFloor.gutterActiveMajorLabelAlpha
                : SpectrumBitFloor.gutterMajorLabelAlpha
            let strokeAlpha = isActive ? 0.55 : 0.38
            majorColor.withAlphaComponent(strokeAlpha).setStroke()
            strokePlotLine(from: CGPoint(x: plot.minX, y: y), to: CGPoint(x: plot.minX + tick, y: y), width: 1)
            let gap = CGFloat(SpectrumBitFloor.gutterMajorLabelTrailingGap)
            let labelW = CGFloat(SpectrumBitFloor.gutterMajorLabelWidth)
            let labelX = plot.minX - gap - labelW
            drawText(
                mark.shortLabel,
                in: CGRect(x: labelX, y: y - 5, width: labelW, height: 10),
                size: CGFloat(SpectrumBitFloor.gutterMajorLabelPointSize),
                color: majorColor.withAlphaComponent(labelAlpha),
                align: .right
            )
        }
    }

    func drawText(
        _ text: String,
        in rect: CGRect,
        size: CGFloat,
        color: NSColor,
        align: NSTextAlignment
    ) {
        PlotNSLabel.draw(text, in: rect, size: size, weight: .medium, color: color, align: align)
    }
}

extension SpectrumPlotNSView {
    override func draw(_ dirtyRect: NSRect) {
        let frame = frameSnapshot
        let plot = plotRect
        guard Double(plot.width) > SpectrumPlotPaint.minPlotExtent,
              Double(plot.height) > SpectrumPlotPaint.minPlotExtent else { return }
        paintedSize = bounds.size
        let range = currentRange()
        let fMin = range.lo
        let fMax = max(range.hi, fMin * 1.01)
        let metering = mode.metering
        let gridBits = frame.sourceOutBits

        NSColor.labelColor.withAlphaComponent(0.06).setFill()
        NSBezierPath(roundedRect: plot, xRadius: 6, yRadius: 6).fill()

        if role == .delta {
            drawGrid(
                plot: plot,
                fMin: fMin,
                fMax: fMax,
                floorDb: SpectrumDelta.floorDb,
                ceilDb: SpectrumDelta.ceilingDb,
                gridBits: gridBits
            )
            if mode.showsDelta(.nyquist) {
                drawNyquist(hz: frame.tap.nyquist, plot: plot, fMin: fMin, fMax: fMax, dashed: false)
                if frame.dspLive {
                    drawNyquist(hz: frame.overlayNyquist, plot: plot, fMin: fMin, fMax: fMax, dashed: true)
                }
            }
            drawLabels(plot: plot, fMin: fMin, fMax: fMax, floorDb: SpectrumDelta.floorDb, ceilDb: SpectrumDelta.ceilingDb)
            bitFloorOverlay.clear()
            drawDragSelect(plot: plot)
            return
        }

        let floorDb = mode.plotFloorDb(gridBits: gridBits)
        let ceilDb = metering.ceilingDb
        drawGrid(plot: plot, fMin: fMin, fMax: fMax, floorDb: floorDb, ceilDb: ceilDb, gridBits: gridBits)
        if frame.dspLive, mode.shows(.kernel) {
            drawKernelBands(plot: plot, fMin: fMin, fMax: fMax, tapNyquist: frame.tap.nyquist, dspNyquist: frame.overlayNyquist)
        }
        if mode.shows(.nyquist) {
            drawNyquist(hz: frame.tap.nyquist, plot: plot, fMin: fMin, fMax: fMax, dashed: false)
            if frame.dspLive {
                drawNyquist(hz: frame.overlayNyquist, plot: plot, fMin: fMin, fMax: fMax, dashed: true)
            }
        }
        drawLabels(plot: plot, fMin: fMin, fMax: fMax, floorDb: floorDb, ceilDb: ceilDb)
        refreshBitFloorOverlay(gridBits: gridBits)
        drawDragSelect(plot: plot)
    }

    func refreshBitFloorOverlay(gridBits: Int) {
        if role == .delta {
            bitFloorOverlay.clear()
            return
        }
        let plot = plotRect
        let snap = SpectrumBitFloorOverlaySync.snapshot(
            isDelta: false,
            plotX: Double(plot.minX),
            plotY: Double(plot.minY),
            plotWidth: Double(plot.width),
            plotHeight: Double(plot.height),
            gridBits: gridBits,
            plotFloor: mode.plotFloor,
            metering: mode.metering,
            recordingFloorDb: frameSnapshot.recordingFloorDb
        )
        bitFloorOverlay.apply(snap)
    }

    func drawKernelBands(
        plot: CGRect,
        fMin: Double,
        fMax: Double,
        tapNyquist: Double,
        dspNyquist: Double
    ) {
        for band in SpectrumKernelBand.allCases {
            guard let bounds = band.bounds(
                tapNyquist: tapNyquist,
                dspNyquist: dspNyquist,
                passband: kernel.passband,
                multiplier: kernel.multiplier
            ) else { continue }
            let lo = max(fMin, bounds.lo)
            let hi = min(fMax, bounds.hi)
            guard hi > lo else { continue }
            let x0 = plot.minX + CGFloat(SpectrumAxis.t(hz: lo, fMin: fMin, fMax: fMax)) * plot.width
            let x1 = plot.minX + CGFloat(SpectrumAxis.t(hz: hi, fMin: fMin, fMax: fMax)) * plot.width
            let rect = CGRect(x: x0, y: plot.minY, width: max(x1 - x0, 1), height: plot.height)
            kernelFill(band).setFill()
            NSBezierPath(rect: rect).fill()
        }
    }

    func kernelFill(_ band: SpectrumKernelBand) -> NSColor {
        switch band {
        case .passband:
            NSColor.systemBlue.withAlphaComponent(0.05)
        case .transition:
            NSColor.systemYellow.withAlphaComponent(0.10)
        case .images:
            NSColor.systemOrange.withAlphaComponent(kernel.allowImaging ? 0.16 : 0.07)
        case .ultrasonic:
            NSColor.systemPurple.withAlphaComponent(0.10)
        @unknown default:
            NSColor.clear
        }
    }

    func drawDragSelect(plot: CGRect) {
        guard let startX = dragStartX, let currentX = dragCurrentX else { return }
        let lo = min(startX, currentX)
        let hi = max(startX, currentX)
        guard hi - lo > 4 else { return }
        let rect = CGRect(x: lo, y: plot.minY, width: hi - lo, height: plot.height)
        NSColor.systemYellow.withAlphaComponent(0.18).setFill()
        NSBezierPath(rect: rect).fill()
        NSColor.systemYellow.withAlphaComponent(0.6).setStroke()
        let stroke = NSBezierPath(rect: rect)
        stroke.lineWidth = 1
        stroke.stroke()
    }

    func drawGrid(
        plot: CGRect,
        fMin: Double,
        fMax: Double,
        floorDb: Double,
        ceilDb: Double,
        gridBits: Int
    ) {
        let span = max(ceilDb - floorDb, 1)
        for db in SpectrumMetering.gridLevels(floor: floorDb, ceiling: ceilDb) {
            if SpectrumBitFloor.replacesGridLine(
                db,
                gridBits: gridBits,
                floor: floorDb,
                ceiling: ceilDb
            ) { continue }
            let y = plot.maxY - CGFloat((db - floorDb) / span) * plot.height
            NSColor.labelColor.withAlphaComponent(db == 0 ? 0.28 : 0.10).setStroke()
            strokePlotLine(from: CGPoint(x: plot.minX, y: y), to: CGPoint(x: plot.maxX, y: y), width: 1)
        }
        for hz in SpectrumAxis.frequencyMarks where hz >= fMin && hz <= fMax {
            let x = plot.minX + CGFloat(SpectrumAxis.t(hz: hz, fMin: fMin, fMax: fMax)) * plot.width
            NSColor.labelColor.withAlphaComponent(0.10).setStroke()
            strokePlotLine(from: CGPoint(x: x, y: plot.minY), to: CGPoint(x: x, y: plot.maxY), width: 1)
        }
    }
}
