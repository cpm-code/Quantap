@testable import Quantap
import Testing

extension HALHealthLabelTests {
    @Test func cPUProbeLogLineFormat() {
        var hal = HALHealth()
        hal.ioCallbacks = 80
        hal.gridUs = 42
        hal.huntUs = 3.5
        hal.ioCycleUsage = 0.724
        var chrome = ChromeHealth()
        chrome.chromeMs = 1.23
        chrome.dspDelayHits = 5
        chrome.dspDelayMisses = 12
        var spectrum = SpectrumHealth()
        spectrum.tickMs = 2.04
        spectrum.hopsLast = 3
        var dsp = DSPLoopHealth()
        dsp.running = true
        dsp.blocks = 40
        dsp.usage = 0.91
        let line = CPUProbeLog.line(hal: hal, chrome: chrome, spectrum: spectrum, dsp: dsp)
        #expect(line.hasPrefix("cpu-probe "))
        #expect(line == "cpu-probe grid=42us hunt=3.5us chrome=1.2ms dspDelay=5/12 spectrum=2.0ms hops=3 hal=72%+ dsp=91%+")

        let idle = CPUProbeLog.line(hal: HALHealth(), chrome: ChromeHealth(), spectrum: SpectrumHealth(), dsp: DSPLoopHealth())
        #expect(idle == "cpu-probe grid=0.0us hunt=0.0us chrome=0.00ms dspDelay=0/0 spectrum=0.00ms hops=0 hal=idle dsp=off")
    }

    @Test func shownCaptureFollowsTheLabelNotEveryCallback() {
        var base = HALHealth()
        base.ioCycleUsage = 0.201
        base.ioCyclePeak = 0.301
        base.ioBufferFrames = 512
        base.ingestOn = true
        base.ioCallbacks = 40
        var tick = base
        tick.ioCallbacks = 200
        tick.ioCycleUsage = 0.204
        tick.ioCyclePeak = 0.304
        #expect(base.sameShownCapture(as: tick))
        tick.ioCallbacks = 440
        #expect(!(tick.sameShownCapture(as: base)))
        tick.ioCallbacks = 40
        tick.ioCycleUsage = 0.60
        #expect(tick.pressure)
        #expect(!(tick.sameShownCapture(as: base)))
        tick.ioCycleUsage = 0.204
        tick.ioBufferFrames = 1_024
        #expect(!(tick.sameShownCapture(as: base)))
        tick.ioBufferFrames = 512
        tick.ingestOn = false
        #expect(!(tick.sameShownCapture(as: base)))
        tick.ingestOn = true
        tick.droppedIngests = 1
        #expect(!(tick.sameShownCapture(as: base)))
        tick.droppedIngests = 0
        tick.abnormalStops = 1
        #expect(!(tick.sameShownCapture(as: base)))
        tick.abnormalStops = 0
        tick.tapOverloads = 3
        #expect(!(tick.sameShownCapture(as: base)))
        tick.tapOverloads = 0
        tick.ioCyclePeak = 0.40
        #expect(!(tick.sameShownCapture(as: base)))
    }

    @Test func shownDSPLoadFollowsThePercentNotEveryBlock() {
        var base = DSPLoopHealth()
        base.running = true
        base.usage = 0.501
        base.usagePeak = 0.611
        base.blocks = 40
        base.tapHz = 44_100.2
        base.multiplier = 16
        base.blockFrames = 4_096
        var tick = base
        tick.blocks = 90
        tick.usage = 0.504
        tick.tapHz = 44_100.4
        #expect(base.sameShownLoad(as: tick))
        tick.blocks = 140
        #expect(!(tick.sameShownLoad(as: base)))
        tick.blocks = 40
        tick.usage = 0.90
        #expect(tick.pressure)
        #expect(!(tick.sameShownLoad(as: base)))
        tick.usage = 0.40
        tick.inputSeconds = 1.4
        tick.inputCapSeconds = 2
        var calm = tick
        calm.inputSeconds = 0.2
        #expect(tick.tapInPressure)
        #expect(!(calm.tapInPressure))
        #expect(!(tick.sameShownLoad(as: calm)))
        tick.inputSeconds = 0
        tick.inputCapSeconds = 0
        tick.usage = 0.504
        tick.running = false
        #expect(!(tick.sameShownLoad(as: base)))
        tick.running = true
        tick.starvedBlocks = 1
        #expect(!(tick.sameShownLoad(as: base)))
        tick.starvedBlocks = 0
        tick.overflowDrops = 1
        #expect(!(tick.sameShownLoad(as: base)))
        tick.overflowDrops = 0
        tick.multiplier = 8
        #expect(!(tick.sameShownLoad(as: base)))
        tick.multiplier = 16
        tick.blockFrames = 2_048
        #expect(!(tick.sameShownLoad(as: base)))
        tick.blockFrames = 4_096
        tick.usagePeak = 0.70
        #expect(!(tick.sameShownLoad(as: base)))
        tick.usagePeak = 0.611
        tick.overBudgetBlocks = 1
        #expect(!(tick.sameShownLoad(as: base)))
        tick.overBudgetBlocks = 0
        tick.tapHz = StreamFormat.dvdRate
        #expect(!(tick.sameShownLoad(as: base)))
    }

    @MainActor
    @Test func publishedByteRateMatchesTheWindowLabel() {
        #expect(SessionAnalyserModel.publishedByteRate(.nan) == 0)
        #expect(SessionAnalyserModel.publishedByteRate(.infinity) == 0)
        #expect(SessionAnalyserModel.publishedByteRate(-4) == 0)
        #expect(SessionAnalyserModel.publishedByteRate(499) == 0)
        let raw = 1_040_000.0
        let published = SessionAnalyserModel.publishedByteRate(raw)
        #expect(SessionAnalyserModel.byteRateLabel(raw) == "8.3 Mbps")
        #expect(SessionAnalyserModel.byteRateLabel(published) == SessionAnalyserModel.byteRateLabel(raw))
        #expect(SessionAnalyserModel.publishedByteRate(published) == published)
        #expect(SessionAnalyserModel.publishedByteRate(500) == 0)
        #expect(SessionAnalyserModel.byteRateLabel(SessionAnalyserModel.publishedByteRate(6_250)) == "0.1 Mbps")
    }

    @Test func shownChromeAndSpectrumCostsFollowTheLabel() {
        var chrome = ChromeHealth()
        chrome.ticks = 3
        chrome.chromeMs = 1.04
        chrome.dspDelayHits = 2
        var next = chrome
        next.ticks = 4
        next.chromeMs = 1.04
        #expect(chrome.sameShownCost(as: next))
        next.ticks = 8
        #expect(!(next.sameShownCost(as: chrome)))
        next.ticks = 3
        next.chromeMs = 1.2
        #expect(!(next.sameShownCost(as: chrome)))
        next.chromeMs = 1.04
        next.dspDelayMisses = 1
        #expect(!(next.sameShownCost(as: chrome)))

        var spectrum = SpectrumHealth()
        spectrum.ticks = 20
        spectrum.tickMs = 0.04
        spectrum.hopsLast = 2
        var later = spectrum
        later.ticks = 200
        later.tickMs = 0.041
        #expect(spectrum.sameShownCost(as: later))
        later.ticks = 420
        #expect(!(later.sameShownCost(as: spectrum)))
        later.ticks = 20
        later.hopsLast = 3
        #expect(!(later.sameShownCost(as: spectrum)))
    }

    @Test func meterPresentRecordsPaintCostAndFrameLateness() {
        let monitor = MeterPresentHealthMonitor()
        let period = 1.0 / 60.0
        monitor.record(workSeconds: 0.002, intervalSeconds: period * 2, preferredHertz: 60)
        let snap = monitor.snapshot()
        #expect(snap.ticks == 1)
        #expect(abs((snap.hertz) - 60) <= 0.1)
        #expect(snap.workMs > 0)
        #expect(snap.lateMs > 0)
        monitor.reset()
        #expect(monitor.snapshot().ticks == 0)
        #expect(abs((monitor.snapshot().workMs) - 0) <= 0.0001)
    }
}
