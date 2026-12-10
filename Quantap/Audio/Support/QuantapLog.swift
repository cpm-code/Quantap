import Foundation
import os
import OSLog
import Synchronization

enum QuantapLogAmount: Int, CaseIterable, Identifiable, Sendable {
    case quiet = 0
    case general = 1
    case debug = 2

    var id: Int {
        rawValue
    }

    var pickerLabel: String {
        switch self {
        case .quiet: String(localized: "Quiet")
        case .general: String(localized: "General")
        case .debug: String(localized: "Debug")
        }
    }

    var help: String {
        switch self {
        case .quiet:
            String(localized: "Errors, mix-clock Set, Source IO mix-set/stop, Source recover skip, Source off unit-dyadic, notify→TAP race, HAL/DSP pressure.")
        case .general:
            String(localized: "Quiet plus grid skip/confirm, mix-clock stamps, Source-clock mix-set, Source wait/hold, session notes.")
        case .debug:
            String(localized: "General plus cadence, Source window stats, CPU probe, other Source-clock GETs, Local DAC already on-rate.")
        }
    }

    static func parse(_ raw: Int?) -> QuantapLogAmount {
        guard let raw, let amount = QuantapLogAmount(rawValue: raw) else {
            return .general
        }
        return amount
    }

    static var current: QuantapLogAmount {
        parse(Int(quantap_rt_log_get_amount()))
    }

    static func apply(_ amount: QuantapLogAmount) {
        quantap_rt_log_set_amount(Int32(amount.rawValue))
    }

    func allows(_ required: QuantapLogAmount) -> Bool {
        rawValue >= required.rawValue
    }
}

enum QuantapLogComponent: String, CaseIterable, Identifiable, Sendable {
    case source
    case dac
    case dsp
    case hunt
    case http
    case mixClock
    case music
    case settings
    case cpu

    var id: String {
        rawValue
    }

    var label: String {
        switch self {
        case .source: "Source"
        case .dac: "DAC"
        case .dsp: "DSP"
        case .hunt: "Hunt"
        case .http: "HTTP"
        case .mixClock: "Mix-clock"
        case .music: "Music"
        case .settings: "Settings"
        case .cpu: "CPU"
        }
    }

    var mask: UInt32 {
        switch self {
        case .source: UInt32(quantapLogComponentSource)
        case .dac: UInt32(quantapLogComponentDAC)
        case .dsp: UInt32(quantapLogComponentDSP)
        case .hunt: UInt32(quantapLogComponentHunt)
        case .http: UInt32(quantapLogComponentHTTP)
        case .mixClock: UInt32(quantapLogComponentMixClock)
        case .music: UInt32(quantapLogComponentMusic)
        case .settings: UInt32(quantapLogComponentSettings)
        case .cpu: UInt32(quantapLogComponentCPU)
        }
    }

    static func apply(_ mask: UInt32) {
        quantap_rt_log_set_components(mask)
    }
}

enum QuantapLogPolicy {
    static func requiredAmount(forKind kind: UInt8) -> QuantapLogAmount {
        switch Int(kind) {
        case Int(quantapRTLogKindOffGrid),
             Int(quantapRTLogKindHealthHighLoad),
             Int(quantapRTLogKindHealthDroppedIngest),
             Int(quantapRTLogKindHealthOverload),
             Int(quantapRTLogKindHealthAbnormalStop),
             Int(quantapRTLogKindDSPHighLoad):
            .quiet
        case Int(quantapRTLogKindWindow),
             Int(quantapRTLogKindCadenceLost),
             Int(quantapRTLogKindCadence):
            .debug
        default:
            .general
        }
    }

    static func healthLine(_ record: QuantapRTLogRecord) -> String {
        switch Int(record.kind) {
        case Int(quantapRTLogKindHealthHighLoad):
            return "HAL IO averaging \(Int((record.d0 * 100).rounded()))% of the callback budget — skip-cycle risk"
        case Int(quantapRTLogKindHealthDroppedIngest):
            return "HAL ingest dropped a cycle (buffer too small). Count \(record.i0)."
        case Int(quantapRTLogKindHealthOverload):
            let overloadSide = (record.flags & UInt8(quantapRTLogFlagIsTap)) != 0 ? "Source" : "DAC/output"
            return "HAL skipped an IO cycle on \(overloadSide) — same as Xcode AMCP overload. Source \(record.i0) · DAC \(record.i1)"
        case Int(quantapRTLogKindHealthAbnormalStop):
            if (record.flags & UInt8(quantapRTLogFlagIsTap)) != 0 {
                return "Source IO stopped abnormally. Count \(record.i0)."
            }
            return "DAC IO stopped abnormally. Count \(record.i0)."
        default:
            return "HAL health"
        }
    }

    static func dspLine(_ record: QuantapRTLogRecord) -> String {
        "DSP block \(record.i0)% of ingress budget — PEQ/FIR late, DSP-in ring will fill"
    }

    static func tapDepth(from windowKind: UInt8) -> TapDepthKind? {
        switch Int(windowKind) {
        case Int(quantapRTLogWindowModified24): .modified24
        case Int(quantapRTLogWindowPerfect16): .perfect16
        case Int(quantapRTLogWindowPerfect24): .perfect24
        default: nil
        }
    }

    static func windowKindName(_ kind: UInt8) -> String {
        tapDepth(from: kind)?.windowName ?? "Source window"
    }

    static func gridConfirmName(_ kind: UInt8) -> String {
        tapDepth(from: kind)?.confirmToken ?? "grid"
    }

    static func windowKind(_ kind: TapDepthKind) -> UInt8 {
        switch kind {
        case .modified24: UInt8(quantapRTLogWindowModified24)
        case .perfect16: UInt8(quantapRTLogWindowPerfect16)
        case .perfect24: UInt8(quantapRTLogWindowPerfect24)
        @unknown default:
            UInt8(quantapRTLogWindowModified24)
        }
    }

    static func windowKind(fromConfirm name: String) -> UInt8 {
        windowKind(TapDepthKind.parseConfirm(name))
    }

    static func sessionAmount(error: Bool, health: Bool) -> QuantapLogAmount {
        if error || health { return .quiet }
        return .general
    }
}

enum CaptureWarningKind: Equatable, Sendable, CaseIterable {
    case notBitPerfect
    case systemOutput
    case other

    static func kind(of message: String) -> CaptureWarningKind {
        if message.contains("not bit-perfect") { return .notBitPerfect }
        if message.contains("Set System Settings") || message.contains("Set system output") {
            return .systemOutput
        }
        return .other
    }
}

enum QuantapLogChannel: String {
    case session
    case mixClock = "mix-clock"
    case tapProbe = "tap-probe"
    case app
    case hal
    case dsp
}

enum QuantapLogOSLevel {
    case debug, info, notice, warning, error
}

enum QuantapLog {
    private struct Hooks: Sendable {
        var health: (@Sendable (String) -> Void)?
        var dsp: (@Sendable (String) -> Void)?
    }

    private static let hooks = Mutex(Hooks())

    /// Drain runs on the TAP-probe serial queue; synchronized via `hooks`, not MainActor.
    static var onHealthMessage: (@Sendable (String) -> Void)? {
        get { hooks.withLock { $0.health } }
        set { hooks.withLock { $0.health = newValue } }
    }

    static var onDSPMessage: (@Sendable (String) -> Void)? {
        get { hooks.withLock { $0.dsp } }
        set { hooks.withLock { $0.dsp = newValue } }
    }

    private static let healthLog = Logger(subsystem: "com.quantap.app", category: "hal")
    private static let dspLog = Logger(subsystem: "com.quantap.app", category: "dsp")
    private static let sessionLogger = Logger(subsystem: "com.quantap.app", category: "session")
    private static let mixClockLogger = Logger(subsystem: "com.quantap.app", category: "mix-clock")
    private static let tapProbeLogger = Logger(subsystem: "com.quantap.app", category: "tap-probe")
    private static let appLogger = Logger(subsystem: "com.quantap.app", category: "app")

    static var isRunningUnderXCTest: Bool {
        ProcessInfo.processInfo.environment["XCTestConfigurationFilePath"] != nil
    }

    static func allows(_ amount: QuantapLogAmount, component: QuantapLogComponent? = nil) -> Bool {
        quantap_rt_log_allows_at(Int32(amount.rawValue), component?.mask ?? 0) != 0
    }

    static func recordZero() -> QuantapRTLogRecord {
        quantap_rt_log_record_zero()
    }

    @discardableResult
    static func push(_ record: inout QuantapRTLogRecord) -> Int32 {
        quantap_rt_log_push(&record)
    }

    static var pcmTraceEnabled: Bool {
        quantap_rt_log_get_pcm_trace() != 0
    }

    /// Enqueues a note onto the RT log ring; call from control or HAL worker threads, not IOProc.
    static func fieldTrace(
        _ line: String,
        amount: QuantapLogAmount = .general,
        component: QuantapLogComponent? = nil
    ) {
        guard allows(amount, component: component) else { return }
        var record = recordZero()
        record.amount = UInt8(amount.rawValue)
        record.kind = UInt8(quantapRTLogKindNote)
        record.component = component?.mask ?? 0
        line.withCString { quantap_rt_log_record_set_text(&record, $0) }
        _ = push(&record)
    }

    static func fieldTraceLine(
        token: String,
        where site: String,
        _ fields: String,
        amount: QuantapLogAmount = .general,
        component: QuantapLogComponent? = nil
    ) {
        fieldTrace("\(token) where=\(site) \(fields)", amount: amount, component: component)
    }

    static func mixClock(
        _ amount: QuantapLogAmount,
        _ message: String,
        component: QuantapLogComponent? = nil
    ) {
        fieldTrace(message, amount: amount, component: component)
    }

    static func write(
        _ amount: QuantapLogAmount,
        _ channel: QuantapLogChannel,
        _ level: QuantapLogOSLevel,
        _ message: String
    ) {
        guard allows(amount) else { return }
        let logger = logger(channel)
        switch level {
        case .debug:
            logger.debug("\(message, privacy: .public)")
        case .info:
            logger.info("\(message, privacy: .public)")
        case .notice:
            logger.notice("\(message, privacy: .public)")
        case .warning:
            logger.warning("\(message, privacy: .public)")
        case .error:
            logger.error("\(message, privacy: .public)")
        }
    }

    private static func logger(_ channel: QuantapLogChannel) -> Logger {
        switch channel {
        case .session: sessionLogger
        case .mixClock: mixClockLogger
        case .tapProbe: tapProbeLogger
        case .app: appLogger
        case .hal: healthLog
        case .dsp: dspLog
        }
    }

    static func ensureDrain() {
        TapProbeLog.shared.ensureDrain()
    }

    static func drainOnce() {
        TapProbeLog.shared.queue.syncReentrant {
            QuantapRTLogDrain.drainOnce(TapProbeLog.shared.rtLogDrainDoor)
        }
    }

    static func publishHealthLine(_ line: String) {
        healthLog.warning("\(line, privacy: .public)")
        fieldTrace(line, amount: .quiet, component: healthComponent(line))
        onHealthMessage?(line)
    }

    static func publishDSPLine(_ line: String) {
        dspLog.warning("\(line, privacy: .public)")
        fieldTrace(line, amount: .quiet, component: .dsp)
        onDSPMessage?(line)
    }

    private static func healthComponent(_ line: String) -> QuantapLogComponent? {
        if line.contains("Source") { return .source }
        if line.contains("DAC") { return .dac }
        return nil
    }
}
