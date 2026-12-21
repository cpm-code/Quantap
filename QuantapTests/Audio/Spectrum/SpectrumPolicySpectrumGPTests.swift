import Metal
@testable import Quantap
import Testing

extension SpectrumPolicyTests {
    @Test func spectrumGPUTraceStaysOffTheMeterQueue() {
        #expect(SpectrumGPUGateAction.allCases == [.start, .coalesce])
        #expect(SpectrumGPUQueue.label == "com.quantap.spectrum.gpu")
        #expect(SpectrumGPUQueue.blocksTapVU(SpectrumPumpLane.tapVU.queueLabel))
        #expect(SpectrumGPUQueue.blocksTapVU(SpectrumPumpLane.fft.queueLabel))
        #expect(!(SpectrumGPUQueue.blocksTapVU(SpectrumGPUQueue.label)))
        #expect(!(SpectrumGPUQueue.blocksTapVU("")))

        var slot = SpectrumGPUSlot<Int>()
        #expect(slot.offer(1) == .start)
        #expect(slot.busy)
        #expect(slot.offer(2) == .coalesce)
        #expect(slot.offer(3) == .coalesce)
        #expect(slot.finish() == 3)
        #expect(slot.busy)
        #expect(slot.finish() == nil)
        #expect(!(slot.busy))
        #expect(slot.finish() == nil)
        #expect(slot.offer(4) == .start)

        let top = SpectrumGPUMesh.point(t: 0, db: 0, width: 100, height: 40, floorDb: -20, ceilDb: 0)
        #expect(abs((top.x) - 0) <= 1e-9)
        #expect(abs((top.y) - 0) <= 1e-9)
        let bottom = SpectrumGPUMesh.point(t: 1, db: -20, width: 100, height: 40, floorDb: -20, ceilDb: 0)
        #expect(abs((bottom.x) - 100) <= 1e-9)
        #expect(abs((bottom.y) - 40) <= 1e-9)
        let nan = SpectrumGPUMesh.point(t: -2, db: .nan, width: 100, height: 40, floorDb: -20, ceilDb: 0)
        #expect(abs((nan.x) - 0) <= 1e-9)
        #expect(abs((nan.y) - 40) <= 1e-9)
        let over = SpectrumGPUMesh.point(t: 4, db: 12, width: 80, height: 10, floorDb: -20, ceilDb: 0)
        #expect(abs((over.x) - 80) <= 1e-9)
        #expect(abs((over.y) - 0) <= 1e-9)

        let flat = [
            SpectrumTraceCurve.Sample(t: 0, db: -10),
            SpectrumTraceCurve.Sample(t: 1, db: -10),
        ]
        #expect(SpectrumGPUMesh.strokeQuads(
            samples: flat,
            width: 100,
            height: 40,
            floorDb: -20,
            ceilDb: 0,
            color: SpectrumGPUMesh.blue,
            scale: 0,
            halfWidth: 2
        ).isEmpty)
        #expect(SpectrumGPUMesh.strokeQuads(
            samples: [flat[0]],
            width: 100,
            height: 40,
            floorDb: -20,
            ceilDb: 0,
            color: SpectrumGPUMesh.blue,
            scale: 1,
            halfWidth: 2
        ).isEmpty)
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
        #expect(quads.count == 6)
        #expect(abs((quads[0].y) - 22) <= 1e-4)
        #expect(abs((quads[1].y) - 18) <= 1e-4)
        #expect(abs((quads[0].r) - (SpectrumGPUMesh.blue.x)) <= 1e-5)
        let fill = SpectrumGPUMesh.fillStrip(
            samples: flat,
            width: 100,
            height: 40,
            floorDb: -20,
            ceilDb: 0,
            color: SpectrumGPUMesh.blue,
            scale: 1
        )
        #expect(fill.count == 6)
        #expect(abs((fill[1].y) - 40) <= 1e-4)
        #expect(abs((fill[1].a) - 0.18) <= 1e-5)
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
        #expect(!(drawn.fill.isEmpty))
        #expect(!(drawn.stroke.isEmpty))
        #expect(drawn.negativeStroke.isEmpty)
        #expect(!(drawn.isEmpty))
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
        #expect(signed.fill.isEmpty)
        #expect(!(signed.stroke.isEmpty))
        #expect(!(signed.negativeStroke.isEmpty))
        let oneRun = SpectrumGPUMesh.signedRuns([SpectrumTraceCurve.Sample(t: 0, db: 1)])
        #expect(oneRun.positive.isEmpty)
        #expect(oneRun.negative.isEmpty)

        #expect(SpectrumGPUTrace.lanes(frame: .silent, mode: .default, deltaPlot: false).isEmpty)
        #expect(SpectrumGPUTrace.lanes(frame: .silent, mode: .default, deltaPlot: true).isEmpty)
        var frame = SpectrumFrame.silent
        frame.tap = SpectrumLane(db: [Float](repeating: -3, count: 3), dbSecondary: [], sampleRate: StreamFormat.dvdRate, fftSize: 8)
        #expect(SpectrumGPUTrace.lanes(frame: frame, mode: .default, deltaPlot: false).isEmpty)
        let bins = [Float](repeating: -12, count: 33)
        frame.tap = SpectrumLane(db: bins, dbSecondary: bins, sampleRate: StreamFormat.dvdRate, fftSize: 64)
        // Reset defaults hide Peak, Unshaped and Underlay; show every trace here.
        var allShown = SpectrumMode.default
        allShown.legend = SpectrumLegend()
        let live = SpectrumGPUTrace.lanes(frame: frame, mode: allShown, deltaPlot: false)
        #expect(live.last?.bins == bins)
        #expect(live.last?.fill == true)
        #expect(live.contains { $0.color == SpectrumGPUMesh.orange })
        frame.dsp = frame.tap
        let dspLanes = SpectrumGPUTrace.lanes(frame: frame, mode: allShown, deltaPlot: false)
        #expect(dspLanes.first { $0.color == SpectrumGPUMesh.teal }?.fill == false, "DSP Unshaped is a line")
        #expect(dspLanes.last?.fill == true, "Source always fills")
        frame.delta = frame.tap
        let delta = SpectrumGPUTrace.lanes(frame: frame, mode: .default, deltaPlot: true)
        #expect(delta.count == 1)
        #expect(delta[0].negative == SpectrumGPUMesh.orangeSolid)
        #expect(delta[0].floorDb == SpectrumDelta.floorDb)
        var under = allShown
        under.channel = .both
        frame.underlay = frame.tap
        #expect(SpectrumGPUTrace.lanes(frame: frame, mode: under, deltaPlot: false)
            .contains { $0.color == SpectrumGPUMesh.tealFaint })
        let key = SpectrumTraceColumnMap.Key(
            binCount: bins.count,
            fftSize: 64,
            pixels: 64,
            sampleRate: StreamFormat.dvdRate,
            fMin: 20,
            fMax: 24_000
        )
        let gpu = SpectrumGPUTrace.draw(lane: live[0], map: SpectrumTraceColumnMap.build(key), plotWidth: 64, plotHeight: 40, scale: 2)
        #expect(!(gpu.isEmpty))
        let mismatch = SpectrumTraceColumnMap.Key(
            binCount: 4,
            fftSize: 8,
            pixels: 8,
            sampleRate: StreamFormat.dvdRate,
            fMin: 20,
            fMax: 24_000
        )
        #expect(SpectrumGPUTrace.draw(
            lane: live[0],
            map: SpectrumTraceColumnMap.build(mismatch),
            plotWidth: 64,
            plotHeight: 40,
            scale: 2
        ).isEmpty)
    }

    @Test func shapedPCMDecodesTheQuantizerGrid() {
        let unused = [UInt8](repeating: 0, count: 1)
        unused.withUnsafeBufferPointer { packed in
            var dest = [Float](repeating: 9, count: 2)
            let zero = dest.withUnsafeMutableBufferPointer { buf -> Int in
                SpectrumShapedPCM.decode(packed: packed.baseAddress!, frames: 0, outputBits: 24, dest: buf.baseAddress!)
            }
            #expect(zero == 0)
            let negative = dest.withUnsafeMutableBufferPointer { buf -> Int in
                SpectrumShapedPCM.decode(packed: packed.baseAddress!, frames: -4, outputBits: 32, dest: buf.baseAddress!)
            }
            #expect(negative == 0)
            #expect(dest[0] == 9)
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
        #expect(n24 == 2)
        #expect(abs(decoded24[0] - 0.5) <= 1e-6)
        #expect(abs(decoded24[1] - -0.5) <= 1e-6)
        #expect(abs(decoded24[2] - Float(-1.0 / 8_388_608.0)) <= 1e-8)
        #expect(abs(decoded24[3] - 0) <= 0)
        let as24WhenBitsAreLow = packed24.withUnsafeBufferPointer { packed in
            decoded24.withUnsafeMutableBufferPointer { dest -> Int in
                SpectrumShapedPCM.decode(packed: packed.baseAddress!, frames: 1, outputBits: 0, dest: dest.baseAddress!)
            }
        }
        #expect(as24WhenBitsAreLow == 1)
        #expect(abs(decoded24[0] - 0.5) <= 1e-6)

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
        #expect(n32 == 2)
        #expect(abs(decoded32[0] - 0.5) <= 1e-6)
        #expect(abs(decoded32[1] - -1) <= 1e-6)
        #expect(abs(decoded32[2] - 0) <= 0)
        #expect(abs(decoded32[3] - -0.5) <= 1e-6)
        let wider = packed32.withUnsafeBufferPointer { packed in
            decoded32.withUnsafeMutableBufferPointer { dest -> Int in
                SpectrumShapedPCM.decode(packed: packed.baseAddress!, frames: 1, outputBits: 40, dest: dest.baseAddress!)
            }
        }
        #expect(wider == 1)
        #expect(abs(decoded32[0] - 0.5) <= 1e-6)
    }

    @Test func shapedLaneIsOnTheGPUTraceUntilTheLegendHidesIt() {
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
        #expect(shown.contains { $0.color == SpectrumGPUMesh.shaped && $0.fill == false })
        let delta = SpectrumGPUTrace.lanes(frame: frame, mode: mode, deltaPlot: true)
        #expect(!(delta.contains { $0.color == SpectrumGPUMesh.shaped }))
        mode.legend = mode.legend.toggled(.shaped)
        #expect(!(mode.shows(.shaped)))
        let hidden = SpectrumGPUTrace.lanes(frame: frame, mode: mode, deltaPlot: false)
        #expect(!(hidden.contains { $0.color == SpectrumGPUMesh.shaped }))
    }

    /// Hz-align puts pipe-rate green on Source binHz so peaks share the axis.
    @Test func shapedHzAlignedMatchesSourceBinHz() {
        let srcN = 32_768
        let srcRate = StreamFormat.cdRate
        let pipeN = 131_072
        let pipeRate = 705_600.0 // 44.1×16 — pipe FFT cap bites
        #expect(abs((srcRate / Double(srcN)) - (pipeRate / Double(pipeN))) > 0.01)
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
        #expect(abs((aligned.sampleRate) - srcRate) <= 0.1)
        #expect(aligned.fftSize == srcN)
        let alignedBinHz = aligned.sampleRate / Double(aligned.fftSize)
        let sourceBinHz = srcRate / Double(srcN)
        #expect(abs(alignedBinHz - sourceBinHz) <= 1e-9)
        let peakHz = aligned.db.withUnsafeBufferPointer { buf in
            quantap_spectrum_peak_hz(buf.baseAddress, Int32(buf.count), aligned.sampleRate, Int32(aligned.fftSize))
        }
        #expect(abs(peakHz - spikeHz) <= (alignedBinHz * 1.5))
    }
}

extension SpectrumPolicyTests {
    @Test func spectrumPlotFloorAutoAndFixedEveryBranch() {
        #expect(SpectrumPlotFloor.allCases == [.auto, .dbfs110])
        #expect(SpectrumPlotFloor.default == .auto)
        #expect(SpectrumMode.default.plotFloor == .auto)
        #expect(SpectrumPlotFloor.dbfsCardFloorDb == -110)
        #expect(SpectrumPlotFloor.deepFloorDb == -144.49)
        #expect(SpectrumPlotFloor.deepFloorDb == SpectrumBitFloor.levelDb24)
        #expect(SpectrumPlotFloor.clamped("x") == .default)
        #expect(SpectrumPlotFloor.clamped("") == .default)
        var labels = Set<String>()
        var helps = Set<String>()
        for item in SpectrumPlotFloor.allCases {
            #expect(SpectrumPlotFloor.clamped(item.persistName) == item)
            #expect(!(item.pickerLabel.isEmpty), "\(item.persistName)")
            #expect(!(item.help.isEmpty), "\(item.persistName)")
            #expect(labels.insert(item.pickerLabel).inserted, "\(item.pickerLabel)")
            #expect(helps.insert(item.help).inserted, "\(item.persistName)")
        }
        #expect(SpectrumPlotFloor.auto.pickerLabel == "Auto")
        #expect(SpectrumPlotFloor.dbfs110.pickerLabel == "−110")
        for floor in SpectrumPlotFloor.allCases {
            #expect(!(floor.pickerLabel.contains("∞")), "\(floor.persistName)")
            #expect(!(floor.pickerLabel.contains("−∞")), "\(floor.persistName)")
            #expect(!(floor.help.contains("−∞")), "\(floor) help must not use infinity glyph for Floor")
            let resolved = SpectrumPlotFloor.resolvedFloorDb(plotFloor: floor, metering: .dbfs, gridBits: 16)
            let axis = SpectrumCopy.plotAxisDbLabel(resolved)
            #expect(!(axis.contains("∞")), "\(floor) axis @ 16")
            #expect(axis == SpectrumCopy.plotAxisDbLabel(resolved))
        }
        for floor in SpectrumPlotFloor.allCases {
            for bits in [0, 16, 24] {
                let resolved = SpectrumPlotFloor.resolvedFloorDb(plotFloor: floor, metering: .dbfs, gridBits: bits)
                let label = SpectrumCopy.plotAxisDbLabel(resolved)
                #expect(!(label.contains("∞")), "\(floor) @ \(bits)")
                #expect(!(label.isEmpty), "\(floor) @ \(bits)")
                if abs(resolved - SpectrumBitFloor.levelDb16) < 0.005 {
                    #expect(label == "−96.33", "\(floor) @ \(bits)")
                }
                if abs(resolved - SpectrumBitFloor.levelDb24) < 0.005 {
                    #expect(label == "−144.49", "\(floor) @ \(bits)")
                }
                if abs(resolved - -110) < 0.005 {
                    #expect(label == "−110", "\(floor) @ \(bits)")
                }
            }
        }
        #expect(SpectrumPlotFloor.auto.help.contains("−96.33"))
        #expect(SpectrumPlotFloor.auto.help.contains("−144.49"))
        #expect(SpectrumPlotFloor.dbfs110.help.contains("pinned to the bottom edge"))
        #expect(SpectrumPlotFloor.dbfs110.help.contains("24-bit"))
        #expect(!(SpectrumPlotFloor.auto.help.contains("6 dB ×")))
        #expect(!(SpectrumPlotFloor.dbfs110.help.contains("stays below the card")))
        #expect(!(SpectrumCopy.plotAxisDbLabel(-144.49).contains("∞")))

        #expect(SpectrumPlotFloor.resolvedFloorDb(plotFloor: .auto, metering: .dbfs, gridBits: 16) == -96.33)
        #expect(SpectrumPlotFloor.resolvedFloorDb(plotFloor: .auto, metering: .dbfs, gridBits: 24) == -144.49)
        #expect(SpectrumPlotFloor.resolvedFloorDb(plotFloor: .auto, metering: .dbfs, gridBits: 0) == -110, "Auto idle keeps −110 until Source Out grid is known")
        for bits in [16, 24] {
            let mark = SpectrumBitFloor.levelDb(bits: bits)
            let floor = SpectrumPlotFloor.resolvedFloorDb(plotFloor: .auto, metering: .dbfs, gridBits: bits)
            #expect(floor == mark, "auto @ \(bits)")
            #expect(SpectrumBitFloor.shows(bits: bits, floor: floor, ceiling: 0), "mark must coincide with Auto floor @ \(bits)")
        }
        #expect(SpectrumPlotFloor.resolvedFloorDb(plotFloor: .dbfs110, metering: .dbfs, gridBits: 16) == -110)
        #expect(SpectrumPlotFloor.resolvedFloorDb(plotFloor: .dbfs110, metering: .dbfs, gridBits: 24) == -110)
        for floor in SpectrumPlotFloor.allCases {
            for metering in SpectrumMetering.allCases where metering != .dbfs {
                #expect(SpectrumPlotFloor.resolvedFloorDb(
                    plotFloor: floor,
                    metering: metering,
                    gridBits: 16
                ) == metering.floorDb, "\(floor) / \(metering)")
            }
        }

        var mode = SpectrumMode.default
        #expect(mode.plotFloorDb(gridBits: 16) == -96.33)
        #expect(mode.plotFloorDb(gridBits: 24) == -144.49)
        #expect(mode.plotFloorDb(gridBits: 0) == -110)
        mode.plotFloor = .dbfs110
        #expect(mode.clamped().plotFloor == .dbfs110)
        #expect(mode.plotFloorDb(gridBits: 24) == -110)
        mode.metering = .dbfs30
        #expect(mode.plotFloorDb(gridBits: 16) == -30, "Floor only applies to the dBFS meter")

        #expect(SpectrumBitFloor.shows(gridBits: 16, floor: -96.33, ceiling: 0))
        #expect(SpectrumBitFloor.replacesGridLine(-96.33, gridBits: 16, floor: -96.33, ceiling: 0))
        #expect(SpectrumBitFloor.replacesGridLine(-96, gridBits: 16, floor: -96.33, ceiling: 0))
        #expect(SpectrumBitFloor.shows(gridBits: 24, floor: -144.49, ceiling: 0))
        #expect(SpectrumBitFloor.shows(gridBits: 24, floor: -110, ceiling: 0))
        #expect(SpectrumBitFloor.paintDb(gridBits: 24, floor: -110, ceiling: 0) == -110)
        #expect(SpectrumBitFloor.shows(gridBits: 16, floor: -144.49, ceiling: 0))
        #expect(SpectrumBitFloor.replacesGridLine(-96, gridBits: 16, floor: -144.49, ceiling: 0))
        for floor in SpectrumPlotFloor.allCases {
            for bits in [0, 16, 24] {
                let plotFloor = SpectrumPlotFloor.resolvedFloorDb(plotFloor: floor, metering: .dbfs, gridBits: bits)
                let mark = SpectrumBitFloor.markDbForCard(gridBits: bits, floor: plotFloor, ceiling: 0)
                let visible = SpectrumBitFloor.showsOnCard(gridBits: bits, floor: plotFloor, ceiling: 0)
                let paint = SpectrumBitFloor.paintDb(gridBits: bits, floor: plotFloor, ceiling: 0)
                let fillFloor = SpectrumBitFloor.fillFloorDb(plotFloor: plotFloor, gridBits: bits, ceiling: 0)
                #expect(visible, "\(floor) @ \(bits) always paints")
                #expect(paint == max(mark, plotFloor), "\(floor) @ \(bits) paintY")
                switch (floor, bits) {
                case (.auto, 16):
                    #expect(plotFloor == -96.33, "\(floor) @ \(bits)")
                    #expect(mark == -96.33, "\(floor) @ \(bits)")
                    #expect(fillFloor == -96.33, "\(floor) @ \(bits)")
                case (.auto, 24):
                    #expect(plotFloor == -144.49, "\(floor) @ \(bits)")
                    #expect(mark == -144.49, "\(floor) @ \(bits)")
                    #expect(fillFloor == -144.49, "\(floor) @ \(bits)")
                case (.auto, 0):
                    #expect(plotFloor == -110, "idle Auto")
                    #expect(mark == -96.33)
                    #expect(fillFloor == -96.33)
                case (.dbfs110, 16), (.dbfs110, 0):
                    #expect(plotFloor == -110, "\(floor) @ \(bits)")
                    #expect(mark == -96.33, "\(floor) @ \(bits)")
                    #expect(fillFloor == -96.33, "\(floor) @ \(bits)")
                case (.dbfs110, 24):
                    #expect(plotFloor == -110)
                    #expect(mark == -144.49)
                    #expect(paint == -110, "24-bit clamps to −110")
                    #expect(fillFloor == -110)
                default:
                    Issue.record("unhandled Floor \(floor) bits \(bits)")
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
        #expect(!(lanes16.isEmpty))
        #expect(lanes16.allSatisfy { $0.floorDb == -96.33 })
        frame.sourceOutBits = 24
        let lanes24 = SpectrumGPUTrace.lanes(frame: frame, mode: autoMode, deltaPlot: false)
        #expect(lanes24.allSatisfy { $0.floorDb == -144.49 })
        autoMode.plotFloor = .dbfs110
        frame.sourceOutBits = 16
        let lanesFixed110 = SpectrumGPUTrace.lanes(frame: frame, mode: autoMode, deltaPlot: false)
        #expect(lanesFixed110.allSatisfy { $0.floorDb == -110 })
        #expect(lanesFixed110.filter(\.fill).allSatisfy { $0.resolvedFillFloorDb == -96.33 }, "−110 Source fill stops at the 16-bit mark")
        // Idle Auto GPU lanes keep −110 (no grid yet).
        frame.sourceOutBits = 0
        autoMode.plotFloor = .auto
        let lanesIdle = SpectrumGPUTrace.lanes(frame: frame, mode: autoMode, deltaPlot: false)
        #expect(lanesIdle.allSatisfy { $0.floorDb == -110 })
        #expect(lanesIdle.filter(\.fill).allSatisfy { $0.resolvedFillFloorDb == -96.33 }, "idle −110 fill stops at the 16-bit reference mark")
    }
}
