import CoreAudio
@testable import Quantap
import Testing

/// Spectrum pump branches. Display path only — these ticks never touch the DAC.
struct SpectrumPumpTests {
    @Test func closedAnalyserStopsTheFFT() {
        let fix = SpectrumPumpHarness()
        defer { fix.shutdown() }
        fix.pump.notePanelShown(true)
        fix.pump.notePumpWanted(true)
        fix.pump.finishSpectrumQueue()
        #expect(fix.pump.spectrumLiveApplied)
        fix.pump.notePanelShown(false)
        fix.pump.finishSpectrumQueue()
        #expect(!(fix.pump.spectrumLiveApplied))
        fix.pump.notePanelShown(true)
        fix.pump.finishSpectrumQueue()
        #expect(fix.pump.spectrumLiveApplied)
    }

    @Test func missingEngineAndDisabledFFTPublishNothing() {
        let store = SpectrumStore()
        let utilityPump = AnalyserUtilityPump.create()
        defer { AnalyserUtilityPump.destroy(utilityPump) }
        let missing = SpectrumPump(store: store, utilityPump: utilityPump)
        missing.runTick()
        #expect(store.snapshot().hopSeq == 0)
        missing.notePumpWanted(true)
        missing.finishSpectrumQueue()
        missing.runTick()
        #expect(store.snapshot().hopSeq == 0)
        missing.notePumpWanted(false)
        missing.finishSpectrumQueue()
        missing.notePumpWanted(false)
        missing.finishSpectrumQueue()
        missing.notePumpWanted(true)
        missing.finishSpectrumQueue()
        #expect(store.snapshot().hopSeq == 0)

        let fix = SpectrumPumpHarness()
        defer { fix.shutdown() }
        fix.write(.tap, frames: fix.fftN, rate: fix.tapRate, amplitude: 0.5)
        fix.pump.setSpectrumEnable(.off)
        fix.pump.finishSpectrumQueue()
        fix.pump.spectrumTapFeed.setArmed(true)
        fix.write(.tap, frames: fix.fftN, rate: fix.tapRate, amplitude: 0.5)
        fix.pump.runTick()
        #expect(fix.store.snapshot().hopSeq == 0)
        #expect(fix.store.snapshot().tap == .silent)
    }

    @Test func tapHopThenIdleKeepsTheFrame() {
        let fix = SpectrumPumpHarness()
        defer { fix.shutdown() }
        fix.pump.runTick()
        #expect(fix.store.snapshot().hopSeq == 0)

        fix.write(.tap, frames: fix.fftN, rate: fix.tapRate, amplitude: 0.5)
        fix.pump.runTick()
        let frame = fix.store.snapshot()
        #expect(frame.hopSeq == 1)
        #expect(frame.tap.fftSize == fix.fftN)
        #expect(frame.tap.sampleRate == fix.tapRate)
        #expect(!(frame.tap.db.isEmpty))
        #expect(!(frame.dspLive))
        #expect(frame.dsp == .silent)
        #expect(frame.lastStage == .off)
        #expect(fix.store.snapshotChrome().sourceOutBits == frame.sourceOutBits)

        fix.pump.runTick()
        #expect(fix.store.snapshot().hopSeq == 1)
        #expect(fix.store.snapshot().tap.db == frame.tap.db)
    }

    @Test func sourceOutGridDepthSwitchSilenceAndDSPUntouched() {
        let fix = SpectrumPumpHarness()
        defer { fix.shutdown() }
        var mode = fix.mode
        mode.slope = .none
        mode.smoothing = .none
        fix.pump.setSpectrumMode(mode)
        fix.pump.finishSpectrumQueue()
        let under16 = Float(0.25 / TapBlockGrid.scale16)
        let n = fix.fftN

        fix.setSource(payloadBits: 16, confirmWindows: 0, musicBits: 16)
        var hush = [Float](repeating: 0, count: n * 2)
        for i in 0..<n {
            hush[i * 2] = under16
            hush[i * 2 + 1] = under16
        }
        hush.withUnsafeBufferPointer { buf in
            fix.pump.spectrumTapFeed.writeInterleaved(buf.baseAddress!, frames: n, sampleRate: fix.tapRate)
        }
        fix.pump.runTick()
        let silent16 = fix.store.snapshot()
        #expect(silent16.sourceOutBits == 16)
        #expect(silent16.dsp == .silent)
        #expect(silent16.shaped == .silent)
        let peak16 = silent16.tap.db.filter(\.isFinite).max() ?? 0
        #expect(abs(Double(peak16) - (SpectrumBitFloor.levelDb16)) <= 0.05, "int16 grid Source hush pins at the 16-bit mark")

        fix.setSource(payloadBits: 24, confirmWindows: AudioFormatAnalyzer.confirmWindows, musicBits: 24)
        fix.pump.resetSpectrumState()
        fix.pump.finishSpectrumQueue()
        hush.withUnsafeBufferPointer { buf in
            fix.pump.spectrumTapFeed.writeInterleaved(buf.baseAddress!, frames: n, sampleRate: fix.tapRate)
        }
        fix.pump.runTick()
        let live24 = fix.store.snapshot()
        #expect(live24.sourceOutBits == 24)
        let peak24 = live24.tap.db.filter(\.isFinite).max() ?? Float(SpectrumMode.floorDb)
        #expect(Double(peak24) > SpectrumBitFloor.levelDb24 + 6, "int24 Source sees the hush LSB above the bit mark")
        #expect(Double(peak24) < SpectrumBitFloor.levelDb16 - 1, "24-bit LSB stays under the 16-bit mark")

        fix.pump.resetSpectrumState()
        fix.pump.finishSpectrumQueue()
        let zeros = [Float](repeating: 0, count: n * 2)
        zeros.withUnsafeBufferPointer { buf in
            fix.pump.spectrumTapFeed.writeInterleaved(buf.baseAddress!, frames: n, sampleRate: fix.tapRate)
        }
        fix.pump.runTick()
        let silent = fix.store.snapshot()
        #expect(silent.sourceOutBits == 24)
        let peakZ = silent.tap.db.filter(\.isFinite).max() ?? 0
        #expect(abs(Double(peakZ) - (SpectrumBitFloor.levelDb24)) <= 0.05, "digital silence pins at the 24-bit mark")

        #expect(silent.dsp == .silent)
        #expect(silent.shaped == .silent)
    }

    @Test func metersCountEachFrameOnceAcrossOverlappingHops() {
        let fix = SpectrumPumpHarness()
        defer { fix.shutdown() }
        let hop = fix.hop
        #expect(hop < fix.fftN)

        fix.write(.tap, frames: fix.fftN, rate: fix.tapRate, amplitude: 0.5)
        fix.pump.runTick()
        #expect(fix.store.snapshot().hopSeq == 1)
        #expect(fix.store.snapshot().meters.clipCount == 0)

        fix.writeClipped(.tap, frames: hop, rate: fix.tapRate)
        fix.pump.runTick()
        #expect(fix.store.snapshot().hopSeq == 2)
        #expect(fix.store.snapshot().meters.clipCount == hop, "one hop of clipped frames, not the whole window")

        fix.pump.runTick()
        #expect(fix.store.snapshot().hopSeq == 2, "idle tick does not re-meter")
        #expect(fix.store.snapshot().meters.clipCount == hop)

        fix.writeClipped(.tap, frames: 3 * hop, rate: fix.tapRate)
        fix.pump.runTick()
        #expect(fix.store.snapshot().meters.clipCount == 4 * hop, "a late hop meters every frame that arrived")

        fix.pump.resetSpectrumState()
        fix.pump.finishSpectrumQueue()
        #expect(fix.store.snapshot().meters.clipCount == 0)
        fix.writeClipped(.tap, frames: hop, rate: fix.tapRate)
        fix.pump.runTick()
        #expect(fix.store.snapshot().meters.clipCount == 5 * hop)

        fix.setDSP(on: true, multiplier: 2)
        let dspRate = fix.tapRate * 2
        let dspHop = SpectrumUsagePlan.resolve(sampleRate: dspRate).hopFrames
        fix.write(.dsp, frames: fix.frames(for: dspRate), rate: dspRate, amplitude: 0.25)
        fix.write(.tap, frames: hop, rate: fix.tapRate, amplitude: 0.5)
        fix.pump.runTick()
        #expect(fix.store.snapshot().dspLive)
        #expect(fix.store.snapshot().meters.clipCount == 5 * hop)
        fix.writeClipped(.dsp, frames: dspHop, rate: dspRate)
        fix.write(.tap, frames: hop, rate: fix.tapRate, amplitude: 0.5)
        fix.pump.runTick()
        #expect(fix.store.snapshot().meters.clipCount == 5 * hop, "DSP clips leave the Source count alone")
    }

    @Test func dSPOffMovesSourceToTheNewestTapAndClearsDSP() {
        let fix = SpectrumPumpHarness()
        defer { fix.shutdown() }
        fix.setDSP(on: true, multiplier: 2)
        fix.write(.tap, frames: fix.fftN, rate: fix.tapRate, amplitude: 0.5)
        fix.write(.hold, frames: fix.fftN, rate: fix.tapRate, amplitude: 0.5)
        let dspRate = fix.tapRate * 2
        fix.write(.dsp, frames: fix.frames(for: dspRate), rate: dspRate, amplitude: 0.25)
        fix.pump.runTick()
        #expect(fix.store.snapshot().dspLive)
        #expect(fix.store.snapshot().lastStage == .hpTPDF)
        #expect(fix.store.snapshot().tap.fftSize == 32_768)
        #expect(fix.store.snapshot().dsp.fftSize == 32_768)
        #expect(!(fix.store.snapshot().dsp.db.isEmpty))

        fix.setDSP(on: false)
        fix.pump.runTick()
        let cleared = fix.store.snapshot()
        #expect(cleared.hopSeq == 2)
        #expect(!(cleared.tap.db.isEmpty))
        #expect(!(cleared.dspLive))
        #expect(cleared.dsp == .silent)
        #expect(cleared.lastStage == .off)
        #expect(cleared.bypassHold == .silent)
        #expect(cleared.soloDelta == .silent)
        #expect(cleared.tone == .silent)
        #expect(!(cleared.abLive))

        fix.pump.runTick()
        #expect(fix.store.snapshot().hopSeq == 2, "no ready hop, so the published frame stays")
    }

    @Test func everyOverlayJobAndTheClearPaths() {
        let fix = SpectrumPumpHarness()
        defer { fix.shutdown() }
        fix.setDSP(on: true, multiplier: 4, hold: true, compare: true)
        var mode = fix.pump.spectrumMode
        mode.deltaA = .dsp
        mode.deltaB = .source
        fix.pump.setSpectrumMode(mode)
        fix.pump.finishSpectrumQueue()

        let dspRate = fix.tapRate * 4
        let dspFrames = fix.frames(for: dspRate)
        fix.write(.tap, frames: fix.fftN, rate: fix.tapRate, amplitude: 0.6)
        fix.write(.hold, frames: fix.fftN, rate: fix.tapRate, amplitude: 0.6)
        fix.write(.dsp, frames: dspFrames, rate: dspRate, amplitude: 0.2)
        fix.write(.compare, frames: dspFrames, rate: dspRate, amplitude: 0.15)
        fix.write(.tone, frames: fix.fftN, rate: fix.tapRate, amplitude: 0.4)
        fix.pump.runTick()

        let frame = fix.store.snapshot()
        #expect(frame.hopSeq == 1)
        #expect(frame.tap.fftSize == 32_768)
        #expect(frame.dsp.fftSize == frame.tap.fftSize)
        let pipeFFT = SpectrumUsagePlan.resolve(sampleRate: dspRate).fftSize.rawValue
        #expect(frame.bypassHold.fftSize == pipeFFT)
        #expect(!(frame.tone.db.isEmpty))
        #expect(frame.tone.db.max() ?? -200 > -60, "Tone carries the 1 kHz tone")
        #expect(frame.tone.fftSize == frame.tap.fftSize)
        #expect(abs((frame.tone.sampleRate) - (frame.tap.sampleRate)) <= 0.5)
        #expect(!(frame.tap.db.isEmpty))
        #expect(!(frame.dsp.db.isEmpty))
        #expect(!(frame.delta.db.isEmpty))
        #expect(!(frame.bypassHold.db.isEmpty))
        #expect(frame.dspLive)
        #expect(frame.abLive)
        #expect(frame.holdLive)
        #expect(frame.deltaKind == .dspMinusTap)
        #expect(frame.deltaTitle == "DSP Unshaped − Source")
        #expect(frame.deltaKind == SpectrumDeltaKind.resolve(dspLive: frame.dspLive, a: .dsp, b: .source))
        #expect(frame.lastStage == .hpTPDFShaped)
        #expect(frame.lastStage == SpectrumLastStageView.resolve(dspLive: true, multiplier: 4))

        fix.pump.runTick()
        #expect(fix.store.snapshot().hopSeq == 1)

        fix.setDSP(on: true, multiplier: 4, hold: true)
        fix.write(.tap, frames: fix.hop, rate: fix.tapRate, amplitude: 0.6)
        fix.write(.hold, frames: fix.hop, rate: fix.tapRate, amplitude: 0.6)
        fix.pump.runTick()
        let parked = fix.store.snapshot()
        #expect(!(parked.abLive))
        #expect(parked.deltaKind == .dspMinusTap)
        #expect(parked.holdLive)
        #expect(parked.dspLive)

        fix.setDSP(on: false)
        fix.pump.runTick()
        let off = fix.store.snapshot()
        #expect(!(off.dspLive))
        #expect(off.dsp == .silent)
        #expect(off.bypassHold == .silent)
        #expect(off.soloDelta == .silent)
        #expect(off.tone == .silent)
        #expect(!(off.abLive))
        #expect(off.lastStage == .off)
        #expect(off.hopSeq == parked.hopSeq + 1, "leaving FIR-peak align hops the TAP plot")
    }
}
