import Foundation
import Synchronization

enum StageEMA {
    static func apply(
        values: inout [Double],
        samples: [Double],
        dt: Double,
        primed: inout Bool
    ) {
        let n = min(values.count, samples.count)
        guard n > 0 else { return }
        var flag: Int32 = primed ? 1 : 0
        values.withUnsafeMutableBufferPointer { destination in
            samples.withUnsafeBufferPointer { source in
                quantap_stage_ema_bank(destination.baseAddress, source.baseAddress, Int32(n), dt, &flag)
            }
        }
        primed = flag != 0
    }
}

func healthMilliseconds(_ ms: Double) -> String {
    if ms < 0.1 { return String(format: "%.2f", ms) }
    if ms < 10 { return String(format: "%.1f", ms) }
    return String(format: "%.0f", ms)
}

func healthMillisecondsLabel(_ ms: Double) -> String {
    "\(healthMilliseconds(ms)) ms"
}

func healthSecondsAsMillisecondsLabel(_ seconds: Double) -> String {
    healthMillisecondsLabel(seconds * 1_000)
}

struct ChromeHealth: Equatable, Sendable {
    var ticks: UInt64 = 0
    var chromeMs: Double = 0
    var dspDelayHits: UInt64 = 0
    var dspDelayMisses: UInt64 = 0

    var costLabel: String {
        guard ticks > 0 else {
            return "chrome idle"
        }
        let cache = dspDelayHits + dspDelayMisses
        let hitPct = cache > 0 ? Int((Double(dspDelayHits) / Double(cache) * 100).rounded()) : 0
        return """
        #\(ticks)  (~2000 ms avg)
        chrome \(healthMillisecondsLabel(chromeMs))  ·  DSP delay cache \(dspDelayHits)/\(cache) (\(hitPct)% hit)
        """
    }

    func sameShownCost(as other: ChromeHealth) -> Bool {
        healthMilliseconds(chromeMs) == healthMilliseconds(other.chromeMs)
            && dspDelayMisses == other.dspDelayMisses
            && ticks / 5 == other.ticks / 5
    }
}

final nonisolated class ChromeHealthMonitor: Sendable {
    private struct Gate: Sendable {
        var health = ChromeHealth()
        var stageEMAReady = false
    }

    private let gate = Mutex(Gate())

    private static let chromeTickHz = SessionChromeCadence.chromeTickHertz

    func snapshot() -> ChromeHealth {
        gate.withLock { $0.health }
    }

    func reset() {
        gate.withLock { g in
            g.health = ChromeHealth()
            g.stageEMAReady = false
        }
    }

    func recordChromeTick(nanoseconds: UInt64) {
        let ms = Double(nanoseconds) / 1_000_000
        let dt = 1.0 / Self.chromeTickHz

        gate.withLock { g in
            var chrome = [g.health.chromeMs]
            StageEMA.apply(values: &chrome, samples: [ms], dt: dt, primed: &g.stageEMAReady)
            g.health.chromeMs = chrome[0]
            g.health.ticks &+= 1
        }
    }

    func recordDSPDelayCache(hit: Bool) {
        gate.withLock { g in
            if hit {
                g.health.dspDelayHits &+= 1
            } else {
                g.health.dspDelayMisses &+= 1
            }
        }
    }
}

struct SpectrumHealth: Equatable, Sendable {
    var ticks: UInt64 = 0
    var tickMs: Double = 0
    var hopsLast: Int = 0

    var costLabel: String {
        guard ticks > 0 else {
            return "spectrum idle"
        }
        return """
        #\(ticks)  (~2000 ms avg)  \(hopsLast) hop\(hopsLast == 1 ? "" : "s") last
        tick \(healthMillisecondsLabel(tickMs))
        """
    }

    func sameShownCost(as other: SpectrumHealth) -> Bool {
        healthMilliseconds(tickMs) == healthMilliseconds(other.tickMs)
            && hopsLast == other.hopsLast
            && ticks / 400 == other.ticks / 400
    }
}

final nonisolated class SpectrumHealthMonitor: Sendable {
    private struct Gate: Sendable {
        var health = SpectrumHealth()
        var stageEMAReady = false
    }

    private let gate = Mutex(Gate())

    private static let tickHz = SpectrumPumpCadence.fft.hertz

    func snapshot() -> SpectrumHealth {
        gate.withLock { $0.health }
    }

    func reset() {
        gate.withLock { g in
            g.health = SpectrumHealth()
            g.stageEMAReady = false
        }
    }

    func recordTick(nanoseconds: UInt64, hops: Int) {
        let ms = Double(nanoseconds) / 1_000_000
        let dt = 1.0 / Self.tickHz

        gate.withLock { g in
            var tick = [g.health.tickMs]
            StageEMA.apply(values: &tick, samples: [ms], dt: dt, primed: &g.stageEMAReady)
            g.health.tickMs = tick[0]
            g.health.hopsLast = max(hops, 0)
            g.health.ticks &+= 1
        }
    }
}

struct MeterPresentHealth: Equatable, Sendable {
    var ticks: UInt64 = 0
    var workMs: Double = 0
    var lateMs: Double = 0
    var hertz: Double = 0

    func sameShownCost(as other: MeterPresentHealth) -> Bool {
        healthMilliseconds(workMs) == healthMilliseconds(other.workMs)
            && healthMilliseconds(lateMs) == healthMilliseconds(other.lateMs)
            && ticks / 400 == other.ticks / 400
    }
}

final nonisolated class MeterPresentHealthMonitor: Sendable {
    static let shared = MeterPresentHealthMonitor()

    private struct Gate: Sendable {
        var health = MeterPresentHealth()
        var stageEMAReady = false
    }

    private let gate = Mutex(Gate())

    func snapshot() -> MeterPresentHealth {
        gate.withLock { $0.health }
    }

    func reset() {
        gate.withLock { g in
            g.health = MeterPresentHealth()
            g.stageEMAReady = false
        }
    }

    /// `workSeconds` is the paint. `intervalSeconds` is the gap since the
    /// previous frame target; lateness is that gap past one frame.
    func record(workSeconds: Double, intervalSeconds: Double, preferredHertz: Double) {
        let hz = preferredHertz > 1 ? preferredHertz : 60
        let period = 1.0 / hz
        let workMs = max(0, workSeconds) * 1_000
        let haveInterval = intervalSeconds > 0
        let lateMs = haveInterval ? max(0, intervalSeconds - period) * 1_000 : 0
        gate.withLock { g in
            var values = [g.health.workMs, g.health.lateMs]
            let samples = [workMs, haveInterval ? lateMs : g.health.lateMs]
            StageEMA.apply(values: &values, samples: samples, dt: period, primed: &g.stageEMAReady)
            g.health.workMs = values[0]
            if haveInterval { g.health.lateMs = values[1] }
            g.health.hertz = hz
            g.health.ticks &+= 1
        }
    }
}

enum CPUProbeLog {
    static func line(
        hal: HALHealth,
        chrome: ChromeHealth,
        spectrum: SpectrumHealth,
        dsp: DSPLoopHealth
    ) -> String {
        let halLoad = hal.ioCallbacks > 0
            ? "\(Int((hal.ioCycleUsage * 100).rounded()))%\(hal.pressure ? "+" : "")"
            : "idle"
        let dspLoad = dsp.showsLoad
            ? "\(Int((dsp.usage * 100).rounded()))%\(dsp.pressure ? "+" : "")"
            : ((dsp.enabled || dsp.running) ? "starting" : "off")
        return "cpu-probe grid=\(fmtUs(hal.gridUs))us hunt=\(fmtUs(hal.huntUs))us " +
            "chrome=\(healthMilliseconds(chrome.chromeMs))ms dspDelay=\(chrome.dspDelayHits)/\(chrome.dspDelayMisses) " +
            "spectrum=\(healthMilliseconds(spectrum.tickMs))ms hops=\(spectrum.hopsLast) hal=\(halLoad) dsp=\(dspLoad)"
    }

    private static func fmtUs(_ us: Double) -> String {
        if us < 10 { return String(format: "%.1f", us) }
        return String(format: "%.0f", us)
    }
}
