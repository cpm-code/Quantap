import Foundation
import Synchronization

enum TapGridVerdict: Equatable {
    case silence
    case tooQuiet
    case onGrid
    case offGrid
}

struct TapGridProbe: Equatable {
    var verdict: TapGridVerdict
    var samples: Int
    var maxStandard: Float
    var meanBest: Float
    var padRate: Float
    var padZeros: Int
    var padConsidered: Int
    var padMaterialStrays: Int
    /// Kept empty on the IO path to avoid per-callback allocation.
    var materialLSBHist: [UInt8: Int]
    var tapBitDepth: Int
    var hitRate: Float
    var quarterRate: Float
    var unitDyadic25Rate: Float
    var messyRate: Float
    var halfRate: Float
    var floatPCMUnitDyadic: Bool

    var unitDyadicMass: Float {
        hitRate + quarterRate + unitDyadic25Rate + halfRate
    }

    static let emptyLSBHist: [UInt8: Int] = [:]
}

extension TapProbeLog {
    static func noteText(_ record: QuantapRTLogRecord) -> String {
        quantapBridgedFixedCString(record.text)
    }

    func logMusicNotify(trackKey: String?, playing: Bool?, newTrack: Bool) {
        queue.async {
            let track = trackKey?
                .replacingOccurrences(of: "\u{1e}", with: " — ") ?? "—"
            let stateText = playing.map { $0 ? "playing" : "paused" } ?? "—"
            let now = Date()
            let stamp = Self.stamp()
            let output = self.raceLock.withLock { s -> (startLine: String?, notifyLine: String, summary: (line: String, ui: String)?)? in
                var startLine: String?
                if newTrack {
                    Self.resetRace(&s, track: track, now: now)
                    startLine = "\(stamp) race-start #\(s.raceID) via=notify track=\(s.raceTrack)"
                } else if s.raceStart == nil || s.raceSummarized {
                    return nil
                }
                let ms = Self.raceElapsedMs(s, now: now)
                if s.raceNotifyMs == nil {
                    s.raceNotifyMs = ms
                }
                let notifyLine = String(
                    format: "%@ music-notify race=#%llu t+%dms track=%@ state=%@ new-track=%@",
                    stamp,
                    s.raceID,
                    ms,
                    track,
                    stateText,
                    newTrack ? "yes" : "no"
                )
                let summary = Self.buildRaceSummary(&s, stamp: stamp)
                return (startLine, notifyLine, summary)
            }
            guard let output else { return }
            if let startLine = output.startLine {
                self.emitProbeLine(startLine, amount: .quiet)
            }
            self.emitProbeLine(output.notifyLine, amount: .quiet)
            if let summary = output.summary {
                self.emitProbeLine(summary.line, amount: .quiet)
                let raceSummary = self.onRaceSummary
                raceSummary?(summary.line, summary.ui)
            }
        }
    }

    private static func resetRace(_ state: inout RaceState, track: String, now: Date) {
        state.raceID &+= 1
        state.raceStart = now
        state.raceTrack = track.isEmpty ? "—" : track
        state.raceNotifyMs = nil
        state.raceTapFirstMs = nil
        state.raceTapConfirmMs = nil
        state.raceTapNote = ""
        state.raceSummarized = false
        state.raceConfirmEmitted = false
        state.lastEmittedUI = ""
    }

    private static func raceElapsedMs(_ state: RaceState, now: Date) -> Int {
        guard let start = state.raceStart else { return 0 }
        return max(0, Int((now.timeIntervalSince(start) * 1_000).rounded()))
    }

    func markRaceTapLocked(kind: String, gridConfirm: Int, uptimeNs: UInt64 = 0) {
        let now = Date()
        let stamp = Self.stamp(uptimeNs: uptimeNs)
        let kindPrefix = String(kind.prefix(while: { $0 != " " }))
        let denom = Self.gridConfirmDenom
        let outcome = raceLock.withLock { s -> (lines: [String], summary: (line: String, ui: String)?)? in
            guard s.raceStart != nil, s.raceNotifyMs != nil, !s.raceConfirmEmitted else { return nil }
            let ms = Self.raceElapsedMs(s, now: now)
            // Reset first-tap and confirm if bit depth flips mid-race.
            let kindChanged = s.raceTapFirstMs != nil
                && !s.raceTapNote.isEmpty
                && !s.raceTapNote.hasPrefix(kindPrefix)
            if kindChanged {
                s.raceTapFirstMs = nil
                s.raceTapConfirmMs = nil
                s.raceTapNote = ""
                s.raceConfirmEmitted = false
                s.raceSummarized = false
                s.lastEmittedUI = ""
            }
            var lines: [String] = []
            var recordedFirst = false
            if s.raceTapFirstMs == nil {
                s.raceTapFirstMs = ms
                recordedFirst = true
                s.raceTapNote = "\(kind) grid=\(gridConfirm)/\(denom)"
                lines.append("\(stamp) race-tap-first #\(s.raceID) t+\(ms)ms \(s.raceTapNote)")
            }
            // Require a subsequent window so confirm never ties first-tap at the same timestamp.
            if gridConfirm >= TapGridPolicy.confirmWindows,
               s.raceTapConfirmMs == nil,
               !recordedFirst {
                s.raceTapConfirmMs = ms
                lines.append("\(stamp) race-tap-confirm #\(s.raceID) t+\(ms)ms \(kind) grid=\(gridConfirm)/\(denom)")
            }
            let summary = Self.buildRaceSummary(&s, stamp: stamp)
            return (lines, summary)
        }
        guard let outcome else { return }
        for line in outcome.lines {
            emitProbeLine(line, amount: .quiet)
        }
        if let summary = outcome.summary {
            emitProbeLine(summary.line, amount: .quiet)
            let raceSummary = onRaceSummary
            raceSummary?(summary.line, summary.ui)
        }
    }

    static let raceEventOrder: [String: Int] = [
        "notify": 0, "source": 1, "confirm": 2,
    ]

    private static func buildRaceSummary(_ state: inout RaceState, stamp: String) -> (line: String, ui: String)? {
        guard state.raceNotifyMs != nil else { return nil }

        var events: [(String, Int)] = []
        if let n = state.raceNotifyMs { events.append(("notify", n)) }
        if let t = state.raceTapFirstMs { events.append(("source", t)) }
        if let c = state.raceTapConfirmMs { events.append(("confirm", c)) }
        events.sort {
            if $0.1 != $1.1 { return $0.1 < $1.1 }
            return (Self.raceEventOrder[$0.0] ?? 99) < (Self.raceEventOrder[$1.0] ?? 99)
        }
        guard let leader = events.first else { return nil }
        let origin = leader.1

        var parts: [String] = events.map { name, ms in
            "\(name) +\(max(0, ms - origin))ms"
        }
        if state.raceTapFirstMs == nil {
            parts.append("source —")
        }
        if state.raceTapConfirmMs == nil {
            parts.append("confirm …")
        }

        let relative = parts.joined(separator: " · ")
        let formatLine = state.raceTrack == "—" ? "" : state.raceTrack
        let ui = formatLine.isEmpty
            ? "Race #\(state.raceID) · \(relative)"
            : "Race #\(state.raceID) · \(relative)\n\(formatLine)"
        guard ui != state.lastEmittedUI else { return nil }
        state.lastEmittedUI = ui

        state.raceSummarized = true
        if state.raceTapConfirmMs != nil {
            state.raceConfirmEmitted = true
        }

        let line =
            "\(stamp) race-summary #\(state.raceID) leader=\(leader.0) \(relative) track=\(state.raceTrack)"
        return (line, ui)
    }

    func wireRTLogDrainBridge() {
        let ctx = CBridgeTokenRegistry.rawContext(callbackToken)
        QuantapRTLogDrain.setHealth(rtLogDrainBridge, fn: Self.healthDrainTrampoline, context: nil)
        QuantapRTLogDrain.setDSP(rtLogDrainBridge, fn: Self.dspDrainTrampoline, context: nil)
        QuantapRTLogDrain.setProbe(rtLogDrainBridge, fn: Self.probeDrainTrampoline, context: ctx)
    }

    func ensureDrain() {
        guard !QuantapLog.isRunningUnderXCTest else { return }
        QuantapRTLogDrain.start(rtLogDrainBridge, queue: queue)
    }

    private static let healthDrainTrampoline: QuantapRTLogDrain.HealthFn = { _, line in
        QuantapLog.publishHealthLine(QuantapCString.decode(line))
    }

    private static let dspDrainTrampoline: QuantapRTLogDrain.DSPFn = { _, line in
        QuantapLog.publishDSPLine(QuantapCString.decode(line))
    }

    private static let probeDrainTrampoline: QuantapRTLogDrain.ProbeFn = { ctx, record in
        guard let log = CBridgeTokenRegistry.lookup(ctx, as: TapProbeLog.self) else { return }
        log.consumeRT(record.pointee)
    }
}

enum TapGridPolicy {
    static let gridThresholds = quantap_grid_thresholds()
    static let confirmWindows = Int(gridThresholds.confirmWindows)
    static let useShapeGridVote = gridThresholds.useShapeGridVote != 0

    static func offGridWhy(meanBest: Float, hitRate: Float, quarterRate: Float, unitDyadic25Rate: Float, messyRate: Float, halfRate: Float, isFloatTap: Bool = false, floatPCMUnitDyadic: Bool = false) -> String {
        String(cString: quantap_grid_off_why(meanBest, hitRate, quarterRate, unitDyadic25Rate, messyRate, halfRate, isFloatTap ? 1 : 0, floatPCMUnitDyadic ? 1 : 0))
    }

    static func offGridWhy(probe: TapGridProbe, isFloatTap: Bool = true) -> String {
        offGridWhy(
            meanBest: probe.meanBest,
            hitRate: probe.hitRate,
            quarterRate: probe.quarterRate,
            unitDyadic25Rate: probe.unitDyadic25Rate,
            messyRate: probe.messyRate,
            halfRate: probe.halfRate,
            isFloatTap: isFloatTap,
            floatPCMUnitDyadic: probe.floatPCMUnitDyadic
        )
    }
}
