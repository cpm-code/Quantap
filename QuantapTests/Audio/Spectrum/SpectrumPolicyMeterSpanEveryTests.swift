import Metal
@testable import Quantap
import Testing

extension SpectrumPolicyTests {
    @Test func meterSpanEveryBranch() {
        #expect(SpectrumDSPAlign.default == .firPeak)
        #expect(SpectrumDSPAlign.clamped("") == .default)
        #expect(SpectrumDSPAlign.clamped("TAPNOW") == .default)
        #expect(SpectrumDSPAlign.clamped("firPeak") == .firPeak)
        #expect(Set(SpectrumDSPAlign.allCases.map(\.rawValue)).count == SpectrumDSPAlign.allCases.count)
        #expect(!(SpectrumDSPAlign.tapNow.usesHoldFeed))
        #expect(SpectrumDSPAlign.firPeak.usesHoldFeed)
        #expect(SpectrumDSPAlign.tapLane(dspLive: false) == .tapNow)
        #expect(SpectrumDSPAlign.tapLane(dspLive: false, holdPublished: 99) == .tapNow)
        #expect(SpectrumDSPAlign.tapLane(dspLive: true, holdPublished: 0) == .tapNow)
        #expect(SpectrumDSPAlign.tapLane(dspLive: true, holdPublished: 1) == .firPeak)
        #expect(SpectrumLRebin.stride(0) == 1)
        #expect(SpectrumLRebin.stride(4) == 4)
        #expect(SpectrumLRebin.stride(32) == SpectrumLRebin.maxStride)
        #expect(SpectrumLRebin.sourceFrames(tapFFT: 32_768, stride: 4) == 131_072)
        #expect(SpectrumLRebin.tapPhase(peakIndex: 5, stride: 4) == 1)
        #expect(SpectrumLRebin.tapDelayFrames(peakIndex: 5, stride: 4) == 1)
        #expect(SpectrumLRebin.tapDelayFrames(peakIndex: 5, stride: 4, queuedTapFrames: 10) == 11)
        #expect(SpectrumLRebin.tapDelayFrames(peakIndex: 5, stride: 0, queuedTapFrames: 10) == 15)
        #expect(SpectrumLRebin.tapDelayFrames(peakIndex: -4, stride: 4, queuedTapFrames: 3) == 3)
        #expect(SpectrumLRebin.tapDelayFrames(peakIndex: 5, stride: 4, queuedTapFrames: -8) == 1)
        // Pipe cursor 16000 @ L=4 with delay 11 → Hold ends at 4000 − 11.
        #expect(SpectrumLRebin.holdEnd(pipeCursor: 16_000, stride: 4, tapDelayFrames: 11) == 3_989)
        #expect(SpectrumLRebin.holdEnd(pipeCursor: 100, stride: 4, tapDelayFrames: 50) == 0, "delay past pipe → clamp")
        #expect(SpectrumLRebin.holdEnd(pipeCursor: 8_000, stride: 8, tapDelayFrames: 0) == 1_000)
        #expect(SpectrumOverlayTrace.holdTitle == "Hold")
        #expect(SpectrumOverlayTrace.holdTitle == "Hold")
        #expect(SpectrumOverlayTrace.bypassHold.pickerLabel == "Hold")
        #expect(SpectrumOverlayTrace.bypassHold.pickerLabel == "Hold")
        func hopCursor(last: UInt64, seq: UInt64, hopFrames: Int) -> UInt64? {
            var out: UInt64 = 0
            guard quantap_spectrum_hop_cursor(last, seq, Int32(hopFrames), &out) != 0 else {
                return nil
            }
            return out
        }
        #expect(hopCursor(last: 0, seq: 50_000, hopFrames: 1_024) == 50_000)
        #expect(hopCursor(last: 50_000, seq: 60_000, hopFrames: 1_024) == 59_216)
        #expect(hopCursor(last: 59_216, seq: 59_500, hopFrames: 1_024) == nil)
        #expect(SpectrumDSPAlign.dspHopFrames(tapHop: 2_048, multiplier: 4) == 8_192)
        #expect(SpectrumDSPAlign.dspHopFrames(tapHop: 2_048, multiplier: 1) == 2_048)
        #expect(SpectrumDSPAlign.dspHopFrames(tapHop: 0, multiplier: 4) == 4)
        #expect(SpectrumDSPAlign.dspHopFrames(tapHop: 2_048, multiplier: 0) == 2_048)
        #expect(SpectrumDSPAlign.dspHopFrames(tapHop: -8, multiplier: -2) == 1)
        // Hold feed is Source-rate: its hop is the TAP hop, never tapHop / L.
        #expect(SpectrumDSPAlign.holdHopFrames(tapHop: 2_048) == 2_048)
        #expect(SpectrumDSPAlign.holdHopFrames(tapHop: 0) == 1)
        #expect(SpectrumDSPAlign.holdHopFrames(tapHop: -8) == 1)
        for L in [1, 2, 4, 8] {
            #expect(SpectrumDSPAlign.holdHopFrames(tapHop: 2_048) * L == SpectrumDSPAlign.dspHopFrames(tapHop: 2_048, multiplier: L), "Hold and DSP hops cover the same wall-clock at L=\(L)")
        }
        for align in SpectrumDSPAlign.allCases {
            #expect(!(align.help.isEmpty))
            #expect(SpectrumDSPAlign.clamped(align.persistName) == align)
            #expect(align.usesHoldFeed == (align == .firPeak))
        }
        #expect(SpectrumDSPAlign.tapNow.help.contains("IOProc"))
        #expect(SpectrumDSPAlign.firPeak.help.contains("Hold feed"))
        #expect(SpectrumPushWork.allCases == [.metersAndFFT, .fftOnly, .metersOnly])
        for work in SpectrumPushWork.allCases {
            #expect(work.runsMeters == (work != .fftOnly))
            #expect(work.runsFFT == (work != .metersOnly))
            #expect(SpectrumPushWork(rawValue: work.rawValue) == work)
        }
    }

    @Test func fFTFanoutIndependentHopsEveryBranch() {
        #expect(SpectrumFFTFanout.allCases == [.serial, .concurrent])
        #expect(SpectrumFFTFanout.default == .concurrent)
        #expect(SpectrumFFTFanout.plan(readyHops: 0) == .serial)
        #expect(SpectrumFFTFanout.plan(readyHops: 1) == .serial)
        #expect(SpectrumFFTFanout.plan(readyHops: 2) == .concurrent)
        #expect(SpectrumFFTFanout.plan(readyHops: 7) == .concurrent)
        #expect(SpectrumFFTFanout.plan(readyHops: -4) == .serial)
        #expect(!(SpectrumFFTFanout.serial.usesConcurrentPerform))
        #expect(SpectrumFFTFanout.concurrent.usesConcurrentPerform)
        #expect(SpectrumFFTFanout.clamped("") == .default)
        #expect(SpectrumFFTFanout.clamped("SERIAL") == .default)
        #expect(Set(SpectrumFFTFanout.allCases.map(\.rawValue)).count == SpectrumFFTFanout.allCases.count)
        for fanout in SpectrumFFTFanout.allCases {
            #expect(!(fanout.help.isEmpty))
            #expect(SpectrumFFTFanout.clamped(fanout.persistName) == fanout)
            #expect(fanout.usesConcurrentPerform == (fanout == .concurrent))
        }
        #expect(SpectrumFFTFanout.concurrent.help.contains("utility cores"))
        #expect(!(SpectrumFFTFanout.concurrent.help.contains("Never HAL")))
        #expect(SpectrumFFTFanout.workerCap(readyHops: 0) == 1)
        #expect(SpectrumFFTFanout.workerCap(readyHops: 1) == 1)
        #expect(SpectrumFFTFanout.workerCap(readyHops: 3) == 3)
        #expect(SpectrumFFTFanout.workerCap(readyHops: -1) == 1)
        #expect(SpectrumFFTFanout.workerCap(readyHops: 99) == SpectrumFFTJob.allCases.count)

        var serialOrder: [Int] = []
        SpectrumFFTFanout.serial.apply(count: 4) { serialOrder.append($0) }
        #expect(serialOrder == [0, 1, 2, 3])
        SpectrumFFTFanout.serial.apply(count: 0) { _ in Issue.record("serial zero must not hop") }
        SpectrumFFTFanout.serial.apply(count: -2) { _ in Issue.record("serial negative must not hop") }

        let lock = NSLock()
        var concurrentSeen = Set<Int>()
        SpectrumFFTFanout.concurrent.apply(count: SpectrumFFTJob.allCases.count) { i in
            lock.lock()
            concurrentSeen.insert(i)
            lock.unlock()
        }
        #expect(concurrentSeen == Set(0..<SpectrumFFTJob.allCases.count))
        concurrentSeen.removeAll()
        SpectrumFFTFanout.concurrent.apply(count: 0) { _ in
            lock.lock()
            concurrentSeen.insert(-1)
            lock.unlock()
        }
        #expect(concurrentSeen.isEmpty)

        var runSeen = Set<Int>()
        SpectrumFFTFanout.run(count: 1) { runSeen.insert($0) }
        #expect(runSeen == [0])
        runSeen.removeAll()
        SpectrumFFTFanout.run(count: 3) { i in
            lock.lock()
            runSeen.insert(i)
            lock.unlock()
        }
        #expect(runSeen == [0, 1, 2])
        SpectrumFFTFanout.run(count: 0) { _ in Issue.record("run zero must not hop") }

        #expect(SpectrumFFTJob.allCases == [.tap, .dsp, .shaped, .compare, .hold, .tone, .solo])
        #expect(SpectrumFFTJob.default == .tap)
        #expect(SpectrumFFTJob.clamped("") == .default)
        #expect(SpectrumFFTJob.clamped("TAP") == .default)
        #expect(Set(SpectrumFFTJob.allCases.map(\.rawValue)).count == SpectrumFFTJob.allCases.count)
        for job in SpectrumFFTJob.allCases {
            #expect(!(job.help.isEmpty))
            #expect(SpectrumFFTJob.clamped(job.persistName) == job)
        }
        #expect(SpectrumFFTJob.tap.help.contains("Source"))
        #expect(SpectrumFFTJob.dsp.help.contains("Interpolator"))
        #expect(SpectrumFFTJob.shaped.help.contains("quantizer"))
        #expect(SpectrumFFTJob.compare.help.contains("A/B"))
        #expect(SpectrumFFTJob.hold.help.contains("ZOH"))
        #expect(SpectrumFFTJob.tone.help.contains("PEQ"))
        #expect(SpectrumFFTJob.solo.help.contains("Hold"))
    }

    @Test func spectrumEnableEveryBranch() {
        #expect(SpectrumEnable.allCases == [.off, .on])
        #expect(SpectrumEnable.default == .off)
        #expect(SpectrumEnable.clamped("") == .default)
        #expect(SpectrumEnable.clamped("ON") == .default)
        #expect(SpectrumEnable.fromToggle(true) == .on)
        #expect(SpectrumEnable.fromToggle(false) == .off)
        #expect(Set(SpectrumEnable.allCases.map(\.persistName)).count == SpectrumEnable.allCases.count)
        for enable in SpectrumEnable.allCases {
            #expect(!(enable.pickerLabel.isEmpty))
            #expect(!(enable.help.isEmpty))
            #expect(SpectrumEnable.clamped(enable.persistName) == enable)
            #expect(enable.runsFFT == (enable == .on))
            #expect(enable.armsFeeds == enable.runsFFT)
            #expect(SpectrumEnable.fromToggle(enable.runsFFT) == enable)
        }
        #expect(SpectrumEnable.off.help.contains("zero FFT overhead"))
        #expect(SpectrumEnable.off.help.contains("level meters stay active"))
        #expect(SpectrumEnable.on.help.contains("120 Hz"))
        #expect(!(SpectrumEnable.off.runsFFT))
        #expect(SpectrumEnable.on.runsFFT)
    }

    @Test func spectrumPanelBadgeUsesConfirmedSnapshotNotRequestedEnable() {
        #expect(SpectrumPanelBadge.liveEnable(.silent) == .off)
        #expect(SpectrumPanelBadge.resolve(.silent) == nil)
        #expect(SpectrumPanelBadge.resolve(enable: .on, dspLive: false, title: "DSP Unshaped − Source") == nil)
        #expect(SpectrumPanelBadge.resolve(enable: .on, dspLive: true, title: "") == nil)
        #expect(SpectrumPanelBadge.resolve(enable: .off, dspLive: true, title: "DSP Unshaped − Source") == nil)

        var leftover = SpectrumChrome.silent
        leftover.dspLive = true
        leftover.deltaKind = .dspMinusTap
        leftover.deltaTitle = SpectrumDeltaKind.dspMinusTap.paneTitle
        #expect(SpectrumPanelBadge.liveEnable(leftover) == .on)
        #expect(SpectrumPanelBadge.resolve(leftover) == leftover.deltaTitle)

        leftover.dspLive = false
        leftover.deltaTitle = SpectrumDeltaKind.dspMinusTap.paneTitle
        leftover.deltaKind = .dspMinusTap
        #expect(SpectrumPanelBadge.liveEnable(leftover) == .off)
        #expect(SpectrumPanelBadge.resolve(leftover) == nil, "requested On cannot keep a leftover pair")

        leftover.dspLive = true
        leftover.deltaTitle = ""
        leftover.deltaKind = .off
        #expect(SpectrumPanelBadge.resolve(leftover) == nil)

        for kind in SpectrumDeltaKind.allCases {
            var chrome = SpectrumChrome.silent
            chrome.dspLive = true
            chrome.deltaKind = kind
            chrome.deltaTitle = kind.isLive ? kind.paneTitle : ""
            let got = SpectrumPanelBadge.resolve(chrome)
            if kind.isLive {
                #expect(got == kind.paneTitle, "\(kind)")
            } else {
                #expect(got == nil, "\(kind)")
            }
            chrome.dspLive = false
            #expect(SpectrumPanelBadge.liveEnable(chrome) == .off)
            #expect(SpectrumPanelBadge.resolve(chrome) == nil, "\(kind) off")
        }

        for a in SpectrumDeltaEnd.allCases {
            for b in SpectrumDeltaEnd.allCases {
                var chrome = SpectrumChrome.silent
                chrome.dspLive = true
                chrome.deltaKind = SpectrumDeltaKind.resolve(dspLive: true, a: a, b: b)
                chrome.deltaTitle = SpectrumDeltaEnd.title(a: a, b: b)
                let named = SpectrumPanelBadge.resolve(enable: .on, deltaKind: chrome.deltaKind)
                let hop = SpectrumPanelBadge.resolve(
                    enable: SpectrumPanelBadge.liveEnable(chrome),
                    dspLive: chrome.dspLive,
                    title: chrome.deltaTitle
                )
                #expect(SpectrumPanelBadge.resolve(chrome) == hop, "\(a) \(b)")
                if chrome.deltaKind.isLive {
                    #expect(named == chrome.deltaKind.paneTitle, "\(a) \(b)")
                    #expect(hop == chrome.deltaTitle, "\(a) \(b)")
                } else if chrome.deltaTitle.isEmpty {
                    #expect(hop == nil, "\(a) \(b)")
                } else {
                    #expect(hop == chrome.deltaTitle, "\(a) \(b) custom")
                }
                chrome.dspLive = false
                #expect(SpectrumPanelBadge.resolve(chrome) == nil, "\(a) \(b) not live")
            }
        }
    }

    @Test func slopePivotAndOctaveGain() {
        #expect(SpectrumSlope.allCases == [.none, .pink])
        #expect(SpectrumSlope.none.dbPerOctave == 0)
        #expect(SpectrumSlope.pink.dbPerOctave == 3)
        #expect(SpectrumSlope.pink.persistName == "pink")
        #expect(SpectrumSlope.default == .none)
        #expect(SpectrumSlope.clamped("pink") == .pink)
        #expect(SpectrumSlope.clamped("program") == .default, "4.5 dB/oct is gone")
        #expect(SpectrumSlope(rawValue: "span") == nil)
        #expect(SpectrumSlope.clamped("span") == .default)
        #expect(SpectrumSlope.clamped("SPAN") == .default)
        #expect(SpectrumSlope.clamped("4.5") == .default)
        #expect(SpectrumSlope.pink.pickerLabel == "3 dB/oct")
        #expect(SpectrumSlope.pink.help == "Pink. 3 dB/octave, pivot 1 kHz.")
        for slope in SpectrumSlope.allCases {
            #expect(!(slope.pickerLabel.isEmpty))
            #expect(!(slope.help.isEmpty))
            #expect(!(slope.help.contains("SPAN")), "\(slope.help)")
            #expect(!(slope.pickerLabel.contains("SPAN")), "\(slope.pickerLabel)")
        }
    }

    /// Flat magnitude through `quantap_spectrum_fft_kernel_prepare_paint` + `quantap_spectrum_fft_kernel_paint_db`.
    /// 1 kHz paints 0 dB. One octave is `dbPerOctave`. A computed bin below
    /// 1 Hz is rewritten to 1 Hz. A non-finite slope adds nothing. NaN and
    /// +∞ rates add nothing. A −∞ rate rewrites bins above DC to 1 Hz.
    func paintFlatMagnitude(
        kernel: OpaquePointer,
        bins: Int,
        sampleRate: Double,
        fftSize: Int,
        slopeDbPerOctave: Double,
        magnitude: Double = 1,
        floorDb: Double = SpectrumMode.floorDb
    ) -> [Float] {
        let mag = [Double](repeating: magnitude, count: bins)
        var db = [Float](repeating: 99, count: bins)
        quantap_spectrum_fft_kernel_prepare_paint(kernel, Int32(bins), sampleRate, Int32(fftSize), 0, slopeDbPerOctave)
        quantap_spectrum_fft_kernel_paint_db(kernel, mag, Int32(bins), floorDb, &db)
        return db
    }
}

extension SpectrumPolicyTests {
    @Test func holdZOHExpandEveryBranch() {
        var dest = [Float](repeating: 9, count: 16)
        var tap = [Float](repeating: 0, count: 8)
        tap[0] = 0.5
        tap[1] = -0.25
        tap[2] = 0.125
        tap[3] = -0.5
        let empty = dest.withUnsafeMutableBufferPointer { d -> Int in
            tap.withUnsafeBufferPointer { s in
                Int(quantap_spectrum_hold_expand(
                    s.baseAddress!, Int32(0), Int32(4),
                    d.baseAddress!, Int32(8)
                ))
            }
        }
        #expect(empty == 0)
        #expect(dest[0] == 9)
        let noCap = dest.withUnsafeMutableBufferPointer { d -> Int in
            tap.withUnsafeBufferPointer { s in
                Int(quantap_spectrum_hold_expand(
                    s.baseAddress!, Int32(2), Int32(4),
                    d.baseAddress!, Int32(0)
                ))
            }
        }
        #expect(noCap == 0)
        dest = [Float](repeating: 9, count: 16)
        let identity = dest.withUnsafeMutableBufferPointer { d -> Int in
            tap.withUnsafeBufferPointer { s in
                Int(quantap_spectrum_hold_expand(
                    s.baseAddress!, Int32(2), Int32(1),
                    d.baseAddress!, Int32(2)
                ))
            }
        }
        #expect(identity == 2)
        #expect(dest[0] == 0.5)
        #expect(dest[1] == -0.25)
        #expect(dest[2] == 0.125)
        #expect(dest[3] == -0.5)
        dest = [Float](repeating: 9, count: 16)
        let zeroL = dest.withUnsafeMutableBufferPointer { d -> Int in
            tap.withUnsafeBufferPointer { s in
                Int(quantap_spectrum_hold_expand(
                    s.baseAddress!, Int32(1), Int32(0),
                    d.baseAddress!, Int32(1)
                ))
            }
        }
        #expect(zeroL == 1)
        #expect(dest[0] == 0.5)
        dest = [Float](repeating: 9, count: 16)
        let negL = dest.withUnsafeMutableBufferPointer { d -> Int in
            tap.withUnsafeBufferPointer { s in
                Int(quantap_spectrum_hold_expand(
                    s.baseAddress!, Int32(1), Int32(-3),
                    d.baseAddress!, Int32(1)
                ))
            }
        }
        #expect(negL == 1)
        dest = [Float](repeating: 9, count: 16)
        let zoh = dest.withUnsafeMutableBufferPointer { d -> Int in
            tap.withUnsafeBufferPointer { s in
                Int(quantap_spectrum_hold_expand(
                    s.baseAddress!, Int32(2), Int32(4),
                    d.baseAddress!, Int32(8)
                ))
            }
        }
        #expect(zoh == 8)
        for i in 0..<4 {
            #expect(dest[i * 2] == 0.5, "copy \(i)")
            #expect(dest[i * 2 + 1] == -0.25, "copy \(i)")
        }
        for i in 4..<8 {
            #expect(dest[i * 2] == 0.125, "copy \(i)")
            #expect(dest[i * 2 + 1] == -0.5, "copy \(i)")
        }
        dest = [Float](repeating: 9, count: 16)
        let partial = dest.withUnsafeMutableBufferPointer { d -> Int in
            tap.withUnsafeBufferPointer { s in
                Int(quantap_spectrum_hold_expand(
                    s.baseAddress!, Int32(2), Int32(4),
                    d.baseAddress!, Int32(5)
                ))
            }
        }
        #expect(partial == 5)
        #expect(dest[8] == 0.125)
        #expect(dest[9] == -0.5)
        #expect(dest[10] == 9)
        #expect(abs(quantap_spectrum_hold_dsp_sample_rate(StreamFormat.cdRate, Int32(4), StreamFormat.isLiveRate(StreamFormat.cdRate) ? 1 : 0) - 176_400) <= 0)
        #expect(abs(quantap_spectrum_hold_dsp_sample_rate(StreamFormat.dvdRate, Int32(0), StreamFormat.isLiveRate(StreamFormat.dvdRate) ? 1 : 0) - (StreamFormat.dvdRate)) <= 0)
        #expect(abs(quantap_spectrum_hold_dsp_sample_rate(StreamFormat.dvdRate, Int32(-1), StreamFormat.isLiveRate(StreamFormat.dvdRate) ? 1 : 0) - (StreamFormat.dvdRate)) <= 0)
        #expect(abs(quantap_spectrum_hold_dsp_sample_rate(.nan, Int32(4), StreamFormat.isLiveRate(.nan) ? 1 : 0) - 0) <= 0)
        #expect(abs(quantap_spectrum_hold_dsp_sample_rate(100, Int32(4), StreamFormat.isLiveRate(100) ? 1 : 0) - 0) <= 0)
        #expect(abs(quantap_spectrum_hold_dsp_sample_rate(0, Int32(4), StreamFormat.isLiveRate(0) ? 1 : 0) - 0) <= 0)
        #expect(Int(quantap_spectrum_hold_tap_frames_for_fft(Int32(8_192), Int32(4))) == 2_048)
        #expect(Int(quantap_spectrum_hold_tap_frames_for_fft(Int32(8_192), Int32(0))) == 8_192)
        #expect(Int(quantap_spectrum_hold_tap_frames_for_fft(Int32(0), Int32(4))) == 0)
        #expect(Int(quantap_spectrum_hold_tap_frames_for_fft(Int32(1), Int32(4))) == 1)
        #expect(Int(quantap_spectrum_hold_tap_frames_for_fft(Int32(-8), Int32(4))) == 0)
    }

    @Test func modeClampAndCopy() {
        var mode = SpectrumMode.default
        #expect(mode.slope == SpectrumSlope.none)
        #expect(!(mode.hold))
        mode.hold = true
        #expect(mode.clamped().hold == true)
        #expect(!(SpectrumCopy.panelTitle.isEmpty))
        #expect(!(SpectrumCopy.holdHelp.isEmpty))
        #expect(!(SpectrumCopy.resetHelp.isEmpty))
        #expect(SpectrumCopy.tallHelp == "Hide the pickers and meters so the plot is taller. Spectrum stays as configured. Click again to show them.")
        // Tall's own toggle swaps icon and title so the way back is always labelled.
        #expect(SpectrumCopy.tallToggle(on: false).symbol == "arrow.up.left.and.arrow.down.right")
        #expect(SpectrumCopy.tallToggle(on: false).title == "Expand plot")
        #expect(SpectrumCopy.tallToggle(on: true).symbol == "arrow.down.right.and.arrow.up.left")
        #expect(SpectrumCopy.tallToggle(on: true).title == "Show controls")
        #expect(SpectrumCopy.csvHelp.contains("every shown trace"))
        #expect(SpectrumCopy.csvHelp.contains("Source lane"))
        #expect(!(SpectrumCopy.csvHelp.contains("the live trace")))
        #expect(!(SpectrumCopy.pngHelp.isEmpty))
        #expect(!(SpectrumCopy.cursorHelp.isEmpty))
        #expect(!(SpectrumCopy.nyquistHelp.isEmpty))
        #expect(!(SpectrumCopy.deltaHelp.isEmpty))
        #expect(!(SpectrumCopy.zoomHelp.isEmpty))
        #expect(!(SpectrumCopy.overlayHelp.isEmpty))
        #expect(!(SpectrumCopy.kernelHelp.isEmpty))
        #expect(!(SpectrumCopy.deltaPaneHelp.isEmpty))
        #expect(SpectrumCopy.noteLabel(440) == "A4")
        #expect(SpectrumCopy.noteLabel(880) == "A5")
        #expect(SpectrumCopy.noteLabel(261.626) == "C4")
        #expect(SpectrumCopy.noteLabel(0) == "—")
        #expect(SpectrumCopy.noteLabel(.nan) == "—")
        #expect(SpectrumCopy.noteLabel(0.001) == "—")
        #expect(SpectrumCopy.dbLabel(-.infinity) == "−∞")
        #expect(SpectrumCopy.dbLabel(SpectrumMode.floorDb) == "−∞")
        #expect(SpectrumCopy.dbLabel(0) == "0.0")
        #expect(SpectrumCopy.hzLabel(1_000) == "1k")
        #expect(SpectrumCopy.hzLabel(1_500) == "1.5k")
        #expect(SpectrumCopy.hzLabel(10_000) == "10k")
        #expect(SpectrumCopy.hzLabel(40_000) == "40k")
        #expect(SpectrumCopy.hzLabel(200) == "200")
        #expect(SpectrumCopy.hzLabel(20) == "20.0")
        #expect(SpectrumCopy.hzLabel(0) == "—")
        #expect(SpectrumCopy.hzLabel(.nan) == "—")
        #expect(SpectrumCopy.dbLabel(.nan) == "−∞")
        #expect(SpectrumCopy.dbLabel(-3, digits: 0) == "-3")
        // Analyser axis / grid marks: exact dB, never −∞ / never round −96.33 → −96.
        #expect(SpectrumCopy.plotAxisDbLabel(SpectrumBitFloor.levelDb16) == "−96.33")
        #expect(SpectrumCopy.plotAxisDbLabel(-96.33) == "−96.33")
        #expect(SpectrumCopy.plotAxisDbLabel(SpectrumBitFloor.levelDb24) == "−144.49")
        #expect(SpectrumCopy.plotAxisDbLabel(-144.49) == "−144.49")
        #expect(SpectrumCopy.plotAxisDbLabel(-110) == "−110")
        #expect(SpectrumCopy.plotAxisDbLabel(0) == "0")
        #expect(SpectrumCopy.plotAxisDbLabel(-30) == "−30")
        #expect(SpectrumCopy.plotAxisDbLabel(-90.5) == "−90.50")
        #expect(SpectrumCopy.plotAxisDbLabel(.nan) == "—")
        #expect(SpectrumCopy.plotAxisDbLabel(-.infinity) == "—")
        #expect(SpectrumCopy.plotAxisDbLabel(.infinity) == "—")
        #expect(!(SpectrumCopy.plotAxisDbLabel(-144.49).contains("∞")))
        #expect(!(SpectrumCopy.plotAxisDbLabel(-96.33).contains("96.0")))
        #expect(SpectrumCopy.plotAxisDbLabel(-96.33) != SpectrumCopy.dbLabel(-96.33, digits: 0))
        #expect(SpectrumCopy.dbLabel(-144.49, digits: 0) == "−∞", "meter silence clamp still hits ≤ −120")
        #expect(SpectrumCopy.plotAxisDbLabel(-144.49) != "−∞", "plot axis must not reuse the meter −∞ clamp")
    }
}
