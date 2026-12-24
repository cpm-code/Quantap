import CoreAudio
import Foundation
import Observation
import Synchronization

@MainActor
@Observable
final class SessionDeviceController {
    @ObservationIgnored weak var session: StreamSession!

    var captureKind: CaptureKind = .processTap
    var captureSources: [AudioCaptureSource] = []
    var loopbackDevices: [HALAudioDevice] = []
    var selectedLoopbackID: AudioObjectID = 0
    var loopbackDeviceName = "—"
    var monitorDevices: [HALAudioDevice] = []
    var selectedMonitorID: AudioObjectID = 0
    var monitorOutputName = "—"
    var usbChainText = ""
    var usbChainWarning = ""
    var dacCardModeText = ""
    var dacCardDriftText = ""
    var dacCardBufferText = ""
    var dacHasDriftText = false
    var dacHasBufferText = false
    var dacCardSyncWarn = false
    var alertOutputName = "—"
    var systemOutputIsLoopback = false

    var outputDeviceName = "—"
    var outputWarning: String?
    var deviceSampleRate: Double = 0
    var loopbackSampleRate: Double = 0
    var musicMixDeviceName = "—"
    var tapSampleRate: Double = 0
    var availableRatesLabel = "—"

    var dacExclusive = false
    var localDACLive = false
    var dacHALClientKind: DACHALClientKind = .idle
    var dacIntegerClientDeclined = false
    var dacIntegerDeclineReason: String?
    var dacPhysicalWidth: HopWidth = .unknown
    var dacPhysicalAlignedHigh = false
    var dacPhysicalSampleRate: Double = 0
    var dacPhysicalBits: DACWirePick = .follow
    var dacCaps = RendererCapabilities.unknown

    private final class DACCardRefreshBox: Sendable {
        struct State: Sendable {
            var inFlight = false
            var cached: (deviceID: AudioObjectID, lines: QuantapDACCardLines)?
        }

        let state = Mutex(State())
    }

    @ObservationIgnored private let teardownBag = DeinitTeardownBag()
    @ObservationIgnored private let dacCardRefresh = DACCardRefreshBox()
    @ObservationIgnored private var availableRatesCache: (id: AudioObjectID, rates: [Double], label: String)?
    @ObservationIgnored private static let halCardQueue = DispatchQueue(label: "com.quantap.dac-card-hal", qos: .utility)
    @ObservationIgnored var deviceListGeneration: UInt64 = 0
    @ObservationIgnored var dacRetargetGeneration: UInt64 = 0

    var deviceListRefreshTask: Task<Void, Never>? {
        get { teardownBag.task(forKey: "deviceListRefresh") }
        set { teardownBag.storeTask(newValue, forKey: "deviceListRefresh") }
    }

    var dacRetargetTask: Task<Void, Never>? {
        get { teardownBag.task(forKey: "dacRetarget") }
        set { teardownBag.storeTask(newValue, forKey: "dacRetarget") }
    }

    func startHardwareDeviceWatcher(isPreview: Bool, onChange: @escaping @MainActor () -> Void) {
        guard !isPreview, !teardownBag.hasCustomTeardown(forKey: "deviceWatcher") else { return }
        let watcher = HALDeviceWatcher()
        watcher.onChange = {
            Task { @MainActor in
                onChange()
            }
        }
        watcher.start()
        teardownBag.setCustomTeardown(forKey: "deviceWatcher") {
            watcher.stop()
        }
    }

    func scheduleHardwareDeviceRefresh(_ onRefresh: @escaping @MainActor () -> Void) {
        let delayNs = HostWait.nanoseconds(.deviceRefresh)
        let task = Task { @MainActor in
            let result = await SessionExecutionControl.active.wait(timeout: delayNs)
            if result == .cancelled { return }
            onRefresh()
        }
        teardownBag.replaceTask(task, forKey: "deviceRefresh")
    }

    @discardableResult
    func supersedeDACRetargetJobs(_ incoming: DACRetargetJobKind) -> UInt64 {
        var cancelDeviceList: Int32 = 0
        var cancelDACRetarget: Int32 = 0
        var generationKind: Int32 = 0
        quantap_dac_retarget_incoming_plan(policyCode(incoming), &cancelDeviceList, &cancelDACRetarget, &generationKind)
        if cancelDeviceList != 0 {
            deviceListRefreshTask?.cancel()
            _ = DACRetargetGeneration.bump(&deviceListGeneration)
        }
        if cancelDACRetarget != 0 {
            dacRetargetTask?.cancel()
            _ = DACRetargetGeneration.bump(&dacRetargetGeneration)
        }
        if generationKind == quantapDACRetargetGenDeviceList {
            return deviceListGeneration
        }
        return dacRetargetGeneration
    }

    func deviceListJobShouldAbort(_ job: UInt64) -> Bool {
        DACRetargetGeneration.shouldAbort(jobGeneration: job, currentGeneration: deviceListGeneration, cancelled: Task.isCancelled)
    }

    func localDACRetargetJobShouldAbort(_ job: UInt64) -> Bool {
        DACRetargetGeneration.shouldAbort(jobGeneration: job, currentGeneration: dacRetargetGeneration, cancelled: Task.isCancelled)
    }

    func persistSelectedMonitorUID(_ id: AudioObjectID, isPreview: Bool, defaults: UserDefaults = AppSettingsStore.defaults) {
        guard !isPreview else { return }
        let uid = monitorDevices.first(where: { $0.id == id })?.uid ?? ""
        if uid.isEmpty {
            defaults.removeObject(forKey: StreamSession.selectedMonitorUIDKey)
        } else {
            defaults.set(uid, forKey: StreamSession.selectedMonitorUIDKey)
        }
    }

    func monitorUID(for id: AudioObjectID) -> String {
        monitorDevices.first(where: { $0.id == id })?.uid ?? ""
    }

    func clearStaleDACCardClock() {
        dacCaps = .unknown
        dacIntegerClientDeclined = false
        dacHALClientKind = .idle
        dacPhysicalWidth = .unknown
        dacPhysicalAlignedHigh = false
        dacPhysicalSampleRate = 0
    }

    func applyLoopbackDevices(_ devices: [HALAudioDevice]) {
        loopbackDevices = devices
        let current = loopbackDevices.first(where: { $0.id == selectedLoopbackID })
        if selectedLoopbackID == 0 || current == nil {
            selectedLoopbackID = HALAudioDevice.pickLoopback(from: devices)?.id ?? 0
        }
        loopbackDeviceName = loopbackDevices.first(where: { $0.id == selectedLoopbackID })?.name ?? "—"
    }

    func refreshCaptureSources() {
        let sources = AudioCaptureSource.available()
        if sources != captureSources {
            captureSources = sources
        }
    }

    func cachedAvailableRatesLabel(for dev: HALAudioDevice) -> String {
        if let cached = availableRatesCache, cached.id == dev.id, cached.rates == dev.availableRates {
            return cached.label
        }
        let label = dev.availableRates.map { StreamFormat.rateLabel(for: $0) }.joined(separator: ", ")
        availableRatesCache = (dev.id, dev.availableRates, label)
        return label
    }

    func refreshDACCardStatus(isPreview: Bool) {
        if isPreview || selectedMonitorID == 0 {
            if !dacCardModeText.isEmpty { dacCardModeText = "" }
            if !dacCardDriftText.isEmpty { dacCardDriftText = "" }
            if !dacCardBufferText.isEmpty { dacCardBufferText = "" }
            if dacCardSyncWarn { dacCardSyncWarn = false }
            dacCardRefresh.state.withLock { $0.cached = nil }
            return
        }
        let started = dacCardRefresh.state.withLock { state in
            if state.inFlight { return false }
            state.inFlight = true
            return true
        }
        guard started else { return }
        let deviceID = selectedMonitorID
        let uid = monitorUID(for: deviceID)
        let refresh = dacCardRefresh
        Self.halCardQueue.async { [weak self] in
            var lines = QuantapDACCardLines()
            _ = uid.withCString { uidPtr in
                quantap_dac_card_copy(deviceID, uidPtr, &lines)
            }
            let snapshot = lines
            let unchanged = refresh.state.withLock { state in
                if let cached = state.cached, cached.deviceID == deviceID {
                    var lhs = cached.lines
                    var rhs = snapshot
                    let same = withUnsafeBytes(of: &lhs) { lRaw in
                        withUnsafeBytes(of: &rhs) { rRaw in
                            lRaw.count == rRaw.count && memcmp(lRaw.baseAddress!, rRaw.baseAddress!, lRaw.count) == 0
                        }
                    }
                    if same {
                        state.inFlight = false
                        return true
                    }
                }
                state.cached = (deviceID, snapshot)
                return false
            }
            if unchanged {
                return
            }
            let mode = quantapBridgedFixedCString(lines.mode)
            let drift = quantapBridgedFixedCString(lines.drift)
            let buffer = quantapBridgedFixedCString(lines.buffer)
            let warn = lines.warnSync != 0
            Task { @MainActor [weak self] in
                refresh.state.withLock { $0.inFlight = false }
                guard let self, selectedMonitorID == deviceID else { return }
                if dacCardModeText != mode { dacCardModeText = mode }
                if dacCardDriftText != drift { dacCardDriftText = drift }
                let hasDrift = !drift.isEmpty
                if dacHasDriftText != hasDrift { dacHasDriftText = hasDrift }
                if dacCardBufferText != buffer { dacCardBufferText = buffer }
                let hasBuffer = !buffer.isEmpty
                if dacHasBufferText != hasBuffer { dacHasBufferText = hasBuffer }
                if dacCardSyncWarn != warn { dacCardSyncWarn = warn }
            }
        }
    }

    var dacCapsSummary: String {
        dacCaps.hopCapsLabel
    }

    var dacCapsHelp: String {
        dacCaps.isUnknown ? "HAL has not listed PCM rates yet." : dacCaps.capsHover
    }

    var selectedVolumeProfile: DACVolumeProfile {
        monitorDevices.first(where: { $0.id == selectedMonitorID })?.volumeProfile ?? .unknown
    }

    func dacClientBadge(packedPipeBits: Int) -> String? {
        if dacHALClientKind.isInteger {
            USBPhysicalMatrix.packed(packedPipeBits).cardLabel
        } else if dacHALClientKind.isFloat32Declined {
            "float32 · integer declined"
        } else if dacHALClientKind.isIdle {
            dacIntegerClientDeclined ? "integer declined" : nil
        } else {
            "float32"
        }
    }

    func dacClientBadgeHelp(packedPipeBits: Int) -> String? {
        if dacHALClientKind.isInteger {
            return "Integer AUHAL plays packed egress \(USBPhysicalMatrix.packed(packedPipeBits).cardLabel) — what the DAC gets."
        }
        if dacHALClientKind.isFloat32Declined {
            if let detail = dacIntegerDeclineReason {
                return "float32 because \(detail) — not Source native, not a mismatch."
            }
            return "float32 because integer was declined — not Source native, not a mismatch."
        }
        if !dacHALClientKind.isIdle {
            return "Handoff to Core Audio in float32 — USB volume with PCM still held, or no integer physical to match. Software volume itself stays on the integer client."
        }
        if !dacIntegerClientDeclined { return nil }
        if let detail = dacIntegerDeclineReason {
            return "\(detail). Ready commit retries integer."
        }
        return "Integer AUHAL client was declined. Ready commit retries integer."
    }
}

extension SessionDeviceController {
    func refreshDACCardStatus() {
        session.devices.refreshDACCardStatus(isPreview: session.isPreview)
    }

    var dacCardUACRow: String {
        let hal = session.volume.dacHardwareRow == "—" ? "" : session.volume.dacHardwareRow
        return [session.devices.dacCardModeText, hal].filter { !$0.isEmpty }.joined(separator: " · ")
    }

    var dacCardRows: [(String, String)] {
        let uac = dacCardUACRow
        return [("UAC", uac), ("Drift", session.devices.dacCardDriftText), ("Buf", session.devices.dacCardBufferText)].filter { !$0.1.isEmpty }
    }

    static let dacCardDriftHelp =
        "DAC clock vs the Mac clock, as Core Audio measures it. + means the DAC runs fast. A small steady value (tens of ppm) is normal crystal tolerance, and asynchronous USB absorbs it. Watch for large swings."
    static let dacCardHALHelp =
        "Then the controls macOS exposes for this device: vol (hardware volume), mute, pan (stereo balance), clock (selectable clock source)."
    static let dacCardBufferHelp =
        "Audio queued ahead of the DAC while playing: now, then the low–high range and trend over recent readings. Playback keeps one source block queued before the DAC plays. A steady value is healthy; dips toward 0 ms risk dropouts. Empty when nothing is playing."

    var dacCardRowHelps: [String: String] {
        ["UAC": "\(dacCardModeHelp) \(Self.dacCardHALHelp)", "Drift": Self.dacCardDriftHelp, "Buf": Self.dacCardBufferHelp]
    }

    var dacCardModeHelp: String {
        session.devices.dacCardSyncWarn
            ? "Adaptive or synchronous USB sync: the DAC clock follows the Mac. Asynchronous is preferred."
            : "USB Audio Class and endpoint sync mode."
    }
}
