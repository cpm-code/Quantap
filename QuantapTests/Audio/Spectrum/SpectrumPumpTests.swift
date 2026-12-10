import CoreAudio
@testable import Quantap
import XCTest

/// Spectrum pump branches. Display path only — these ticks never touch the DAC.
final class SpectrumPumpTests: XCTestCase {
    func testClosedAnalyserStopsTheFFT() {
        let fix = SpectrumPumpHarness()
        defer { fix.shutdown() }
        fix.pump.notePumpWanted(true)
        fix.pump.finishSpectrumQueue()
        XCTAssertTrue(fix.pump.spectrumLiveApplied)
        fix.pump.notePanelShown(false)
        fix.pump.finishSpectrumQueue()
        XCTAssertFalse(fix.pump.spectrumLiveApplied)
        fix.pump.notePanelShown(true)
        fix.pump.finishSpectrumQueue()
        XCTAssertTrue(fix.pump.spectrumLiveApplied)
    }

    func testMissingEngineAndDisabledFFTPublishNothing() {
        let store = SpectrumStore()
        let utilityPump = AnalyserUtilityPump.create()
        defer { AnalyserUtilityPump.destroy(utilityPump) }
        let missing = SpectrumPump(store: store, utilityPump: utilityPump)
        missing.runTick()
        XCTAssertEqual(store.snapshot().hopSeq, 0)
        missing.notePumpWanted(true)
        missing.finishSpectrumQueue()
        missing.runTick()
        XCTAssertEqual(store.snapshot().hopSeq, 0)
        missing.notePumpWanted(false)
        missing.finishSpectrumQueue()
        missing.notePumpWanted(false)
        missing.finishSpectrumQueue()
        missing.notePumpWanted(true)
        missing.finishSpectrumQueue()
        XCTAssertEqual(store.snapshot().hopSeq, 0)

        let fix = SpectrumPumpHarness()
        defer { fix.shutdown() }
        fix.write(.tap, frames: fix.fftN, rate: fix.tapRate, amplitude: 0.5)
        fix.pump.setSpectrumEnable(.off)
        fix.pump.finishSpectrumQueue()
        fix.pump.spectrumTapFeed.setArmed(true)
        fix.write(.tap, frames: fix.fftN, rate: fix.tapRate, amplitude: 0.5)
        fix.pump.runTick()
        XCTAssertEqual(fix.store.snapshot().hopSeq, 0)
        XCTAssertEqual(fix.store.snapshot().tap, .silent)
    }

    func testTapHopThenIdleKeepsTheFrame() {
        let fix = SpectrumPumpHarness()
        defer { fix.shutdown() }
        fix.pump.runTick()
        XCTAssertEqual(fix.store.snapshot().hopSeq, 0)

        fix.write(.tap, frames: fix.fftN, rate: fix.tapRate, amplitude: 0.5)
        fix.pump.runTick()
        let frame = fix.store.snapshot()
        XCTAssertEqual(frame.hopSeq, 1)
        XCTAssertEqual(frame.tap.fftSize, fix.fftN)
        XCTAssertEqual(frame.tap.sampleRate, fix.tapRate)
        XCTAssertFalse(frame.tap.db.isEmpty)
        XCTAssertFalse(frame.dspLive)
        XCTAssertEqual(frame.dsp, .silent)
        XCTAssertEqual(frame.lastStage, .off)
        XCTAssertEqual(fix.store.snapshotChrome().sourceOutBits, frame.sourceOutBits)

        fix.pump.runTick()
        XCTAssertEqual(fix.store.snapshot().hopSeq, 1)
        XCTAssertEqual(fix.store.snapshot().tap.db, frame.tap.db)
    }

    func testSourceOutGridDepthSwitchSilenceAndDSPUntouched() {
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
        XCTAssertEqual(silent16.sourceOutBits, 16)
        XCTAssertEqual(silent16.dsp, .silent)
        XCTAssertEqual(silent16.shaped, .silent)
        let peak16 = silent16.tap.db.filter(\.isFinite).max() ?? 0
        XCTAssertEqual(Double(peak16), SpectrumBitFloor.levelDb16, accuracy: 0.05, "int16 grid Source hush pins at the 16-bit mark")

        fix.setSource(payloadBits: 24, confirmWindows: AudioFormatAnalyzer.confirmWindows, musicBits: 24)
        fix.pump.resetSpectrumState()
        fix.pump.finishSpectrumQueue()
        hush.withUnsafeBufferPointer { buf in
            fix.pump.spectrumTapFeed.writeInterleaved(buf.baseAddress!, frames: n, sampleRate: fix.tapRate)
        }
        fix.pump.runTick()
        let live24 = fix.store.snapshot()
        XCTAssertEqual(live24.sourceOutBits, 24)
        let peak24 = live24.tap.db.filter(\.isFinite).max() ?? Float(SpectrumMode.floorDb)
        XCTAssertGreaterThan(Double(peak24), SpectrumBitFloor.levelDb24 + 6, "int24 Source sees the hush LSB above the bit mark")
        XCTAssertLessThan(Double(peak24), SpectrumBitFloor.levelDb16 - 1, "24-bit LSB stays under the 16-bit mark")

        fix.pump.resetSpectrumState()
        fix.pump.finishSpectrumQueue()
        let zeros = [Float](repeating: 0, count: n * 2)
        zeros.withUnsafeBufferPointer { buf in
            fix.pump.spectrumTapFeed.writeInterleaved(buf.baseAddress!, frames: n, sampleRate: fix.tapRate)
        }
        fix.pump.runTick()
        let silent = fix.store.snapshot()
        XCTAssertEqual(silent.sourceOutBits, 24)
        let peakZ = silent.tap.db.filter(\.isFinite).max() ?? 0
        XCTAssertEqual(Double(peakZ), SpectrumBitFloor.levelDb24, accuracy: 0.05, "digital silence pins at the 24-bit mark")

        XCTAssertEqual(silent.dsp, .silent)
        XCTAssertEqual(silent.shaped, .silent)
    }

    func testMetersCountEachFrameOnceAcrossOverlappingHops() {
        let fix = SpectrumPumpHarness()
        defer { fix.shutdown() }
        let hop = fix.hop
        XCTAssertLessThan(hop, fix.fftN)

        fix.write(.tap, frames: fix.fftN, rate: fix.tapRate, amplitude: 0.5)
        fix.pump.runTick()
        XCTAssertEqual(fix.store.snapshot().hopSeq, 1)
        XCTAssertEqual(fix.store.snapshot().meters.clipCount, 0)

        fix.writeClipped(.tap, frames: hop, rate: fix.tapRate)
        fix.pump.runTick()
        XCTAssertEqual(fix.store.snapshot().hopSeq, 2)
        XCTAssertEqual(fix.store.snapshot().meters.clipCount, hop, "one hop of clipped frames, not the whole window")

        fix.pump.runTick()
        XCTAssertEqual(fix.store.snapshot().hopSeq, 2, "idle tick does not re-meter")
        XCTAssertEqual(fix.store.snapshot().meters.clipCount, hop)

        fix.writeClipped(.tap, frames: 3 * hop, rate: fix.tapRate)
        fix.pump.runTick()
        XCTAssertEqual(fix.store.snapshot().meters.clipCount, 4 * hop, "a late hop meters every frame that arrived")

        fix.pump.resetSpectrumState()
        fix.pump.finishSpectrumQueue()
        XCTAssertEqual(fix.store.snapshot().meters.clipCount, 0)
        fix.writeClipped(.tap, frames: hop, rate: fix.tapRate)
        fix.pump.runTick()
        XCTAssertEqual(fix.store.snapshot().meters.clipCount, 5 * hop)

        fix.setDSP(on: true, multiplier: 2)
        let dspRate = fix.tapRate * 2
        let dspHop = SpectrumUsagePlan.resolve(sampleRate: dspRate).hopFrames
        fix.write(.dsp, frames: fix.frames(for: dspRate), rate: dspRate, amplitude: 0.25)
        fix.write(.tap, frames: hop, rate: fix.tapRate, amplitude: 0.5)
        fix.pump.runTick()
        XCTAssertTrue(fix.store.snapshot().dspLive)
        XCTAssertEqual(fix.store.snapshot().meters.clipCount, 5 * hop)
        fix.writeClipped(.dsp, frames: dspHop, rate: dspRate)
        fix.write(.tap, frames: hop, rate: fix.tapRate, amplitude: 0.5)
        fix.pump.runTick()
        XCTAssertEqual(fix.store.snapshot().meters.clipCount, 5 * hop, "DSP clips leave the Source count alone")
    }

    func testDSPOffMovesSourceToTheNewestTapAndClearsDSP() {
        let fix = SpectrumPumpHarness()
        defer { fix.shutdown() }
        fix.setDSP(on: true, multiplier: 2)
        fix.write(.tap, frames: fix.fftN, rate: fix.tapRate, amplitude: 0.5)
        fix.write(.hold, frames: fix.fftN, rate: fix.tapRate, amplitude: 0.5)
        let dspRate = fix.tapRate * 2
        fix.write(.dsp, frames: fix.frames(for: dspRate), rate: dspRate, amplitude: 0.25)
        fix.pump.runTick()
        XCTAssertTrue(fix.store.snapshot().dspLive)
        XCTAssertEqual(fix.store.snapshot().lastStage, .hpTPDF)
        XCTAssertEqual(fix.store.snapshot().tap.fftSize, 32_768)
        XCTAssertEqual(fix.store.snapshot().dsp.fftSize, 32_768)
        XCTAssertFalse(fix.store.snapshot().dsp.db.isEmpty)

        fix.setDSP(on: false)
        fix.pump.runTick()
        let cleared = fix.store.snapshot()
        XCTAssertEqual(cleared.hopSeq, 2)
        XCTAssertFalse(cleared.tap.db.isEmpty)
        XCTAssertFalse(cleared.dspLive)
        XCTAssertEqual(cleared.dsp, .silent)
        XCTAssertEqual(cleared.lastStage, .off)
        XCTAssertEqual(cleared.bypassHold, .silent)
        XCTAssertEqual(cleared.soloDelta, .silent)
        XCTAssertEqual(cleared.tone, .silent)
        XCTAssertFalse(cleared.abLive)

        fix.pump.runTick()
        XCTAssertEqual(fix.store.snapshot().hopSeq, 2, "no ready hop, so the published frame stays")
    }

    func testEveryOverlayJobAndTheClearPaths() {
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
        XCTAssertEqual(frame.hopSeq, 1)
        XCTAssertEqual(frame.tap.fftSize, 32_768)
        XCTAssertEqual(frame.dsp.fftSize, frame.tap.fftSize)
        let pipeFFT = SpectrumUsagePlan.resolve(sampleRate: dspRate).fftSize.rawValue
        XCTAssertEqual(frame.bypassHold.fftSize, pipeFFT)
        XCTAssertFalse(frame.tone.db.isEmpty)
        XCTAssertGreaterThan(frame.tone.db.max() ?? -200, -60, "Tone carries the 1 kHz tone")
        XCTAssertEqual(frame.tone.fftSize, frame.tap.fftSize)
        XCTAssertEqual(frame.tone.sampleRate, frame.tap.sampleRate, accuracy: 0.5)
        XCTAssertFalse(frame.tap.db.isEmpty)
        XCTAssertFalse(frame.dsp.db.isEmpty)
        XCTAssertFalse(frame.delta.db.isEmpty)
        XCTAssertFalse(frame.bypassHold.db.isEmpty)
        XCTAssertTrue(frame.dspLive)
        XCTAssertTrue(frame.abLive)
        XCTAssertTrue(frame.holdLive)
        XCTAssertEqual(frame.deltaKind, .dspMinusTap)
        XCTAssertEqual(frame.deltaTitle, "DSP Unshaped − Source")
        XCTAssertEqual(frame.deltaKind, SpectrumDeltaKind.resolve(dspLive: frame.dspLive, a: .dsp, b: .source))
        XCTAssertEqual(frame.lastStage, .hpTPDFShaped)
        XCTAssertEqual(frame.lastStage, SpectrumLastStageView.resolve(dspLive: true, multiplier: 4))

        fix.pump.runTick()
        XCTAssertEqual(fix.store.snapshot().hopSeq, 1)

        fix.setDSP(on: true, multiplier: 4, hold: true)
        fix.write(.tap, frames: fix.hop, rate: fix.tapRate, amplitude: 0.6)
        fix.write(.hold, frames: fix.hop, rate: fix.tapRate, amplitude: 0.6)
        fix.pump.runTick()
        let parked = fix.store.snapshot()
        XCTAssertFalse(parked.abLive)
        XCTAssertEqual(parked.deltaKind, .dspMinusTap)
        XCTAssertTrue(parked.holdLive)
        XCTAssertTrue(parked.dspLive)

        fix.setDSP(on: false)
        fix.pump.runTick()
        let off = fix.store.snapshot()
        XCTAssertFalse(off.dspLive)
        XCTAssertEqual(off.dsp, .silent)
        XCTAssertEqual(off.bypassHold, .silent)
        XCTAssertEqual(off.soloDelta, .silent)
        XCTAssertEqual(off.tone, .silent)
        XCTAssertFalse(off.abLive)
        XCTAssertEqual(off.lastStage, .off)
        XCTAssertEqual(off.hopSeq, parked.hopSeq + 1, "leaving FIR-peak align hops the TAP plot")
    }
}
