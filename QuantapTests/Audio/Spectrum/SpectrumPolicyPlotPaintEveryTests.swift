import Metal
@testable import Quantap
import XCTest

extension SpectrumPolicyTests {
    func testPlotPaintEveryPanelAndWindowBranch() {
        for panelExpanded in [false, true] {
            for windowVisible in [false, true] {
                XCTAssertEqual(
                    SpectrumPlotPaint.shouldPaint(
                        panelExpanded: panelExpanded,
                        windowVisible: windowVisible
                    ),
                    panelExpanded && windowVisible,
                    "expanded=\(panelExpanded) visible=\(windowVisible)"
                )
            }
        }
        XCTAssertEqual(SpectrumPlotPaint.minPlotExtent, 8)
        XCTAssertEqual(SpectrumPlotPaint.plotLeadingInset, 48)
        XCTAssertEqual(SpectrumPlotPaint.plotTrailingInset, 16)
        XCTAssertEqual(SpectrumCopy.plotAxisDbLabelWidth, 44)
        XCTAssertEqual(SpectrumPlotPaint.spectrumVerticalInset, 22)
        XCTAssertEqual(SpectrumPlotPaint.deltaVerticalInset, 16)
        XCTAssertEqual(SpectrumPlotPaint.spectrumHeight, 200)
        XCTAssertEqual(SpectrumPlotPaint.spectrumTallHeight, 280)
        XCTAssertEqual(SpectrumPlotPaint.deltaHeight, 96)
        XCTAssertLessThan(
            SpectrumPlotPaint.plotTrailingInset,
            SpectrumPlotPaint.plotLeadingInset,
            "trailing must stay narrower than the dB gutter so wide cards fill horizontally"
        )
        XCTAssertEqual(SpectrumPlotPaint.verticalInset(isDelta: false), SpectrumPlotPaint.spectrumVerticalInset)
        XCTAssertEqual(SpectrumPlotPaint.verticalInset(isDelta: true), SpectrumPlotPaint.deltaVerticalInset)
        XCTAssertEqual(SpectrumPlotPaint.intrinsicHeight(isDelta: false, tall: false), SpectrumPlotPaint.spectrumHeight)
        XCTAssertEqual(SpectrumPlotPaint.intrinsicHeight(isDelta: false, tall: true), SpectrumPlotPaint.spectrumTallHeight)
        XCTAssertEqual(SpectrumPlotPaint.intrinsicHeight(isDelta: true, tall: false), SpectrumPlotPaint.deltaHeight)
        XCTAssertEqual(
            SpectrumPlotPaint.intrinsicHeight(isDelta: true, tall: true),
            SpectrumPlotPaint.deltaHeight,
            "Δ pane ignores Tall"
        )
        for tall in [false, true] {
            for isDelta in [false, true] {
                let height = SpectrumPlotPaint.intrinsicHeight(isDelta: isDelta, tall: tall)
                XCTAssertGreaterThan(height, 0, "tall=\(tall) delta=\(isDelta)")
                if isDelta {
                    XCTAssertEqual(height, SpectrumPlotPaint.deltaHeight)
                } else if tall {
                    XCTAssertEqual(height, SpectrumPlotPaint.spectrumTallHeight)
                } else {
                    XCTAssertEqual(height, SpectrumPlotPaint.spectrumHeight)
                }
            }
        }
        // Wide dashboard card: asymmetric insets reclaim the mirrored trailing gutter.
        let wide = SpectrumPlotPaint.plotContentRect(
            boundsWidth: 1_000,
            boundsHeight: 244,
            verticalInset: Double(SpectrumPlotPaint.spectrumVerticalInset)
        )
        XCTAssertEqual(wide.x, Double(SpectrumPlotPaint.plotLeadingInset))
        XCTAssertEqual(wide.y, Double(SpectrumPlotPaint.spectrumVerticalInset))
        XCTAssertEqual(wide.width, 1_000 - Double(SpectrumPlotPaint.plotLeadingInset) - Double(SpectrumPlotPaint.plotTrailingInset))
        XCTAssertEqual(wide.height, 244 - 2 * Double(SpectrumPlotPaint.spectrumVerticalInset))
        XCTAssertGreaterThan(
            wide.width,
            1_000 - 2 * Double(SpectrumPlotPaint.plotLeadingInset),
            "must be wider than a symmetric leading-inset shrink"
        )
        let delta = SpectrumPlotPaint.plotContentRect(
            boundsWidth: 640,
            boundsHeight: 128,
            verticalInset: Double(SpectrumPlotPaint.deltaVerticalInset)
        )
        XCTAssertEqual(delta.y, Double(SpectrumPlotPaint.deltaVerticalInset))
        XCTAssertEqual(delta.height, 128 - 2 * Double(SpectrumPlotPaint.deltaVerticalInset))
        let tiny = SpectrumPlotPaint.plotContentRect(
            boundsWidth: Double(SpectrumPlotPaint.plotLeadingInset),
            boundsHeight: 10,
            verticalInset: Double(SpectrumPlotPaint.spectrumVerticalInset)
        )
        XCTAssertEqual(tiny.width, 0)
        XCTAssertEqual(tiny.height, 0)
        let negative = SpectrumPlotPaint.plotContentRect(boundsWidth: 100, boundsHeight: 40, verticalInset: -4)
        XCTAssertEqual(negative.y, 0)
        XCTAssertEqual(negative.height, 40)
        for bad in [Double.nan, .infinity, -.infinity] {
            let rect = SpectrumPlotPaint.plotContentRect(boundsWidth: 200, boundsHeight: 100, verticalInset: bad)
            XCTAssertEqual(rect.y, 0, "verticalInset=\(bad)")
            XCTAssertEqual(rect.height, 100, "verticalInset=\(bad)")
            XCTAssertEqual(
                rect.width,
                200 - Double(SpectrumPlotPaint.plotLeadingInset) - Double(SpectrumPlotPaint.plotTrailingInset),
                "verticalInset=\(bad)"
            )
        }
        let subFloorWidth = SpectrumPlotPaint.plotContentRect(
            boundsWidth: Double(SpectrumPlotPaint.plotLeadingInset + SpectrumPlotPaint.plotTrailingInset) - 1,
            boundsHeight: 200,
            verticalInset: 0
        )
        XCTAssertEqual(subFloorWidth.width, 0)
        XCTAssertEqual(subFloorWidth.height, 200)
        XCTAssertEqual(SpectrumPlotPaint.preferredFrameHertz(screenMaximum: 60), 60)
        XCTAssertEqual(SpectrumPlotPaint.preferredFrameHertz(screenMaximum: 120), 120)
        XCTAssertEqual(SpectrumPlotPaint.preferredFrameHertz(screenMaximum: 144), 120)
        XCTAssertEqual(SpectrumPlotPaint.preferredFrameHertz(screenMaximum: 0), 60)
        XCTAssertEqual(SpectrumPlotPaint.preferredFrameHertz(screenMaximum: -30), 60)
        XCTAssertEqual(SpectrumPlotPaint.preferredFrameHertz(screenMaximum: 59), 60)
        XCTAssertEqual(SpectrumPlotPaint.preferredFrameHertz(screenMaximum: 120), Float(SpectrumPumpCadence.fft.hertz))
        XCTAssertFalse(SpectrumPlotPaint.bgRedraw(pTap: 0, pOverlay: 0, pBits: 0, cTap: 0, cOverlay: 0, cBits: 0))
        XCTAssertTrue(SpectrumPlotPaint.bgRedraw(pOverlay: 352_800, pBits: 0, cLive: true, cOverlay: 352_800, cBits: 0))
        XCTAssertTrue(SpectrumPlotPaint.bgRedraw(pLive: true, pOverlay: 352_800, cLive: true, cTap: 24_000, cOverlay: 352_800))
        XCTAssertTrue(SpectrumPlotPaint.bgRedraw(pLive: true, pOverlay: 352_800, cLive: true, cOverlay: 176_400))
        XCTAssertFalse(
            SpectrumPlotPaint.bgRedraw(pLive: true, pTap: .nan, pOverlay: .nan, pBits: 24, cLive: true, cTap: .nan, cOverlay: .nan, cBits: 24)
        )
        XCTAssertTrue(SpectrumPlotPaint.bgRedraw(pTap: .nan, pOverlay: 0, pBits: 0, cOverlay: 0, cBits: 0))
        // Grid resolve on Metal chrome must dirty AppKit without a click.
        XCTAssertTrue(SpectrumPlotPaint.bgRedraw(pLive: true, pBits: 0, cLive: true))
        XCTAssertTrue(SpectrumPlotPaint.bgRedraw(pLive: true, cLive: true, cBits: 24))
        XCTAssertFalse(SpectrumPlotPaint.bgRedraw(pLive: true, cLive: true))
        XCTAssertTrue(SpectrumPlotPaint.defersChromeRevealAfterPresent(metalTraces: true))
        XCTAssertFalse(SpectrumPlotPaint.defersChromeRevealAfterPresent(metalTraces: false))
        for appHidden in [false, true] {
            for allowsPaint in [false, true] {
                for anyPlotVisible in [false, true] {
                    XCTAssertEqual(
                        SpectrumPlotPaint.linkPaused(
                            appHidden: appHidden,
                            allowsPaint: allowsPaint,
                            anyPlotVisible: anyPlotVisible
                        ),
                        appHidden || !allowsPaint || !anyPlotVisible,
                        "hidden=\(appHidden) paint=\(allowsPaint) visible=\(anyPlotVisible)"
                    )
                }
            }
        }
        for wasPaused in [false, true] {
            for paused in [false, true] {
                XCTAssertEqual(
                    SpectrumPlotPaint.shouldRedrawOnUnpause(wasPaused: wasPaused, paused: paused),
                    wasPaused && !paused,
                    "was=\(wasPaused) now=\(paused)"
                )
            }
        }
        XCTAssertFalse(
            SpectrumPlotPaint.needsLayoutPaint(
                boundsWidth: 400, boundsHeight: 200,
                paintedWidth: 0, paintedHeight: 0,
                plotWidth: SpectrumPlotPaint.minPlotExtent, plotHeight: 200
            )
        )
        XCTAssertFalse(
            SpectrumPlotPaint.needsLayoutPaint(
                boundsWidth: 400, boundsHeight: 200,
                paintedWidth: 0, paintedHeight: 0,
                plotWidth: 400, plotHeight: SpectrumPlotPaint.minPlotExtent
            )
        )
        XCTAssertFalse(
            SpectrumPlotPaint.needsLayoutPaint(
                boundsWidth: 400, boundsHeight: 200,
                paintedWidth: 0, paintedHeight: 0,
                plotWidth: .nan, plotHeight: 200
            )
        )
        XCTAssertFalse(
            SpectrumPlotPaint.needsLayoutPaint(
                boundsWidth: 400, boundsHeight: 200,
                paintedWidth: 400, paintedHeight: 200,
                plotWidth: 400, plotHeight: 200
            )
        )
        XCTAssertTrue(
            SpectrumPlotPaint.needsLayoutPaint(
                boundsWidth: 400, boundsHeight: 200,
                paintedWidth: 0, paintedHeight: 200,
                plotWidth: 400, plotHeight: 200
            )
        )
        XCTAssertTrue(
            SpectrumPlotPaint.needsLayoutPaint(
                boundsWidth: 400, boundsHeight: 220,
                paintedWidth: 400, paintedHeight: 200,
                plotWidth: SpectrumPlotPaint.minPlotExtent + 0.1, plotHeight: 200
            )
        )
    }

    /// dBFS draws down to −110. A 6 dB step that would land on −108 is omitted
    /// so it does not sit on the floor line. Every other scale still starts
    /// on its ceiling and ends on its floor, once.
    func testMeterGridReachesTheDBFSFloorWithoutADoubleLine() {
        let dbfs = SpectrumMetering.gridLevels(floor: SpectrumMetering.dbfs.floorDb, ceiling: SpectrumMetering.dbfs.ceilingDb)
        XCTAssertEqual(dbfs.first, 0)
        XCTAssertEqual(dbfs.last, -110)
        XCTAssertTrue(dbfs.contains(-102))
        XCTAssertTrue(dbfs.contains(-6))
        XCTAssertFalse(dbfs.contains(-108))
        XCTAssertEqual(dbfs.count, Set(dbfs).count)
        XCTAssertEqual(
            SpectrumMetering.gridLevels(floor: -90, ceiling: 0),
            stride(from: 0.0, through: -90, by: -6).map { $0 }
        )
        XCTAssertEqual(SpectrumMetering.gridLevels(floor: -2, ceiling: 6), [6, -2])
        XCTAssertEqual(SpectrumMetering.gridLevels(floor: -3, ceiling: 6), [6, 0, -3])
        XCTAssertEqual(
            SpectrumMetering.gridLevels(floor: SpectrumDelta.floorDb, ceiling: SpectrumDelta.ceilingDb),
            stride(from: 24.0, through: -24, by: -6).map { $0 }
        )
        for item in SpectrumMetering.allCases {
            let lines = SpectrumMetering.gridLevels(floor: item.floorDb, ceiling: item.ceilingDb)
            XCTAssertEqual(lines.first, item.ceilingDb, item.pickerLabel)
            XCTAssertEqual(lines.last, item.floorDb, item.pickerLabel)
            XCTAssertEqual(lines.count, Set(lines).count, item.pickerLabel)
            for pair in zip(lines, lines.dropFirst()) {
                XCTAssertGreaterThan(pair.0, pair.1, item.pickerLabel)
                XCTAssertGreaterThanOrEqual(pair.0 - pair.1, 3 - 1e-9, item.pickerLabel)
            }
        }
        XCTAssertTrue(SpectrumMetering.gridLevels(floor: .nan, ceiling: 0).isEmpty)
        XCTAssertTrue(SpectrumMetering.gridLevels(floor: -110, ceiling: .nan).isEmpty)
        XCTAssertTrue(SpectrumMetering.gridLevels(floor: -110, ceiling: 0, step: .nan).isEmpty)
        XCTAssertTrue(SpectrumMetering.gridLevels(floor: -110, ceiling: 0, step: .infinity).isEmpty)
        XCTAssertTrue(SpectrumMetering.gridLevels(floor: -110, ceiling: 0, step: 0).isEmpty)
        XCTAssertTrue(SpectrumMetering.gridLevels(floor: -110, ceiling: 0, step: -6).isEmpty)
        XCTAssertTrue(SpectrumMetering.gridLevels(floor: -110, ceiling: 0, step: 0.5).isEmpty)
        XCTAssertTrue(SpectrumMetering.gridLevels(floor: 0, ceiling: 0).isEmpty)
        XCTAssertTrue(SpectrumMetering.gridLevels(floor: 0, ceiling: -110).isEmpty)
        XCTAssertTrue(SpectrumMetering.gridLevels(floor: -1_000, ceiling: 0, step: 1).isEmpty)
    }

    // Source Out grid: CATap float → int16/int24 codes → float64 scale.
    // Snap is `quantap_spectrum_grid_quantize_interleaved` (exact 16, otherwise 24).
    // Chrome stays honest (Source In float vs packed grid). No HAL.
}

extension SpectrumPolicyTests {
    func testSecondaryUnderlayHopAndMeteringTables() {
        XCTAssertEqual(SpectrumSecondary.allCases, [.none, .realtimeMax, .allTimeMax])
        XCTAssertEqual(SpectrumAveraging.allCases, [.none, .fast, .slow, .infinite])
        XCTAssertEqual(SpectrumMetering.allCases, [.dbfs, .dbfs30, .dbfs15, .k20, .k14, .k12, .lufsML, .lufsSL])
        XCTAssertEqual(SpectrumSecondary.default, .none)
        XCTAssertEqual(SpectrumAveraging.default, .none)
        XCTAssertEqual(SpectrumSmoothing.default, .none)
        XCTAssertEqual(SpectrumAveraging.none.alpha, 1, accuracy: 0)
        XCTAssertEqual(SpectrumAveraging.fast.alpha, 0.40, accuracy: 1e-12)
        XCTAssertEqual(SpectrumAveraging.slow.alpha, 0.05, accuracy: 1e-12)
        XCTAssertEqual(SpectrumAveraging.infinite.alpha, 0, accuracy: 0)
        XCTAssertTrue(SpectrumAveraging.infinite.isInfinite)
        XCTAssertFalse(SpectrumAveraging.slow.isInfinite)
        XCTAssertEqual(SpectrumAveraging.clamped("medium"), .default, "Med is gone")
        XCTAssertEqual(SpectrumDelta.floorDb, -24)
        XCTAssertEqual(SpectrumDelta.ceilingDb, 24)
        XCTAssertEqual(SpectrumDelta.clipDb, 48)
        XCTAssertEqual(SpectrumMetering.default, .dbfs)
        XCTAssertEqual(SpectrumMetering.k20.rmsTauSeconds, 0.600, accuracy: 0)
        XCTAssertEqual(SpectrumMetering.dbfs.rmsTauSeconds, 0.300, accuracy: 0)
        XCTAssertEqual(SpectrumMetering.k20.rmsBiasDb, 20)
        XCTAssertEqual(SpectrumMetering.k14.rmsBiasDb, 14)
        XCTAssertEqual(SpectrumMetering.k12.rmsBiasDb, 12)
        XCTAssertTrue(SpectrumMetering.k20.usesKSystemRMS)
        XCTAssertFalse(SpectrumMetering.dbfs.usesKSystemRMS)
        XCTAssertTrue(SpectrumMetering.lufsML.usesLUFS)
        XCTAssertFalse(SpectrumMetering.k14.usesLUFS)
        XCTAssertEqual(SpectrumMetering.dbfs.floorDb, -110)
        XCTAssertTrue(SpectrumMetering.dbfs.help.contains("Floor picker"))
        XCTAssertEqual(SpectrumMetering.dbfs30.floorDb, -30)
        XCTAssertEqual(SpectrumMetering.dbfs15.floorDb, -15)
        XCTAssertEqual(SpectrumMetering.lufsSL.ceilingDb, 9)
        for item in SpectrumSecondary.allCases {
            XCTAssertFalse(item.pickerLabel.isEmpty)
            XCTAssertFalse(item.help.isEmpty)
            XCTAssertEqual(SpectrumSecondary.clamped(item.persistName), item)
        }
        for item in SpectrumAveraging.allCases {
            XCTAssertFalse(item.pickerLabel.isEmpty)
            XCTAssertFalse(item.help.isEmpty)
            XCTAssertEqual(SpectrumAveraging.clamped(item.persistName), item)
            XCTAssertGreaterThanOrEqual(item.alpha, 0)
            XCTAssertLessThanOrEqual(item.alpha, 1)
        }
        XCTAssertEqual(SpectrumAveraging.clamped("x"), .default)
        for item in SpectrumMetering.allCases {
            XCTAssertFalse(item.pickerLabel.isEmpty)
            XCTAssertFalse(item.help.isEmpty)
            XCTAssertEqual(SpectrumMetering.clamped(item.persistName), item)
            XCTAssertLessThan(item.floorDb, item.ceilingDb)
        }
        XCTAssertEqual(SpectrumSecondary.clamped("x"), .default)
        XCTAssertEqual(SpectrumChannel.clamped("x"), .default)
        XCTAssertEqual(SpectrumMetering.clamped("x"), .default)
        XCTAssertEqual(SpectrumZoom.clamped("x"), .default)
        XCTAssertEqual(SpectrumDeltaKind.clamped("x"), .default)
    }

    func testTruePeakIsFixedITU4x() {
        XCTAssertTrue(SpectrumCopy.metersHelp.contains("first slot is RMS"))
        XCTAssertTrue(SpectrumCopy.metersHelp.contains("LUFS ML or SL"))
        XCTAssertTrue(SpectrumCopy.metersHelp.contains("Annex 2"))
        XCTAssertTrue(SpectrumCopy.metersHelp.contains("4×"))
        XCTAssertTrue(SpectrumCopy.metersHelp.contains("TP clip"))
        XCTAssertFalse(SpectrumCopy.metersHelp.contains("cubic"), "Catmull-Rom is gone")
        XCTAssertFalse(SpectrumCopy.metersHelp.contains("Pick"), "there is no TP picker")
    }

    func testChannelChipCyclesAndLabels() {
        XCTAssertEqual(SpectrumChannel.allCases, [.sum, .left, .right, .both, .difference])
        XCTAssertEqual(SpectrumChannel.default, .sum)
        var mode = SpectrumMode.default
        var seen: [SpectrumChannel] = []
        for _ in SpectrumChannel.allCases {
            seen.append(mode.channel)
            mode = mode.cyclingChannel()
        }
        XCTAssertEqual(seen, SpectrumChannel.allCases)
        XCTAssertEqual(seen.map(\.pickerLabel), ["L+R", "L", "R", "L&R", "L−R"])
        XCTAssertEqual(mode, SpectrumMode.default, "a full cycle returns to L+R")
        var held = SpectrumMode.default
        held.hold = true
        let resumed = held.cyclingChannel()
        XCTAssertEqual(resumed.channel, .left)
        XCTAssertFalse(resumed.hold, "channel switches resume the live traces")
        XCTAssertTrue(held.hold, "cyclingChannel does not mutate in place")
    }

    @MainActor
    func testSetSpectrumModeClearsHoldWhenChannelChanges() {
        let session = StreamSession(preview: .idle)
        var held = SpectrumMode.default
        held.hold = true
        session.analyser.setSpectrumMode(held)
        XCTAssertTrue(session.analyser.spectrumMode.hold)
        XCTAssertEqual(session.analyser.spectrumMode.channel, .sum)

        var switched = held
        switched.channel = .left
        session.analyser.setSpectrumMode(switched)
        XCTAssertEqual(session.analyser.spectrumMode.channel, .left)
        XCTAssertFalse(session.analyser.spectrumMode.hold, "setSpectrumMode must drop Hold on a channel change")

        session.analyser.setSpectrumHold(true)
        XCTAssertTrue(session.analyser.spectrumMode.hold)
        XCTAssertEqual(session.analyser.spectrumMode.channel, .left, "same-channel Hold toggles still work")
    }

    func testChannelChipHelpCoversEveryChoice() {
        for channel in SpectrumChannel.allCases {
            XCTAssertTrue(SpectrumCopy.channelChipHelp.contains(channel.pickerLabel), channel.pickerLabel)
            XCTAssertFalse(channel.help.isEmpty)
        }
        XCTAssertTrue(SpectrumCopy.channelChipHelp.contains("L&R (R underneath)"))
        XCTAssertTrue(SpectrumChannel.difference.help.contains("Stereo difference"))
    }

    func testChannelBothDrawsRightUnderLeft() {
        for channel in SpectrumChannel.allCases {
            XCTAssertEqual(channel.drawsUnderlay, channel == .both, "\(channel)")
            var mode = SpectrumMode.default
            mode.channel = channel
            let clamped = mode.clamped()
            XCTAssertEqual(clamped.shows(.underlay), channel == .both, "R underneath shows only in L&R")
            XCTAssertEqual(clamped.pumpPushMode(dspOverlay: false).underlayOther, channel == .both ? 1 : 0)
            XCTAssertEqual(clamped.pumpPushMode(dspOverlay: true).underlayOther, 0)
            XCTAssertEqual(clamped.pumpPublishChrome().underlayOther, channel == .both ? 1 : 0)
        }
        XCTAssertEqual(SpectrumChannel.both.fftKernel, SpectrumChannel.left.fftKernel, "Peak / Max follow Left")
        XCTAssertEqual(SpectrumChannel.both.complement, .right)
    }

    func testChannelPersistsAsOneSetting() {
        for channel in SpectrumChannel.allCases {
            XCTAssertEqual(SpectrumChannel.clamped(channel.persistName), channel)
        }
        XCTAssertEqual(SpectrumChannel.both.persistName, "both")
        XCTAssertEqual(SpectrumChannel.difference.persistName, "difference")
    }

    func testPeakChipCyclesOffPeakMax() {
        var mode = SpectrumMode.default
        XCTAssertEqual(mode.secondary, .none)
        XCTAssertFalse(mode.shows(.peak))
        XCTAssertEqual(mode.chipLabel(.peak), "Peak", "Off still reads Peak, dimmed")
        mode = mode.cyclingPeak()
        XCTAssertEqual(mode.secondary, .realtimeMax)
        XCTAssertTrue(mode.shows(.peak))
        XCTAssertEqual(mode.chipLabel(.peak), "Peak")
        mode = mode.cyclingPeak()
        XCTAssertEqual(mode.secondary, .allTimeMax)
        XCTAssertTrue(mode.shows(.peak))
        XCTAssertEqual(mode.chipLabel(.peak), "Max")
        mode = mode.cyclingPeak()
        XCTAssertEqual(mode, SpectrumMode.default, "a full cycle returns to Off")
        XCTAssertTrue(SpectrumLegendItem.peak.help.contains("Off → Peak (1.7 s hold) → Max"))
    }

    func testPeakAndChannelChipStateRestoresFromStoredKnobs() {
        // Saved legend bits never disagree with the knobs: the knob wins on restore.
        var stored = SpectrumMode.default
        stored.secondary = SpectrumSecondary.clamped(SpectrumSecondary.allTimeMax.persistName)
        stored.channel = SpectrumChannel.clamped(SpectrumChannel.both.persistName)
        stored.legend = SpectrumLegend.clamped(stored: SpectrumMode.default.legend.stored)
        let restored = stored.clamped()
        XCTAssertEqual(restored.secondary, .allTimeMax)
        XCTAssertEqual(restored.channel, .both)
        XCTAssertTrue(restored.shows(.peak))
        XCTAssertTrue(restored.shows(.underlay))
        var hidden = restored
        hidden.secondary = .none
        hidden.channel = .left
        hidden.legend = SpectrumLegend()
        XCTAssertFalse(hidden.clamped().shows(.peak))
        XCTAssertFalse(hidden.clamped().shows(.underlay))
        XCTAssertTrue(hidden.clamped().shows(.tap), "other chips keep their own state")
        XCTAssertEqual(SpectrumLegend.clamped(stored: restored.legend.stored), restored.legend)
    }

    func testZoomAndDeltaKindEveryCase() {
        XCTAssertEqual(SpectrumZoom.allCases, [.full, .bass, .lowMid, .highMid, .air, .images, .custom])
        XCTAssertEqual(
            SpectrumDeltaKind.allCases,
            [.off, .dspMinusTap, .shapedMinusTap, .shapedMinusDSP, .holdMinusTap, .shapedMinusHold, .compare, .hold]
        )
        XCTAssertEqual(SpectrumDeltaKind.resolve(dspLive: false), .off)
        // Default ends are Source vs Source — no named Δ until the user picks sides.
        XCTAssertEqual(SpectrumDeltaKind.resolve(dspLive: true), .off)
        XCTAssertEqual(SpectrumDeltaKind.resolve(dspLive: true, a: .dsp, b: .source), .dspMinusTap)
        XCTAssertEqual(SpectrumDeltaKind.resolve(dspLive: true, a: .compare, b: .dsp), .compare)
        XCTAssertEqual(SpectrumDeltaKind.resolve(dspLive: true, a: .source, b: .dsp), .off)
        XCTAssertEqual(SpectrumDeltaEnd.title(a: .source, b: .dsp), "Source − DSP Unshaped")
        XCTAssertNil(SpectrumDeltaKind.matching(a: .source, b: .dsp))
        XCTAssertFalse(SpectrumDeltaKind.off.isLive)
        XCTAssertTrue(SpectrumDeltaKind.dspMinusTap.isLive)
        for kind in SpectrumDeltaKind.allCases {
            XCTAssertFalse(kind.paneTitle.isEmpty)
            XCTAssertFalse(kind.help.isEmpty)
            XCTAssertEqual(SpectrumDeltaKind.clamped(kind.rawValue), kind)
            XCTAssertEqual(kind.isLive, kind != .off, "\(kind)")
        }
        let deltaTitles = SpectrumDeltaKind.allCases.map(\.paneTitle)
        XCTAssertEqual(Set(deltaTitles).count, deltaTitles.count)
        XCTAssertFalse(deltaTitles.contains("Images Δ"))
        XCTAssertEqual(SpectrumDeltaKind.hold.paneTitle, "FIR − Hold")
        XCTAssertEqual(SpectrumOverlayTrace.tap.pickerLabel, "Source")
        XCTAssertEqual(SpectrumOverlayTrace.dsp.pickerLabel, "DSP Unshaped")
        XCTAssertEqual(SpectrumOverlayTrace.shaped.pickerLabel, "DSP Shaped")
        XCTAssertEqual(SpectrumDeltaEnd.dsp.pickerLabel, "DSP Unshaped")
        XCTAssertEqual(SpectrumDeltaEnd.shaped.pickerLabel, "DSP Shaped")
        XCTAssertEqual(SpectrumDeltaKind.dspMinusTap.paneTitle, "DSP Unshaped − Source")
        XCTAssertEqual(SpectrumDeltaKind.shapedMinusTap.paneTitle, "DSP Shaped − Source")
        XCTAssertEqual(SpectrumDeltaKind.shapedMinusDSP.paneTitle, "DSP Shaped − DSP Unshaped")
        XCTAssertEqual(SpectrumDeltaKind.holdMinusTap.paneTitle, "Hold − Source")
        XCTAssertEqual(SpectrumDeltaKind.shapedMinusHold.paneTitle, "DSP Shaped − Hold")
        XCTAssertEqual(SpectrumDeltaKind.resolve(dspLive: true, a: .dsp, b: .hold).paneTitle, "FIR − Hold")
        XCTAssertTrue(SpectrumDeltaKind.hold.help.contains("Hold"))
        XCTAssertTrue(SpectrumDeltaKind.shapedMinusDSP.help.contains("shaper"))
        XCTAssertTrue(SpectrumDeltaKind.holdMinusTap.help.contains("staircase"))
        XCTAssertTrue(SpectrumCopy.deltaPaneHelp.contains("A minus B"))
        XCTAssertEqual(SpectrumMode.default.deltaA, .source)
        XCTAssertEqual(SpectrumMode.default.deltaB, .source)
        let compareSides: [(SpectrumDeltaEnd, SpectrumDeltaEnd, SpectrumDeltaKind)] = [
            (.dsp, .source, .dspMinusTap),
            (.shaped, .source, .shapedMinusTap),
            (.shaped, .dsp, .shapedMinusDSP),
            (.hold, .source, .holdMinusTap),
            (.dsp, .hold, .hold),
            (.shaped, .hold, .shapedMinusHold),
        ]
        for (a, b, kind) in compareSides {
            XCTAssertEqual(SpectrumDeltaKind.resolve(dspLive: true, a: a, b: b), kind, "\(a) vs \(b)")
            XCTAssertEqual(SpectrumDeltaKind.resolve(dspLive: false, a: a, b: b), .off, "\(a) vs \(b)")
            var mode = SpectrumMode.default
            mode.deltaA = a
            mode.deltaB = b
            XCTAssertEqual(mode.clamped().deltaA, a)
            XCTAssertEqual(mode.clamped().deltaB, b)
        }
        XCTAssertEqual(SpectrumDeltaKind.resolve(dspLive: true, a: .compare, b: .dsp), .compare)
        XCTAssertTrue(SpectrumCopy.deltaHelp.contains("A minus B"))
        XCTAssertTrue(SpectrumCopy.deltaPaneHelp.contains("Two menus"))
        let full = SpectrumZoom.full.bounds(tapNyquist: 22_050, dspNyquist: 88_200, customLo: 0, customHi: 0)
        XCTAssertEqual(full.lo, 20, accuracy: 0)
        XCTAssertEqual(full.hi, 88_200, accuracy: 0)
        let bass = SpectrumZoom.bass.bounds(tapNyquist: 22_050, dspNyquist: 88_200, customLo: 0, customHi: 0)
        XCTAssertEqual(bass.lo, 20, accuracy: 0)
        XCTAssertEqual(bass.hi, 250, accuracy: 0)
        let low = SpectrumZoom.lowMid.bounds(tapNyquist: 22_050, dspNyquist: 88_200, customLo: 0, customHi: 0)
        XCTAssertEqual(low.lo, 250, accuracy: 0)
        XCTAssertEqual(low.hi, 2_000, accuracy: 0)
        let high = SpectrumZoom.highMid.bounds(tapNyquist: 22_050, dspNyquist: 88_200, customLo: 0, customHi: 0)
        XCTAssertEqual(high.lo, 2_000, accuracy: 0)
        XCTAssertEqual(high.hi, 8_000, accuracy: 0)
        let air = SpectrumZoom.air.bounds(tapNyquist: 22_050, dspNyquist: 88_200, customLo: 0, customHi: 0)
        XCTAssertEqual(air.lo, 8_000, accuracy: 0)
        XCTAssertEqual(air.hi, 22_050, accuracy: 0)
        let images = SpectrumZoom.images.bounds(tapNyquist: 22_050, dspNyquist: 88_200, customLo: 0, customHi: 0)
        XCTAssertEqual(images.lo, 22_050, accuracy: 0)
        XCTAssertEqual(images.hi, 88_200, accuracy: 0)
        let locked = SpectrumZoom.custom.bounds(tapNyquist: 22_050, dspNyquist: 88_200, customLo: 1_000, customHi: 3_000)
        XCTAssertEqual(locked.lo, 1_000, accuracy: 0)
        XCTAssertEqual(locked.hi, 3_000, accuracy: 0)
        let badCustom = SpectrumZoom.custom.bounds(tapNyquist: 22_050, dspNyquist: 88_200, customLo: .nan, customHi: 10)
        XCTAssertEqual(badCustom.lo, 20, accuracy: 0)
        XCTAssertGreaterThan(badCustom.hi, badCustom.lo)
        let noDSP = SpectrumZoom.images.bounds(tapNyquist: 22_050, dspNyquist: 0, customLo: 0, customHi: 0)
        XCTAssertGreaterThan(noDSP.hi, noDSP.lo)
        for zoom in SpectrumZoom.allCases {
            XCTAssertFalse(zoom.pickerLabel.isEmpty)
            XCTAssertFalse(zoom.help.isEmpty)
            XCTAssertEqual(SpectrumZoom.clamped(zoom.rawValue), zoom)
            let b = zoom.bounds(tapNyquist: 22_050, dspNyquist: 88_200, customLo: 400, customHi: 800)
            XCTAssertGreaterThan(b.hi, b.lo, "\(zoom)")
        }
        var mode = SpectrumMode.default
        mode.zoom = .custom
        mode.zoomLoHz = .nan
        mode.zoomHiHz = -1
        let clamped = mode.clamped()
        XCTAssertGreaterThan(clamped.zoomHiHz, clamped.zoomLoHz)
        let range = SpectrumMode.default.displayRange(tapNyquist: 22_050, dspNyquist: 88_200)
        XCTAssertEqual(range.lo, 20, accuracy: 0)
        XCTAssertEqual(range.hi, 88_200, accuracy: 0)
        XCTAssertEqual(SpectrumOverlayTrace.allCases, [.tap, .dsp, .shaped, .bypassHold, .tone, .soloDelta])
        XCTAssertEqual(Set(SpectrumOverlayTrace.allCases).count, SpectrumOverlayTrace.allCases.count)
        XCTAssertEqual(SpectrumOverlayTrace.default, .tap)
        XCTAssertFalse(SpectrumOverlayTrace.tap.drawsUnderPrimary)
        XCTAssertTrue(SpectrumOverlayTrace.dsp.drawsUnderPrimary)
        XCTAssertTrue(SpectrumOverlayTrace.shaped.drawsUnderPrimary)
        XCTAssertTrue(SpectrumOverlayTrace.bypassHold.drawsUnderPrimary)
        XCTAssertTrue(SpectrumOverlayTrace.tone.drawsUnderPrimary)
        XCTAssertTrue(SpectrumOverlayTrace.soloDelta.drawsUnderPrimary)
        XCTAssertEqual(SpectrumOverlayTrace.clamped("x"), .default)
        for trace in SpectrumOverlayTrace.allCases {
            XCTAssertFalse(trace.pickerLabel.isEmpty)
            XCTAssertFalse(trace.help.isEmpty)
            XCTAssertEqual(SpectrumOverlayTrace.clamped(trace.rawValue), trace)
        }
    }

    func testDefaultLegendShowsSourceAndHidesSolo() {
        let legend = SpectrumLegend.default
        XCTAssertTrue(legend.shows(.tap))
        XCTAssertTrue(legend.shows(.kernel))
        XCTAssertTrue(legend.shows(.nyquist))
        XCTAssertFalse(legend.shows(.dsp))
        XCTAssertFalse(legend.shows(.shaped))
        XCTAssertFalse(legend.shows(.bypassHold))
        XCTAssertFalse(legend.shows(.tone))
        XCTAssertFalse(legend.shows(.soloDelta))
        XCTAssertFalse(legend.shows(.peak))
        XCTAssertFalse(legend.shows(.underlay))
    }
}
