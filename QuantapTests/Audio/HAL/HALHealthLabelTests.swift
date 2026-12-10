@testable import Quantap
import XCTest

final class HALHealthLabelTests: XCTestCase {
    func testChromeHealthCostLabelIncludesChromeAndCache() {
        var health = ChromeHealth()
        health.ticks = 12
        health.chromeMs = 1.8
        health.dspDelayHits = 40
        health.dspDelayMisses = 10
        XCTAssertTrue(health.costLabel.contains("#12"))
        XCTAssertTrue(health.costLabel.contains("chrome 1.8 ms"))
        XCTAssertTrue(health.costLabel.contains("40/50 (80% hit)"))
    }

    func testSpectrumHealthCostLabelIncludesTickAndHops() {
        var health = SpectrumHealth()
        health.ticks = 8
        health.tickMs = 2.4
        health.hopsLast = 3
        XCTAssertTrue(health.costLabel.contains("#8"))
        XCTAssertTrue(health.costLabel.contains("tick 2.4 ms"))
        XCTAssertTrue(health.costLabel.contains("3 hops last"))
    }

    func testLoadLabelUsesPercentAndFrames() {
        var health = HALHealth()
        health.ioCycleUsage = 0.42
        health.ioCyclePeak = 0.81
        health.ioBufferFrames = 512
        XCTAssertEqual(health.loadLabel, "42% now · 81% peak · 512 frames")
    }

    func testProbeLabelsDistinguishMonitorAndIngest() {
        var health = HALHealth()
        health.ioCallbacks = 12
        health.ingestOn = false
        health.probeUs = 8.2
        health.packUs = 11
        XCTAssertTrue(health.probeChipLabel.contains("IO"))
        health.ingestOn = true
        health.ioCallbacks = 0
        XCTAssertEqual(health.probeChipLabel, "IO …")
    }

    func testPressureUsesHALPressurePolicy() {
        var health = HALHealth()
        health.ioCycleUsage = 0.9
        health.ioCallbacks = 3
        health.tapOverloads = 4
        health.lastEventAt = Date()
        XCTAssertFalse(health.pressure)
        health.ioCallbacks = 80
        XCTAssertTrue(health.pressure)
    }

    func testOverloadLabelListsCounts() {
        var health = HALHealth()
        health.tapOverloads = 2
        health.outputOverloads = 1
        health.droppedIngests = 3
        XCTAssertEqual(health.overloadLabel, "Source 2 · DAC 1 · dropped 3")
        XCTAssertFalse(health.overloadLabel.contains("tap 2"), health.overloadLabel)
        XCTAssertFalse(health.overloadLabel.hasPrefix("tap "), health.overloadLabel)
        XCTAssertEqual(health.totalOverloads, 3)

        health.droppedIngests = 0
        health.abnormalStops = 0
        health.lastEventAt = nil
        XCTAssertEqual(health.overloadLabel, "Source 2 · DAC 1")

        health.abnormalStops = 4
        XCTAssertEqual(health.overloadLabel, "Source 2 · DAC 1 · IO stop 4")

        health.tapOverloads = 0
        health.outputOverloads = 0
        health.abnormalStops = 0
        XCTAssertEqual(health.overloadLabel, "Source 0 · DAC 0")
        XCTAssertFalse(health.overloadLabel.contains("tap "), health.overloadLabel)
    }

    func testIOBudgetSampleRateUsesTheShared441Floor() {
        XCTAssertEqual(quantap_hal_io_budget_sample_rate(StreamFormat.minRate), StreamFormat.minRate)
        XCTAssertEqual(quantap_hal_io_budget_sample_rate(7_999), StreamFormat.dvdRate)
        XCTAssertEqual(quantap_hal_io_budget_sample_rate(8_000), StreamFormat.dvdRate)
        XCTAssertEqual(quantap_hal_io_budget_sample_rate(32_000), StreamFormat.dvdRate)
        XCTAssertEqual(quantap_hal_io_budget_sample_rate(44_099), StreamFormat.dvdRate)
        XCTAssertEqual(quantap_hal_io_budget_sample_rate(0), StreamFormat.dvdRate)
        XCTAssertEqual(quantap_hal_io_budget_sample_rate(-1), StreamFormat.dvdRate)
        XCTAssertEqual(quantap_hal_io_budget_sample_rate(StreamFormat.cdRate), StreamFormat.cdRate)
        XCTAssertEqual(quantap_hal_io_budget_sample_rate(.infinity), .infinity)
        XCTAssertEqual(quantap_hal_io_budget_sample_rate(-.infinity), StreamFormat.dvdRate)
        XCTAssertEqual(quantap_hal_io_budget_sample_rate(.nan), StreamFormat.dvdRate)
    }

    func testLoadEMAColdStartCapAndBlend() {
        XCTAssertEqual(quantap_hal_io_load_warn_next_ema(0, 0.10), 0.10, accuracy: 1e-12)
        XCTAssertEqual(quantap_hal_io_load_warn_next_ema(0, 0), 0)
        XCTAssertEqual(quantap_hal_io_load_warn_next_ema(0, 2.60), quantap_hal_io_load_warn_cold_start_cap(), accuracy: 1e-12)
        XCTAssertEqual(
            quantap_hal_io_load_warn_next_ema(0, quantap_hal_io_load_warn_cold_start_cap()),
            quantap_hal_io_load_warn_cold_start_cap(),
            accuracy: 1e-12
        )
        XCTAssertEqual(quantap_hal_io_load_warn_next_ema(0, -1), -1, accuracy: 1e-12)
        XCTAssertEqual(quantap_hal_io_load_warn_next_ema(0, -.infinity), -.infinity)
        XCTAssertEqual(quantap_hal_io_load_warn_next_ema(0, .infinity), quantap_hal_io_load_warn_cold_start_cap(), accuracy: 1e-12)
        XCTAssertTrue(quantap_hal_io_load_warn_next_ema(0, .nan).isNaN)
        XCTAssertEqual(
            quantap_hal_io_load_warn_next_ema(0.20, 0.40),
            0.20 * quantap_hal_io_load_warn_ema_keep() + 0.40 * quantap_hal_io_load_warn_ema_blend(),
            accuracy: 1e-12
        )
        XCTAssertTrue(quantap_hal_io_load_warn_next_ema(0.20, .nan).isNaN)
        XCTAssertTrue(quantap_hal_io_load_warn_next_ema(.nan, 0.20).isNaN)
        XCTAssertEqual(quantap_hal_io_load_warn_fire_at(), 0.70, accuracy: 1e-12)
        XCTAssertEqual(quantap_hal_io_load_warn_clear_at(), 0.45, accuracy: 1e-12)
        XCTAssertEqual(quantap_hal_io_load_warn_min_callbacks(), HALPressure.quietCallbacks)
        XCTAssertLessThan(quantap_hal_io_load_warn_clear_at(), quantap_hal_io_load_warn_fire_at())
        XCTAssertLessThan(quantap_hal_io_load_warn_cold_start_cap(), quantap_hal_io_load_warn_clear_at())
    }

    func testWarnStateFiresOnSustainedAverageAndLatches() {
        var fire = false
        var warned = false
        (fire, warned) = ioLoadNextWarnState(usageEMA: quantap_hal_io_load_warn_fire_at(), callbacks: quantap_hal_io_load_warn_min_callbacks() - 1, warned: false)
        XCTAssertFalse(fire)
        XCTAssertFalse(warned)

        (fire, warned) = ioLoadNextWarnState(usageEMA: quantap_hal_io_load_warn_fire_at() - 0.001, callbacks: 100, warned: false)
        XCTAssertFalse(fire)
        XCTAssertFalse(warned)

        (fire, warned) = ioLoadNextWarnState(usageEMA: quantap_hal_io_load_warn_fire_at(), callbacks: 0, warned: false)
        XCTAssertFalse(fire)

        (fire, warned) = ioLoadNextWarnState(usageEMA: quantap_hal_io_load_warn_fire_at(), callbacks: quantap_hal_io_load_warn_min_callbacks(), warned: false)
        XCTAssertTrue(fire)
        XCTAssertTrue(warned)

        (fire, warned) = ioLoadNextWarnState(usageEMA: .infinity, callbacks: quantap_hal_io_load_warn_min_callbacks(), warned: warned)
        XCTAssertFalse(fire, "already latched")
        XCTAssertTrue(warned)

        (fire, warned) = ioLoadNextWarnState(usageEMA: quantap_hal_io_load_warn_clear_at(), callbacks: 100, warned: warned)
        XCTAssertFalse(fire)
        XCTAssertTrue(warned, "clear is strictly below clearAt")

        (fire, warned) = ioLoadNextWarnState(usageEMA: quantap_hal_io_load_warn_clear_at() - 0.001, callbacks: 100, warned: warned)
        XCTAssertFalse(fire)
        XCTAssertFalse(warned)

        (fire, warned) = ioLoadNextWarnState(usageEMA: .infinity, callbacks: quantap_hal_io_load_warn_min_callbacks(), warned: false)
        XCTAssertTrue(fire)
        XCTAssertTrue(warned)

        (fire, warned) = ioLoadNextWarnState(usageEMA: -.infinity, callbacks: 100, warned: warned)
        XCTAssertFalse(fire)
        XCTAssertFalse(warned)

        warned = true
        (fire, warned) = ioLoadNextWarnState(usageEMA: .nan, callbacks: 100, warned: warned)
        XCTAssertFalse(fire)
        XCTAssertTrue(warned, "NaN must not clear or fire")

        (fire, warned) = ioLoadNextWarnState(usageEMA: .nan, callbacks: 100, warned: false)
        XCTAssertFalse(fire)
        XCTAssertFalse(warned)
    }

    func testIsolatedPreemptedSlicesDoNotCrossTheLogThreshold() {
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
        XCTAssertEqual(fires, 0)
        XCTAssertFalse(warned)
        XCTAssertLessThan(ema, quantap_hal_io_load_warn_fire_at())
    }

    func testSustainedLoadLogsOnceUntilTheAverageClears() {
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
        XCTAssertEqual(fires, 1)
        XCTAssertGreaterThanOrEqual(ema, quantap_hal_io_load_warn_fire_at())
        XCTAssertTrue(warned)
        for i in 41...80 {
            step(0.05, UInt64(i))
        }
        XCTAssertEqual(fires, 1)
        XCTAssertFalse(warned)
        XCTAssertLessThan(ema, quantap_hal_io_load_warn_clear_at())
        for i in 81...120 {
            step(0.95, UInt64(i))
        }
        XCTAssertEqual(fires, 2)
    }

    func testDSPLoadLabelOffOnlyWhenDisabled() {
        var health = DSPLoopHealth()
        XCTAssertEqual(health.loadLabel, "DSP off")
        XCTAssertEqual(health.statusText, "DSP off")

        var chrome = QuantapSourceToSinkDSPChrome()
        chrome.dspOn = 1
        health.applySourceToSinkChrome(chrome, live: true, priorPeak: 0)
        XCTAssertEqual(health.loadLabel, "DSP starting…")
        XCTAssertNotEqual(health.loadLabel, "DSP off")
        XCTAssertEqual(health.statusText, "DSP starting…")
    }

    func testDSPLoadLabelShowsWorkWhenOnAndRunning() {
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
        XCTAssertTrue(health.showsLoad)
        XCTAssertFalse(health.loadLabel.contains("DSP off"))
        XCTAssertTrue(health.loadLabel.contains("now"))
    }

    func testDSPLoadLabelOffWhenSessionNotLive() {
        var chrome = QuantapSourceToSinkDSPChrome()
        chrome.dspOn = 1
        var health = DSPLoopHealth()
        health.applySourceToSinkChrome(chrome, live: false, priorPeak: 0)
        XCTAssertEqual(health.loadLabel, "DSP off")
    }
}

private func ioLoadNextWarnState(usageEMA: Double, callbacks: UInt64, warned: Bool) -> (fire: Bool, warned: Bool) {
    var fire: Int32 = 0
    var outWarned: Int32 = 0
    quantap_hal_io_load_warn_next_state(usageEMA, callbacks, warned ? 1 : 0, &fire, &outWarned)
    return (fire != 0, outWarned != 0)
}
