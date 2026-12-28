import CoreAudio
@testable import Quantap
import Testing

extension SpectrumPumpTests {
    @Test func mismatchedDSPRateSkipsSolo() {
        let fix = SpectrumPumpHarness()
        defer { fix.shutdown() }
        fix.setDSP(on: true, multiplier: 2)
        fix.write(.tap, frames: fix.fftN, rate: fix.tapRate, amplitude: 0.5)
        fix.write(.hold, frames: fix.fftN, rate: fix.tapRate, amplitude: 0.5)
        fix.write(.dsp, frames: fix.fftN, rate: fix.tapRate, amplitude: 0.5)
        fix.pump.runTick()
        let frame = fix.store.snapshot()
        #expect(!(frame.bypassHold.db.isEmpty))
        #expect(frame.lastStage == .hpTPDF)
    }

    @Test func multiplierOneStaysOffTheLastStage() {
        let fix = SpectrumPumpHarness()
        defer { fix.shutdown() }
        fix.setDSP(on: true, multiplier: 1)
        fix.write(.tap, frames: fix.fftN, rate: fix.tapRate, amplitude: 0.4)
        fix.write(.dsp, frames: fix.fftN, rate: fix.tapRate, amplitude: 0.4)
        fix.pump.runTick()
        #expect(fix.store.snapshot().dspLive)
        #expect(fix.store.snapshot().lastStage == .off)
    }

    @Test func underlayEveryCaseAndMetersFollowSource() {
        let fix = SpectrumPumpHarness()
        defer { fix.shutdown() }
        fix.setDSP(on: true, multiplier: 2)
        let dspRate = fix.tapRate * 2
        fix.write(.tap, frames: fix.fftN, rate: fix.tapRate, amplitude: 0.8)
        fix.write(.hold, frames: fix.fftN, rate: fix.tapRate, amplitude: 0.8)
        fix.write(.dsp, frames: fix.frames(for: dspRate), rate: dspRate, amplitude: 0.02)
        fix.pump.runTick()

        for channel in [SpectrumChannel.left, .both] {
            var mode = fix.mode
            mode.channel = channel
            fix.pump.setSpectrumMode(mode)
            fix.pump.finishSpectrumQueue()
            fix.write(.tap, frames: fix.hop, rate: fix.tapRate, amplitude: 0.8)
            fix.write(.hold, frames: fix.hop, rate: fix.tapRate, amplitude: 0.8)
            fix.write(.dsp, frames: fix.hop * 2, rate: dspRate, amplitude: 0.02)
            fix.pump.runTick()
            let frame = fix.store.snapshot()
            if channel == .both {
                #expect(!(frame.underlay.db.isEmpty), "L&R draws Right underneath")
            } else {
                #expect(frame.underlay == .silent)
            }
        }

        fix.pump.setSpectrumMode(fix.mode)
        fix.pump.finishSpectrumQueue()
        fix.write(.tap, frames: fix.hop, rate: fix.tapRate, amplitude: 0.8)
        fix.write(.hold, frames: fix.hop, rate: fix.tapRate, amplitude: 0.8)
        fix.write(.dsp, frames: fix.hop * 2, rate: dspRate, amplitude: 0.02)
        fix.pump.runTick()
        let frame = fix.store.snapshot()
        #expect(frame.underlay == .silent)
        #expect(frame.meters.truePeakDb > -15, "meters follow the loud Source, not the quiet DSP")
    }

    @Test func holdAlignChangeHopsWithoutANewTapAdvance() {
        let fix = SpectrumPumpHarness()
        defer { fix.shutdown() }
        fix.write(.tap, frames: fix.fftN, rate: fix.tapRate, amplitude: 0.5)
        fix.pump.runTick()
        #expect(fix.store.snapshot().hopSeq == 1)
        fix.pump.runTick()
        #expect(fix.store.snapshot().hopSeq == 1)

        fix.setDSP(on: true, multiplier: 2)
        fix.write(.hold, frames: fix.fftN, rate: fix.tapRate, amplitude: 0.5)
        fix.pump.runTick()
        #expect(fix.store.snapshot().hopSeq == 2, "FIR-peak align resets the TAP seq and hops")
        #expect(!(fix.store.snapshot().bypassHold.db.isEmpty))
    }

    @Test func enableArmsOnlyWhileWantedAndOffResets() {
        let fix = SpectrumPumpHarness()
        defer { fix.shutdown() }
        fix.pump.notePanelShown(true)
        fix.pump.notePumpWanted(true)
        fix.pump.finishSpectrumQueue()
        fix.write(.tap, frames: fix.fftN, rate: fix.tapRate, amplitude: 0.5)
        fix.pump.runTick()
        #expect(fix.store.snapshot().hopSeq == 1)

        fix.pump.notePumpWanted(false)
        fix.pump.finishSpectrumQueue()
        #expect(!(fix.pump.spectrumTapFeed.isArmed))
        #expect(fix.store.snapshot().hopSeq == 1, "wanted false keeps the plot while FFT stays enabled")

        fix.pump.notePumpWanted(true)
        fix.pump.finishSpectrumQueue()
        for feed in fix.feeds {
            #expect(feed.isArmed)
        }

        fix.pump.setSpectrumEnable(.off)
        fix.pump.finishSpectrumQueue()
        for feed in fix.feeds {
            #expect(!(feed.isArmed))
        }
        #expect(fix.store.snapshot().hopSeq == 0)

        fix.pump.setSpectrumEnable(.on)
        fix.pump.finishSpectrumQueue()
        for feed in fix.feeds {
            #expect(feed.isArmed)
        }

        fix.pump.notePumpWanted(false)
        fix.pump.setSpectrumEnable(.on)
        fix.pump.finishSpectrumQueue()
        #expect(!(fix.pump.spectrumTapFeed.isArmed))
    }

    @Test func resetStateClearsThePlotAndStatisticsDoNot() {
        let fix = SpectrumPumpHarness()
        defer { fix.shutdown() }
        fix.write(.tap, frames: fix.fftN, rate: fix.tapRate, amplitude: 0.5)
        fix.pump.runTick()
        let painted = fix.store.snapshot()
        #expect(painted.hopSeq == 1)
        #expect(!(painted.tap.db.isEmpty))

        fix.pump.resetSpectrumStatistics()
        fix.pump.finishSpectrumQueue()
        #expect(fix.store.snapshot().hopSeq == 1)
        #expect(fix.store.snapshot().tap.db == painted.tap.db)

        fix.pump.resetSpectrumState()
        fix.pump.finishSpectrumQueue()
        #expect(fix.store.snapshot().hopSeq == 0)
        #expect(fix.store.snapshot().tap == .silent)

        fix.write(.tap, frames: fix.fftN, rate: fix.tapRate, amplitude: 0.5)
        fix.pump.runTick()
        #expect(fix.store.snapshot().hopSeq == 1)
    }

    @Test func storedFFTDoesNotOverrideTheRatePlan() {
        let fix = SpectrumPumpHarness()
        defer { fix.shutdown() }
        #expect(fix.pump.spectrumTapFeed.publishedSampleRate == StreamFormat.cdRate)
        fix.write(.tap, frames: 1_024, rate: 96_000, amplitude: 0.4)
        #expect(fix.pump.spectrumTapFeed.publishedSampleRate == 96_000)
        fix.write(.tap, frames: 64, rate: 1_000, amplitude: 0.4)
        #expect(fix.pump.spectrumTapFeed.publishedSampleRate == 96_000, "a non-live write keeps the live rate")
        let plan = SpectrumUsagePlan.resolve(sampleRate: 96_000)
        fix.write(.tap, frames: plan.fftSize.rawValue, rate: 96_000, amplitude: 0.4)
        fix.pump.runTick()
        let frame = fix.store.snapshot()
        #expect(frame.hopSeq == 1)
        #expect(frame.tap.fftSize == plan.fftSize.rawValue)
        #expect(frame.tap.sampleRate == 96_000)
        #expect(frame.tap.fftSize != 2_048)

        let hi = SpectrumUsagePlan.resolve(sampleRate: 768_000)
        fix.write(.tap, frames: hi.fftSize.rawValue, rate: 768_000, amplitude: 0.2)
        fix.pump.runTick()
        #expect(fix.store.snapshot().hopSeq == 2)
        #expect(fix.store.snapshot().tap.fftSize == hi.fftSize.rawValue)
        #expect(fix.store.snapshot().tap.sampleRate == 768_000)
    }

    @Test func shapedHopPublishesTheQuantizerLane() {
        let fix = SpectrumPumpHarness()
        defer { fix.shutdown() }
        fix.setDSP(on: true, multiplier: 4)
        let dspRate = fix.tapRate * 4
        fix.write(.tap, frames: fix.fftN, rate: fix.tapRate, amplitude: 0.5)
        fix.write(.hold, frames: fix.fftN, rate: fix.tapRate, amplitude: 0.5)
        fix.write(.shaped, frames: fix.frames(for: dspRate), rate: dspRate, amplitude: 0.2)
        fix.pump.runTick()
        let frame = fix.store.snapshot()
        #expect(!(frame.shaped.db.isEmpty))
        #expect(abs((frame.shaped.sampleRate) - (fix.tapRate)) <= 0.5)
        #expect(frame.shaped.fftSize == frame.tap.fftSize)
        let tapBin = frame.tap.sampleRate / Double(frame.tap.fftSize)
        let shapedBin = frame.shaped.sampleRate / Double(frame.shaped.fftSize)
        #expect(abs(tapBin - shapedBin) <= 1e-9)
        #expect(SpectrumChrome.from(frame).shapedLive)
        fix.setDSP(on: false)
        fix.write(.tap, frames: fix.hop, rate: fix.tapRate, amplitude: 0.5)
        fix.pump.runTick()
        #expect(fix.store.snapshot().shaped.db.isEmpty)
        #expect(!(SpectrumChrome.from(fix.store.snapshot()).shapedLive))
    }

    @Test func highRateWindowMatchesShaped() {
        let fix = SpectrumPumpHarness()
        defer { fix.shutdown() }
        fix.setDSP(on: true, multiplier: 8)
        let pipe = fix.tapRate * 8
        let shapedN = fix.frames(for: pipe)
        fix.write(.tap, frames: fix.fftN, rate: fix.tapRate, amplitude: 0.5)
        fix.write(.hold, frames: fix.fftN, rate: fix.tapRate, amplitude: 0.5)
        fix.write(.dsp, frames: shapedN, rate: pipe, amplitude: 0.2)
        fix.write(.shaped, frames: shapedN, rate: pipe, amplitude: 0.2)
        fix.pump.runTick()
        let frame = fix.store.snapshot()
        let tapDur = Double(frame.tap.fftSize) / frame.tap.sampleRate
        let shapedDur = Double(frame.shaped.fftSize) / frame.shaped.sampleRate
        #expect(frame.tap.fftSize == 16_384)
        #expect(frame.shaped.fftSize == 16_384, "green on Source plan")
        #expect(abs((frame.shaped.sampleRate) - (fix.tapRate)) <= 0.5)
        #expect(abs((frame.dsp.sampleRate) - (fix.tapRate)) <= 0.5, "teal block-averaged onto Source plan")
        #expect(frame.dsp.fftSize == 16_384)
        #expect(abs(tapDur - shapedDur) <= 1e-6)
        let tapBin = frame.tap.sampleRate / Double(frame.tap.fftSize)
        let shapedBin = frame.shaped.sampleRate / Double(frame.shaped.fftSize)
        #expect(abs(tapBin - shapedBin) <= 1e-9)
    }
}

extension SpectrumPumpTests {
    @Test func unshapedAndShapedPassbandTonePeaksAlign() {
        let fix = SpectrumPumpHarness()
        defer { fix.shutdown() }
        fix.setDSP(on: true, multiplier: 4)
        let L = 4
        let pipe = fix.tapRate * Double(L)
        let tapN = fix.fftN
        let pipeN = SpectrumUsagePlan.resolve(sampleRate: pipe).fftSize.rawValue
        let toneHz = 1_000.0
        var tap = [Float](repeating: 0, count: tapN * 2)
        var pipeTone = [Float](repeating: 0, count: pipeN * 2)
        let tapStep = 2 * Double.pi * toneHz / fix.tapRate
        let pipeStep = 2 * Double.pi * toneHz / pipe
        for i in 0..<tapN {
            let s = Float(0.5 * sin(tapStep * Double(i)))
            tap[i * 2] = s
            tap[i * 2 + 1] = s
        }
        for i in 0..<pipeN {
            let s = Float(0.5 * sin(pipeStep * Double(i)))
            pipeTone[i * 2] = s
            pipeTone[i * 2 + 1] = s
        }
        for _ in 0..<4 {
            tap.withUnsafeBufferPointer { buf in
                fix.pump.spectrumTapFeed.writeInterleaved(buf.baseAddress!, frames: tapN, sampleRate: fix.tapRate)
                fix.pump.spectrumHoldFeed.writeInterleaved(buf.baseAddress!, frames: tapN, sampleRate: fix.tapRate)
            }
        }
        // Identical PCM on Unshaped + Shaped — only Mix reconstruction differs.
        pipeTone.withUnsafeBufferPointer { buf in
            fix.pump.spectrumDSPFeed.writeInterleaved(buf.baseAddress!, frames: pipeN, sampleRate: pipe)
            fix.pump.spectrumShapedFeed.writeInterleaved(buf.baseAddress!, frames: pipeN, sampleRate: pipe)
        }
        fix.pump.runTick()
        let frame = fix.store.snapshot()
        #expect(!(frame.dsp.db.isEmpty), "teal Unshaped lane")
        #expect(!(frame.shaped.db.isEmpty), "green Shaped lane")
        #expect(abs((frame.dsp.sampleRate) - (frame.shaped.sampleRate)) <= 0.5)
        #expect(frame.dsp.fftSize == frame.shaped.fftSize)
        #expect(abs((frame.dsp.sampleRate) - (fix.tapRate)) <= 0.5)
        func peakNear(_ lane: SpectrumLane, target: Double) -> Double {
            let fs = lane.sampleRate
            let n = max(lane.fftSize, 1)
            guard !lane.db.isEmpty, fs >= StreamFormat.minRate else { return 0 }
            let lo = target * 0.85
            let hi = target * 1.15
            var best = 0
            var bestDb = -Float.greatestFiniteMagnitude
            for i in 1..<lane.db.count {
                let hz = Double(i) * fs / Double(n)
                guard hz >= lo, hz <= hi else { continue }
                let v = lane.db[i]
                if v.isFinite, v > bestDb {
                    bestDb = v
                    best = i
                }
            }
            return Double(best) * fs / Double(n)
        }
        let unshapedPeak = peakNear(frame.dsp, target: toneHz)
        let shapedPeak = peakNear(frame.shaped, target: toneHz)
        #expect(unshapedPeak > toneHz * 0.8, "teal has passband energy near the tone")
        #expect(shapedPeak > toneHz * 0.8, "green has passband energy near the tone")
        let binHz = frame.dsp.sampleRate / Double(max(frame.dsp.fftSize, 1))
        #expect(abs(unshapedPeak - shapedPeak) <= (binHz * 1.5), "Unshaped vs Shaped peak misaligned: teal=\(unshapedPeak) green=\(shapedPeak) bin=\(binHz)")
    }

    @Test func blockAverageDecimateRejectsStrideLAlias() {
        // 40 kHz at 176.4 kHz: stride-L keeps energy; block average nulls it.
        let L = 4
        let pipe = 176_400.0
        let pipeN = 4_096
        let ultra = 40_000.0
        var src = [Float](repeating: 0, count: pipeN * 2)
        let step = 2 * Double.pi * ultra / pipe
        for i in 0..<pipeN {
            let s = Float(sin(step * Double(i)))
            src[i * 2] = s
            src[i * 2 + 1] = s
        }
        var strideOut = [Float](repeating: 0, count: (pipeN / L) * 2)
        var avgOut = [Float](repeating: 0, count: (pipeN / L) * 2)
        src.withUnsafeBufferPointer { sb in
            // stride-L phase 0
            for i in 0..<(pipeN / L) {
                strideOut[i * 2] = sb[i * L * 2]
                strideOut[i * 2 + 1] = sb[i * L * 2 + 1]
            }
            avgOut.withUnsafeMutableBufferPointer { db in
                _ = SpectrumLRebin.blockAverageDecimate(
                    source: sb.baseAddress!,
                    sourceFrames: pipeN,
                    stride: L,
                    dest: db.baseAddress!,
                    maxFrames: pipeN / L
                )
            }
        }
        let stridePower = strideOut.reduce(Float(0)) { $0 + $1 * $1 }
        let avgPower = avgOut.reduce(Float(0)) { $0 + $1 * $1 }
        #expect(stridePower > 100, "stride-L aliases ultrasonic into baseband")
        #expect(avgPower < stridePower * 0.05, "block average kills the alias")
    }

    @Test func pumpUsesLiveStrideWhenSessionMultiplierDesyncs() {
        let fix = SpectrumPumpHarness()
        defer { fix.shutdown() }
        fix.setDSP(on: true, multiplier: 4)
        let tapRate = fix.tapRate
        let pipe = 705_600.0
        let pipeN = fix.frames(for: pipe)
        fix.write(.tap, frames: fix.fftN, rate: tapRate, amplitude: 0.5)
        fix.write(.hold, frames: fix.fftN, rate: tapRate, amplitude: 0.5)
        fix.write(.dsp, frames: pipeN, rate: pipe, amplitude: 0.2)
        fix.write(.shaped, frames: pipeN, rate: pipe, amplitude: 0.2)
        fix.pump.runTick()
        let frame = fix.store.snapshot()
        #expect(!(frame.tap.db.isEmpty))
        #expect(!(frame.shaped.db.isEmpty))
        #expect(abs((frame.tap.sampleRate) - tapRate) <= 0.5, "Mix clock, not L=4 skew")
        #expect(abs((frame.shaped.sampleRate) - tapRate) <= 0.5, "live L=16 → Mix")
        #expect(abs((frame.dsp.sampleRate) - tapRate) <= 0.5, "teal block-averaged onto Mix")
        #expect(abs((frame.shaped.sampleRate) - 176_400) > 1, "session L=4 must not leave Shaped at pipe/4")
        #expect(frame.shaped.fftSize == frame.tap.fftSize)
        #expect(frame.dsp.fftSize == frame.tap.fftSize)
        let tapDur = Double(frame.tap.fftSize) / frame.tap.sampleRate
        let shapedDur = Double(frame.shaped.fftSize) / frame.shaped.sampleRate
        #expect(abs(tapDur - shapedDur) <= 1e-6)
        let tapBin = frame.tap.sampleRate / Double(frame.tap.fftSize)
        let shapedBin = frame.shaped.sampleRate / Double(frame.shaped.fftSize)
        #expect(abs(tapBin - shapedBin) <= 1e-9)
    }

    @Test func sourceFFTStaysOnAlignedHoldWhenHoldIsLive() {
        let fix = SpectrumPumpHarness()
        defer { fix.shutdown() }
        fix.setDSP(on: true, multiplier: 4, hold: true)
        let L = 4
        let tapRate = fix.tapRate
        let pipe = tapRate * Double(L)
        let tapN = fix.fftN
        let pipeN = fix.frames(for: pipe)
        let tapTone = 2_000.0
        let shapedTone = 1_000.0
        var tap = [Float](repeating: 0, count: tapN * 2)
        var shaped = [Float](repeating: 0, count: pipeN * 2)
        let tapStep = 2 * Double.pi * tapTone / tapRate
        let pipeStep = 2 * Double.pi * shapedTone / pipe
        for i in 0..<tapN {
            let s = Float(0.5 * sin(tapStep * Double(i)))
            tap[i * 2] = s
            tap[i * 2 + 1] = s
        }
        for i in 0..<pipeN {
            let s = Float(0.5 * sin(pipeStep * Double(i)))
            shaped[i * 2] = s
            shaped[i * 2 + 1] = s
        }
        for _ in 0..<4 {
            tap.withUnsafeBufferPointer { buf in
                fix.pump.spectrumTapFeed.writeInterleaved(buf.baseAddress!, frames: tapN, sampleRate: tapRate)
                fix.pump.spectrumHoldFeed.writeInterleaved(buf.baseAddress!, frames: tapN, sampleRate: tapRate)
            }
        }
        shaped.withUnsafeBufferPointer { buf in
            fix.pump.spectrumShapedFeed.writeInterleaved(buf.baseAddress!, frames: pipeN, sampleRate: pipe)
        }
        // Shaped is live, so Hold must keep Source on aligned TAP rather than decimated Shaped.
        fix.write(.dsp, frames: pipeN, rate: pipe, amplitude: 0.05)
        fix.pump.runTick()
        let frame = fix.store.snapshot()
        #expect(!(frame.tap.db.isEmpty))
        #expect(!(frame.shaped.db.isEmpty))
        #expect(abs((frame.tap.sampleRate) - tapRate) <= 0.5)
        #expect(abs((frame.shaped.sampleRate) - tapRate) <= 0.5, "live L=4 → Mix")
        func peakNear(_ lane: SpectrumLane, target: Double) -> Double {
            let fs = lane.sampleRate
            let n = max(lane.fftSize, 1)
            guard !lane.db.isEmpty, fs >= StreamFormat.minRate else { return 0 }
            let lo = target * 0.7
            let hi = target * 1.3
            var best = 0
            var bestDb = -Float.greatestFiniteMagnitude
            for i in 1..<lane.db.count {
                let hz = Double(i) * fs / Double(n)
                guard hz >= lo, hz <= hi else { continue }
                let v = lane.db[i]
                if v.isFinite, v > bestDb {
                    bestDb = v
                    best = i
                }
            }
            return Double(best) * fs / Double(n)
        }
        let sourcePeak = peakNear(frame.tap, target: tapTone)
        let shapedPeak = peakNear(frame.shaped, target: shapedTone)
        #expect(shapedPeak > shapedTone * 0.8, "green near Shaped tone")
        #expect(shapedPeak < shapedTone * 1.2)
        #expect(sourcePeak > tapTone * 0.8, "blue follows aligned Hold/TAP, not Shaped 1 kHz")
        #expect(sourcePeak < tapTone * 1.2)
        let shapedTwinPeak = peakNear(frame.tap, target: shapedTone)
        #expect(abs(sourcePeak - tapTone) < abs(shapedTwinPeak - shapedTone) + 50, "blue closer to TAP 2 kHz than to Shaped 1 kHz")
    }

    @Test func coldStartShowsNoSourceUntilHoldIsLive() {
        let fix = SpectrumPumpHarness()
        defer { fix.shutdown() }
        fix.setDSP(on: true, multiplier: 4)
        let pipe = 96_000.0 * 4
        let pipeN = fix.frames(for: pipe)
        var shaped = [Float](repeating: 0, count: pipeN * 2)
        let step = 2 * Double.pi * 1_000 / pipe
        for i in 0..<pipeN {
            let s = Float(0.45 * sin(step * Double(i)))
            shaped[i * 2] = s
            shaped[i * 2 + 1] = s
        }
        for _ in 0..<6 {
            shaped.withUnsafeBufferPointer { buf in
                fix.pump.spectrumShapedFeed.writeInterleaved(buf.baseAddress!, frames: pipeN, sampleRate: pipe)
                fix.pump.spectrumDSPFeed.writeInterleaved(buf.baseAddress!, frames: pipeN, sampleRate: pipe)
            }
        }
        #expect(fix.pump.spectrumHoldFeed.publishedCount == 0, "Hold must stay cold")
        fix.pump.runTick()
        let frame = fix.store.snapshot()
        #expect(!(frame.shaped.db.isEmpty), "green Shaped on first tick")
        #expect(frame.shaped.db.max() ?? -200 > -60, "Shaped carries the 1 kHz tone")
        #expect(frame.tap.db.max() ?? -200 < -100, "no Source stand-in before Hold is live")
    }

    @Test func shapedForcedMixWhenPipeDriftExceedsHalfHz() {
        let fix = SpectrumPumpHarness()
        defer { fix.shutdown() }
        fix.setDSP(on: true, multiplier: 4)
        let tapRate = fix.tapRate
        let pipe = 176_404.0
        let pipeN = fix.frames(for: pipe)
        fix.write(.tap, frames: fix.fftN, rate: tapRate, amplitude: 0.5)
        fix.write(.hold, frames: fix.fftN, rate: tapRate, amplitude: 0.5)
        fix.write(.shaped, frames: pipeN, rate: pipe, amplitude: 0.2)
        fix.pump.runTick()
        let frame = fix.store.snapshot()
        #expect(!(frame.shaped.db.isEmpty))
        #expect(abs((frame.shaped.sampleRate) - tapRate) <= 0.01, "forcedMix snaps drifted pipe/L onto Hold/TAP Mix")
        #expect(frame.shaped.fftSize == frame.tap.fftSize)
    }

    @Test func highTrebleToneMatchesSourceWithoutBoxcarDroopAt16x() {
        let fix = SpectrumPumpHarness()
        defer { fix.shutdown() }
        fix.setDSP(on: true, multiplier: 16, hold: true)
        let L = 16
        let tapRate = fix.tapRate
        let pipe = tapRate * Double(L)
        let tapN = fix.fftN
        let pipeN = fix.frames(for: pipe)
        let toneHz = 18_000.0
        var tap = [Float](repeating: 0, count: tapN * 2)
        var pipePCM = [Float](repeating: 0, count: pipeN * 2)
        let tapStep = 2 * Double.pi * toneHz / tapRate
        let pipeStep = 2 * Double.pi * toneHz / pipe
        for i in 0..<tapN {
            let s = Float(0.5 * sin(tapStep * Double(i)))
            tap[i * 2] = s
            tap[i * 2 + 1] = s
        }
        for i in 0..<pipeN {
            let s = Float(0.5 * sin(pipeStep * Double(i)))
            pipePCM[i * 2] = s
            pipePCM[i * 2 + 1] = s
        }
        tap.withUnsafeBufferPointer { buf in
            fix.pump.spectrumTapFeed.writeInterleaved(buf.baseAddress!, frames: tapN, sampleRate: tapRate)
            fix.pump.spectrumHoldFeed.writeInterleaved(buf.baseAddress!, frames: tapN, sampleRate: tapRate)
        }
        let stamp = UInt64(tapN)
        pipePCM.withUnsafeBufferPointer { buf in
            fix.pump.spectrumDSPFeed.writeInterleaved(buf.baseAddress!, frames: pipeN, sampleRate: pipe, sourceCursorEnd: stamp)
            fix.pump.spectrumShapedFeed.writeInterleaved(buf.baseAddress!, frames: pipeN, sampleRate: pipe, sourceCursorEnd: stamp)
        }
        fix.pump.runTick()
        let frame = fix.store.snapshot()
        func maxNear18k(_ lane: SpectrumLane) -> Float {
            let fs = lane.sampleRate
            let n = max(lane.fftSize, 1)
            var best: Float = -120
            for i in 1..<lane.db.count {
                let hz = Double(i) * fs / Double(n)
                if hz >= 17_500, hz <= 18_500, lane.db[i] > best { best = lane.db[i] }
            }
            return best
        }
        let tapPeak = maxNear18k(frame.tap)
        let dspPeak = maxNear18k(frame.dsp)
        let shapedPeak = maxNear18k(frame.shaped)
        #expect(abs(Double(dspPeak) - Double(tapPeak)) <= 0.15)
        #expect(abs(Double(shapedPeak) - Double(tapPeak)) <= 0.15)
    }
}
