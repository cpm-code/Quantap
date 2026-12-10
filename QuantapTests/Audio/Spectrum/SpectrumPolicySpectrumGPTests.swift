import Metal
@testable import Quantap
import XCTest

extension SpectrumPolicyTests {
    func testSpectrumGPUTraceStaysOffTheMeterQueue() {
        XCTAssertEqual(SpectrumGPUGateAction.allCases, [.start, .coalesce])
        XCTAssertEqual(SpectrumGPUQueue.label, "com.quantap.spectrum.gpu")
        XCTAssertTrue(SpectrumGPUQueue.blocksTapVU(SpectrumPumpLane.tapVU.queueLabel))
        XCTAssertTrue(SpectrumGPUQueue.blocksTapVU(SpectrumPumpLane.fft.queueLabel))
        XCTAssertFalse(SpectrumGPUQueue.blocksTapVU(SpectrumGPUQueue.label))
        XCTAssertFalse(SpectrumGPUQueue.blocksTapVU(""))

        var slot = SpectrumGPUSlot<Int>()
        XCTAssertEqual(slot.offer(1), .start)
        XCTAssertTrue(slot.busy)
        XCTAssertEqual(slot.offer(2), .coalesce)
        XCTAssertEqual(slot.offer(3), .coalesce)
        XCTAssertEqual(slot.finish(), 3)
        XCTAssertTrue(slot.busy)
        XCTAssertNil(slot.finish())
        XCTAssertFalse(slot.busy)
        XCTAssertNil(slot.finish())
        XCTAssertEqual(slot.offer(4), .start)

        let top = SpectrumGPUMesh.point(t: 0, db: 0, width: 100, height: 40, floorDb: -20, ceilDb: 0)
        XCTAssertEqual(top.x, 0, accuracy: 1e-9)
        XCTAssertEqual(top.y, 0, accuracy: 1e-9)
        let bottom = SpectrumGPUMesh.point(t: 1, db: -20, width: 100, height: 40, floorDb: -20, ceilDb: 0)
        XCTAssertEqual(bottom.x, 100, accuracy: 1e-9)
        XCTAssertEqual(bottom.y, 40, accuracy: 1e-9)
        let nan = SpectrumGPUMesh.point(t: -2, db: .nan, width: 100, height: 40, floorDb: -20, ceilDb: 0)
        XCTAssertEqual(nan.x, 0, accuracy: 1e-9)
        XCTAssertEqual(nan.y, 40, accuracy: 1e-9)
        let over = SpectrumGPUMesh.point(t: 4, db: 12, width: 80, height: 10, floorDb: -20, ceilDb: 0)
        XCTAssertEqual(over.x, 80, accuracy: 1e-9)
        XCTAssertEqual(over.y, 0, accuracy: 1e-9)

        let flat = [
            SpectrumTraceCurve.Sample(t: 0, db: -10),
            SpectrumTraceCurve.Sample(t: 1, db: -10),
        ]
        XCTAssertTrue(
            SpectrumGPUMesh.strokeQuads(
                samples: flat,
                width: 100,
                height: 40,
                floorDb: -20,
                ceilDb: 0,
                color: SpectrumGPUMesh.blue,
                scale: 0,
                halfWidth: 2
            ).isEmpty
        )
        XCTAssertTrue(
            SpectrumGPUMesh.strokeQuads(
                samples: [flat[0]],
                width: 100,
                height: 40,
                floorDb: -20,
                ceilDb: 0,
                color: SpectrumGPUMesh.blue,
                scale: 1,
                halfWidth: 2
            ).isEmpty
        )
        let quads = SpectrumGPUMesh.strokeQuads(
            samples: flat,
            width: 100,
            height: 40,
            floorDb: -20,
            ceilDb: 0,
            color: SpectrumGPUMesh.blue,
            scale: 1,
            halfWidth: 2
        )
        XCTAssertEqual(quads.count, 6)
        XCTAssertEqual(quads[0].y, 22, accuracy: 1e-4)
        XCTAssertEqual(quads[1].y, 18, accuracy: 1e-4)
        XCTAssertEqual(quads[0].r, SpectrumGPUMesh.blue.x, accuracy: 1e-5)
        let fill = SpectrumGPUMesh.fillStrip(
            samples: flat,
            width: 100,
            height: 40,
            floorDb: -20,
            ceilDb: 0,
            color: SpectrumGPUMesh.blue,
            scale: 1
        )
        XCTAssertEqual(fill.count, 6)
        XCTAssertEqual(fill[1].y, 40, accuracy: 1e-4)
        XCTAssertEqual(fill[1].a, 0.18, accuracy: 1e-5)
        let drawn = SpectrumGPUMesh.draw(
            samples: flat,
            width: 100,
            height: 40,
            floorDb: -20,
            ceilDb: 0,
            color: SpectrumGPUMesh.teal,
            fill: true,
            negative: nil,
            scale: 2
        )
        XCTAssertFalse(drawn.fill.isEmpty)
        XCTAssertFalse(drawn.stroke.isEmpty)
        XCTAssertTrue(drawn.negativeStroke.isEmpty)
        XCTAssertFalse(drawn.isEmpty)
        let signed = SpectrumGPUMesh.draw(
            samples: [
                SpectrumTraceCurve.Sample(t: 0, db: 6),
                SpectrumTraceCurve.Sample(t: 0.4, db: 2),
                SpectrumTraceCurve.Sample(t: 0.6, db: -4),
                SpectrumTraceCurve.Sample(t: 1, db: -8),
            ],
            width: 100,
            height: 40,
            floorDb: -24,
            ceilDb: 24,
            color: SpectrumGPUMesh.tealSolid,
            fill: true,
            negative: SpectrumGPUMesh.orangeSolid,
            scale: 1
        )
        XCTAssertTrue(signed.fill.isEmpty)
        XCTAssertFalse(signed.stroke.isEmpty)
        XCTAssertFalse(signed.negativeStroke.isEmpty)
        let oneRun = SpectrumGPUMesh.signedRuns([SpectrumTraceCurve.Sample(t: 0, db: 1)])
        XCTAssertTrue(oneRun.positive.isEmpty)
        XCTAssertTrue(oneRun.negative.isEmpty)

        XCTAssertTrue(SpectrumGPUTrace.lanes(frame: .silent, mode: .default, deltaPlot: false).isEmpty)
        XCTAssertTrue(SpectrumGPUTrace.lanes(frame: .silent, mode: .default, deltaPlot: true).isEmpty)
        var frame = SpectrumFrame.silent
        frame.tap = SpectrumLane(db: [Float](repeating: -3, count: 3), dbSecondary: [], sampleRate: StreamFormat.dvdRate, fftSize: 8)
        XCTAssertTrue(SpectrumGPUTrace.lanes(frame: frame, mode: .default, deltaPlot: false).isEmpty)
        let bins = [Float](repeating: -12, count: 33)
        frame.tap = SpectrumLane(db: bins, dbSecondary: bins, sampleRate: StreamFormat.dvdRate, fftSize: 64)
        // Reset defaults hide Peak, Unshaped and Underlay; show every trace here.
        var allShown = SpectrumMode.default
        allShown.legend = SpectrumLegend()
        let live = SpectrumGPUTrace.lanes(frame: frame, mode: allShown, deltaPlot: false)
        XCTAssertEqual(live.last?.bins, bins)
        XCTAssertEqual(live.last?.fill, true)
        XCTAssertTrue(live.contains { $0.color == SpectrumGPUMesh.orange })
        frame.dsp = frame.tap
        let dspLanes = SpectrumGPUTrace.lanes(frame: frame, mode: allShown, deltaPlot: false)
        XCTAssertEqual(dspLanes.first { $0.color == SpectrumGPUMesh.teal }?.fill, false, "DSP Unshaped is a line")
        XCTAssertEqual(dspLanes.last?.fill, true, "Source always fills")
        frame.delta = frame.tap
        let delta = SpectrumGPUTrace.lanes(frame: frame, mode: .default, deltaPlot: true)
        XCTAssertEqual(delta.count, 1)
        XCTAssertEqual(delta[0].negative, SpectrumGPUMesh.orangeSolid)
        XCTAssertEqual(delta[0].floorDb, SpectrumDelta.floorDb)
        var under = allShown
        under.channel = .both
        frame.underlay = frame.tap
        XCTAssertTrue(
            SpectrumGPUTrace.lanes(frame: frame, mode: under, deltaPlot: false)
                .contains { $0.color == SpectrumGPUMesh.tealFaint }
        )
        let key = SpectrumTraceColumnMap.Key(
            binCount: bins.count,
            fftSize: 64,
            pixels: 64,
            sampleRate: StreamFormat.dvdRate,
            fMin: 20,
            fMax: 24_000
        )
        let gpu = SpectrumGPUTrace.draw(lane: live[0], map: SpectrumTraceColumnMap.build(key), plotWidth: 64, plotHeight: 40, scale: 2)
        XCTAssertFalse(gpu.isEmpty)
        let mismatch = SpectrumTraceColumnMap.Key(
            binCount: 4,
            fftSize: 8,
            pixels: 8,
            sampleRate: StreamFormat.dvdRate,
            fMin: 20,
            fMax: 24_000
        )
        XCTAssertTrue(
            SpectrumGPUTrace.draw(
                lane: live[0],
                map: SpectrumTraceColumnMap.build(mismatch),
                plotWidth: 64,
                plotHeight: 40,
                scale: 2
            ).isEmpty
        )
    }

    func testShapedPCMDecodesTheQuantizerGrid() {
        let unused = [UInt8](repeating: 0, count: 1)
        unused.withUnsafeBufferPointer { packed in
            var dest = [Float](repeating: 9, count: 2)
            let zero = dest.withUnsafeMutableBufferPointer { buf -> Int in
                SpectrumShapedPCM.decode(packed: packed.baseAddress!, frames: 0, outputBits: 24, dest: buf.baseAddress!)
            }
            XCTAssertEqual(zero, 0)
            let negative = dest.withUnsafeMutableBufferPointer { buf -> Int in
                SpectrumShapedPCM.decode(packed: packed.baseAddress!, frames: -4, outputBits: 32, dest: buf.baseAddress!)
            }
            XCTAssertEqual(negative, 0)
            XCTAssertEqual(dest[0], 9)
        }

        func store24(_ value: Int32, into bytes: inout [UInt8], offset: Int) {
            bytes[offset] = UInt8(truncatingIfNeeded: value)
            bytes[offset + 1] = UInt8(truncatingIfNeeded: value >> 8)
            bytes[offset + 2] = UInt8(truncatingIfNeeded: value >> 16)
        }
        func store32(_ value: Int32, into bytes: inout [UInt8], offset: Int) {
            let bits = UInt32(bitPattern: value)
            bytes[offset] = UInt8(bits & 0xFF)
            bytes[offset + 1] = UInt8((bits >> 8) & 0xFF)
            bytes[offset + 2] = UInt8((bits >> 16) & 0xFF)
            bytes[offset + 3] = UInt8((bits >> 24) & 0xFF)
        }

        var packed24 = [UInt8](repeating: 0, count: 12)
        store24(4_194_304, into: &packed24, offset: 0)
        store24(-4_194_304, into: &packed24, offset: 3)
        store24(-1, into: &packed24, offset: 6)
        store24(0, into: &packed24, offset: 9)
        var decoded24 = [Float](repeating: 0, count: 4)
        let n24 = packed24.withUnsafeBufferPointer { packed in
            decoded24.withUnsafeMutableBufferPointer { dest -> Int in
                SpectrumShapedPCM.decode(packed: packed.baseAddress!, frames: 2, outputBits: 24, dest: dest.baseAddress!)
            }
        }
        XCTAssertEqual(n24, 2)
        XCTAssertEqual(decoded24[0], 0.5, accuracy: 1e-6)
        XCTAssertEqual(decoded24[1], -0.5, accuracy: 1e-6)
        XCTAssertEqual(decoded24[2], Float(-1.0 / 8_388_608.0), accuracy: 1e-8)
        XCTAssertEqual(decoded24[3], 0, accuracy: 0)
        let as24WhenBitsAreLow = packed24.withUnsafeBufferPointer { packed in
            decoded24.withUnsafeMutableBufferPointer { dest -> Int in
                SpectrumShapedPCM.decode(packed: packed.baseAddress!, frames: 1, outputBits: 0, dest: dest.baseAddress!)
            }
        }
        XCTAssertEqual(as24WhenBitsAreLow, 1)
        XCTAssertEqual(decoded24[0], 0.5, accuracy: 1e-6)

        var packed32 = [UInt8](repeating: 0, count: 16)
        store32(1_073_741_824, into: &packed32, offset: 0)
        store32(Int32.min, into: &packed32, offset: 4)
        store32(0, into: &packed32, offset: 8)
        store32(-1_073_741_824, into: &packed32, offset: 12)
        var decoded32 = [Float](repeating: 0, count: 4)
        let n32 = packed32.withUnsafeBufferPointer { packed in
            decoded32.withUnsafeMutableBufferPointer { dest -> Int in
                SpectrumShapedPCM.decode(packed: packed.baseAddress!, frames: 2, outputBits: 32, dest: dest.baseAddress!)
            }
        }
        XCTAssertEqual(n32, 2)
        XCTAssertEqual(decoded32[0], 0.5, accuracy: 1e-6)
        XCTAssertEqual(decoded32[1], -1, accuracy: 1e-6)
        XCTAssertEqual(decoded32[2], 0, accuracy: 0)
        XCTAssertEqual(decoded32[3], -0.5, accuracy: 1e-6)
        let wider = packed32.withUnsafeBufferPointer { packed in
            decoded32.withUnsafeMutableBufferPointer { dest -> Int in
                SpectrumShapedPCM.decode(packed: packed.baseAddress!, frames: 1, outputBits: 40, dest: dest.baseAddress!)
            }
        }
        XCTAssertEqual(wider, 1)
        XCTAssertEqual(decoded32[0], 0.5, accuracy: 1e-6)
    }

    func testShapedLaneIsOnTheGPUTraceUntilTheLegendHidesIt() {
        var frame = SpectrumFrame.silent
        frame.shaped = SpectrumLane(
            db: [Float](repeating: -40, count: 8),
            dbSecondary: [],
            sampleRate: 176_400,
            fftSize: 16
        )
        var mode = SpectrumMode.default
        mode.legend = SpectrumLegend() // Reset defaults hide Shaped
        let shown = SpectrumGPUTrace.lanes(frame: frame, mode: mode, deltaPlot: false)
        XCTAssertTrue(shown.contains { $0.color == SpectrumGPUMesh.shaped && $0.fill == false })
        let delta = SpectrumGPUTrace.lanes(frame: frame, mode: mode, deltaPlot: true)
        XCTAssertFalse(delta.contains { $0.color == SpectrumGPUMesh.shaped })
        mode.legend = mode.legend.toggled(.shaped)
        XCTAssertFalse(mode.shows(.shaped))
        let hidden = SpectrumGPUTrace.lanes(frame: frame, mode: mode, deltaPlot: false)
        XCTAssertFalse(hidden.contains { $0.color == SpectrumGPUMesh.shaped })
    }

    /// Hz-align puts pipe-rate green on Source binHz so peaks share the axis.
    func testShapedHzAlignedMatchesSourceBinHz() {
        let srcN = 32_768
        let srcRate = StreamFormat.cdRate
        let pipeN = 131_072
        let pipeRate = 705_600.0 // 44.1×16 — pipe FFT cap bites
        XCTAssertNotEqual(srcRate / Double(srcN), pipeRate / Double(pipeN), accuracy: 0.01)
        // Spike at 1 kHz on the pipe grid.
        let pipeBins = pipeN / 2 + 1
        var pipeDb = [Float](repeating: -120, count: pipeBins)
        let spikeHz = 1_000.0
        let pipeBin = Int((spikeHz * Double(pipeN) / pipeRate).rounded())
        pipeDb[pipeBin] = 0
        let pipe = SpectrumLane(db: pipeDb, dbSecondary: [], sampleRate: pipeRate, fftSize: pipeN)
        let source = SpectrumLane(
            db: [Float](repeating: -120, count: srcN / 2 + 1),
            dbSecondary: [],
            sampleRate: srcRate,
            fftSize: srcN
        )
        let aligned = pipe.hzAligned(onto: source)
        XCTAssertEqual(aligned.sampleRate, srcRate, accuracy: 0.1)
        XCTAssertEqual(aligned.fftSize, srcN)
        let alignedBinHz = aligned.sampleRate / Double(aligned.fftSize)
        let sourceBinHz = srcRate / Double(srcN)
        XCTAssertEqual(alignedBinHz, sourceBinHz, accuracy: 1e-9)
        let peakHz = aligned.db.withUnsafeBufferPointer { buf in
            quantap_spectrum_peak_hz(buf.baseAddress, Int32(buf.count), aligned.sampleRate, Int32(aligned.fftSize))
        }
        XCTAssertEqual(peakHz, spikeHz, accuracy: alignedBinHz * 1.5)
    }
}

extension SpectrumPolicyTests {
    func testSpectrumPlotFloorAutoAndFixedEveryBranch() {
        XCTAssertEqual(SpectrumPlotFloor.allCases, [.auto, .dbfs110])
        XCTAssertEqual(SpectrumPlotFloor.default, .auto)
        XCTAssertEqual(SpectrumMode.default.plotFloor, .auto)
        XCTAssertEqual(SpectrumPlotFloor.dbfsCardFloorDb, -110)
        XCTAssertEqual(SpectrumPlotFloor.deepFloorDb, -144.49)
        XCTAssertEqual(SpectrumPlotFloor.deepFloorDb, SpectrumBitFloor.levelDb24)
        XCTAssertEqual(SpectrumPlotFloor.clamped("x"), .default)
        XCTAssertEqual(SpectrumPlotFloor.clamped(""), .default)
        var labels = Set<String>()
        var helps = Set<String>()
        for item in SpectrumPlotFloor.allCases {
            XCTAssertEqual(SpectrumPlotFloor.clamped(item.persistName), item)
            XCTAssertFalse(item.pickerLabel.isEmpty, item.persistName)
            XCTAssertFalse(item.help.isEmpty, item.persistName)
            XCTAssertTrue(labels.insert(item.pickerLabel).inserted, item.pickerLabel)
            XCTAssertTrue(helps.insert(item.help).inserted, item.persistName)
        }
        XCTAssertEqual(SpectrumPlotFloor.auto.pickerLabel, "Auto")
        XCTAssertEqual(SpectrumPlotFloor.dbfs110.pickerLabel, "−110")
        for floor in SpectrumPlotFloor.allCases {
            XCTAssertFalse(floor.pickerLabel.contains("∞"), floor.persistName)
            XCTAssertFalse(floor.pickerLabel.contains("−∞"), floor.persistName)
            XCTAssertFalse(floor.help.contains("−∞"), "\(floor) help must not use infinity glyph for Floor")
            let resolved = SpectrumPlotFloor.resolvedFloorDb(plotFloor: floor, metering: .dbfs, gridBits: 16)
            let axis = SpectrumCopy.plotAxisDbLabel(resolved)
            XCTAssertFalse(axis.contains("∞"), "\(floor) axis @ 16")
            XCTAssertEqual(axis, SpectrumCopy.plotAxisDbLabel(resolved))
        }
        for floor in SpectrumPlotFloor.allCases {
            for bits in [0, 16, 24] {
                let resolved = SpectrumPlotFloor.resolvedFloorDb(plotFloor: floor, metering: .dbfs, gridBits: bits)
                let label = SpectrumCopy.plotAxisDbLabel(resolved)
                XCTAssertFalse(label.contains("∞"), "\(floor) @ \(bits)")
                XCTAssertFalse(label.isEmpty, "\(floor) @ \(bits)")
                if abs(resolved - SpectrumBitFloor.levelDb16) < 0.005 {
                    XCTAssertEqual(label, "−96.33", "\(floor) @ \(bits)")
                }
                if abs(resolved - SpectrumBitFloor.levelDb24) < 0.005 {
                    XCTAssertEqual(label, "−144.49", "\(floor) @ \(bits)")
                }
                if abs(resolved - -110) < 0.005 {
                    XCTAssertEqual(label, "−110", "\(floor) @ \(bits)")
                }
            }
        }
        XCTAssertTrue(SpectrumPlotFloor.auto.help.contains("−96.33"))
        XCTAssertTrue(SpectrumPlotFloor.auto.help.contains("−144.49"))
        XCTAssertTrue(SpectrumPlotFloor.dbfs110.help.contains("clamps"))
        XCTAssertTrue(SpectrumPlotFloor.dbfs110.help.contains("24-bit"))
        XCTAssertFalse(SpectrumPlotFloor.auto.help.contains("6 dB ×"))
        XCTAssertFalse(SpectrumPlotFloor.dbfs110.help.contains("stays below the card"))
        XCTAssertFalse(SpectrumCopy.plotAxisDbLabel(-144.49).contains("∞"))

        XCTAssertEqual(SpectrumPlotFloor.resolvedFloorDb(plotFloor: .auto, metering: .dbfs, gridBits: 16), -96.33)
        XCTAssertEqual(SpectrumPlotFloor.resolvedFloorDb(plotFloor: .auto, metering: .dbfs, gridBits: 24), -144.49)
        XCTAssertEqual(
            SpectrumPlotFloor.resolvedFloorDb(plotFloor: .auto, metering: .dbfs, gridBits: 0),
            -110,
            "Auto idle keeps −110 until Source Out grid is known"
        )
        for bits in [16, 24] {
            let mark = SpectrumBitFloor.levelDb(bits: bits)
            let floor = SpectrumPlotFloor.resolvedFloorDb(plotFloor: .auto, metering: .dbfs, gridBits: bits)
            XCTAssertEqual(floor, mark, "auto @ \(bits)")
            XCTAssertTrue(SpectrumBitFloor.shows(bits: bits, floor: floor, ceiling: 0), "mark must coincide with Auto floor @ \(bits)")
        }
        XCTAssertEqual(SpectrumPlotFloor.resolvedFloorDb(plotFloor: .dbfs110, metering: .dbfs, gridBits: 16), -110)
        XCTAssertEqual(SpectrumPlotFloor.resolvedFloorDb(plotFloor: .dbfs110, metering: .dbfs, gridBits: 24), -110)
        for floor in SpectrumPlotFloor.allCases {
            for metering in SpectrumMetering.allCases where metering != .dbfs {
                XCTAssertEqual(
                    SpectrumPlotFloor.resolvedFloorDb(
                        plotFloor: floor,
                        metering: metering,
                        gridBits: 16
                    ),
                    metering.floorDb,
                    "\(floor) / \(metering)"
                )
            }
        }

        var mode = SpectrumMode.default
        XCTAssertEqual(mode.plotFloorDb(gridBits: 16), -96.33)
        XCTAssertEqual(mode.plotFloorDb(gridBits: 24), -144.49)
        XCTAssertEqual(mode.plotFloorDb(gridBits: 0), -110)
        mode.plotFloor = .dbfs110
        XCTAssertEqual(mode.clamped().plotFloor, .dbfs110)
        XCTAssertEqual(mode.plotFloorDb(gridBits: 24), -110)
        mode.metering = .dbfs30
        XCTAssertEqual(mode.plotFloorDb(gridBits: 16), -30, "Floor only applies to the dBFS meter")

        XCTAssertTrue(SpectrumBitFloor.shows(gridBits: 16, floor: -96.33, ceiling: 0))
        XCTAssertTrue(SpectrumBitFloor.replacesGridLine(-96.33, gridBits: 16, floor: -96.33, ceiling: 0))
        XCTAssertTrue(SpectrumBitFloor.replacesGridLine(-96, gridBits: 16, floor: -96.33, ceiling: 0))
        XCTAssertTrue(SpectrumBitFloor.shows(gridBits: 24, floor: -144.49, ceiling: 0))
        XCTAssertTrue(SpectrumBitFloor.shows(gridBits: 24, floor: -110, ceiling: 0))
        XCTAssertEqual(SpectrumBitFloor.paintDb(gridBits: 24, floor: -110, ceiling: 0), -110)
        XCTAssertTrue(SpectrumBitFloor.shows(gridBits: 16, floor: -144.49, ceiling: 0))
        XCTAssertTrue(SpectrumBitFloor.replacesGridLine(-96, gridBits: 16, floor: -144.49, ceiling: 0))
        for floor in SpectrumPlotFloor.allCases {
            for bits in [0, 16, 24] {
                let plotFloor = SpectrumPlotFloor.resolvedFloorDb(plotFloor: floor, metering: .dbfs, gridBits: bits)
                let mark = SpectrumBitFloor.markDbForCard(gridBits: bits, floor: plotFloor, ceiling: 0)
                let visible = SpectrumBitFloor.showsOnCard(gridBits: bits, floor: plotFloor, ceiling: 0)
                let paint = SpectrumBitFloor.paintDb(gridBits: bits, floor: plotFloor, ceiling: 0)
                let fillFloor = SpectrumBitFloor.fillFloorDb(plotFloor: plotFloor, gridBits: bits, ceiling: 0)
                XCTAssertTrue(visible, "\(floor) @ \(bits) always paints")
                XCTAssertEqual(paint, max(mark, plotFloor), "\(floor) @ \(bits) paintY")
                switch (floor, bits) {
                case (.auto, 16):
                    XCTAssertEqual(plotFloor, -96.33, "\(floor) @ \(bits)")
                    XCTAssertEqual(mark, -96.33, "\(floor) @ \(bits)")
                    XCTAssertEqual(fillFloor, -96.33, "\(floor) @ \(bits)")
                case (.auto, 24):
                    XCTAssertEqual(plotFloor, -144.49, "\(floor) @ \(bits)")
                    XCTAssertEqual(mark, -144.49, "\(floor) @ \(bits)")
                    XCTAssertEqual(fillFloor, -144.49, "\(floor) @ \(bits)")
                case (.auto, 0):
                    XCTAssertEqual(plotFloor, -110, "idle Auto")
                    XCTAssertEqual(mark, -96.33)
                    XCTAssertEqual(fillFloor, -96.33)
                case (.dbfs110, 16), (.dbfs110, 0):
                    XCTAssertEqual(plotFloor, -110, "\(floor) @ \(bits)")
                    XCTAssertEqual(mark, -96.33, "\(floor) @ \(bits)")
                    XCTAssertEqual(fillFloor, -96.33, "\(floor) @ \(bits)")
                case (.dbfs110, 24):
                    XCTAssertEqual(plotFloor, -110)
                    XCTAssertEqual(mark, -144.49)
                    XCTAssertEqual(paint, -110, "24-bit clamps to −110")
                    XCTAssertEqual(fillFloor, -110)
                default:
                    XCTFail("unhandled Floor \(floor) bits \(bits)")
                }
            }
        }

        var frame = SpectrumFrame.silent
        frame.sourceOutBits = 16
        frame.tap = SpectrumLane(
            db: [Float](repeating: -12, count: 33),
            dbSecondary: [],
            sampleRate: StreamFormat.dvdRate,
            fftSize: 64
        )
        var autoMode = SpectrumMode.default
        let lanes16 = SpectrumGPUTrace.lanes(frame: frame, mode: autoMode, deltaPlot: false)
        XCTAssertFalse(lanes16.isEmpty)
        XCTAssertTrue(lanes16.allSatisfy { $0.floorDb == -96.33 })
        frame.sourceOutBits = 24
        let lanes24 = SpectrumGPUTrace.lanes(frame: frame, mode: autoMode, deltaPlot: false)
        XCTAssertTrue(lanes24.allSatisfy { $0.floorDb == -144.49 })
        autoMode.plotFloor = .dbfs110
        frame.sourceOutBits = 16
        let lanesFixed110 = SpectrumGPUTrace.lanes(frame: frame, mode: autoMode, deltaPlot: false)
        XCTAssertTrue(lanesFixed110.allSatisfy { $0.floorDb == -110 })
        XCTAssertTrue(
            lanesFixed110.filter(\.fill).allSatisfy { $0.resolvedFillFloorDb == -96.33 },
            "−110 Source fill stops at the 16-bit mark"
        )
        // Idle Auto GPU lanes keep −110 (no grid yet).
        frame.sourceOutBits = 0
        autoMode.plotFloor = .auto
        let lanesIdle = SpectrumGPUTrace.lanes(frame: frame, mode: autoMode, deltaPlot: false)
        XCTAssertTrue(lanesIdle.allSatisfy { $0.floorDb == -110 })
        XCTAssertTrue(
            lanesIdle.filter(\.fill).allSatisfy { $0.resolvedFillFloorDb == -96.33 },
            "idle −110 fill stops at the 16-bit reference mark"
        )
    }
}
