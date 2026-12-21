@testable import Quantap
import Testing

struct HALHealthLabelTests {
    @Test func chromeHealthCostLabelIncludesChromeAndCache() {
        var health = ChromeHealth()
        health.ticks = 12
        health.chromeMs = 1.8
        health.dspDelayHits = 40
        health.dspDelayMisses = 10
        #expect(health.costLabel.contains("#12"))
        #expect(health.costLabel.contains("chrome 1.8 ms"))
        #expect(health.costLabel.contains("40/50 (80% hit)"))
    }

    @Test func spectrumHealthCostLabelIncludesTickAndHops() {
        var health = SpectrumHealth()
        health.ticks = 8
        health.tickMs = 2.4
        health.hopsLast = 3
        #expect(health.costLabel.contains("#8"))
        #expect(health.costLabel.contains("tick 2.4 ms"))
        #expect(health.costLabel.contains("3 hops last"))
    }

    @Test func loadLabelUsesPercentAndFrames() {
        var health = HALHealth()
        health.ioCycleUsage = 0.42
        health.ioCyclePeak = 0.81
        health.ioBufferFrames = 512
        #expect(health.loadLabel == "42% now · 81% peak · 512 frames")
    }

    @Test func probeLabelsDistinguishMonitorAndIngest() {
        var health = HALHealth()
        health.ioCallbacks = 12
        health.ingestOn = false
        health.probeUs = 8.2
        health.packUs = 11
        #expect(health.probeChipLabel.contains("IO"))
        health.ingestOn = true
        health.ioCallbacks = 0
        #expect(health.probeChipLabel == "IO …")
    }

    @Test func pressureUsesHALPressurePolicy() {
        var health = HALHealth()
        health.ioCycleUsage = 0.9
        health.ioCallbacks = 3
        health.tapOverloads = 4
        health.lastEventAt = Date()
        #expect(!(health.pressure))
        health.ioCallbacks = 80
        #expect(health.pressure)
    }

    @Test func overloadLabelListsCounts() {
        var health = HALHealth()
        health.tapOverloads = 2
        health.outputOverloads = 1
        health.droppedIngests = 3
        #expect(health.overloadLabel == "Source 2 · DAC 1 · dropped 3")
        #expect(!(health.overloadLabel.contains("tap 2")), "\(health.overloadLabel)")
        #expect(!(health.overloadLabel.hasPrefix("tap ")), "\(health.overloadLabel)")
        #expect(health.totalOverloads == 3)

        health.droppedIngests = 0
        health.abnormalStops = 0
        health.lastEventAt = nil
        #expect(health.overloadLabel == "Source 2 · DAC 1")

        health.abnormalStops = 4
        #expect(health.overloadLabel == "Source 2 · DAC 1 · IO stop 4")

        health.tapOverloads = 0
        health.outputOverloads = 0
        health.abnormalStops = 0
        #expect(health.overloadLabel == "Source 0 · DAC 0")
        #expect(!(health.overloadLabel.contains("tap ")), "\(health.overloadLabel)")
    }

    @Test func dSPLoadLabelOffOnlyWhenDisabled() {
        var health = DSPLoopHealth()
        #expect(health.loadLabel == "DSP off")
        #expect(health.statusText == "DSP off")

        var chrome = QuantapSourceToSinkDSPChrome()
        chrome.dspOn = 1
        health.applySourceToSinkChrome(chrome, live: true, priorPeak: 0)
        #expect(health.loadLabel == "DSP starting…")
        #expect(health.loadLabel != "DSP off")
        #expect(health.statusText == "DSP starting…")
    }

    @Test func dSPLoadLabelShowsWorkWhenOnAndRunning() {
        var chrome = QuantapSourceToSinkDSPChrome()
        chrome.dspOn = 1
        chrome.running = 1
        chrome.dspLive = 1
        chrome.blocks = 12
        chrome.blockFrames = 4_096
        chrome.tapRate = StreamFormat.cdRate
        chrome.totalNs = 1_000_000
        var health = DSPLoopHealth()
        health.applySourceToSinkChrome(chrome, live: true, priorPeak: 0)
        #expect(health.showsLoad)
        #expect(!(health.loadLabel.contains("DSP off")))
        #expect(health.loadLabel.contains("now"))
    }

    @Test func dSPLoadLabelOffWhenSessionNotLive() {
        var chrome = QuantapSourceToSinkDSPChrome()
        chrome.dspOn = 1
        var health = DSPLoopHealth()
        health.applySourceToSinkChrome(chrome, live: false, priorPeak: 0)
        #expect(health.loadLabel == "DSP off")
    }
}
