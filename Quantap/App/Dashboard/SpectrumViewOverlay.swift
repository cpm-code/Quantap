import AppKit

final class SpectrumBitFloorOverlay: NSView {
    private var plot = CGRect.zero
    private var floorDb: Double = -110
    private var ceilDb: Double = 0
    private var gridBits: Int = 0
    private var recordingFloorDb: Double = -.infinity
    private var applied: SpectrumBitFloorOverlaySync.Snapshot?

    override var isOpaque: Bool {
        false
    }

    override var isFlipped: Bool {
        true
    }

    override func hitTest(_ point: NSPoint) -> NSView? {
        nil
    }

    func apply(_ next: SpectrumBitFloorOverlaySync.Snapshot) {
        guard SpectrumBitFloorOverlaySync.shouldApply(previous: applied, next: next) else { return }
        applied = next
        plot = CGRect(x: next.plotX, y: next.plotY, width: next.plotWidth, height: next.plotHeight)
        floorDb = next.floorDb
        ceilDb = next.ceilDb
        gridBits = next.gridBits
        recordingFloorDb = next.recordingFloorDb
        needsDisplay = true
    }

    func clear() {
        guard applied != nil || plot.width > 0 else { return }
        applied = nil
        plot = .zero
        floorDb = -110
        ceilDb = 0
        gridBits = 0
        recordingFloorDb = -.infinity
        needsDisplay = true
    }

    override func draw(_ dirtyRect: NSRect) {
        SpectrumBitFloorOverlay.paint(
            plot: plot,
            floorDb: floorDb,
            ceilDb: ceilDb,
            gridBits: gridBits,
            recordingFloorDb: recordingFloorDb
        )
    }

    static func paint(
        plot: CGRect,
        floorDb: Double,
        ceilDb: Double,
        gridBits: Int,
        recordingFloorDb: Double = -.infinity
    ) {
        paintGrid(plot: plot, floorDb: floorDb, ceilDb: ceilDb, gridBits: gridBits)
        paintRecordingFloor(plot: plot, floorDb: floorDb, ceilDb: ceilDb, recordingFloorDb: recordingFloorDb)
    }

    private static func paintGrid(
        plot: CGRect,
        floorDb: Double,
        ceilDb: Double,
        gridBits: Int
    ) {
        if SpectrumBitFloor.paintsSeparateReference16(
            gridBits: gridBits,
            floor: floorDb,
            ceiling: ceilDb
        ) {
            paintBitHairline(
                plot: plot,
                floorDb: floorDb,
                ceilDb: ceilDb,
                markDb: SpectrumBitFloor.levelDb16,
                alpha: SpectrumBitFloor.referenceMarkAlpha,
                caption: SpectrumBitFloor.onPlotReference16Caption
            )
        }
        guard SpectrumBitFloor.showsOnCard(
            gridBits: gridBits,
            floor: floorDb,
            ceiling: ceilDb
        ), let markPaintDb = SpectrumBitFloor.paintDb(
            gridBits: gridBits,
            floor: floorDb,
            ceiling: ceilDb
        ) else { return }
        paintBitHairline(
            plot: plot,
            floorDb: floorDb,
            ceilDb: ceilDb,
            markDb: markPaintDb,
            alpha: SpectrumBitFloor.markAlpha,
            caption: SpectrumBitFloor.onPlotCaption(
                gridBits: gridBits,
                floor: floorDb,
                ceiling: ceilDb
            )
        )
    }

    private static func paintBitHairline(
        plot: CGRect,
        floorDb: Double,
        ceilDb: Double,
        markDb: Double,
        alpha: Double,
        caption: String
    ) {
        let span = max(ceilDb - floorDb, 1)
        let rawY = plot.maxY - CGFloat((markDb - floorDb) / span) * plot.height
        guard let y = PlotLineStroke.inside(Double(rawY), lo: Double(plot.minY), hi: Double(plot.maxY)),
              let x0 = PlotLineStroke.inside(Double(plot.minX), lo: Double(plot.minX), hi: Double(plot.maxX)),
              let x1 = PlotLineStroke.inside(Double(plot.maxX), lo: Double(plot.minX), hi: Double(plot.maxX))
        else { return }
        let color = NSColor.secondaryLabelColor.withAlphaComponent(alpha)
        color.setStroke()
        strokePlotLine(
            from: CGPoint(x: x0, y: y),
            to: CGPoint(x: x1, y: y),
            width: 1,
            dashOn: SpectrumBitFloor.dashOn,
            dashOff: SpectrumBitFloor.dashOff
        )
        guard !caption.isEmpty else { return }
        let textY = SpectrumBitFloor.captionOriginY(lineY: Double(y), plotMinY: Double(plot.minY))
        PlotNSLabel.draw(
            caption,
            in: CGRect(
                x: plot.minX + CGFloat(SpectrumBitFloor.captionInset),
                y: CGFloat(textY),
                width: CGFloat(SpectrumBitFloor.captionWidth),
                height: CGFloat(SpectrumBitFloor.captionHeight)
            ),
            size: CGFloat(SpectrumBitFloor.captionPointSize),
            weight: .medium,
            color: color,
            align: .left
        )
    }

    private static func paintRecordingFloor(
        plot: CGRect,
        floorDb: Double,
        ceilDb: Double,
        recordingFloorDb: Double
    ) {
        let paintDb = SpectrumRecordingFloor.paintLevelDb(recordingFloorDb)
        guard SpectrumRecordingFloor.shows(
            levelDb: paintDb,
            floor: floorDb,
            ceiling: ceilDb
        ) else { return }
        let span = max(ceilDb - floorDb, 1)
        let rawY = plot.maxY - CGFloat((paintDb - floorDb) / span) * plot.height
        guard let y = PlotLineStroke.inside(Double(rawY), lo: Double(plot.minY), hi: Double(plot.maxY)),
              let x0 = PlotLineStroke.inside(Double(plot.minX), lo: Double(plot.minX), hi: Double(plot.maxX)),
              let x1 = PlotLineStroke.inside(Double(plot.maxX), lo: Double(plot.minX), hi: Double(plot.maxX))
        else { return }
        let color = NSColor.systemTeal.withAlphaComponent(SpectrumRecordingFloor.markAlpha)
        color.setStroke()
        strokePlotLine(
            from: CGPoint(x: x0, y: y),
            to: CGPoint(x: x1, y: y),
            width: 1,
            dashOn: SpectrumRecordingFloor.dashOn,
            dashOff: SpectrumRecordingFloor.dashOff
        )
        let textY = SpectrumRecordingFloor.captionOriginY(lineY: Double(y), plotMinY: Double(plot.minY))
        PlotNSLabel.draw(
            SpectrumRecordingFloor.caption(levelDb: paintDb),
            in: CGRect(
                x: plot.minX + CGFloat(SpectrumRecordingFloor.captionInset),
                y: CGFloat(textY),
                width: CGFloat(SpectrumRecordingFloor.captionWidth),
                height: CGFloat(SpectrumRecordingFloor.captionHeight)
            ),
            size: CGFloat(SpectrumRecordingFloor.captionPointSize),
            weight: .medium,
            color: color,
            align: .left
        )
    }
}

final class SpectrumCursorOverlay: NSView {
    private var hz: Double = 0
    private var fMin: Double = 20
    private var fMax: Double = 20_000
    private var plot = CGRect.zero
    private var label = ""

    override var isOpaque: Bool {
        false
    }

    override var isFlipped: Bool {
        true
    }

    override func hitTest(_ point: NSPoint) -> NSView? {
        nil
    }

    func apply(hz: Double, fMin: Double, fMax: Double, plot: CGRect, label: String) {
        self.hz = hz
        self.fMin = fMin
        self.fMax = fMax
        self.plot = plot
        self.label = label
        needsDisplay = true
    }

    func clear() {
        hz = 0
        label = ""
        needsDisplay = true
    }

    override func draw(_ dirtyRect: NSRect) {
        guard hz > fMin, hz < fMax, plot.width > 1 else { return }
        let x = plot.minX + CGFloat(SpectrumAxis.t(hz: hz, fMin: fMin, fMax: fMax)) * plot.width
        NSColor.labelColor.withAlphaComponent(0.35).setStroke()
        strokePlotLine(from: CGPoint(x: x, y: plot.minY), to: CGPoint(x: x, y: plot.maxY), width: 1)
        if !label.isEmpty {
            PlotNSLabel.draw(
                label,
                in: CGRect(x: plot.minX + 8, y: plot.minY + 4, width: max(plot.width - 16, 80), height: 14),
                size: 10,
                weight: .medium,
                color: .labelColor,
                align: .left
            )
        }
    }
}

func strokePlotLine(
    from start: CGPoint,
    to end: CGPoint,
    width: CGFloat,
    dashOn: Double = 0,
    dashOff: Double = 0
) {
    if dashOn > 0, dashOff > 0, let cg = NSGraphicsContext.current?.cgContext {
        cg.saveGState()
        cg.setLineWidth(width)
        cg.setLineDash(phase: 0, lengths: [CGFloat(dashOn), CGFloat(dashOff)])
        cg.beginPath()
        cg.move(to: start)
        cg.addLine(to: end)
        cg.strokePath()
        cg.restoreGState()
        return
    }
    let path = NSBezierPath()
    path.move(to: start)
    path.line(to: end)
    path.lineWidth = width
    path.stroke()
}
