import AppKit
import SwiftUI

enum TapLifecycleStartChrome {
    enum BlockReason: Equatable, Hashable, CaseIterable, Sendable {
        case waitSheet
        case tapMissing
        case ioUnarmed
    }

    static let preMintNativeLog =
        loc("Press Start so macOS can request System Audio Recording permission")
    static let postMintArmIO =
        loc("Press Start to begin audio capture")
    static let waitSheet =
        loc("Source not ready — allow Microphone / System Audio Recording")
    static let tapMissingPreMint =
        loc("Source not ready — open Music and allow System Audio Recording")
    static let tapMissingPostMint =
        loc("Source not ready — open Music (System Audio Recording already Allowed)")

    static func blockedStatus(reason: BlockReason, tccMinted: Bool) -> String {
        switch reason {
        case .waitSheet:
            waitSheet
        case .tapMissing:
            tccMinted ? tapMissingPostMint : tapMissingPreMint
        case .ioUnarmed:
            tccMinted ? postMintArmIO : preMintNativeLog
        }
    }

    static func isStartBlockedWait(_ status: String) -> Bool {
        SessionStatus.parse(status).isStartBlocked
    }

    static func isWaitingForOutput(_ status: String) -> Bool {
        SessionStatus.parse(status).isWaitingForOutput
    }

    static func statusAfterMintProgress(
        current: String,
        tccMinted: Bool,
        ioStartArmed: Bool,
        isStreaming: Bool,
        canStart: Bool,
        rendererName: String
    ) -> String? {
        guard !isStreaming else { return nil }
        if isWaitingForOutput(current) {
            guard canStart else { return nil }
            let next = OutputSinkChrome.monitoringLine(sinkName: rendererName)
            return current == next ? nil : next
        }
        guard isStartBlockedWait(current) else { return nil }
        if ioStartArmed {
            let next = canStart
                ? OutputSinkChrome.monitoringLine(sinkName: rendererName)
                : OutputSinkChrome.startBlockedLine
            return current == next ? nil : next
        }
        if tccMinted {
            let next = blockedStatus(reason: .ioUnarmed, tccMinted: true)
            return current == next ? nil : next
        }
        return nil
    }
}

extension DashboardStatusLine {
    static func presented(_ status: String, facts: OutputSinkChrome.Facts) -> String? {
        guard let text = text(status) else { return nil }
        return rewrite(text, facts: facts)
    }

    static func badgeLabel(_ status: String, facts: OutputSinkChrome.Facts) -> String? {
        guard let presented = presented(status, facts: facts) else { return nil }
        return DashboardStatusBadge.label(presented)
    }

    static func dashboardRoutineLine(_ status: String, facts: OutputSinkChrome.Facts) -> String? {
        guard let presented = presented(status, facts: facts), badgeLabel(status, facts: facts) == nil else { return nil }
        return presented
    }

    static func sinkPhrase(_ facts: OutputSinkChrome.Facts) -> String {
        let dest = OutputSinkChrome.destinationLabel(facts)
        return dest == "—" ? loc("output") : dest
    }

    static func idleLine(_ facts: OutputSinkChrome.Facts) -> String {
        if facts.remoteMode {
            if facts.usesLocalDAC {
                return loc("Idle — start Music, pick a remote renderer, and arm the Local DAC monitor")
            }
            return loc("Idle — start Music and pick a remote renderer")
        }
        if facts.usesLocalRenderer {
            return loc("Idle — start Music and arm the Local renderer")
        }
        return loc("Idle — start Music and pick a Local DAC")
    }

    private static func rewrite(_ status: String, facts: OutputSinkChrome.Facts) -> String {
        let sink = sinkPhrase(facts)
        switch SessionStatus.parse(status) {
        case .idle:
            return idleLine(facts)
        case .monitoring(let text) where text.hasPrefix("Monitoring Music — Start streams to "):
            return loc("Monitoring Music — Start streams to \(sink)")
        case .opening:
            return loc("Opening \(sink)…")
        case .switchingOutput:
            return loc("Switching output — \(sink)")
        case .waitingForOutput:
            return OutputSinkChrome.startBlockedHover(facts: facts)
        case .waitingForSource(let source, _):
            return loc("\(source)\(sink) armed")
        case .streaming(let text):
            return rewriteStreaming(rewriteExclusiveMonitor(rewriteUnnamedHops(text), facts: facts), facts: facts)
        case .localDACFailed:
            let name = OutputSinkChrome.named(facts.monitorName) ?? loc("the Local DAC")
            return loc("Local DAC failed on \(name) — check Local DAC")
        default:
            return status
        }
    }

    private static func rewriteUnnamedHops(_ status: String) -> String {
        let parts = status.components(separatedBy: " → ")
        guard parts.count >= 3 else { return status }
        var rewritten = parts
        for index in 1..<(parts.count - 1) where OutputSinkChrome.named(parts[index]) == nil {
            rewritten[index] = loc("loopback")
        }
        return rewritten.joined(separator: " → ")
    }

    private static func rewriteExclusiveMonitor(_ status: String, facts: OutputSinkChrome.Facts) -> String {
        guard let marker = status.range(of: "DMR exclusive ") else { return status }
        let name = OutputSinkChrome.named(facts.monitorName) ?? loc("Local DAC")
        return String(status[..<marker.upperBound]) + name
    }

    private static func rewriteStreaming(_ status: String, facts: OutputSinkChrome.Facts) -> String {
        let unnamedLocal = !facts.remoteMode && !facts.usesLocalRenderer
            && OutputSinkChrome.named(facts.monitorName) == nil
        guard facts.remoteMode || facts.usesLocalRenderer || unnamedLocal, let arrow = status.range(of: " → ", options: .backwards) else { return status }
        let sink = unnamedLocal ? loc("Local DAC") : sinkPhrase(facts)
        return String(status[..<arrow.upperBound]) + sink
    }
}

enum DSPEndpointChrome {
    static func title(
        facts: OutputSinkChrome.Facts,
        ownerLabel: String,
        generation: UInt64,
        ownersUnknown: Bool
    ) -> String {
        if generation > 0, !ownersUnknown, let label = OutputSinkChrome.named(ownerLabel), !label.contains("—") {
            return label
        }
        return fallbackTitle(facts)
    }

    static func fallbackTitle(_ facts: OutputSinkChrome.Facts) -> String {
        let dest = OutputSinkChrome.destinationLabel(facts)
        if dest != "—" { return dest }
        if facts.remoteMode { return loc("Remote renderer") }
        if facts.usesLocalRenderer { return loc("Local renderer") }
        return loc("Local DAC")
    }

    static func caption(
        facts: OutputSinkChrome.Facts,
        name: String,
        capsUnknown: Bool,
        dspAllowed: Bool,
        capsDetail: String,
        ratesEmpty: Bool,
        pcmRateOpen: Bool
    ) -> String {
        if facts.remoteMode, capsUnknown {
            if facts.usesLocalDAC {
                return loc("\(name) has not listed PCM rates yet (GetProtocolInfo). DSP is not locked to the renderer and Local DAC yet.")
            }
            return loc("\(name) has not listed PCM rates yet (GetProtocolInfo). DSP is not locked to the renderer yet.")
        }
        if !dspAllowed {
            return loc("\(name) · \(capsDetail). DSP needs 24-bit at the source rate.")
        }
        if ratesEmpty || pcmRateOpen {
            return loc("\(name) · \(capsDetail). Set max PCM rate; Auto stays 1× until then.")
        }
        return ""
    }

    static func toggleHelp(
        blocked: Bool,
        accepts24: Bool,
        name: String,
        maxRateLabel: String
    ) -> String {
        if blocked {
            if !accepts24 {
                return loc("Needs 24-bit at the source rate. \(name) is 16-bit only.")
            }
            return loc("Needs 24-bit at the source rate on \(name). Max \(maxRateLabel) cannot take that.")
        }
        return loc("Upsample by an integer multiple (2×, 4×, etc.) in 24- or 32-bit. Off passes audio through unchanged.")
    }
}

enum BitExactDiagnosticsChrome {
    static func heading(showsDAC: Bool) -> String {
        showsDAC ? loc("To the DAC") : loc("Needs a Local DAC")
    }

    static func pathCaption(showsDAC: Bool) -> String? {
        showsDAC ? nil : loc("Bit-exact Play needs the Local DAC in the path.")
    }
}

enum LocalMonitorChrome {
    static func pickerTitle(remoteMode: Bool, usesLocalDAC: Bool) -> String {
        remoteMode && usesLocalDAC ? loc("Local monitor") : loc("Local DAC")
    }

    static func pickerHelp(remoteMode: Bool, usesLocalDAC: Bool) -> String {
        remoteMode && usesLocalDAC
            ? loc("Monitor the remote stream on speakers, a DAC, or headphones.")
            : loc("Local speakers, DAC, or headphones.")
    }

    static func volumeAccessibility(remoteMode: Bool) -> String {
        remoteMode ? loc("Local monitor volume") : loc("Local DAC volume")
    }

    static func balanceAccessibility(remoteMode: Bool) -> String {
        remoteMode ? loc("Local monitor balance") : loc("Local DAC balance")
    }

    static func syncHelp(remoteMode: Bool) -> String {
        remoteMode
            ? loc("Adds delay to Local DAC monitor output to align audio with external displays or AirPlay/LAN speakers.")
            : loc("Adds delay to Local DAC output to align audio with external displays or AirPlay/LAN speakers.")
    }

    static func syncOffsetHelp(remoteMode: Bool) -> String {
        remoteMode
            ? loc("Adjusts Local DAC monitor delay in 10 ms steps (0–2000 ms).")
            : loc("Adjusts Local DAC delay in 10 ms steps (0–2000 ms).")
    }
}

enum HTTPBodyFooter {
    static func toggleEnabled(body: HTTPStreamBody) -> Bool {
        body.sendsWAVHeader
    }

    static func caption(body: HTTPStreamBody, unknownLength: Bool) -> String {
        guard body.sendsWAVHeader else {
            return loc("Raw PCM has no header — length is not advertised.")
        }
        return unknownLength
            ? loc("Advertises an unlimited WAV length — enable if your renderer stops playing after ~2 GiB.")
            : loc("Standard WAV header (~2 GiB limit) for maximum renderer compatibility.")
    }
}

enum OutputsHTTPStatus {
    static func idleLine(idle: Bool, reason: String) -> String? {
        guard idle else { return nil }
        let trimmed = reason.trimmingCharacters(in: .whitespacesAndNewlines)
        return trimmed.isEmpty ? nil : trimmed
    }

    static func urlLine(_ url: URL?) -> String? {
        guard let url else { return nil }
        let text = url.absoluteString
        return text.isEmpty ? nil : text
    }

    static func preferHopCards(
        showsHTTPOut: Bool,
        showsHTTPIn: Bool,
        httpOutCollapsed: Bool,
        httpInCollapsed: Bool
    ) -> Bool {
        let outUp = showsHTTPOut && !httpOutCollapsed
        let inUp = showsHTTPIn && !httpInCollapsed
        return outUp || inUp
    }
}

enum LiveChainChrome {
    static func shows(
        _ surface: LiveChainChromeSurface,
        facts _: LiveChainHealthFacts
    ) -> Bool {
        switch surface {
        case .mainInline, .setupWindowChecklist, .headerBadge:
            false
        }
    }
}

@MainActor
enum DashboardWindowVisibility {
    /// Stops the display clock and analyser pump when backgrounded/occluded so hidden surfaces do not burn GPU/CPU.
    static func isOnScreen(_ window: NSWindow?) -> Bool {
        guard let window else { return false }
        let occlusionVisible = window.occlusionState.contains(.visible)
        let appActive = NSApp?.isActive ?? true
        return quantap_window_surface_holds_clock(
            window.isMiniaturized ? 1 : 0,
            window.isVisible ? 1 : 0,
            (appActive && window.screen != nil) ? 1 : 0,
            occlusionVisible ? 1 : 0
        ) != 0
    }
}

enum SessionChromeCadence {
    static let audioVisualHertz: Double = 120
    static let graphicsTickHertz: Double = 60
    static let fillBarHertz: Double = 30
    static let chromeTickHertz: Double = 2

    static func chromeTickSeconds(streamingOrMonitoring: Bool) -> TimeInterval {
        streamingOrMonitoring ? 1.0 / chromeTickHertz : 1.0
    }

    static func rounded<T: BinaryFloatingPoint>(_ value: T, places: Int) -> T {
        var scale: T = 1
        if places > 0 {
            for _ in 0..<places {
                scale *= 10
            }
        }
        return (value * scale).rounded() / scale
    }

    static func meterPumpShouldRun(streamingOrMonitoring: Bool, appHidden: Bool, anyWindowVisible: Bool) -> Bool {
        quantap_meter_pump_should_run(streamingOrMonitoring ? 1 : 0, appHidden ? 1 : 0, anyWindowVisible ? 1 : 0) != 0
    }

    @MainActor
    static func anyDashboardWindowVisible() -> Bool {
        NSApp.windows.contains { DashboardWindowVisibility.isOnScreen($0) }
    }

    static func policyTickSeconds(streamingOrMonitoring: Bool) -> TimeInterval {
        streamingOrMonitoring ? 1.0 / chromeTickHertz : 1.0
    }
}

enum DisplayPaintRate: Int32, CaseIterable, Identifiable, Sendable {
    case auto = 0
    case hz30 = 30
    case hz60 = 60
    case hz120 = 120

    var id: DisplayPaintRate {
        self
    }

    var pickerLabel: String {
        switch self {
        case .auto: loc("Auto")
        case .hz30: "30"
        case .hz60: "60"
        case .hz120: "120"
        }
    }

    static let title = loc("VU and spectrum refresh")
    static let help = loc("How often the VU meters and the spectrum draw. Auto follows this screen, up to 120. A rate faster than this screen is unavailable.")

    static func resolved(_ stored: Int?) -> DisplayPaintRate {
        guard let stored, let rate = DisplayPaintRate(rawValue: Int32(stored)) else { return .auto }
        return rate
    }

    func isEnabled(screenMaximum: Int) -> Bool {
        quantap_display_paint_rate_enabled(rawValue, Int32(screenMaximum)) != 0
    }

    static func accepted(
        _ current: DisplayPaintRate,
        picking next: DisplayPaintRate,
        screenMaximum: Int
    ) -> DisplayPaintRate {
        next.isEnabled(screenMaximum: screenMaximum) ? next : current
    }

    @MainActor
    static var screenMaximum: Int {
        NSApp.keyWindow?.screen?.maximumFramesPerSecond
            ?? NSScreen.main?.maximumFramesPerSecond
            ?? 0
    }
}

@MainActor
enum DisplayPaintRateStore {
    static let defaultsKey = "displayPaintRate"

    static var choice: DisplayPaintRate {
        get {
            guard AppSettingsStore.defaults.object(forKey: defaultsKey) != nil else { return .auto }
            return DisplayPaintRate.resolved(AppSettingsStore.defaults.integer(forKey: defaultsKey))
        }
        set {
            AppSettingsStore.defaults.set(Int(newValue.rawValue), forKey: defaultsKey)
            LiveMeterClock.updateRunning()
            SpectrumPlotClock.updateRunning()
            DSPToneLiveSpectrumClock.updateRunning()
        }
    }
}

struct DisplayPaintRatePicker: View {
    @AppStorage(DisplayPaintRateStore.defaultsKey, store: AppSettingsStore.defaults) private var storedRate = 0

    var body: some View {
        VStack(alignment: .leading, spacing: 6) {
            Text(DisplayPaintRate.title)
                .font(.subheadline.weight(.semibold))
                .infoHover(DisplayPaintRate.help, title: DisplayPaintRate.title)
            Picker(DisplayPaintRate.title, selection: selection) {
                ForEach(DisplayPaintRate.allCases) { item in
                    Text(item.pickerLabel).tag(Int(item.rawValue))
                }
            }
            .labelsHidden()
            .pickerStyle(.segmented)
            .infoHover(DisplayPaintRate.help, title: DisplayPaintRate.title)
        }
    }

    private var selection: Binding<Int> {
        Binding(
            get: { Int(DisplayPaintRate.resolved(storedRate).rawValue) },
            set: { raw in
                let current = DisplayPaintRate.resolved(storedRate)
                let picked = DisplayPaintRate(rawValue: Int32(raw)) ?? current
                DisplayPaintRateStore.choice = DisplayPaintRate.accepted(
                    current,
                    picking: picked,
                    screenMaximum: DisplayPaintRate.screenMaximum
                )
            }
        )
    }
}

enum HopLaneID: String, Equatable, Sendable, CaseIterable, Identifiable {
    case musicContent = "music-content"
    case musicMix = "music-mix"
    case tapIn = "tap-in"
    case tapOut = "tap-out"
    case tapHandoff = "tap-handoff"
    case dspIn = "dsp-in"
    case dspProcess = "dsp-process"
    case dspOut = "dsp-out"
    case httpOutIn = "http-out-in"
    case httpInIn = "http-in-in"
    case httpOutOut = "http-out-out"
    case httpInOut = "http-in-out"
    case dacPacked = "dac-packed"
    case dacAUHAL = "dac-auhal"
    case dacDevice = "dac-device"

    var id: String {
        rawValue
    }

    var hoverTitle: String {
        switch self {
        case .musicContent: loc("File")
        case .musicMix, .tapHandoff, .dspOut, .httpOutOut, .httpInOut: loc("Handoff")
        case .tapIn: loc("Source In")
        case .tapOut: CaptureChrome.GridVoteHop.hopTitle
        case .dspIn: loc("DSP In")
        case .dspProcess: loc("Process")
        case .httpOutIn, .httpInIn: loc("In")
        case .dacPacked: loc("Packed")
        case .dacAUHAL: loc("AUHAL")
        case .dacDevice: loc("Device")
        }
    }
}
