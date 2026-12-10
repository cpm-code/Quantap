import Metal
@testable import Quantap
import XCTest

extension SpectrumPolicyTests {
    func testMeterSpanEveryBranch() {
        XCTAssertEqual(SpectrumDSPAlign.default, .firPeak)
        XCTAssertEqual(SpectrumDSPAlign.clamped(""), .default)
        XCTAssertEqual(SpectrumDSPAlign.clamped("TAPNOW"), .default)
        XCTAssertEqual(SpectrumDSPAlign.clamped("firPeak"), .firPeak)
        XCTAssertEqual(Set(SpectrumDSPAlign.allCases.map(\.rawValue)).count, SpectrumDSPAlign.allCases.count)
        XCTAssertFalse(SpectrumDSPAlign.tapNow.usesHoldFeed)
        XCTAssertTrue(SpectrumDSPAlign.firPeak.usesHoldFeed)
        XCTAssertEqual(SpectrumDSPAlign.tapLane(dspLive: false), .tapNow)
        XCTAssertEqual(SpectrumDSPAlign.tapLane(dspLive: false, holdPublished: 99), .tapNow)
        XCTAssertEqual(SpectrumDSPAlign.tapLane(dspLive: true, holdPublished: 0), .tapNow)
        XCTAssertEqual(SpectrumDSPAlign.tapLane(dspLive: true, holdPublished: 1), .firPeak)
        XCTAssertEqual(SpectrumLRebin.stride(0), 1)
        XCTAssertEqual(SpectrumLRebin.stride(4), 4)
        XCTAssertEqual(SpectrumLRebin.stride(32), SpectrumLRebin.maxStride)
        XCTAssertEqual(SpectrumLRebin.sourceFrames(tapFFT: 32_768, stride: 4), 131_072)
        XCTAssertEqual(SpectrumLRebin.tapPhase(peakIndex: 5, stride: 4), 1)
        XCTAssertEqual(SpectrumLRebin.tapDelayFrames(peakIndex: 5, stride: 4), 1)
        XCTAssertEqual(SpectrumLRebin.tapDelayFrames(peakIndex: 5, stride: 4, queuedTapFrames: 10), 11)
        XCTAssertEqual(SpectrumLRebin.tapDelayFrames(peakIndex: 5, stride: 0, queuedTapFrames: 10), 15)
        XCTAssertEqual(SpectrumLRebin.tapDelayFrames(peakIndex: -4, stride: 4, queuedTapFrames: 3), 3)
        XCTAssertEqual(SpectrumLRebin.tapDelayFrames(peakIndex: 5, stride: 4, queuedTapFrames: -8), 1)
        // Pipe cursor 16000 @ L=4 with delay 11 → Hold ends at 4000 − 11.
        XCTAssertEqual(SpectrumLRebin.holdEnd(pipeCursor: 16_000, stride: 4, tapDelayFrames: 11), 3_989)
        XCTAssertEqual(SpectrumLRebin.holdEnd(pipeCursor: 100, stride: 4, tapDelayFrames: 50), 0, "delay past pipe → clamp")
        XCTAssertEqual(SpectrumLRebin.holdEnd(pipeCursor: 8_000, stride: 8, tapDelayFrames: 0), 1_000)
        XCTAssertEqual(SpectrumOverlayTrace.holdTitle, "Hold")
        XCTAssertEqual(SpectrumOverlayTrace.holdTitle, "Hold")
        XCTAssertEqual(SpectrumOverlayTrace.bypassHold.pickerLabel, "Hold")
        XCTAssertEqual(SpectrumOverlayTrace.bypassHold.pickerLabel, "Hold")
        func hopCursor(last: UInt64, seq: UInt64, hopFrames: Int) -> UInt64? {
            var out: UInt64 = 0
            guard quantap_spectrum_hop_cursor(last, seq, Int32(hopFrames), &out) != 0 else {
                return nil
            }
            return out
        }
        XCTAssertEqual(hopCursor(last: 0, seq: 50_000, hopFrames: 1_024), 50_000)
        XCTAssertEqual(hopCursor(last: 50_000, seq: 60_000, hopFrames: 1_024), 59_216)
        XCTAssertNil(hopCursor(last: 59_216, seq: 59_500, hopFrames: 1_024))
        XCTAssertEqual(SpectrumDSPAlign.dspHopFrames(tapHop: 2_048, multiplier: 4), 8_192)
        XCTAssertEqual(SpectrumDSPAlign.dspHopFrames(tapHop: 2_048, multiplier: 1), 2_048)
        XCTAssertEqual(SpectrumDSPAlign.dspHopFrames(tapHop: 0, multiplier: 4), 4)
        XCTAssertEqual(SpectrumDSPAlign.dspHopFrames(tapHop: 2_048, multiplier: 0), 2_048)
        XCTAssertEqual(SpectrumDSPAlign.dspHopFrames(tapHop: -8, multiplier: -2), 1)
        // Hold feed is Source-rate: its hop is the TAP hop, never tapHop / L.
        XCTAssertEqual(SpectrumDSPAlign.holdHopFrames(tapHop: 2_048), 2_048)
        XCTAssertEqual(SpectrumDSPAlign.holdHopFrames(tapHop: 0), 1)
        XCTAssertEqual(SpectrumDSPAlign.holdHopFrames(tapHop: -8), 1)
        for L in [1, 2, 4, 8] {
            XCTAssertEqual(
                SpectrumDSPAlign.holdHopFrames(tapHop: 2_048) * L,
                SpectrumDSPAlign.dspHopFrames(tapHop: 2_048, multiplier: L),
                "Hold and DSP hops cover the same wall-clock at L=\(L)"
            )
        }
        for align in SpectrumDSPAlign.allCases {
            XCTAssertFalse(align.help.isEmpty)
            XCTAssertEqual(SpectrumDSPAlign.clamped(align.persistName), align)
            XCTAssertEqual(align.usesHoldFeed, align == .firPeak)
        }
        XCTAssertTrue(SpectrumDSPAlign.tapNow.help.contains("IOProc"))
        XCTAssertTrue(SpectrumDSPAlign.firPeak.help.contains("Hold feed"))
        XCTAssertEqual(SpectrumPushWork.allCases, [.metersAndFFT, .fftOnly, .metersOnly])
        for work in SpectrumPushWork.allCases {
            XCTAssertEqual(work.runsMeters, work != .fftOnly)
            XCTAssertEqual(work.runsFFT, work != .metersOnly)
            XCTAssertEqual(SpectrumPushWork(rawValue: work.rawValue), work)
        }
    }

    func testFFTFanoutIndependentHopsEveryBranch() {
        XCTAssertEqual(SpectrumFFTFanout.allCases, [.serial, .concurrent])
        XCTAssertEqual(SpectrumFFTFanout.default, .concurrent)
        XCTAssertEqual(SpectrumFFTFanout.plan(readyHops: 0), .serial)
        XCTAssertEqual(SpectrumFFTFanout.plan(readyHops: 1), .serial)
        XCTAssertEqual(SpectrumFFTFanout.plan(readyHops: 2), .concurrent)
        XCTAssertEqual(SpectrumFFTFanout.plan(readyHops: 7), .concurrent)
        XCTAssertEqual(SpectrumFFTFanout.plan(readyHops: -4), .serial)
        XCTAssertFalse(SpectrumFFTFanout.serial.usesConcurrentPerform)
        XCTAssertTrue(SpectrumFFTFanout.concurrent.usesConcurrentPerform)
        XCTAssertEqual(SpectrumFFTFanout.clamped(""), .default)
        XCTAssertEqual(SpectrumFFTFanout.clamped("SERIAL"), .default)
        XCTAssertEqual(Set(SpectrumFFTFanout.allCases.map(\.rawValue)).count, SpectrumFFTFanout.allCases.count)
        for fanout in SpectrumFFTFanout.allCases {
            XCTAssertFalse(fanout.help.isEmpty)
            XCTAssertEqual(SpectrumFFTFanout.clamped(fanout.persistName), fanout)
            XCTAssertEqual(fanout.usesConcurrentPerform, fanout == .concurrent)
        }
        XCTAssertTrue(SpectrumFFTFanout.concurrent.help.contains("utility cores"))
        XCTAssertFalse(SpectrumFFTFanout.concurrent.help.contains("Never HAL"))
        XCTAssertEqual(SpectrumFFTFanout.workerCap(readyHops: 0), 1)
        XCTAssertEqual(SpectrumFFTFanout.workerCap(readyHops: 1), 1)
        XCTAssertEqual(SpectrumFFTFanout.workerCap(readyHops: 3), 3)
        XCTAssertEqual(SpectrumFFTFanout.workerCap(readyHops: -1), 1)
        XCTAssertEqual(SpectrumFFTFanout.workerCap(readyHops: 99), SpectrumFFTJob.allCases.count)

        var serialOrder: [Int] = []
        SpectrumFFTFanout.serial.apply(count: 4) { serialOrder.append($0) }
        XCTAssertEqual(serialOrder, [0, 1, 2, 3])
        SpectrumFFTFanout.serial.apply(count: 0) { _ in XCTFail("serial zero must not hop") }
        SpectrumFFTFanout.serial.apply(count: -2) { _ in XCTFail("serial negative must not hop") }

        let lock = NSLock()
        var concurrentSeen = Set<Int>()
        SpectrumFFTFanout.concurrent.apply(count: SpectrumFFTJob.allCases.count) { i in
            lock.lock()
            concurrentSeen.insert(i)
            lock.unlock()
        }
        XCTAssertEqual(concurrentSeen, Set(0..<SpectrumFFTJob.allCases.count))
        concurrentSeen.removeAll()
        SpectrumFFTFanout.concurrent.apply(count: 0) { _ in
            lock.lock()
            concurrentSeen.insert(-1)
            lock.unlock()
        }
        XCTAssertTrue(concurrentSeen.isEmpty)

        var runSeen = Set<Int>()
        SpectrumFFTFanout.run(count: 1) { runSeen.insert($0) }
        XCTAssertEqual(runSeen, [0])
        runSeen.removeAll()
        SpectrumFFTFanout.run(count: 3) { i in
            lock.lock()
            runSeen.insert(i)
            lock.unlock()
        }
        XCTAssertEqual(runSeen, [0, 1, 2])
        SpectrumFFTFanout.run(count: 0) { _ in XCTFail("run zero must not hop") }

        XCTAssertEqual(SpectrumFFTJob.allCases, [.tap, .dsp, .shaped, .compare, .hold, .tone, .solo])
        XCTAssertEqual(SpectrumFFTJob.default, .tap)
        XCTAssertEqual(SpectrumFFTJob.clamped(""), .default)
        XCTAssertEqual(SpectrumFFTJob.clamped("TAP"), .default)
        XCTAssertEqual(Set(SpectrumFFTJob.allCases.map(\.rawValue)).count, SpectrumFFTJob.allCases.count)
        for job in SpectrumFFTJob.allCases {
            XCTAssertFalse(job.help.isEmpty)
            XCTAssertEqual(SpectrumFFTJob.clamped(job.persistName), job)
        }
        XCTAssertTrue(SpectrumFFTJob.tap.help.contains("Source"))
        XCTAssertTrue(SpectrumFFTJob.dsp.help.contains("Interpolator"))
        XCTAssertTrue(SpectrumFFTJob.shaped.help.contains("quantizer"))
        XCTAssertTrue(SpectrumFFTJob.compare.help.contains("A/B"))
        XCTAssertTrue(SpectrumFFTJob.hold.help.contains("ZOH"))
        XCTAssertTrue(SpectrumFFTJob.tone.help.contains("PEQ"))
        XCTAssertTrue(SpectrumFFTJob.solo.help.contains("Hold"))
    }

    func testSpectrumEnableEveryBranch() {
        XCTAssertEqual(SpectrumEnable.allCases, [.off, .on])
        XCTAssertEqual(SpectrumEnable.default, .off)
        XCTAssertEqual(SpectrumEnable.clamped(""), .default)
        XCTAssertEqual(SpectrumEnable.clamped("ON"), .default)
        XCTAssertEqual(SpectrumEnable.fromToggle(true), .on)
        XCTAssertEqual(SpectrumEnable.fromToggle(false), .off)
        XCTAssertEqual(Set(SpectrumEnable.allCases.map(\.persistName)).count, SpectrumEnable.allCases.count)
        for enable in SpectrumEnable.allCases {
            XCTAssertFalse(enable.pickerLabel.isEmpty)
            XCTAssertFalse(enable.help.isEmpty)
            XCTAssertEqual(SpectrumEnable.clamped(enable.persistName), enable)
            XCTAssertEqual(enable.runsFFT, enable == .on)
            XCTAssertEqual(enable.armsFeeds, enable.runsFFT)
            XCTAssertEqual(SpectrumEnable.fromToggle(enable.runsFFT), enable)
        }
        XCTAssertTrue(SpectrumEnable.off.help.contains("No Source copies"))
        XCTAssertTrue(SpectrumEnable.off.help.contains("Source meters"))
        XCTAssertTrue(SpectrumEnable.on.help.contains("120 Hz"))
        XCTAssertFalse(SpectrumEnable.off.runsFFT)
        XCTAssertTrue(SpectrumEnable.on.runsFFT)
    }

    func testSpectrumPanelBadgeUsesConfirmedSnapshotNotRequestedEnable() {
        XCTAssertEqual(SpectrumPanelBadge.liveEnable(.silent), .off)
        XCTAssertNil(SpectrumPanelBadge.resolve(.silent))
        XCTAssertNil(SpectrumPanelBadge.resolve(enable: .on, dspLive: false, title: "DSP Unshaped − Source"))
        XCTAssertNil(SpectrumPanelBadge.resolve(enable: .on, dspLive: true, title: ""))
        XCTAssertNil(SpectrumPanelBadge.resolve(enable: .off, dspLive: true, title: "DSP Unshaped − Source"))

        var leftover = SpectrumChrome.silent
        leftover.dspLive = true
        leftover.deltaKind = .dspMinusTap
        leftover.deltaTitle = SpectrumDeltaKind.dspMinusTap.paneTitle
        XCTAssertEqual(SpectrumPanelBadge.liveEnable(leftover), .on)
        XCTAssertEqual(SpectrumPanelBadge.resolve(leftover), leftover.deltaTitle)

        leftover.dspLive = false
        leftover.deltaTitle = SpectrumDeltaKind.dspMinusTap.paneTitle
        leftover.deltaKind = .dspMinusTap
        XCTAssertEqual(SpectrumPanelBadge.liveEnable(leftover), .off)
        XCTAssertNil(SpectrumPanelBadge.resolve(leftover), "requested On cannot keep a leftover pair")

        leftover.dspLive = true
        leftover.deltaTitle = ""
        leftover.deltaKind = .off
        XCTAssertNil(SpectrumPanelBadge.resolve(leftover))

        for kind in SpectrumDeltaKind.allCases {
            var chrome = SpectrumChrome.silent
            chrome.dspLive = true
            chrome.deltaKind = kind
            chrome.deltaTitle = kind.isLive ? kind.paneTitle : ""
            let got = SpectrumPanelBadge.resolve(chrome)
            if kind.isLive {
                XCTAssertEqual(got, kind.paneTitle, "\(kind)")
            } else {
                XCTAssertNil(got, "\(kind)")
            }
            chrome.dspLive = false
            XCTAssertEqual(SpectrumPanelBadge.liveEnable(chrome), .off)
            XCTAssertNil(SpectrumPanelBadge.resolve(chrome), "\(kind) off")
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
                XCTAssertEqual(SpectrumPanelBadge.resolve(chrome), hop, "\(a) \(b)")
                if chrome.deltaKind.isLive {
                    XCTAssertEqual(named, chrome.deltaKind.paneTitle, "\(a) \(b)")
                    XCTAssertEqual(hop, chrome.deltaTitle, "\(a) \(b)")
                } else if chrome.deltaTitle.isEmpty {
                    XCTAssertNil(hop, "\(a) \(b)")
                } else {
                    XCTAssertEqual(hop, chrome.deltaTitle, "\(a) \(b) custom")
                }
                chrome.dspLive = false
                XCTAssertNil(SpectrumPanelBadge.resolve(chrome), "\(a) \(b) not live")
            }
        }
    }

    func testSlopePivotAndOctaveGain() {
        XCTAssertEqual(SpectrumSlope.allCases, [.none, .pink])
        XCTAssertEqual(SpectrumSlope.none.dbPerOctave, 0)
        XCTAssertEqual(SpectrumSlope.pink.dbPerOctave, 3)
        XCTAssertEqual(SpectrumSlope.pink.persistName, "pink")
        XCTAssertEqual(SpectrumSlope.default, .none)
        XCTAssertEqual(SpectrumSlope.clamped("pink"), .pink)
        XCTAssertEqual(SpectrumSlope.clamped("program"), .default, "4.5 dB/oct is gone")
        XCTAssertNil(SpectrumSlope(rawValue: "span"))
        XCTAssertEqual(SpectrumSlope.clamped("span"), .default)
        XCTAssertEqual(SpectrumSlope.clamped("SPAN"), .default)
        XCTAssertEqual(SpectrumSlope.clamped("4.5"), .default)
        XCTAssertEqual(SpectrumSlope.pink.pickerLabel, "3 dB/oct")
        XCTAssertEqual(SpectrumSlope.pink.help, "Pink. 3 dB/octave, pivot 1 kHz.")
        for slope in SpectrumSlope.allCases {
            XCTAssertFalse(slope.pickerLabel.isEmpty)
            XCTAssertFalse(slope.help.isEmpty)
            XCTAssertFalse(slope.help.contains("SPAN"), slope.help)
            XCTAssertFalse(slope.pickerLabel.contains("SPAN"), slope.pickerLabel)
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
    func testHoldZOHExpandEveryBranch() {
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
        XCTAssertEqual(empty, 0)
        XCTAssertEqual(dest[0], 9)
        let noCap = dest.withUnsafeMutableBufferPointer { d -> Int in
            tap.withUnsafeBufferPointer { s in
                Int(quantap_spectrum_hold_expand(
                    s.baseAddress!, Int32(2), Int32(4),
                    d.baseAddress!, Int32(0)
                ))
            }
        }
        XCTAssertEqual(noCap, 0)
        dest = [Float](repeating: 9, count: 16)
        let identity = dest.withUnsafeMutableBufferPointer { d -> Int in
            tap.withUnsafeBufferPointer { s in
                Int(quantap_spectrum_hold_expand(
                    s.baseAddress!, Int32(2), Int32(1),
                    d.baseAddress!, Int32(2)
                ))
            }
        }
        XCTAssertEqual(identity, 2)
        XCTAssertEqual(dest[0], 0.5)
        XCTAssertEqual(dest[1], -0.25)
        XCTAssertEqual(dest[2], 0.125)
        XCTAssertEqual(dest[3], -0.5)
        dest = [Float](repeating: 9, count: 16)
        let zeroL = dest.withUnsafeMutableBufferPointer { d -> Int in
            tap.withUnsafeBufferPointer { s in
                Int(quantap_spectrum_hold_expand(
                    s.baseAddress!, Int32(1), Int32(0),
                    d.baseAddress!, Int32(1)
                ))
            }
        }
        XCTAssertEqual(zeroL, 1)
        XCTAssertEqual(dest[0], 0.5)
        dest = [Float](repeating: 9, count: 16)
        let negL = dest.withUnsafeMutableBufferPointer { d -> Int in
            tap.withUnsafeBufferPointer { s in
                Int(quantap_spectrum_hold_expand(
                    s.baseAddress!, Int32(1), Int32(-3),
                    d.baseAddress!, Int32(1)
                ))
            }
        }
        XCTAssertEqual(negL, 1)
        dest = [Float](repeating: 9, count: 16)
        let zoh = dest.withUnsafeMutableBufferPointer { d -> Int in
            tap.withUnsafeBufferPointer { s in
                Int(quantap_spectrum_hold_expand(
                    s.baseAddress!, Int32(2), Int32(4),
                    d.baseAddress!, Int32(8)
                ))
            }
        }
        XCTAssertEqual(zoh, 8)
        for i in 0..<4 {
            XCTAssertEqual(dest[i * 2], 0.5, "copy \(i)")
            XCTAssertEqual(dest[i * 2 + 1], -0.25, "copy \(i)")
        }
        for i in 4..<8 {
            XCTAssertEqual(dest[i * 2], 0.125, "copy \(i)")
            XCTAssertEqual(dest[i * 2 + 1], -0.5, "copy \(i)")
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
        XCTAssertEqual(partial, 5)
        XCTAssertEqual(dest[8], 0.125)
        XCTAssertEqual(dest[9], -0.5)
        XCTAssertEqual(dest[10], 9)
        XCTAssertEqual(quantap_spectrum_hold_dsp_sample_rate(StreamFormat.cdRate, Int32(4), StreamFormat.isLiveRate(StreamFormat.cdRate) ? 1 : 0), 176_400, accuracy: 0)
        XCTAssertEqual(quantap_spectrum_hold_dsp_sample_rate(StreamFormat.dvdRate, Int32(0), StreamFormat.isLiveRate(StreamFormat.dvdRate) ? 1 : 0), StreamFormat.dvdRate, accuracy: 0)
        XCTAssertEqual(quantap_spectrum_hold_dsp_sample_rate(StreamFormat.dvdRate, Int32(-1), StreamFormat.isLiveRate(StreamFormat.dvdRate) ? 1 : 0), StreamFormat.dvdRate, accuracy: 0)
        XCTAssertEqual(quantap_spectrum_hold_dsp_sample_rate(.nan, Int32(4), StreamFormat.isLiveRate(.nan) ? 1 : 0), 0, accuracy: 0)
        XCTAssertEqual(quantap_spectrum_hold_dsp_sample_rate(100, Int32(4), StreamFormat.isLiveRate(100) ? 1 : 0), 0, accuracy: 0)
        XCTAssertEqual(quantap_spectrum_hold_dsp_sample_rate(0, Int32(4), StreamFormat.isLiveRate(0) ? 1 : 0), 0, accuracy: 0)
        XCTAssertEqual(Int(quantap_spectrum_hold_tap_frames_for_fft(Int32(8_192), Int32(4))), 2_048)
        XCTAssertEqual(Int(quantap_spectrum_hold_tap_frames_for_fft(Int32(8_192), Int32(0))), 8_192)
        XCTAssertEqual(Int(quantap_spectrum_hold_tap_frames_for_fft(Int32(0), Int32(4))), 0)
        XCTAssertEqual(Int(quantap_spectrum_hold_tap_frames_for_fft(Int32(1), Int32(4))), 1)
        XCTAssertEqual(Int(quantap_spectrum_hold_tap_frames_for_fft(Int32(-8), Int32(4))), 0)
    }

    func testModeClampAndCopy() {
        var mode = SpectrumMode.default
        XCTAssertEqual(mode.slope, SpectrumSlope.none)
        XCTAssertFalse(mode.hold)
        mode.hold = true
        XCTAssertEqual(mode.clamped().hold, true)
        XCTAssertFalse(SpectrumCopy.panelTitle.isEmpty)
        XCTAssertFalse(SpectrumCopy.holdHelp.isEmpty)
        XCTAssertFalse(SpectrumCopy.resetHelp.isEmpty)
        XCTAssertEqual(
            SpectrumCopy.tallHelp,
            "Hide the pickers and meters so the plot is taller. Spectrum stays as configured. Click again to show them."
        )
        // Tall's own toggle swaps icon and title so the way back is always labelled.
        XCTAssertEqual(SpectrumCopy.tallToggle(on: false).symbol, "arrow.up.left.and.arrow.down.right")
        XCTAssertEqual(SpectrumCopy.tallToggle(on: false).title, "Expand plot")
        XCTAssertEqual(SpectrumCopy.tallToggle(on: true).symbol, "arrow.down.right.and.arrow.up.left")
        XCTAssertEqual(SpectrumCopy.tallToggle(on: true).title, "Show controls")
        XCTAssertTrue(SpectrumCopy.csvHelp.contains("every shown trace"))
        XCTAssertTrue(SpectrumCopy.csvHelp.contains("Source lane"))
        XCTAssertFalse(SpectrumCopy.csvHelp.contains("the live trace"))
        XCTAssertFalse(SpectrumCopy.pngHelp.isEmpty)
        XCTAssertFalse(SpectrumCopy.cursorHelp.isEmpty)
        XCTAssertFalse(SpectrumCopy.nyquistHelp.isEmpty)
        XCTAssertFalse(SpectrumCopy.deltaHelp.isEmpty)
        XCTAssertFalse(SpectrumCopy.zoomHelp.isEmpty)
        XCTAssertFalse(SpectrumCopy.overlayHelp.isEmpty)
        XCTAssertFalse(SpectrumCopy.kernelHelp.isEmpty)
        XCTAssertFalse(SpectrumCopy.deltaPaneHelp.isEmpty)
        XCTAssertEqual(SpectrumCopy.noteLabel(440), "A4")
        XCTAssertEqual(SpectrumCopy.noteLabel(880), "A5")
        XCTAssertEqual(SpectrumCopy.noteLabel(261.626), "C4")
        XCTAssertEqual(SpectrumCopy.noteLabel(0), "—")
        XCTAssertEqual(SpectrumCopy.noteLabel(.nan), "—")
        XCTAssertEqual(SpectrumCopy.noteLabel(0.001), "—")
        XCTAssertEqual(SpectrumCopy.dbLabel(-.infinity), "−∞")
        XCTAssertEqual(SpectrumCopy.dbLabel(SpectrumMode.floorDb), "−∞")
        XCTAssertEqual(SpectrumCopy.dbLabel(0), "0.0")
        XCTAssertEqual(SpectrumCopy.hzLabel(1_000), "1k")
        XCTAssertEqual(SpectrumCopy.hzLabel(1_500), "1.5k")
        XCTAssertEqual(SpectrumCopy.hzLabel(10_000), "10k")
        XCTAssertEqual(SpectrumCopy.hzLabel(40_000), "40k")
        XCTAssertEqual(SpectrumCopy.hzLabel(200), "200")
        XCTAssertEqual(SpectrumCopy.hzLabel(20), "20.0")
        XCTAssertEqual(SpectrumCopy.hzLabel(0), "—")
        XCTAssertEqual(SpectrumCopy.hzLabel(.nan), "—")
        XCTAssertEqual(SpectrumCopy.dbLabel(.nan), "−∞")
        XCTAssertEqual(SpectrumCopy.dbLabel(-3, digits: 0), "-3")
        // Analyser axis / grid marks: exact dB, never −∞ / never round −96.33 → −96.
        XCTAssertEqual(SpectrumCopy.plotAxisDbLabel(SpectrumBitFloor.levelDb16), "−96.33")
        XCTAssertEqual(SpectrumCopy.plotAxisDbLabel(-96.33), "−96.33")
        XCTAssertEqual(SpectrumCopy.plotAxisDbLabel(SpectrumBitFloor.levelDb24), "−144.49")
        XCTAssertEqual(SpectrumCopy.plotAxisDbLabel(-144.49), "−144.49")
        XCTAssertEqual(SpectrumCopy.plotAxisDbLabel(-110), "−110")
        XCTAssertEqual(SpectrumCopy.plotAxisDbLabel(0), "0")
        XCTAssertEqual(SpectrumCopy.plotAxisDbLabel(-30), "−30")
        XCTAssertEqual(SpectrumCopy.plotAxisDbLabel(-90.5), "−90.50")
        XCTAssertEqual(SpectrumCopy.plotAxisDbLabel(.nan), "—")
        XCTAssertEqual(SpectrumCopy.plotAxisDbLabel(-.infinity), "—")
        XCTAssertEqual(SpectrumCopy.plotAxisDbLabel(.infinity), "—")
        XCTAssertFalse(SpectrumCopy.plotAxisDbLabel(-144.49).contains("∞"))
        XCTAssertFalse(SpectrumCopy.plotAxisDbLabel(-96.33).contains("96.0"))
        XCTAssertNotEqual(SpectrumCopy.plotAxisDbLabel(-96.33), SpectrumCopy.dbLabel(-96.33, digits: 0))
        XCTAssertEqual(SpectrumCopy.dbLabel(-144.49, digits: 0), "−∞", "meter silence clamp still hits ≤ −120")
        XCTAssertNotEqual(SpectrumCopy.plotAxisDbLabel(-144.49), "−∞", "plot axis must not reuse the meter −∞ clamp")
    }
}
