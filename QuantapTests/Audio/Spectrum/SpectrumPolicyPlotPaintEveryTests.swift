import Metal
@testable import Quantap
import Testing

extension SpectrumPolicyTests {
    @Test func plotPaintEveryPanelAndWindowBranch() {
        for panelExpanded in [false, true] {
            for windowVisible in [false, true] {
                #expect(SpectrumPlotPaint.shouldPaint(
                    panelExpanded: panelExpanded,
                    windowVisible: windowVisible
                ) == (panelExpanded && windowVisible), "expanded=\(panelExpanded) visible=\(windowVisible)")
            }
        }
        #expect(SpectrumPlotPaint.minPlotExtent == 8)
        #expect(SpectrumPlotPaint.plotLeadingInset == 48)
        #expect(SpectrumPlotPaint.plotTrailingInset == 16)
        #expect(SpectrumCopy.plotAxisDbLabelWidth == 44)
        #expect(SpectrumPlotPaint.spectrumVerticalInset == 22)
        #expect(SpectrumPlotPaint.deltaVerticalInset == 16)
        #expect(SpectrumPlotPaint.spectrumHeight == 200)
        #expect(SpectrumPlotPaint.spectrumTallHeight == 280)
        #expect(SpectrumPlotPaint.deltaHeight == 96)
        #expect(SpectrumPlotPaint.plotTrailingInset < SpectrumPlotPaint.plotLeadingInset, "trailing must stay narrower than the dB gutter so wide cards fill horizontally")
        #expect(SpectrumPlotPaint.verticalInset(isDelta: false) == SpectrumPlotPaint.spectrumVerticalInset)
        #expect(SpectrumPlotPaint.verticalInset(isDelta: true) == SpectrumPlotPaint.deltaVerticalInset)
        #expect(SpectrumPlotPaint.intrinsicHeight(isDelta: false, tall: false) == SpectrumPlotPaint.spectrumHeight)
        #expect(SpectrumPlotPaint.intrinsicHeight(isDelta: false, tall: true) == SpectrumPlotPaint.spectrumTallHeight)
        #expect(SpectrumPlotPaint.intrinsicHeight(isDelta: true, tall: false) == SpectrumPlotPaint.deltaHeight)
        #expect(SpectrumPlotPaint.intrinsicHeight(isDelta: true, tall: true) == SpectrumPlotPaint.deltaHeight, "Δ pane ignores Tall")
        for tall in [false, true] {
            for isDelta in [false, true] {
                let height = SpectrumPlotPaint.intrinsicHeight(isDelta: isDelta, tall: tall)
                #expect(height > 0, "tall=\(tall) delta=\(isDelta)")
                if isDelta {
                    #expect(height == SpectrumPlotPaint.deltaHeight)
                } else if tall {
                    #expect(height == SpectrumPlotPaint.spectrumTallHeight)
                } else {
                    #expect(height == SpectrumPlotPaint.spectrumHeight)
                }
            }
        }
        // Wide dashboard card: asymmetric insets reclaim the mirrored trailing gutter.
        let wide = SpectrumPlotPaint.plotContentRect(
            boundsWidth: 1_000,
            boundsHeight: 244,
            verticalInset: Double(SpectrumPlotPaint.spectrumVerticalInset)
        )
        #expect(wide.x == Double(SpectrumPlotPaint.plotLeadingInset))
        #expect(wide.y == Double(SpectrumPlotPaint.spectrumVerticalInset))
        #expect(wide.width == 1_000 - Double(SpectrumPlotPaint.plotLeadingInset) - Double(SpectrumPlotPaint.plotTrailingInset))
        #expect(wide.height == 244 - 2 * Double(SpectrumPlotPaint.spectrumVerticalInset))
        #expect(wide.width > 1_000 - 2 * Double(SpectrumPlotPaint.plotLeadingInset), "must be wider than a symmetric leading-inset shrink")
        let delta = SpectrumPlotPaint.plotContentRect(
            boundsWidth: 640,
            boundsHeight: 128,
            verticalInset: Double(SpectrumPlotPaint.deltaVerticalInset)
        )
        #expect(delta.y == Double(SpectrumPlotPaint.deltaVerticalInset))
        #expect(delta.height == 128 - 2 * Double(SpectrumPlotPaint.deltaVerticalInset))
        let tiny = SpectrumPlotPaint.plotContentRect(
            boundsWidth: Double(SpectrumPlotPaint.plotLeadingInset),
            boundsHeight: 10,
            verticalInset: Double(SpectrumPlotPaint.spectrumVerticalInset)
        )
        #expect(tiny.width == 0)
        #expect(tiny.height == 0)
        let negative = SpectrumPlotPaint.plotContentRect(boundsWidth: 100, boundsHeight: 40, verticalInset: -4)
        #expect(negative.y == 0)
        #expect(negative.height == 40)
        for bad in [Double.nan, .infinity, -.infinity] {
            let rect = SpectrumPlotPaint.plotContentRect(boundsWidth: 200, boundsHeight: 100, verticalInset: bad)
            #expect(rect.y == 0, "verticalInset=\(bad)")
            #expect(rect.height == 100, "verticalInset=\(bad)")
            #expect(rect.width == 200 - Double(SpectrumPlotPaint.plotLeadingInset) - Double(SpectrumPlotPaint.plotTrailingInset), "verticalInset=\(bad)")
        }
        let subFloorWidth = SpectrumPlotPaint.plotContentRect(
            boundsWidth: Double(SpectrumPlotPaint.plotLeadingInset + SpectrumPlotPaint.plotTrailingInset) - 1,
            boundsHeight: 200,
            verticalInset: 0
        )
        #expect(subFloorWidth.width == 0)
        #expect(subFloorWidth.height == 200)
        #expect(SpectrumPlotPaint.preferredFrameHertz(screenMaximum: 60) == 60)
        #expect(SpectrumPlotPaint.preferredFrameHertz(screenMaximum: 120) == 120)
        #expect(SpectrumPlotPaint.preferredFrameHertz(screenMaximum: 144) == 120)
        #expect(SpectrumPlotPaint.preferredFrameHertz(screenMaximum: 0) == 60)
        #expect(SpectrumPlotPaint.preferredFrameHertz(screenMaximum: -30) == 60)
        #expect(SpectrumPlotPaint.preferredFrameHertz(screenMaximum: 59) == 60)
        #expect(SpectrumPlotPaint.preferredFrameHertz(screenMaximum: 120) == Float(SpectrumPumpCadence.fft.hertz))
        #expect(!(SpectrumPlotPaint.bgRedraw(pTap: 0, pOverlay: 0, pBits: 0, cTap: 0, cOverlay: 0, cBits: 0)))
        #expect(SpectrumPlotPaint.bgRedraw(pOverlay: 352_800, pBits: 0, cLive: true, cOverlay: 352_800, cBits: 0))
        #expect(SpectrumPlotPaint.bgRedraw(pLive: true, pOverlay: 352_800, cLive: true, cTap: 24_000, cOverlay: 352_800))
        #expect(SpectrumPlotPaint.bgRedraw(pLive: true, pOverlay: 352_800, cLive: true, cOverlay: 176_400))
        #expect(!(SpectrumPlotPaint.bgRedraw(pLive: true, pTap: .nan, pOverlay: .nan, pBits: 24, cLive: true, cTap: .nan, cOverlay: .nan, cBits: 24)))
        #expect(SpectrumPlotPaint.bgRedraw(pTap: .nan, pOverlay: 0, pBits: 0, cOverlay: 0, cBits: 0))
        // Grid resolve on Metal chrome must dirty AppKit without a click.
        #expect(SpectrumPlotPaint.bgRedraw(pLive: true, pBits: 0, cLive: true))
        #expect(SpectrumPlotPaint.bgRedraw(pLive: true, cLive: true, cBits: 24))
        #expect(!(SpectrumPlotPaint.bgRedraw(pLive: true, cLive: true)))
        #expect(SpectrumPlotPaint.defersChromeRevealAfterPresent(metalTraces: true))
        #expect(!(SpectrumPlotPaint.defersChromeRevealAfterPresent(metalTraces: false)))
        for appHidden in [false, true] {
            for allowsPaint in [false, true] {
                for anyPlotVisible in [false, true] {
                    #expect(SpectrumPlotPaint.linkPaused(
                        appHidden: appHidden,
                        allowsPaint: allowsPaint,
                        anyPlotVisible: anyPlotVisible
                    ) == (appHidden || !allowsPaint || !anyPlotVisible), "hidden=\(appHidden) paint=\(allowsPaint) visible=\(anyPlotVisible)")
                }
            }
        }
        for wasPaused in [false, true] {
            for paused in [false, true] {
                #expect(SpectrumPlotPaint.shouldRedrawOnUnpause(wasPaused: wasPaused, paused: paused) == (wasPaused && !paused), "was=\(wasPaused) now=\(paused)")
            }
        }
        #expect(!(SpectrumPlotPaint.needsLayoutPaint(
            boundsWidth: 400, boundsHeight: 200,
            paintedWidth: 0, paintedHeight: 0,
            plotWidth: SpectrumPlotPaint.minPlotExtent, plotHeight: 200
        )))
        #expect(!(SpectrumPlotPaint.needsLayoutPaint(
            boundsWidth: 400, boundsHeight: 200,
            paintedWidth: 0, paintedHeight: 0,
            plotWidth: 400, plotHeight: SpectrumPlotPaint.minPlotExtent
        )))
        #expect(!(SpectrumPlotPaint.needsLayoutPaint(
            boundsWidth: 400, boundsHeight: 200,
            paintedWidth: 0, paintedHeight: 0,
            plotWidth: .nan, plotHeight: 200
        )))
        #expect(!(SpectrumPlotPaint.needsLayoutPaint(
            boundsWidth: 400, boundsHeight: 200,
            paintedWidth: 400, paintedHeight: 200,
            plotWidth: 400, plotHeight: 200
        )))
        #expect(SpectrumPlotPaint.needsLayoutPaint(
            boundsWidth: 400, boundsHeight: 200,
            paintedWidth: 0, paintedHeight: 200,
            plotWidth: 400, plotHeight: 200
        ))
        #expect(SpectrumPlotPaint.needsLayoutPaint(
            boundsWidth: 400, boundsHeight: 220,
            paintedWidth: 400, paintedHeight: 200,
            plotWidth: SpectrumPlotPaint.minPlotExtent + 0.1, plotHeight: 200
        ))
    }

    /// dBFS draws down to −110. A 6 dB step that would land on −108 is omitted
    /// so it does not sit on the floor line. Every other scale still starts
    /// on its ceiling and ends on its floor, once.
    @Test func meterGridReachesTheDBFSFloorWithoutADoubleLine() {
        let dbfs = SpectrumMetering.gridLevels(floor: SpectrumMetering.dbfs.floorDb, ceiling: SpectrumMetering.dbfs.ceilingDb)
        #expect(dbfs.first == 0)
        #expect(dbfs.last == -110)
        #expect(dbfs.contains(-102))
        #expect(dbfs.contains(-6))
        #expect(!(dbfs.contains(-108)))
        #expect(dbfs.count == Set(dbfs).count)
        #expect(SpectrumMetering.gridLevels(floor: -90, ceiling: 0) == stride(from: 0.0, through: -90, by: -6).map { $0 })
        #expect(SpectrumMetering.gridLevels(floor: -2, ceiling: 6) == [6, -2])
        #expect(SpectrumMetering.gridLevels(floor: -3, ceiling: 6) == [6, 0, -3])
        #expect(SpectrumMetering.gridLevels(floor: SpectrumDelta.floorDb, ceiling: SpectrumDelta.ceilingDb) == stride(from: 24.0, through: -24, by: -6).map { $0 })
        for item in SpectrumMetering.allCases {
            let lines = SpectrumMetering.gridLevels(floor: item.floorDb, ceiling: item.ceilingDb)
            #expect(lines.first == item.ceilingDb, "\(item.pickerLabel)")
            #expect(lines.last == item.floorDb, "\(item.pickerLabel)")
            #expect(lines.count == Set(lines).count, "\(item.pickerLabel)")
            for pair in zip(lines, lines.dropFirst()) {
                #expect(pair.0 > pair.1, "\(item.pickerLabel)")
                #expect(pair.0 - pair.1 >= 3 - 1e-9, "\(item.pickerLabel)")
            }
        }
        #expect(SpectrumMetering.gridLevels(floor: .nan, ceiling: 0).isEmpty)
        #expect(SpectrumMetering.gridLevels(floor: -110, ceiling: .nan).isEmpty)
        #expect(SpectrumMetering.gridLevels(floor: -110, ceiling: 0, step: .nan).isEmpty)
        #expect(SpectrumMetering.gridLevels(floor: -110, ceiling: 0, step: .infinity).isEmpty)
        #expect(SpectrumMetering.gridLevels(floor: -110, ceiling: 0, step: 0).isEmpty)
        #expect(SpectrumMetering.gridLevels(floor: -110, ceiling: 0, step: -6).isEmpty)
        #expect(SpectrumMetering.gridLevels(floor: -110, ceiling: 0, step: 0.5).isEmpty)
        #expect(SpectrumMetering.gridLevels(floor: 0, ceiling: 0).isEmpty)
        #expect(SpectrumMetering.gridLevels(floor: 0, ceiling: -110).isEmpty)
        #expect(SpectrumMetering.gridLevels(floor: -1_000, ceiling: 0, step: 1).isEmpty)
    }

    // Source Out grid: CATap float → int16/int24 codes → float64 scale.
    // Snap is `quantap_spectrum_grid_quantize_interleaved` (exact 16, otherwise 24).
    // Chrome stays honest (Source In float vs packed grid). No HAL.
}

extension SpectrumPolicyTests {
    @Test func secondaryUnderlayHopAndMeteringTables() {
        #expect(SpectrumSecondary.allCases == [.none, .realtimeMax, .allTimeMax])
        #expect(SpectrumAveraging.allCases == [.none, .fast, .slow, .infinite])
        #expect(SpectrumMetering.allCases == [.dbfs, .dbfs30, .dbfs15, .k20, .k14, .k12, .lufsML, .lufsSL])
        #expect(SpectrumSecondary.default == .none)
        #expect(SpectrumAveraging.default == .none)
        #expect(SpectrumSmoothing.default == .none)
        #expect(abs((SpectrumAveraging.none.alpha) - 1) <= 0)
        #expect(abs((SpectrumAveraging.fast.alpha) - 0.40) <= 1e-12)
        #expect(abs((SpectrumAveraging.slow.alpha) - 0.05) <= 1e-12)
        #expect(abs((SpectrumAveraging.infinite.alpha) - 0) <= 0)
        #expect(SpectrumAveraging.infinite.isInfinite)
        #expect(!(SpectrumAveraging.slow.isInfinite))
        #expect(SpectrumAveraging.clamped("medium") == .default, "Med is gone")
        #expect(SpectrumDelta.floorDb == -24)
        #expect(SpectrumDelta.ceilingDb == 24)
        #expect(SpectrumDelta.clipDb == 48)
        #expect(SpectrumMetering.default == .dbfs)
        #expect(abs((SpectrumMetering.k20.rmsTauSeconds) - 0.600) <= 0)
        #expect(abs((SpectrumMetering.dbfs.rmsTauSeconds) - 0.300) <= 0)
        #expect(SpectrumMetering.k20.rmsBiasDb == 20)
        #expect(SpectrumMetering.k14.rmsBiasDb == 14)
        #expect(SpectrumMetering.k12.rmsBiasDb == 12)
        #expect(SpectrumMetering.k20.usesKSystemRMS)
        #expect(!(SpectrumMetering.dbfs.usesKSystemRMS))
        #expect(SpectrumMetering.lufsML.usesLUFS)
        #expect(!(SpectrumMetering.k14.usesLUFS))
        #expect(SpectrumMetering.dbfs.floorDb == -110)
        #expect(SpectrumMetering.dbfs.help.contains("Floor picker"))
        #expect(SpectrumMetering.dbfs30.floorDb == -30)
        #expect(SpectrumMetering.dbfs15.floorDb == -15)
        #expect(SpectrumMetering.lufsSL.ceilingDb == 9)
        for item in SpectrumSecondary.allCases {
            #expect(!(item.pickerLabel.isEmpty))
            #expect(!(item.help.isEmpty))
            #expect(SpectrumSecondary.clamped(item.persistName) == item)
        }
        for item in SpectrumAveraging.allCases {
            #expect(!(item.pickerLabel.isEmpty))
            #expect(!(item.help.isEmpty))
            #expect(SpectrumAveraging.clamped(item.persistName) == item)
            #expect(item.alpha >= 0)
            #expect(item.alpha <= 1)
        }
        #expect(SpectrumAveraging.clamped("x") == .default)
        for item in SpectrumMetering.allCases {
            #expect(!(item.pickerLabel.isEmpty))
            #expect(!(item.help.isEmpty))
            #expect(SpectrumMetering.clamped(item.persistName) == item)
            #expect(item.floorDb < item.ceilingDb)
        }
        #expect(SpectrumSecondary.clamped("x") == .default)
        #expect(SpectrumChannel.clamped("x") == .default)
        #expect(SpectrumMetering.clamped("x") == .default)
        #expect(SpectrumZoom.clamped("x") == .default)
        #expect(SpectrumDeltaKind.clamped("x") == .default)
    }

    @Test func truePeakIsFixedITU4x() {
        #expect(SpectrumCopy.metersHelp.contains("first slot is RMS"))
        #expect(SpectrumCopy.metersHelp.contains("LUFS ML or SL"))
        #expect(SpectrumCopy.metersHelp.contains("Annex 2"))
        #expect(SpectrumCopy.metersHelp.contains("4×"))
        #expect(SpectrumCopy.metersHelp.contains("TP clip"))
        #expect(!(SpectrumCopy.metersHelp.contains("cubic")), "Catmull-Rom is gone")
        #expect(!(SpectrumCopy.metersHelp.contains("Pick")), "there is no TP picker")
    }

    @Test func channelChipCyclesAndLabels() {
        #expect(SpectrumChannel.allCases == [.sum, .left, .right, .both, .difference])
        #expect(SpectrumChannel.default == .sum)
        var mode = SpectrumMode.default
        var seen: [SpectrumChannel] = []
        for _ in SpectrumChannel.allCases {
            seen.append(mode.channel)
            mode = mode.cyclingChannel()
        }
        #expect(seen == SpectrumChannel.allCases)
        #expect(seen.map(\.pickerLabel) == ["L+R", "L", "R", "L&R", "L−R"])
        #expect(mode == SpectrumMode.default, "a full cycle returns to L+R")
        var held = SpectrumMode.default
        held.hold = true
        let resumed = held.cyclingChannel()
        #expect(resumed.channel == .left)
        #expect(!(resumed.hold), "channel switches resume the live traces")
        #expect(held.hold, "cyclingChannel does not mutate in place")
    }

    @MainActor
    @Test func setSpectrumModeClearsHoldWhenChannelChanges() {
        let session = StreamSession(preview: .idle)
        var held = SpectrumMode.default
        held.hold = true
        session.analyser.setSpectrumMode(held)
        #expect(session.analyser.spectrumMode.hold)
        #expect(session.analyser.spectrumMode.channel == .sum)

        var switched = held
        switched.channel = .left
        session.analyser.setSpectrumMode(switched)
        #expect(session.analyser.spectrumMode.channel == .left)
        #expect(!(session.analyser.spectrumMode.hold), "setSpectrumMode must drop Hold on a channel change")

        session.analyser.setSpectrumHold(true)
        #expect(session.analyser.spectrumMode.hold)
        #expect(session.analyser.spectrumMode.channel == .left, "same-channel Hold toggles still work")
    }

    @Test func channelChipHelpCoversEveryChoice() {
        for channel in SpectrumChannel.allCases {
            #expect(SpectrumCopy.channelChipHelp.contains(channel.pickerLabel), "\(channel.pickerLabel)")
            #expect(!(channel.help.isEmpty))
        }
        #expect(SpectrumCopy.channelChipHelp.contains("L&R (R underneath)"))
        #expect(SpectrumChannel.difference.help.contains("Stereo difference"))
    }

    @Test func channelBothDrawsRightUnderLeft() {
        for channel in SpectrumChannel.allCases {
            #expect(channel.drawsUnderlay == (channel == .both), "\(channel)")
            var mode = SpectrumMode.default
            mode.channel = channel
            let clamped = mode.clamped()
            #expect(clamped.shows(.underlay) == (channel == .both), "R underneath shows only in L&R")
            #expect(clamped.pumpPushMode(dspOverlay: false).underlayOther == (channel == .both ? 1 : 0))
            #expect(clamped.pumpPushMode(dspOverlay: true).underlayOther == 0)
            #expect(clamped.pumpPublishChrome().underlayOther == (channel == .both ? 1 : 0))
        }
        #expect(SpectrumChannel.both.fftKernel == SpectrumChannel.left.fftKernel, "Peak / Max follow Left")
        #expect(SpectrumChannel.both.complement == .right)
    }

    @Test func channelPersistsAsOneSetting() {
        for channel in SpectrumChannel.allCases {
            #expect(SpectrumChannel.clamped(channel.persistName) == channel)
        }
        #expect(SpectrumChannel.both.persistName == "both")
        #expect(SpectrumChannel.difference.persistName == "difference")
    }

    @Test func peakChipCyclesOffPeakMax() {
        var mode = SpectrumMode.default
        #expect(mode.secondary == .none)
        #expect(!(mode.shows(.peak)))
        #expect(mode.chipLabel(.peak) == "Peak", "Off still reads Peak, dimmed")
        mode = mode.cyclingPeak()
        #expect(mode.secondary == .realtimeMax)
        #expect(mode.shows(.peak))
        #expect(mode.chipLabel(.peak) == "Peak")
        mode = mode.cyclingPeak()
        #expect(mode.secondary == .allTimeMax)
        #expect(mode.shows(.peak))
        #expect(mode.chipLabel(.peak) == "Max")
        mode = mode.cyclingPeak()
        #expect(mode == SpectrumMode.default, "a full cycle returns to Off")
        #expect(SpectrumLegendItem.peak.help.contains("Off → Peak (1.7 s hold) → Max"))
    }

    @Test func peakAndChannelChipStateRestoresFromStoredParameters() {
        // Saved legend bits never disagree with the parameters: the parameter wins on restore.
        var stored = SpectrumMode.default
        stored.secondary = SpectrumSecondary.clamped(SpectrumSecondary.allTimeMax.persistName)
        stored.channel = SpectrumChannel.clamped(SpectrumChannel.both.persistName)
        stored.legend = SpectrumLegend.clamped(stored: SpectrumMode.default.legend.stored)
        let restored = stored.clamped()
        #expect(restored.secondary == .allTimeMax)
        #expect(restored.channel == .both)
        #expect(restored.shows(.peak))
        #expect(restored.shows(.underlay))
        var hidden = restored
        hidden.secondary = .none
        hidden.channel = .left
        hidden.legend = SpectrumLegend()
        #expect(!(hidden.clamped().shows(.peak)))
        #expect(!(hidden.clamped().shows(.underlay)))
        #expect(hidden.clamped().shows(.tap), "other chips keep their own state")
        #expect(SpectrumLegend.clamped(stored: restored.legend.stored) == restored.legend)
    }

    @Test func zoomAndDeltaKindEveryCase() {
        #expect(SpectrumZoom.allCases == [.full, .bass, .lowMid, .highMid, .air, .images, .custom])
        #expect(SpectrumDeltaKind.allCases == [.off, .dspMinusTap, .shapedMinusTap, .shapedMinusDSP, .holdMinusTap, .shapedMinusHold, .compare, .hold])
        #expect(SpectrumDeltaKind.resolve(dspLive: false) == .off)
        // Default ends are Source vs Source — no named Δ until the user picks sides.
        #expect(SpectrumDeltaKind.resolve(dspLive: true) == .off)
        #expect(SpectrumDeltaKind.resolve(dspLive: true, a: .dsp, b: .source) == .dspMinusTap)
        #expect(SpectrumDeltaKind.resolve(dspLive: true, a: .compare, b: .dsp) == .compare)
        #expect(SpectrumDeltaKind.resolve(dspLive: true, a: .source, b: .dsp) == .off)
        #expect(SpectrumDeltaEnd.title(a: .source, b: .dsp) == "Source − DSP Unshaped")
        #expect(SpectrumDeltaKind.matching(a: .source, b: .dsp) == nil)
        #expect(!(SpectrumDeltaKind.off.isLive))
        #expect(SpectrumDeltaKind.dspMinusTap.isLive)
        for kind in SpectrumDeltaKind.allCases {
            #expect(!(kind.paneTitle.isEmpty))
            #expect(!(kind.help.isEmpty))
            #expect(SpectrumDeltaKind.clamped(kind.rawValue) == kind)
            #expect(kind.isLive == (kind != .off), "\(kind)")
        }
        let deltaTitles = SpectrumDeltaKind.allCases.map(\.paneTitle)
        #expect(Set(deltaTitles).count == deltaTitles.count)
        #expect(!(deltaTitles.contains("Images Δ")))
        #expect(SpectrumDeltaKind.hold.paneTitle == "FIR − Hold")
        #expect(SpectrumOverlayTrace.tap.pickerLabel == "Source")
        #expect(SpectrumOverlayTrace.dsp.pickerLabel == "DSP Unshaped")
        #expect(SpectrumOverlayTrace.shaped.pickerLabel == "DSP Shaped")
        #expect(SpectrumDeltaEnd.dsp.pickerLabel == "DSP Unshaped")
        #expect(SpectrumDeltaEnd.shaped.pickerLabel == "DSP Shaped")
        #expect(SpectrumDeltaKind.dspMinusTap.paneTitle == "DSP Unshaped − Source")
        #expect(SpectrumDeltaKind.shapedMinusTap.paneTitle == "DSP Shaped − Source")
        #expect(SpectrumDeltaKind.shapedMinusDSP.paneTitle == "DSP Shaped − DSP Unshaped")
        #expect(SpectrumDeltaKind.holdMinusTap.paneTitle == "Hold − Source")
        #expect(SpectrumDeltaKind.shapedMinusHold.paneTitle == "DSP Shaped − Hold")
        #expect(SpectrumDeltaKind.resolve(dspLive: true, a: .dsp, b: .hold).paneTitle == "FIR − Hold")
        #expect(SpectrumDeltaKind.hold.help.contains("Hold"))
        #expect(SpectrumDeltaKind.shapedMinusDSP.help.contains("shaper"))
        #expect(SpectrumDeltaKind.holdMinusTap.help.contains("staircase"))
        #expect(SpectrumCopy.deltaPaneHelp.contains("A minus B"))
        #expect(SpectrumMode.default.deltaA == .source)
        #expect(SpectrumMode.default.deltaB == .source)
        let compareSides: [(SpectrumDeltaEnd, SpectrumDeltaEnd, SpectrumDeltaKind)] = [
            (.dsp, .source, .dspMinusTap),
            (.shaped, .source, .shapedMinusTap),
            (.shaped, .dsp, .shapedMinusDSP),
            (.hold, .source, .holdMinusTap),
            (.dsp, .hold, .hold),
            (.shaped, .hold, .shapedMinusHold),
        ]
        for (a, b, kind) in compareSides {
            #expect(SpectrumDeltaKind.resolve(dspLive: true, a: a, b: b) == kind, "\(a) vs \(b)")
            #expect(SpectrumDeltaKind.resolve(dspLive: false, a: a, b: b) == .off, "\(a) vs \(b)")
            var mode = SpectrumMode.default
            mode.deltaA = a
            mode.deltaB = b
            #expect(mode.clamped().deltaA == a)
            #expect(mode.clamped().deltaB == b)
        }
        #expect(SpectrumDeltaKind.resolve(dspLive: true, a: .compare, b: .dsp) == .compare)
        #expect(SpectrumCopy.deltaHelp.contains("A minus B"))
        #expect(SpectrumCopy.deltaPaneHelp.contains("Two menus"))
        let full = SpectrumZoom.full.bounds(tapNyquist: 22_050, dspNyquist: 88_200, customLo: 0, customHi: 0)
        #expect(abs((full.lo) - 20) <= 0)
        #expect(abs((full.hi) - 88_200) <= 0)
        let bass = SpectrumZoom.bass.bounds(tapNyquist: 22_050, dspNyquist: 88_200, customLo: 0, customHi: 0)
        #expect(abs((bass.lo) - 20) <= 0)
        #expect(abs((bass.hi) - 250) <= 0)
        let low = SpectrumZoom.lowMid.bounds(tapNyquist: 22_050, dspNyquist: 88_200, customLo: 0, customHi: 0)
        #expect(abs((low.lo) - 250) <= 0)
        #expect(abs((low.hi) - 2_000) <= 0)
        let high = SpectrumZoom.highMid.bounds(tapNyquist: 22_050, dspNyquist: 88_200, customLo: 0, customHi: 0)
        #expect(abs((high.lo) - 2_000) <= 0)
        #expect(abs((high.hi) - 8_000) <= 0)
        let air = SpectrumZoom.air.bounds(tapNyquist: 22_050, dspNyquist: 88_200, customLo: 0, customHi: 0)
        #expect(abs((air.lo) - 8_000) <= 0)
        #expect(abs((air.hi) - 22_050) <= 0)
        let images = SpectrumZoom.images.bounds(tapNyquist: 22_050, dspNyquist: 88_200, customLo: 0, customHi: 0)
        #expect(abs((images.lo) - 22_050) <= 0)
        #expect(abs((images.hi) - 88_200) <= 0)
        let locked = SpectrumZoom.custom.bounds(tapNyquist: 22_050, dspNyquist: 88_200, customLo: 1_000, customHi: 3_000)
        #expect(abs((locked.lo) - 1_000) <= 0)
        #expect(abs((locked.hi) - 3_000) <= 0)
        let badCustom = SpectrumZoom.custom.bounds(tapNyquist: 22_050, dspNyquist: 88_200, customLo: .nan, customHi: 10)
        #expect(abs((badCustom.lo) - 20) <= 0)
        #expect(badCustom.hi > badCustom.lo)
        let noDSP = SpectrumZoom.images.bounds(tapNyquist: 22_050, dspNyquist: 0, customLo: 0, customHi: 0)
        #expect(noDSP.hi > noDSP.lo)
        for zoom in SpectrumZoom.allCases {
            #expect(!(zoom.pickerLabel.isEmpty))
            #expect(!(zoom.help.isEmpty))
            #expect(SpectrumZoom.clamped(zoom.rawValue) == zoom)
            let b = zoom.bounds(tapNyquist: 22_050, dspNyquist: 88_200, customLo: 400, customHi: 800)
            #expect(b.hi > b.lo, "\(zoom)")
        }
        var mode = SpectrumMode.default
        mode.zoom = .custom
        mode.zoomLoHz = .nan
        mode.zoomHiHz = -1
        let clamped = mode.clamped()
        #expect(clamped.zoomHiHz > clamped.zoomLoHz)
        let range = SpectrumMode.default.displayRange(tapNyquist: 22_050, dspNyquist: 88_200)
        #expect(abs((range.lo) - 20) <= 0)
        #expect(abs((range.hi) - 88_200) <= 0)
        #expect(SpectrumOverlayTrace.allCases == [.tap, .dsp, .shaped, .bypassHold, .tone, .soloDelta])
        #expect(Set(SpectrumOverlayTrace.allCases).count == SpectrumOverlayTrace.allCases.count)
        #expect(SpectrumOverlayTrace.default == .tap)
        #expect(!(SpectrumOverlayTrace.tap.drawsUnderPrimary))
        #expect(SpectrumOverlayTrace.dsp.drawsUnderPrimary)
        #expect(SpectrumOverlayTrace.shaped.drawsUnderPrimary)
        #expect(SpectrumOverlayTrace.bypassHold.drawsUnderPrimary)
        #expect(SpectrumOverlayTrace.tone.drawsUnderPrimary)
        #expect(SpectrumOverlayTrace.soloDelta.drawsUnderPrimary)
        #expect(SpectrumOverlayTrace.clamped("x") == .default)
        for trace in SpectrumOverlayTrace.allCases {
            #expect(!(trace.pickerLabel.isEmpty))
            #expect(!(trace.help.isEmpty))
            #expect(SpectrumOverlayTrace.clamped(trace.rawValue) == trace)
        }
    }

    @Test func defaultLegendShowsSourceAndHidesSolo() {
        let legend = SpectrumLegend.default
        #expect(legend.shows(.tap))
        #expect(legend.shows(.kernel))
        #expect(legend.shows(.nyquist))
        #expect(!(legend.shows(.dsp)))
        #expect(!(legend.shows(.shaped)))
        #expect(!(legend.shows(.bypassHold)))
        #expect(!(legend.shows(.tone)))
        #expect(!(legend.shows(.soloDelta)))
        #expect(!(legend.shows(.peak)))
        #expect(!(legend.shows(.underlay)))
    }
}
