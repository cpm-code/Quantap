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

    @Test func iOBudgetSampleRateUsesTheShared441Floor() {
        #expect(quantap_hal_io_budget_sample_rate(StreamFormat.minRate) == StreamFormat.minRate)
        #expect(quantap_hal_io_budget_sample_rate(7_999) == StreamFormat.dvdRate)
        #expect(quantap_hal_io_budget_sample_rate(8_000) == StreamFormat.dvdRate)
        #expect(quantap_hal_io_budget_sample_rate(32_000) == StreamFormat.dvdRate)
        #expect(quantap_hal_io_budget_sample_rate(44_099) == StreamFormat.dvdRate)
        #expect(quantap_hal_io_budget_sample_rate(0) == StreamFormat.dvdRate)
        #expect(quantap_hal_io_budget_sample_rate(-1) == StreamFormat.dvdRate)
        #expect(quantap_hal_io_budget_sample_rate(StreamFormat.cdRate) == StreamFormat.cdRate)
        #expect(quantap_hal_io_budget_sample_rate(.infinity) == .infinity)
        #expect(quantap_hal_io_budget_sample_rate(-.infinity) == StreamFormat.dvdRate)
        #expect(quantap_hal_io_budget_sample_rate(.nan) == StreamFormat.dvdRate)
    }

    @Test func loadEMAColdStartCapAndBlend() {
        #expect(abs(quantap_hal_io_load_warn_next_ema(0, 0.10) - 0.10) <= 1e-12)
        #expect(quantap_hal_io_load_warn_next_ema(0, 0) == 0)
        #expect(abs(quantap_hal_io_load_warn_next_ema(0, 2.60) - quantap_hal_io_load_warn_cold_start_cap()) <= 1e-12)
        #expect(abs(quantap_hal_io_load_warn_next_ema(0, quantap_hal_io_load_warn_cold_start_cap()) - quantap_hal_io_load_warn_cold_start_cap()) <= 1e-12)
        #expect(abs(quantap_hal_io_load_warn_next_ema(0, -1) - -1) <= 1e-12)
        #expect(quantap_hal_io_load_warn_next_ema(0, -.infinity) == -.infinity)
        #expect(abs(quantap_hal_io_load_warn_next_ema(0, .infinity) - quantap_hal_io_load_warn_cold_start_cap()) <= 1e-12)
        #expect(quantap_hal_io_load_warn_next_ema(0, .nan).isNaN)
        #expect(abs(quantap_hal_io_load_warn_next_ema(0.20, 0.40) - (0.20 * quantap_hal_io_load_warn_ema_keep() + 0.40 * quantap_hal_io_load_warn_ema_blend())) <= 1e-12)
        #expect(quantap_hal_io_load_warn_next_ema(0.20, .nan).isNaN)
        #expect(quantap_hal_io_load_warn_next_ema(.nan, 0.20).isNaN)
        #expect(abs(quantap_hal_io_load_warn_fire_at() - 0.70) <= 1e-12)
        #expect(abs(quantap_hal_io_load_warn_clear_at() - 0.45) <= 1e-12)
        #expect(quantap_hal_io_load_warn_min_callbacks() == HALPressure.quietCallbacks)
        #expect(quantap_hal_io_load_warn_clear_at() < quantap_hal_io_load_warn_fire_at())
        #expect(quantap_hal_io_load_warn_cold_start_cap() < quantap_hal_io_load_warn_clear_at())
    }

    @Test func warnStateFiresOnSustainedAverageAndLatches() {
        var fire = false
        var warned = false
        (fire, warned) = ioLoadNextWarnState(usageEMA: quantap_hal_io_load_warn_fire_at(), callbacks: quantap_hal_io_load_warn_min_callbacks() - 1, warned: false)
        #expect(!fire)
        #expect(!warned)

        (fire, warned) = ioLoadNextWarnState(usageEMA: quantap_hal_io_load_warn_fire_at() - 0.001, callbacks: 100, warned: false)
        #expect(!fire)
        #expect(!warned)

        (fire, warned) = ioLoadNextWarnState(usageEMA: quantap_hal_io_load_warn_fire_at(), callbacks: 0, warned: false)
        #expect(!fire)

        (fire, warned) = ioLoadNextWarnState(usageEMA: quantap_hal_io_load_warn_fire_at(), callbacks: quantap_hal_io_load_warn_min_callbacks(), warned: false)
        #expect(fire)
        #expect(warned)

        (fire, warned) = ioLoadNextWarnState(usageEMA: .infinity, callbacks: quantap_hal_io_load_warn_min_callbacks(), warned: warned)
        #expect(!fire, "already latched")
        #expect(warned)

        (fire, warned) = ioLoadNextWarnState(usageEMA: quantap_hal_io_load_warn_clear_at(), callbacks: 100, warned: warned)
        #expect(!fire)
        #expect(warned, "clear is strictly below clearAt")

        (fire, warned) = ioLoadNextWarnState(usageEMA: quantap_hal_io_load_warn_clear_at() - 0.001, callbacks: 100, warned: warned)
        #expect(!fire)
        #expect(!warned)

        (fire, warned) = ioLoadNextWarnState(usageEMA: .infinity, callbacks: quantap_hal_io_load_warn_min_callbacks(), warned: false)
        #expect(fire)
        #expect(warned)

        (fire, warned) = ioLoadNextWarnState(usageEMA: -.infinity, callbacks: 100, warned: warned)
        #expect(!fire)
        #expect(!warned)

        warned = true
        (fire, warned) = ioLoadNextWarnState(usageEMA: .nan, callbacks: 100, warned: warned)
        #expect(!fire)
        #expect(warned, "NaN must not clear or fire")

        (fire, warned) = ioLoadNextWarnState(usageEMA: .nan, callbacks: 100, warned: false)
        #expect(!fire)
        #expect(!warned)
    }

    @Test func isolatedPreemptedSlicesDoNotCrossTheLogThreshold() {
        var ema = 0.0
        var warned = false
        var fires = 0
        var callbacks: UInt64 = 0
        func step(_ sample: Double) {
            callbacks += 1
            ema = quantap_hal_io_load_warn_next_ema(ema, sample)
            let next = ioLoadNextWarnState(usageEMA: ema, callbacks: callbacks, warned: warned)
            if next.fire { fires += 1 }
            warned = next.warned
        }
        for _ in 0..<40 {
            step(0.08)
        }
        step(1.15)
        for _ in 0..<120 {
            step(0.08)
        }
        step(2.60)
        for _ in 0..<60 {
            step(0.08)
        }
        step(1.28)
        #expect(fires == 0)
        #expect(!warned)
        #expect(ema < quantap_hal_io_load_warn_fire_at())
    }

    @Test func sustainedLoadLogsOnceUntilTheAverageClears() {
        var ema = 0.0
        var warned = false
        var fires = 0
        func step(_ sample: Double, _ callbacks: UInt64) {
            ema = quantap_hal_io_load_warn_next_ema(ema, sample)
            let next = ioLoadNextWarnState(usageEMA: ema, callbacks: callbacks, warned: warned)
            if next.fire { fires += 1 }
            warned = next.warned
        }
        for i in 1...40 {
            step(0.95, UInt64(i))
        }
        #expect(fires == 1)
        #expect(ema >= quantap_hal_io_load_warn_fire_at())
        #expect(warned)
        for i in 41...80 {
            step(0.05, UInt64(i))
        }
        #expect(fires == 1)
        #expect(!warned)
        #expect(ema < quantap_hal_io_load_warn_clear_at())
        for i in 81...120 {
            step(0.95, UInt64(i))
        }
        #expect(fires == 2)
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

private func ioLoadNextWarnState(usageEMA: Double, callbacks: UInt64, warned: Bool) -> (fire: Bool, warned: Bool) {
    var fire: Int32 = 0
    var outWarned: Int32 = 0
    quantap_hal_io_load_warn_next_state(usageEMA, callbacks, warned ? 1 : 0, &fire, &outWarned)
    return (fire != 0, outWarned != 0)
}
