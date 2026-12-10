import Foundation

enum SpectrumBitFloorOverlaySync {
    struct Snapshot: Equatable, Sendable {
        var plotX: Double
        var plotY: Double
        var plotWidth: Double
        var plotHeight: Double
        var floorDb: Double
        var ceilDb: Double
        var gridBits: Int
        var recordingFloorDb: Double

        init(
            plotX: Double,
            plotY: Double,
            plotWidth: Double,
            plotHeight: Double,
            floorDb: Double,
            ceilDb: Double,
            gridBits: Int,
            recordingFloorDb: Double = -.infinity
        ) {
            self.plotX = plotX
            self.plotY = plotY
            self.plotWidth = plotWidth
            self.plotHeight = plotHeight
            self.floorDb = floorDb
            self.ceilDb = ceilDb
            self.gridBits = gridBits
            self.recordingFloorDb = recordingFloorDb
        }

        init(
            plot: (x: Double, y: Double, width: Double, height: Double),
            floorDb: Double,
            ceilDb: Double,
            gridBits: Int,
            recordingFloorDb: Double = -.infinity
        ) {
            self.init(
                plotX: plot.x,
                plotY: plot.y,
                plotWidth: plot.width,
                plotHeight: plot.height,
                floorDb: floorDb,
                ceilDb: ceilDb,
                gridBits: gridBits,
                recordingFloorDb: recordingFloorDb
            )
        }
    }

    static func refreshesOutsideParentDraw(metalTraces: Bool) -> Bool {
        metalTraces
    }

    static var usesOwnLayer: Bool {
        true
    }

    static func shouldApply(previous: Snapshot?, next: Snapshot) -> Bool {
        let prev = previous
        return quantap_spectrum_bitfloor_overlay_should_apply(
            next.plotWidth,
            next.plotHeight,
            next.floorDb,
            next.ceilDb,
            SpectrumPlotPaint.minPlotExtent,
            prev == nil ? 0 : 1,
            prev?.plotX ?? 0,
            prev?.plotY ?? 0,
            prev?.plotWidth ?? 0,
            prev?.plotHeight ?? 0,
            prev?.floorDb ?? 0,
            prev?.ceilDb ?? 0,
            Int32(prev?.gridBits ?? 0),
            prev?.recordingFloorDb ?? 0,
            next.plotX,
            next.plotY,
            next.plotWidth,
            next.plotHeight,
            next.floorDb,
            next.ceilDb,
            Int32(next.gridBits),
            next.recordingFloorDb
        ) != 0
    }

    static func snapshot(
        isDelta: Bool,
        plotX: Double,
        plotY: Double,
        plotWidth: Double,
        plotHeight: Double,
        gridBits: Int,
        plotFloor: SpectrumPlotFloor,
        metering: SpectrumMetering,
        recordingFloorDb: Double = -.infinity
    ) -> Snapshot {
        if isDelta {
            return Snapshot(
                plotX: plotX,
                plotY: plotY,
                plotWidth: plotWidth,
                plotHeight: plotHeight,
                floorDb: SpectrumDelta.floorDb,
                ceilDb: SpectrumDelta.ceilingDb,
                gridBits: gridBits,
                recordingFloorDb: -.infinity
            )
        }
        let floorDb = SpectrumPlotFloor.resolvedFloorDb(plotFloor: plotFloor, metering: metering, gridBits: gridBits)
        return Snapshot(
            plotX: plotX,
            plotY: plotY,
            plotWidth: plotWidth,
            plotHeight: plotHeight,
            floorDb: floorDb,
            ceilDb: metering.ceilingDb,
            gridBits: gridBits,
            recordingFloorDb: recordingFloorDb
        )
    }
}
