import Darwin
import Foundation

enum DSPLoopClock {
    static func ns() -> UInt64 {
        clock_gettime_nsec_np(CLOCK_UPTIME_RAW)
    }
}

struct DSPBlockNanos: Equatable, Sendable {
    var widen: UInt64 = 0
    var peq: UInt64 = 0
    var render: UInt64 = 0
    var limit: UInt64 = 0
    var pack: UInt64 = 0
    var meter: UInt64 = 0
    var xfeed: UInt64 = 0
}

struct DSPLoopHealth: Equatable, Sendable {
    var tapHz: Double = 0
    var blockFrames: Int = 0
    var multiplier: Int = 0
    var budgetMs: Double = 0
    var usage: Double = 0
    var usagePeak: Double = 0
    var inputSeconds: Double = 0
    var inputCapSeconds: Double = 0
    var overflowDrops: UInt64 = 0
    var lastOverflowAge: TimeInterval?
    var starvedBlocks: UInt64 = 0
    var overBudgetBlocks: UInt64 = 0
    var blocks: UInt64 = 0
    var enabled: Bool = false
    var running: Bool = false

    var pressure: Bool {
        quantap_dsp_loop_pressure_is_pressed(
            usage,
            blocks,
            overflowDrops,
            lastOverflowAge == nil ? Int32(0) : Int32(1),
            lastOverflowAge ?? 0,
            inputSeconds,
            inputCapSeconds
        ) != 0
    }

    var tapInPressure: Bool {
        quantap_dsp_loop_pressure_tap_in_pressed(
            blocks,
            overflowDrops,
            lastOverflowAge == nil ? Int32(0) : Int32(1),
            lastOverflowAge ?? 0,
            inputSeconds,
            inputCapSeconds
        ) != 0
    }

    func sameShownLoad(as other: DSPLoopHealth) -> Bool {
        enabled == other.enabled
            && running == other.running
            && pressure == other.pressure
            && tapInPressure == other.tapInPressure
            && starvedBlocks == other.starvedBlocks
            && overflowDrops == other.overflowDrops
            && Int(tapHz.rounded()) == Int(other.tapHz.rounded())
            && multiplier == other.multiplier
            && blockFrames == other.blockFrames
            && Int((usage * 100).rounded()) == Int((other.usage * 100).rounded())
            && Int((usagePeak * 100).rounded()) == Int((other.usagePeak * 100).rounded())
            && blocks / 100 == other.blocks / 100
            && overBudgetBlocks == other.overBudgetBlocks
    }

    var showsLoad: Bool {
        (enabled || running) && running && blocks > 0
    }

    var nowPercentText: String {
        showsLoad ? "\(Int((usage * 100).rounded()))%" : "—"
    }

    var peakPercentText: String {
        showsLoad ? "\(Int((usagePeak * 100).rounded()))%" : "—"
    }

    var framesText: String {
        showsLoad && blockFrames > 0 ? "\(blockFrames) fr" : "—"
    }

    var rateBudgetText: String {
        guard showsLoad else { return "" }
        let hz = tapHz >= 1_000 ? String(format: "%.1f kHz", tapHz / 1_000) : "— Hz"
        return "\(hz) · \(healthMillisecondsLabel(budgetMs))"
    }

    var statusText: String {
        if !enabled && !running { return "DSP off" }
        if !running || blocks == 0 { return "DSP starting…" }
        return overloadLabel
    }

    var loadLabel: String {
        if !showsLoad { return statusText }
        return "\(nowPercentText) now · \(peakPercentText) peak · \(framesText) · \(rateBudgetText) budget"
    }

    mutating func applySourceToSinkChrome(_ chrome: QuantapSourceToSinkDSPChrome, live: Bool, priorPeak: Double) {
        enabled = live && chrome.dspOn != 0
        running = live && (chrome.running != 0 || chrome.dspLive != 0)
        tapHz = chrome.tapRate
        blockFrames = Int(chrome.blockFrames)
        multiplier = max(Int(chrome.multiplier), 1)
        let frames = max(Int(chrome.blockFrames), 0)
        if frames > 0 {
            let rate = DSPLive.budgetTapRate(chrome.tapRate)
            let budgetNs = DSPLive.blockBudgetNs(tapRate: rate, blockFrames: frames)
            budgetMs = budgetNs / 1_000_000
            usage = DSPLoopLoadWarn.liveUsage(totalNs: chrome.totalNs, holdNs: 0, budgetNs: budgetNs)
        }
        usagePeak = max(priorPeak, usage)
        starvedBlocks = chrome.ingressStarve
        overBudgetBlocks = chrome.overBudgetBlocks
        overflowDrops = chrome.egressMiss
        inputSeconds = chrome.inputSeconds
        inputCapSeconds = chrome.inputCapSeconds
        blocks = chrome.blocks
    }

    var overloadLabel: String {
        var parts: [String] = []
        if overBudgetBlocks > 0 { parts.append("over budget \(overBudgetBlocks) blocks") }
        if overflowDrops > 0 { parts.append("DSP-in drop \(overflowDrops)") }
        if starvedBlocks > 0 { parts.append("wait \(starvedBlocks) blocks") }
        return parts.isEmpty ? "in budget" : parts.joined(separator: " · ")
    }
}

enum DSPLoopLoadWarn {
    static var fireAt: Double {
        quantap_dsp_loop_load_warn_fire_at()
    }

    static var clearAt: Double {
        quantap_dsp_loop_load_warn_clear_at()
    }

    static func liveUsage(totalNs: UInt64, holdNs: UInt64, budgetNs: Double) -> Double {
        quantap_dsp_loop_load_warn_live_usage(totalNs, holdNs, budgetNs)
    }

    static func nextWarnState(
        usageEMA: Double,
        blocks: UInt64,
        warned: Bool
    ) -> (fire: Bool, warned: Bool) {
        var fire: Int32 = 0
        var outWarned: Int32 = 0
        quantap_dsp_loop_load_warn_next_state(usageEMA, blocks, warned ? Int32(1) : Int32(0), &fire, &outWarned)
        return (fire != 0, outWarned != 0)
    }
}
