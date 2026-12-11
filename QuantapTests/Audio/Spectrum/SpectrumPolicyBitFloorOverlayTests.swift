import Metal
@testable import Quantap
import Testing

extension SpectrumPolicyTests {
    private func bitSnap(
        x: CGFloat = 36, y: CGFloat = 22, w: CGFloat = 400, h: CGFloat = 160,
        floor: Double = -110, ceil: Double = 0, bits: Int = 16, rec: Double = -.infinity
    ) -> SpectrumBitFloorOverlaySync.Snapshot {
        SpectrumBitFloorOverlaySync.Snapshot(
            plotX: x, plotY: y, plotWidth: w, plotHeight: h,
            floorDb: floor, ceilDb: ceil, gridBits: bits, recordingFloorDb: rec
        )
    }

    @Test func bitFloorOverlaySyncsWithoutClickOrParentDraw() {
        #expect(SpectrumBitFloorOverlaySync.usesOwnLayer)
        #expect(SpectrumBitFloorOverlaySync.refreshesOutsideParentDraw(metalTraces: true))
        #expect(!(SpectrumBitFloorOverlaySync.refreshesOutsideParentDraw(metalTraces: false)))

        let invalid = [
            bitSnap(w: SpectrumPlotPaint.minPlotExtent, h: 100),
            bitSnap(h: SpectrumPlotPaint.minPlotExtent),
            bitSnap(floor: .nan),
            bitSnap(ceil: .nan),
            bitSnap(floor: 0, ceil: -110),
            bitSnap(ceil: -110),
        ]
        for bad in invalid {
            #expect(!(SpectrumBitFloorOverlaySync.shouldApply(previous: nil, next: bad)))
        }

        let first = bitSnap(bits: 0)
        #expect(SpectrumBitFloorOverlaySync.shouldApply(previous: nil, next: first))
        #expect(!(SpectrumBitFloorOverlaySync.shouldApply(previous: first, next: first)))
        let bits16 = bitSnap()
        #expect(SpectrumBitFloorOverlaySync.shouldApply(previous: first, next: bits16))
        #expect(SpectrumBitFloorOverlaySync.shouldApply(previous: bits16, next: bitSnap(w: 480)))
        #expect(SpectrumBitFloorOverlaySync.shouldApply(previous: bits16, next: bitSnap(floor: -144.49, bits: 24)))

        // Recording floor on the snapshot coalesces with grid; Δ clears it.
        let withFloor = bitSnap(rec: -95)
        #expect(SpectrumBitFloorOverlaySync.shouldApply(previous: bits16, next: withFloor))
        #expect(!(SpectrumBitFloorOverlaySync.shouldApply(previous: withFloor, next: withFloor)))
        #expect(abs((withFloor.recordingFloorDb) - -95) <= 1e-12)
        let defaultFloor = bitSnap()
        #expect(defaultFloor.recordingFloorDb == -.infinity)
        #expect(defaultFloor == bits16)

        // Floor × depth × role: spectrum always paints; Δ clears in the view.
        for floor in SpectrumPlotFloor.allCases {
            for bits in [0, 16, 24] {
                for isDelta in [false, true] {
                    let snap = SpectrumBitFloorOverlaySync.snapshot(
                        isDelta: isDelta,
                        plotX: 36,
                        plotY: 22,
                        plotWidth: 400,
                        plotHeight: 160,
                        gridBits: bits,
                        plotFloor: floor,
                        metering: .dbfs,
                        recordingFloorDb: -95
                    )
                    if isDelta {
                        #expect(snap.floorDb == SpectrumDelta.floorDb, "Δ \(floor) @ \(bits)")
                        #expect(snap.ceilDb == SpectrumDelta.ceilingDb, "Δ \(floor) @ \(bits)")
                        #expect(snap.gridBits == bits)
                        #expect(snap.recordingFloorDb == -.infinity, "Δ snapshot drops recording floor \(floor) @ \(bits)")
                        // Policy would clamp; SpectrumPlotNSView.clear() skips Δ paint.
                        #expect(SpectrumBitFloor.showsOnCard(
                            gridBits: bits,
                            floor: snap.floorDb,
                            ceiling: snap.ceilDb
                        ), "Δ scale still reports shows; view clears overlay \(floor) @ \(bits)")
                        #expect(SpectrumBitFloor.paintDb(
                            gridBits: bits,
                            floor: snap.floorDb,
                            ceiling: snap.ceilDb
                        ) == SpectrumDelta.floorDb, "Δ clamps grid mark to −24 \(floor) @ \(bits)")
                        continue
                    }
                    let expectedFloor = SpectrumPlotFloor.resolvedFloorDb(plotFloor: floor, metering: .dbfs, gridBits: bits)
                    #expect(snap.floorDb == expectedFloor, "\(floor) @ \(bits)")
                    #expect(snap.ceilDb == 0)
                    #expect(snap.gridBits == bits)
                    #expect(abs((snap.recordingFloorDb) - -95) <= 1e-12)
                    #expect(SpectrumBitFloor.showsOnCard(
                        gridBits: bits,
                        floor: snap.floorDb,
                        ceiling: snap.ceilDb
                    ), "spectrum always paints \(floor) @ \(bits)")
                    // −95 snaps to 16-bit; blank only if Floor card sits above that mark.
                    #expect(SpectrumRecordingFloor.shows(
                        levelDb: snap.recordingFloorDb,
                        floor: snap.floorDb,
                        ceiling: snap.ceilDb
                    ) || snap.floorDb > SpectrumBitFloor.levelDb16, "Res. 16 on-card unless Floor is above −96.33 \(floor) @ \(bits)")
                    let mark = SpectrumBitFloor.markDbForCard(gridBits: bits, floor: snap.floorDb, ceiling: snap.ceilDb)
                    #expect(SpectrumBitFloor.paintDb(
                        gridBits: bits,
                        floor: snap.floorDb,
                        ceiling: snap.ceilDb
                    ) == max(mark, snap.floorDb), "\(floor) @ \(bits)")
                }
            }
        }

        // Non-dBFS metering keeps metering floor; mark still paints (clamped).
        let dbfs30 = SpectrumBitFloorOverlaySync.snapshot(
            isDelta: false,
            plotX: 0, plotY: 0, plotWidth: 200, plotHeight: 100,
            gridBits: 16,
            plotFloor: .dbfs110,
            metering: .dbfs30,
            recordingFloorDb: -18
        )
        #expect(dbfs30.floorDb == SpectrumMetering.dbfs30.floorDb)
        #expect(dbfs30.recordingFloorDb == -18)
        #expect(SpectrumBitFloor.showsOnCard(
            gridBits: 16,
            floor: dbfs30.floorDb,
            ceiling: dbfs30.ceilDb
        ), "−30 card still paints 16-bit (clamped to bottom)")
        #expect(SpectrumBitFloor.paintDb(gridBits: 16, floor: dbfs30.floorDb, ceiling: dbfs30.ceilDb) == -30)
        // −18 → ~3-bit mark (~−18.06) sits inside −30…0.
        #expect(SpectrumRecordingFloor.shows(
            levelDb: -18,
            floor: dbfs30.floorDb,
            ceiling: dbfs30.ceilDb
        ), "1-bit snap keeps Res on short cards when residual is meaningful")
        #expect(!(SpectrumRecordingFloor.shows(
            levelDb: -95,
            floor: dbfs30.floorDb,
            ceiling: dbfs30.ceilDb
        )), "16-bit mark sits below −30 card — Res off-scale")

        // Tuple plot init + Equatable.
        let viaTuple = SpectrumBitFloorOverlaySync.Snapshot(plot: (36, 22, 400, 160), floorDb: -110, ceilDb: 0, gridBits: 16)
        #expect(viaTuple == bits16)
        let viaTupleRec = SpectrumBitFloorOverlaySync.Snapshot(
            plot: (36, 22, 400, 160),
            floorDb: -110,
            ceilDb: 0,
            gridBits: 16,
            recordingFloorDb: -95
        )
        #expect(viaTupleRec == withFloor)
    }

    @Test func spectrumFFTProcessingGainAlignsGridNoiseToTheMark() {
        let mark16 = Float(bitPattern: 0xC2C0_A8F6)
        let mark24 = Float(bitPattern: 0xC310_7D71)
        #expect(abs(Double(mark16) - -96.33) <= 1e-4)
        #expect(abs(Double(mark24) - -144.49) <= 1e-4)
        #expect(abs((SpectrumMode.floorDb) - -120) <= 0)

        let kernel = quantap_spectrum_fft_create()
        defer { quantap_spectrum_fft_kernel_destroy(kernel) }

        func paint(
            _ magnitudes: [Double],
            floor: Double = SpectrumMode.floorDb,
            bits: Int32
        ) -> [Float] {
            var db = [Float](repeating: 99, count: magnitudes.count)
            magnitudes.withUnsafeBufferPointer { mag in
                db.withUnsafeMutableBufferPointer { out in
                    quantap_spectrum_fft_kernel_paint_grid_db(
                        kernel,
                        mag.baseAddress,
                        Int32(magnitudes.count),
                        floor,
                        bits,
                        out.baseAddress
                    )
                }
            }
            return db
        }

        func paintNil(
            _ magnitudes: [Double],
            floor: Double = SpectrumMode.floorDb,
            bits: Int32
        ) -> [Float] {
            var db = [Float](repeating: 99, count: magnitudes.count)
            magnitudes.withUnsafeBufferPointer { mag in
                db.withUnsafeMutableBufferPointer { out in
                    quantap_spectrum_fft_kernel_paint_grid_db(
                        nil,
                        mag.baseAddress,
                        Int32(magnitudes.count),
                        floor,
                        bits,
                        out.baseAddress
                    )
                }
            }
            return db
        }

        #expect(paintNil([0], bits: 24) == [mark24])

        var sentinel = [Float](repeating: 7, count: 3)
        quantap_spectrum_fft_kernel_paint_grid_db(kernel, nil, 0, -120, 16, &sentinel)
        quantap_spectrum_fft_kernel_paint_grid_db(kernel, nil, -1, -120, 16, &sentinel)
        #expect(sentinel == [Float(7), Float(7), Float(7)])

        for size in SpectrumFFTSize.allCases {
            for window in SpectrumWindow.allCases {
                quantap_spectrum_fft_kernel_set_size(kernel, Int32(size.rawValue), window.fftKernel)
                let label = "\(size) \(window)"
                #expect(paint([0], bits: 16) == [mark16], "quiet 16 \(label)")
                #expect(paint([0], bits: 24) == [mark24], "quiet 24 \(label)")
                #expect(paint([1e-6], bits: 16) == [mark16], "floor sentinel 16 \(label)")
                #expect(paint([1e-6], bits: 24) == [mark24], "floor sentinel 24 \(label)")
                #expect(paint([1], bits: 16) == [Float(0)], "0 dBFS 16 \(label)")
                #expect(paint([1], bits: 24) == [Float(0)], "0 dBFS 24 \(label)")
                #expect(paint([0], bits: 0) == [Float(-120)], "no grid \(label)")
            }
        }

        quantap_spectrum_fft_kernel_set_size(kernel, 2_048, Int32(quantapSpectrumFFTWindowRectangular))
        #expect(paint([0], bits: 15) == [Float(-120)])
        #expect(paint([0], bits: 32) == [Float(-120)])
        #expect(paint([0], floor: .nan, bits: 16) == [mark16])
        #expect(paint([0], floor: .infinity, bits: 24) == [mark24])
        #expect(paint([.nan], bits: 16) == [mark16])
        #expect(paint([.infinity], bits: 24) == [mark24])
        #expect(paint([-1], bits: 16) == [mark16])
        #expect(paint([1e-6], floor: -200, bits: 24) == [Float(-120)])

        for window in SpectrumWindow.allCases {
            quantap_spectrum_fft_kernel_set_size(kernel, 2_048, window.fftKernel)
            #expect(paint([1e-8, 1e-8, 1e-8], floor: -200, bits: 24) == [mark24, mark24, mark24], "\(window) quiet lift stops on the mark")
        }

        let recorded: [(SpectrumWindow, UInt32)] = [
            (.hann, 0xC317_A86D),
            (.blackman, 0xC318_44F2),
            (.rectangular, 0xC315_E5A2),
        ]
        #expect(recorded.map(\.0) == SpectrumWindow.allCases)
        var seen = Set<UInt32>()
        for (window, pattern) in recorded {
            quantap_spectrum_fft_kernel_set_size(kernel, 2_048, window.fftKernel)
            let db = paint([1e-9, 1e-9, 1e-9], floor: -200, bits: 24)
            let want = Float(bitPattern: pattern)
            #expect(abs(db[0] - want) <= 0, "\(window)")
            #expect(abs(db[1] - want) <= 0, "\(window)")
            #expect(abs(db[2] - want) <= 0, "\(window)")
            #expect(want < mark24, "\(window)")
            #expect(want > Float(-180), "\(window)")
            seen.insert(pattern)
        }
        #expect(seen.count == SpectrumWindow.allCases.count)
    }
}

extension SpectrumPolicyTests {
    @Test func kernelBandsClockMismatchCombGridLastStageAndCursor() throws {
        #expect(SpectrumKernelBand.allCases == [.passband, .transition, .images, .ultrasonic])
        #expect(SpectrumKernelBand.default == .passband)
        #expect(SpectrumKernelBand.clamped("x") == .default)
        #expect(SpectrumKernelChrome.off.passband == DSPPassband.default)
        #expect(SpectrumKernelChrome.off.multiplier == 1)
        #expect(!(SpectrumKernelChrome.off.allowImaging))
        let tapN = 22_050.0
        let dspN = 88_200.0
        for passband in DSPPassband.allCases {
            for band in SpectrumKernelBand.allCases {
                #expect(!(band.pickerLabel.isEmpty), "\(band)")
                #expect(!(band.help.isEmpty), "\(band)")
                #expect(SpectrumKernelBand.clamped(band.persistName) == band)
                let on = band.bounds(tapNyquist: tapN, dspNyquist: dspN, passband: passband, multiplier: 4)
                let offImg = band.bounds(tapNyquist: tapN, dspNyquist: dspN, passband: passband, multiplier: 4)
                switch band {
                case .passband:
                    guard let on else {
                        Issue.record("passband \(passband)")
                        continue
                    }
                    #expect(abs((on.lo) - 20) <= 0, "\(passband)")
                    #expect(abs((on.hi) - (tapN * passband.nyquistFraction)) <= 1e-9, "\(passband)")
                    #expect(abs((on.lo) - (offImg?.lo ?? -.infinity)) <= 0, "\(passband)")
                    #expect(abs((on.hi) - (offImg?.hi ?? -.infinity)) <= 0, "\(passband)")
                case .transition:
                    if passband.nyquistFraction >= 0.999 {
                        #expect(on == nil, "brick-wall \(passband)")
                    } else {
                        guard let on else {
                            Issue.record("transition \(passband)")
                            continue
                        }
                        #expect(abs((on.lo) - (tapN * passband.nyquistFraction)) <= 1e-9, "\(passband)")
                        #expect(abs((on.hi) - tapN) <= 0, "\(passband)")
                    }
                case .images:
                    guard let on else {
                        Issue.record("images \(passband)")
                        continue
                    }
                    #expect(abs((on.lo) - tapN) <= 0)
                    #expect(abs((on.hi) - dspN) <= 0)
                    #expect(abs((on.lo) - (offImg?.lo ?? -.infinity)) <= 0)
                    #expect(abs((on.hi) - (offImg?.hi ?? -.infinity)) <= 0)
                case .ultrasonic:
                    guard let on else {
                        Issue.record("ultrasonic \(passband)")
                        continue
                    }
                    #expect(abs((on.lo) - max(tapN, dspN * 0.5)) <= 0)
                    #expect(abs((on.hi) - dspN) <= 0)
                @unknown default:
                    Issue.record("band \(band)")
                }
            }
        }
        #expect(SpectrumKernelBand.passband.bounds(
            tapNyquist: 0,
            dspNyquist: dspN,
            passband: .sox,
            multiplier: 4
        ) == nil)
        #expect(SpectrumKernelBand.passband.bounds(
            tapNyquist: .nan,
            dspNyquist: dspN,
            passband: .sox,
            multiplier: 4
        ) == nil)
        #expect(SpectrumKernelBand.images.bounds(
            tapNyquist: tapN,
            dspNyquist: tapN,
            passband: .brickWall,
            multiplier: 4
        ) == nil)
        #expect(SpectrumKernelBand.ultrasonic.bounds(
            tapNyquist: tapN,
            dspNyquist: dspN,
            passband: .brickWall,
            multiplier: 2
        ) == nil)
        #expect(SpectrumKernelBand.ultrasonic.bounds(
            tapNyquist: tapN,
            dspNyquist: dspN,
            passband: .brickWall,
            multiplier: DSPLastStage.noiseShapeAtMultiplier - 1
        ) == nil)
        #expect(SpectrumKernelBand.transition.bounds(
            tapNyquist: tapN,
            dspNyquist: dspN,
            passband: .brickWall,
            multiplier: 4
        ) == nil)
        let steep = SpectrumKernelBand.transition.bounds(
            tapNyquist: tapN,
            dspNyquist: dspN,
            passband: .steep,
            multiplier: 4
        )
        #expect(steep != nil)
        let steepHi = try #require(steep?.hi)
        let steepLo = try #require(steep?.lo)
        #expect(steepHi > steepLo)
        #expect(SpectrumClockMismatch.allCases == [.match, .logAboveTap, .tapAboveLog, .unknown])
        #expect(SpectrumClockMismatch.default == .unknown)
        #expect(SpectrumClockMismatch.clamped("x") == .default)
        #expect(SpectrumClockMismatch.resolve(logHz: StreamFormat.cdRate, tapRate: StreamFormat.cdRate) == .match)
        #expect(SpectrumClockMismatch.resolve(logHz: 44_100.4, tapRate: StreamFormat.cdRate) == .match)
        #expect(SpectrumClockMismatch.resolve(logHz: 96_000, tapRate: StreamFormat.cdRate) == .logAboveTap)
        #expect(SpectrumClockMismatch.resolve(logHz: StreamFormat.cdRate, tapRate: 96_000) == .tapAboveLog)
        #expect(SpectrumClockMismatch.resolve(logHz: .nan, tapRate: StreamFormat.cdRate) == .unknown)
        #expect(SpectrumClockMismatch.resolve(logHz: StreamFormat.cdRate, tapRate: .nan) == .unknown)
        #expect(SpectrumClockMismatch.resolve(logHz: 7_999, tapRate: StreamFormat.cdRate) == .unknown)
        #expect(SpectrumClockMismatch.resolve(logHz: StreamFormat.cdRate, tapRate: 7_999) == .unknown)
        #expect(SpectrumClockMismatch.resolve(logHz: 8_000, tapRate: 8_000) == .unknown)
        #expect(SpectrumClockMismatch.resolve(logHz: 32_000, tapRate: StreamFormat.cdRate) == .unknown)
        #expect(SpectrumClockMismatch.resolve(logHz: 22_050, tapRate: 22_050) == .unknown)
        #expect(!(SpectrumClockMismatch.match.isMismatch))
        #expect(!(SpectrumClockMismatch.unknown.isMismatch))
        #expect(SpectrumClockMismatch.logAboveTap.isMismatch)
        #expect(SpectrumClockMismatch.tapAboveLog.isMismatch)
        for item in SpectrumClockMismatch.allCases {
            #expect(!(item.pickerLabel.isEmpty))
            #expect(!(item.help.isEmpty))
            #expect(SpectrumClockMismatch.clamped(item.persistName) == item)
            #expect(!(item.help.localizedCaseInsensitiveContains("Music log")), "\(item) help must not say Music log after strip")
            #expect(!(item.help.localizedCaseInsensitiveContains("Play log")), "\(item) help must not say Play log after strip")
            #expect(!(item.pickerLabel.contains("Log")), "\(item) picker must not say Log after Music-log strip")
        }
        #expect(SpectrumClockMismatch.match.pickerLabel == "Music=Source")
        #expect(SpectrumClockMismatch.logAboveTap.pickerLabel == "Music>Source")
        #expect(SpectrumClockMismatch.tapAboveLog.pickerLabel == "Source>Music")
        #expect(SpectrumCombKind.allCases == [.none, .comb])
        #expect(SpectrumCombKind.default == .none)
        #expect(SpectrumCombKind.clamped("x") == .default)
        #expect(!(SpectrumCombKind.none.isComb))
        #expect(SpectrumCombKind.comb.isComb)
        for kind in SpectrumCombKind.allCases {
            #expect(!(kind.pickerLabel.isEmpty))
            #expect(!(kind.help.isEmpty))
            #expect(SpectrumCombKind.clamped(kind.persistName) == kind)
        }
        #expect(SpectrumCombKind.detect(bins: [], sampleRate: StreamFormat.dvdRate, fftSize: 64) == .none)
        #expect(SpectrumCombKind.detect(bins: [Float](repeating: -12, count: 16), sampleRate: 100, fftSize: 16) == .none)
        #expect(SpectrumCombKind.detect(bins: [Float](repeating: -12, count: 16), sampleRate: StreamFormat.dvdRate, fftSize: 0) == .none)
        var floor = [Float](repeating: Float(SpectrumMode.floorDb), count: 64)
        #expect(SpectrumCombKind.detect(bins: floor, sampleRate: StreamFormat.dvdRate, fftSize: 128) == .none)
        floor[2] = -10
        floor[3] = -10
        #expect(SpectrumCombKind.detect(bins: floor, sampleRate: StreamFormat.dvdRate, fftSize: 128) == .none)
        var subAudio = [Float](repeating: -50, count: 64)
        for k in [2, 4, 6, 8, 10, 12] {
            subAudio[k] = -10
        }
        #expect(SpectrumCombKind.detect(bins: subAudio, sampleRate: StreamFormat.dvdRate, fftSize: StreamFormat.dvdRateHz) == .none, "peaks below 100 Hz must not count as PRBS")
        var comb = [Float](repeating: -50, count: 64)
        for k in [4, 8, 12, 16, 20, 24] {
            comb[k] = -10
        }
        #expect(SpectrumCombKind.detect(bins: comb, sampleRate: StreamFormat.dvdRate, fftSize: 128) == .comb)
        var irregular = [Float](repeating: -50, count: 64)
        for k in [3, 5, 11, 18, 31, 50] {
            irregular[k] = -10
        }
        #expect(SpectrumCombKind.detect(bins: irregular, sampleRate: StreamFormat.dvdRate, fftSize: 128) == .none)
        var nanBins = comb
        nanBins[8] = .nan
        _ = SpectrumCombKind.detect(bins: nanBins, sampleRate: StreamFormat.dvdRate, fftSize: 128)
        #expect(SpectrumLastStageView.allCases == [.off, .hpTPDF, .hpTPDFShaped])
        #expect(SpectrumLastStageView.default == .off)
        #expect(SpectrumLastStageView.clamped("x") == .default)
        #expect(SpectrumLastStageView.resolve(dspLive: false, multiplier: 8) == .off)
        #expect(SpectrumLastStageView.resolve(dspLive: true, multiplier: 1) == .hpTPDF)
        #expect(SpectrumLastStageView.resolve(dspLive: true, multiplier: 2) == .hpTPDF)
        #expect(SpectrumLastStageView.resolve(dspLive: true, multiplier: 3) == .hpTPDF)
        #expect(SpectrumLastStageView.resolve(dspLive: true, multiplier: DSPLastStage.noiseShapeAtMultiplier) == .hpTPDFShaped)
        #expect(SpectrumLastStageView.resolve(dspLive: true, multiplier: 8) == .hpTPDFShaped)
        #expect(!(SpectrumLastStageView.off.showsNoiseShaping))
        #expect(!(SpectrumLastStageView.hpTPDF.showsNoiseShaping))
        #expect(SpectrumLastStageView.hpTPDFShaped.showsNoiseShaping)
        for item in SpectrumLastStageView.allCases {
            #expect(!(item.pickerLabel.isEmpty))
            #expect(!(item.help.isEmpty))
            #expect(SpectrumLastStageView.clamped(item.persistName) == item)
        }
        #expect(abs(quantap_spectrum_image_split_delta_db(-12, -24, SpectrumDelta.clipDb) - -12) <= 0)
        #expect(abs(quantap_spectrum_image_split_delta_db(.nan, -12, SpectrumDelta.clipDb) - 0) <= 0)
        #expect(abs(quantap_spectrum_image_split_delta_db(0, .nan, SpectrumDelta.clipDb) - 0) <= 0)
        #expect(abs(quantap_spectrum_image_split_delta_db(0, 100, SpectrumDelta.clipDb) - (SpectrumDelta.clipDb)) <= 0)
        #expect(abs(quantap_spectrum_image_split_delta_db(0, -100, SpectrumDelta.clipDb) - (-SpectrumDelta.clipDb)) <= 0)
        #expect(abs(quantap_spectrum_image_split_delta_db(.infinity, -.infinity, SpectrumDelta.clipDb) - 0) <= 0)
        #expect(abs(quantap_spectrum_image_split_delta_db(-.infinity, -12, SpectrumDelta.clipDb) - 0) <= 0)
        let silentCursor = SpectrumCursorReadout.silent.label(showTone: false, showSolo: false)
        #expect(silentCursor.contains("Source"))
        #expect(silentCursor.contains("DSP Unshaped"))
        #expect(silentCursor.contains("Δ"))
        #expect(!(silentCursor.contains("PEQ")))
        #expect(!(silentCursor.contains("DSP Shaped")))
        #expect(!(silentCursor.contains("Solo")))
        var frame = SpectrumFrame.silent
        frame.tap = SpectrumLane(db: [-6, -3, -12], dbSecondary: [], sampleRate: StreamFormat.dvdRate, fftSize: 4)
        frame.dsp = SpectrumLane(db: [-9, -1, -18], dbSecondary: [], sampleRate: StreamFormat.dvdRate, fftSize: 4)
        frame.bypassHold = SpectrumLane(db: [-8, -2, -20], dbSecondary: [], sampleRate: StreamFormat.dvdRate, fftSize: 4)
        frame.tone = SpectrumLane(db: [-7, -4, -11], dbSecondary: [], sampleRate: StreamFormat.dvdRate, fftSize: 4)
        frame.soloDelta = SpectrumLane(db: [-40, -30, -50], dbSecondary: [], sampleRate: StreamFormat.dvdRate, fftSize: 4)
        frame.shaped = SpectrumLane(db: [-15, -5, -25], dbSecondary: [], sampleRate: StreamFormat.dvdRate, fftSize: 4)
        frame.delta = SpectrumLane(db: [3, 2, -6], dbSecondary: [], sampleRate: StreamFormat.dvdRate, fftSize: 4)
        let readout = SpectrumCursorReadout.from(hz: 12_000, frame: frame)
        #expect(abs((readout.tapDb) - -3) <= 0.01)
        #expect(abs((readout.dspDb) - -1) <= 0.01)
        #expect(abs((readout.holdDb) - -2) <= 0.01)
        #expect(abs((readout.deltaDb) - 2) <= 0.01)
        #expect(abs((readout.shapedDb) - -5) <= 0.01)
        let full = readout.label(showTone: true, showSolo: true)
        #expect(full.contains("PEQ"))
        #expect(full.contains("DSP Unshaped"))
        #expect(full.contains("Solo"))
        #expect(!(full.contains("DSP Shaped")))
        let withShaped = readout.label(showTone: true, showSolo: true, showShaped: true)
        #expect(withShaped.contains("DSP Shaped"))
        #expect(abs((frame.lane(.tap).db[1]) - -3) <= 0)
        #expect(abs((frame.lane(.dsp).db[1]) - -1) <= 0)
        var tapOnly = SpectrumFrame.silent
        tapOnly.tap = frame.tap
        #expect(tapOnly.lane(.dsp).db.count == 0, "no fallback: DSP Unshaped is its own lane")
        #expect(SpectrumFrame.silent.lane(.dsp).db.count == 0)
        #expect(SpectrumFrame.silent.overlayNyquist == 0)
        frame.dspLive = true
        #expect(frame.overlayNyquist > 0)
        var nyquistFrame = SpectrumFrame.silent
        nyquistFrame.tap = SpectrumLane(db: [-6], dbSecondary: [], sampleRate: StreamFormat.dvdRate, fftSize: 2)
        #expect(abs((nyquistFrame.overlayNyquist) - 24_000) <= 0)
        nyquistFrame.tone = SpectrumLane(db: [-6], dbSecondary: [], sampleRate: StreamFormat.dvdRate, fftSize: 2)
        #expect(abs((nyquistFrame.overlayNyquist) - 24_000) <= 0, "Source-rate overlays must not set DSP Nyquist")
        nyquistFrame.dsp = SpectrumLane(db: [-9], dbSecondary: [], sampleRate: 192_000, fftSize: 8)
        #expect(abs((nyquistFrame.overlayNyquist) - 96_000) <= 0)
        nyquistFrame.dsp = .silent
        nyquistFrame.shaped = SpectrumLane(db: [-11], dbSecondary: [], sampleRate: 352_800, fftSize: 8)
        #expect(abs((nyquistFrame.overlayNyquist) - 176_400) <= 0)
        nyquistFrame.shaped = .silent
        nyquistFrame.bypassHold = SpectrumLane(db: [-12], dbSecondary: [], sampleRate: 176_400, fftSize: 8)
        #expect(abs((nyquistFrame.overlayNyquist) - 88_200) <= 0)
        // L-rebinned teal looks Source-rate; dspPipeSampleRate still sets DSP Nyquist.
        var rebin = SpectrumFrame.silent
        rebin.tap = SpectrumLane(db: [-6], dbSecondary: [], sampleRate: StreamFormat.cdRate, fftSize: 16_384)
        rebin.dsp = SpectrumLane(db: [-9], dbSecondary: [], sampleRate: StreamFormat.cdRate, fftSize: 16_384)
        rebin.dspLive = true
        #expect(abs((rebin.overlayNyquist) - 22_050) <= 0, "rebinned teal alone looks like Source")
        rebin.dspPipeSampleRate = 352_800
        #expect(abs((rebin.overlayNyquist) - 176_400) <= 0, "pipe rate restores DSP Nyquist")
        let chrome = SpectrumChrome.from(rebin)
        #expect(abs((chrome.dspPipeSampleRate) - 352_800) <= 0)
        #expect(abs((chrome.overlayNyquist) - 176_400) <= 0)
        let csvMode = SpectrumMode.default
        let csv = SpectrumExport.csv(frame, mode: csvMode)
        for trace in SpectrumOverlayTrace.allCases {
            let item = SpectrumLegendItem.allCases.first { $0.overlayTrace == trace }
            let shown = item.map(csvMode.shows) ?? false
            let wanted = shown && !frame.lane(trace).db.isEmpty
            #expect(csv.contains("# trace=\(trace.pickerLabel)\n") == wanted, "\(trace)")
        }
        #expect(SpectrumExport.csv(.silent, mode: csvMode) == SpectrumFrame.silent.tap.csv(slopeDbPerOctave: csvMode.slope.dbPerOctave), "nothing shown and live: the Source lane alone")
    }
}
