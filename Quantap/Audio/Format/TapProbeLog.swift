import Foundation
import Synchronization

final class TapProbeLog: Sendable {
    static let shared = TapProbeLog()

    let queue = DispatchQueue.quantapSerial(label: "com.quantap.tap-probe-log", qos: .utility)

    let callbackToken: UInt
    let url: URL
    static let maxBytes: UInt64 = 4 * 1_024 * 1_024
    static var gridConfirmDenom: Int {
        AudioFormatAnalyzer.confirmWindows
    }

    typealias DiagCallback = @Sendable (_ fileLine: String, _ uiLine: String) -> Void

    private struct CallbackSlots: Sendable {
        var onRaceSummary: DiagCallback?
        var onDiagLine: DiagCallback?
    }

    private let callbackLock = Mutex(CallbackSlots())
    var onRaceSummary: DiagCallback? {
        get { callbackLock.withLock { $0.onRaceSummary } }
        set { callbackLock.withLock { $0.onRaceSummary = newValue } }
    }

    var onDiagLine: DiagCallback? {
        get { callbackLock.withLock { $0.onDiagLine } }
        set { callbackLock.withLock { $0.onDiagLine = newValue } }
    }

    struct RaceState: Sendable {
        var raceID: UInt64 = 0
        var raceStart: Date?
        var raceTrack: String = "—"
        var raceNotifyMs: Int?
        var raceTapFirstMs: Int?
        var raceTapConfirmMs: Int?
        var raceTapNote: String = ""
        var raceSummarized = false
        var raceConfirmEmitted = false
        var lastEmittedUI = ""
    }

    let raceLock = Mutex(RaceState())

    var pcmTraceEnabled: Bool {
        get { QuantapLog.pcmTraceEnabled }
        set { quantap_rt_log_set_pcm_trace(newValue) }
    }

    @discardableResult
    func applyDigEffective(packTrace: Bool, pcmTrace: Bool) -> Bool {
        quantap_rt_log_apply_dig_effective(packTrace, pcmTrace) != 0
    }

    static func digShouldDemote(
        logAmount: QuantapLogAmount,
        packTraceArmed: Bool,
        pcmTraceArmed: Bool,
        tapPackPathLive: Bool,
        keepDigWhileLive: Bool
    ) -> Bool {
        quantap_rt_log_dig_should_demote(
            Int32(logAmount.rawValue),
            packTraceArmed ? 1 : 0,
            pcmTraceArmed ? 1 : 0,
            tapPackPathLive ? 1 : 0,
            keepDigWhileLive ? 1 : 0
        ) != 0
    }

    var fileURL: URL {
        url
    }

    private let rtLogDrainBridgeHandle: SendableOpaquePointer
    var rtLogDrainBridge: OpaquePointer {
        rtLogDrainBridgeHandle.pointer
    }

    let fileSinkLock: Mutex<TapProbeFileSink>

    init() {
        rtLogDrainBridgeHandle = SendableOpaquePointer(QuantapRTLogDrain.create())
        callbackToken = CBridgeTokenRegistry.allocate()
        let dir = QuantapPaths.applicationSupportDirectory()
        try? QuantapPaths.ensureDirectory(dir)
        let logURL = dir.appendingPathComponent("tap-probe.log")
        url = logURL
        fileSinkLock = Mutex(TapProbeFileSink(url: logURL, maxBytes: Self.maxBytes))
        CBridgeTokenRegistry.bind(callbackToken, to: self)
        wireRTLogDrainBridge()
        ensureDrain()
    }

    deinit {
        CBridgeTokenRegistry.unregister(callbackToken)
        QuantapRTLogDrain.stop(rtLogDrainBridge)
        queue.drainReentrant()
        QuantapRTLogDrain.destroy(rtLogDrainBridge)
    }

    func consumeRT(_ record: QuantapRTLogRecord) {
        switch Int(record.kind) {
        case Int(quantapRTLogKindOffGrid):
            let probe = Self.probe(from: record)
            let samples = Self.dump(from: record)
            let line = Self.offGridLine(probe: probe, gridConfirm: Int(record.i0), uptimeNs: record.pushedUptimeNs)
            append(line + "\n")
            appendSamples(samples.array)
            emitOSLog(line, debug: false)
            if samples.count == 0 {
                let why = AudioFormatAnalyzer.offGridWhy(probe: probe)
                let diag = onDiagLine
                diag?(
                    line,
                    "Source off unit-dyadic · \(why)"
                )
            }
        case Int(quantapRTLogKindWindow):
            let depth = QuantapLogPolicy.tapDepth(from: record.windowKind)
            let kind = QuantapLogPolicy.windowKindName(record.windowKind)
            let commit = Self.windowStats(from: record)
            let samples = Self.dump(from: record)
            let line = Self.windowLine(kind: kind, commit: commit, gridConfirm: Int(record.i0), uptimeNs: record.pushedUptimeNs)
            append(line + "\n")
            appendSamples(samples.array)
            emitOSLog(line, debug: true)
            if let depth, depth.isBitPerfect {
                markRaceTapLocked(kind: kind, gridConfirm: Int(record.i0), uptimeNs: record.pushedUptimeNs)
            }
        case Int(quantapRTLogKindGridConfirm):
            let kind = QuantapLogPolicy.gridConfirmName(record.windowKind)
            let gridConfirm = Int(record.i0)
            markRaceTapLocked(kind: kind, gridConfirm: gridConfirm, uptimeNs: record.pushedUptimeNs)
            emitDiag(file: "grid-confirm \(kind) \(gridConfirm)/\(Self.gridConfirmDenom)", ui: "Source grid \(kind)", debug: false, uptimeNs: record.pushedUptimeNs)
        case Int(quantapRTLogKindGridSkip):
            let measuredHz = record.d0
            let packHz = record.d1
            let lost = (record.flags & UInt8(quantapRTLogFlagLost)) != 0
            let fileLine: String
            let uiLine: String
            if lost {
                fileLine = String(format: "grid-skip cadence-lost tap=%.0f pack=%.0f", measuredHz, packHz)
                uiLine = String(format: "Source grid skip · cadence lost (was %.0f Hz)", measuredHz)
            } else if measuredHz < StreamFormat.minRate {
                fileLine = String(format: "grid-skip unmeasured pack=%.0f", packHz)
                uiLine = String(format: "Source grid skip · waiting for cadence (pack %.0f Hz)", packHz)
            } else {
                fileLine = String(format: "grid-skip cadence tap=%.0f pack=%.0f", measuredHz, packHz)
                uiLine = String(
                    format: "Source grid skip · %.0f Hz callbacks vs %.0f Hz pack",
                    measuredHz,
                    packHz
                )
            }
            emitDiag(file: fileLine, ui: uiLine, debug: false, uptimeNs: record.pushedUptimeNs)
        case Int(quantapRTLogKindGridResume):
            emitDiag(
                file: String(format: "grid-vote resume tap=%.0f pack=%.0f", record.d0, record.d1),
                ui: String(
                    format: "Source grid vote · %.0f Hz callbacks match %.0f Hz pack",
                    record.d0,
                    record.d1
                ),
                debug: false,
                uptimeNs: record.pushedUptimeNs
            )
        case Int(quantapRTLogKindCadenceLost):
            emitDiag(
                file: String(format: "tap-cadence lost was=%.0f", record.d0),
                ui: String(format: "Source cadence lost · was %.0f Hz", record.d0),
                debug: true,
                uptimeNs: record.pushedUptimeNs
            )
        case Int(quantapRTLogKindCadence):
            emitDiag(
                file: String(format: "tap-cadence %.0f", record.d0),
                ui: String(format: "Source cadence · %.0f Hz", record.d0),
                debug: true,
                uptimeNs: record.pushedUptimeNs
            )
        case Int(quantapRTLogKindNote):
            let text = Self.noteText(record)
            emitDiag(file: text, ui: text, debug: record.amount >= UInt8(quantapLogAmountDebug), uptimeNs: record.pushedUptimeNs)
        default:
            break
        }
    }

    func emitDiag(file: String, ui: String, debug: Bool = false, uptimeNs: UInt64 = 0) {
        let line = "\(Self.stamp(uptimeNs: uptimeNs)) \(file)"
        append(line + "\n")
        emitOSLog(line, debug: debug)
        let diag = onDiagLine
        diag?(line, ui)
    }

    func emitProbeLine(_ line: String, amount: QuantapLogAmount) {
        guard QuantapLog.allows(amount) else { return }
        append(line + "\n")
        emitOSLog(line, debug: amount == .debug)
    }

    func emitOSLog(_ line: String, debug: Bool) {
        // Pass .quiet because callers and RT push sites already filter by log amount.
        QuantapLog.write(.quiet, .tapProbe, debug ? .debug : .notice, line)
    }

    func beginSession(note: String) {
        queue.async {
            self.rotateIfNeeded()
            let stamp = Self.stamp()
            self.append("\n=== TAP probe session \(stamp) \(note) ===\n")
        }
    }

    /// Writes directly on the probe queue so long error strings are not truncated to the 191-byte RT slot.
    func logDACError(_ note: String) {
        queue.async {
            let line = "\(Self.stamp()) \(note)"
            self.emitProbeLine(line, amount: .quiet)
        }
    }

    static func swiftSample(_ sample: QuantapRTLogSample) -> TapProbeSample {
        TapProbeSample(
            frame: Int(sample.frame),
            channel: Int(sample.channel),
            float: sample.flt,
            int24: sample.i24,
            err: sample.err,
            lsb: Int(sample.lsb)
        )
    }

    static func dump(from record: QuantapRTLogRecord) -> TapDumpData {
        let n = Int(record.sampleCount)
        return TapDumpData(
            count: n,
            s0: n > 0 ? swiftSample(record.s0) : .silent,
            s1: n > 1 ? swiftSample(record.s1) : .silent,
            s2: n > 2 ? swiftSample(record.s2) : .silent,
            s3: n > 3 ? swiftSample(record.s3) : .silent,
            s4: n > 4 ? swiftSample(record.s4) : .silent
        )
    }

    static func probe(from record: QuantapRTLogRecord) -> TapGridProbe {
        TapGridProbe(
            verdict: .offGrid,
            samples: 0,
            maxStandard: 0,
            meanBest: record.f0,
            padRate: 0,
            padZeros: 0,
            padConsidered: 0,
            padMaterialStrays: 0,
            materialLSBHist: TapGridProbe.emptyLSBHist,
            tapBitDepth: 24,
            hitRate: record.f1,
            quarterRate: record.f2,
            unitDyadic25Rate: record.f3,
            messyRate: record.f4,
            halfRate: record.f5,
            floatPCMUnitDyadic: false
        )
    }
}

extension TapProbeLog {
    static func windowStats(from record: QuantapRTLogRecord) -> TapProbeWindowStats {
        TapProbeWindowStats(
            meanBest24: record.f0,
            padZeros: Int(record.i1),
            padConsidered: Int(record.i2),
            padMaterialStrays: Int(record.i3),
            hitRate: record.f1,
            quarterRate: record.f2,
            unitDyadic25Rate: record.f3,
            messyRate: record.f4,
            halfRate: record.f5
        )
    }
}
