import AppKit
import SwiftUI

enum OutputSinkChrome {
    struct Armed: Equatable, Sendable {
        var usesLocalDAC: Bool
        var usesRemoteHTTP: Bool
        var usesLocalRenderer: Bool
        var rendererName: String
        var monitorOutputName: String
    }

    enum Topology: Equatable, Sendable {
        case localDAC
        case localRenderer
        case remoteOnly
        case remoteWithLocalMonitor
    }

    struct Facts: Equatable, Sendable {
        var usesLocalDAC: Bool
        var usesLocalRenderer: Bool
        var remoteMode: Bool
        var remoteSelected: Bool
        var rendererName: String
        var monitorName: String
        var monitorArmed: Bool

        var topology: Topology {
            if remoteMode {
                return usesLocalDAC ? .remoteWithLocalMonitor : .remoteOnly
            }
            return usesLocalRenderer ? .localRenderer : .localDAC
        }
    }

    static func remoteRendererReady(_ facts: Facts) -> Bool {
        facts.remoteSelected && named(facts.rendererName) != nil
    }

    static func dacArmed(_ facts: Facts) -> Bool {
        facts.monitorArmed && named(facts.monitorName) != nil
    }

    static func named(_ raw: String) -> String? {
        let trimmed = raw.trimmingCharacters(in: .whitespacesAndNewlines)
        if trimmed.isEmpty || trimmed == "—" { return nil }
        return trimmed
    }

    static func sinkName(_ armed: Armed, httpSinkIdle: Bool = false) -> String {
        var namedArm = armed
        if httpSinkIdle { namedArm.usesRemoteHTTP = false }
        let renderer = named(namedArm.rendererName)
        let dac = named(namedArm.monitorOutputName)
        if namedArm.usesRemoteHTTP, namedArm.usesLocalDAC {
            guard let renderer else { return dac ?? "output" }
            guard let dac, renderer != dac else { return renderer }
            return "\(renderer) and \(dac)"
        }
        if namedArm.usesRemoteHTTP {
            return renderer ?? "output"
        }
        if namedArm.usesLocalDAC {
            return dac ?? renderer ?? "output"
        }
        return renderer ?? dac ?? "output"
    }

    static let startBlockedLine = "Waiting for an output sink"
    static let sleepStoppedLine = "Sleep stopped capture — Start to resume"

    static func monitoringLine(sinkName: String) -> String {
        "Monitoring Music — Start streams to \(sinkName)"
    }

    static func openingLine(sinkName: String) -> String {
        "Opening \(sinkName)…"
    }

    static func waitingLine(sinkName: String, musicSource: Bool, captureSourceName: String) -> String {
        if musicSource {
            return "Waiting for Music — \(sinkName) armed"
        }
        return "Waiting for \(captureSourceName) — \(sinkName) armed"
    }

    struct Listen: Equatable, Sendable {
        var armed: Armed
        var isStreaming: Bool
        var monitorLive: Bool
        var dacLive: Bool
        var remotePlaying: Bool
        var httpSinkIdle: Bool
        var httpClients: Int
        var remoteHTTPSawGet: Bool
    }

    enum StatusMove: Equatable, Sendable {
        case unchanged
        case live
        case waiting
    }

    private static func usesHTTPSink(_ armed: Armed) -> Bool {
        armed.usesRemoteHTTP || armed.usesLocalRenderer
    }

    static func remoteSinkNeedsPlay(_ listen: Listen) -> Bool {
        guard usesHTTPSink(listen.armed) else { return false }
        if listen.armed.usesRemoteHTTP, listen.httpSinkIdle { return false }
        if !listen.remotePlaying { return true }
        return listen.httpClients <= 0 && listen.remoteHTTPSawGet
    }

    static func remoteSinkReady(_ listen: Listen) -> Bool {
        if !usesHTTPSink(listen.armed) { return true }
        if listen.armed.usesRemoteHTTP, listen.httpSinkIdle { return false }
        return listen.remotePlaying && listen.httpClients > 0
    }

    static func playBindNeeded(_ listen: Listen) -> Bool {
        guard listen.isStreaming else { return false }
        if listen.armed.usesLocalDAC, !listen.monitorLive { return true }
        return remoteSinkNeedsPlay(listen)
    }

    static func httpSinkBindShouldPlay(_ listen: Listen) -> Bool {
        listen.isStreaming && remoteSinkNeedsPlay(listen)
    }

    static func dacReady(_ listen: Listen) -> Bool {
        !listen.armed.usesLocalDAC || listen.dacLive
    }

    static func sinkArmed(_ armed: Armed) -> Bool {
        armed.usesLocalDAC || armed.usesRemoteHTTP || armed.usesLocalRenderer
    }

    static func sinksReady(_ listen: Listen) -> Bool {
        guard sinkArmed(listen.armed), dacReady(listen) else { return false }
        if listen.armed.usesRemoteHTTP, listen.httpSinkIdle {
            return listen.armed.usesLocalDAC
        }
        return remoteSinkReady(listen)
    }

    static func statusMove(current: String, listen: Listen) -> StatusMove {
        guard listen.isStreaming else { return .unchanged }
        let parsed = SessionStatus.parse(current)
        let ready = sinksReady(listen)
        if ready, parsed.isLiveTransitionSource {
            return .live
        }
        if !ready, parsed.isWaitingEligible {
            return .waiting
        }
        return .unchanged
    }

    static func panicMuteEngaged(
        showsDAC: Bool,
        dacMuted: Bool,
        showsRemoteVolume: Bool,
        remoteMuted: Bool
    ) -> Bool {
        let dacReady = !showsDAC || dacMuted
        let remoteReady = !showsRemoteVolume || remoteMuted
        return (showsDAC || showsRemoteVolume) && dacReady && remoteReady
    }

    static func localDACArmWritesTransportStatus(_ listen: Listen) -> Bool {
        !listen.armed.usesRemoteHTTP && !listen.armed.usesLocalRenderer
    }

    static func remoteFailedLine(_ message: String) -> String {
        failedLine(prefix: "Remote renderer failed", message: message)
    }

    static func rendererFailedLine(_ message: String) -> String {
        failedLine(prefix: "Renderer failed", message: message)
    }

    static func outputFailedLine(_ message: String) -> String {
        failedLine(prefix: "Output failed", message: message)
    }

    static func sinkFailedLine(usesRemoteHTTP: Bool, usesLocalRenderer: Bool, message: String) -> String {
        if usesRemoteHTTP { return remoteFailedLine(message) }
        if usesLocalRenderer { return rendererFailedLine(message) }
        return outputFailedLine(message)
    }

    static func isFailedSinkStatus(_ status: String, localDACFailedPrefix: String) -> Bool {
        status.hasPrefix(localDACFailedPrefix) || SessionStatus.parse(status).isSinkFailure
    }

    private static func failedLine(prefix: String, message: String) -> String {
        let text = message.trimmingCharacters(in: .whitespacesAndNewlines)
        return text.isEmpty ? prefix : "\(prefix): \(text)"
    }

    static func displayName(_ raw: String) -> String {
        named(raw) ?? "—"
    }

    static func selectedRemoteRendererName(_ facts: Facts) -> String? {
        guard facts.remoteMode, facts.remoteSelected else { return nil }
        return named(facts.rendererName)
    }

    static func destinationLabel(_ facts: Facts) -> String {
        let renderer = named(facts.rendererName)
        let monitor = named(facts.monitorName)
        switch facts.topology {
        case .remoteWithLocalMonitor:
            let remote = selectedRemoteRendererName(facts)
            if let monitor {
                if let remote { return "\(remote) · \(monitor)" }
                return "Remote renderer · \(monitor)"
            }
            return remote ?? "Remote renderer"
        case .remoteOnly:
            return selectedRemoteRendererName(facts) ?? "Remote renderer"
        case .localRenderer:
            if let monitor { return "Local renderer · \(monitor)" }
            return renderer ?? "Local renderer"
        case .localDAC:
            return monitor ?? "—"
        }
    }

    static func sinkHopDetail(_ facts: Facts) -> String {
        if !facts.usesLocalDAC {
            guard let renderer = selectedRemoteRendererName(facts) else { return "—" }
            return "Renderer · \(renderer)"
        }
        let dac = QuantapSignalPathPresentation.sinkDetail(deviceName: named(facts.monitorName) ?? "—")
        if facts.remoteMode {
            let renderer = selectedRemoteRendererName(facts) ?? "Remote renderer"
            if dac == "—" { return "Renderer · \(renderer)" }
            return "\(renderer) · \(dac)"
        }
        return dac
    }

    static func sinkArmed(_ facts: Facts) -> Bool {
        switch facts.topology {
        case .remoteWithLocalMonitor: dacArmed(facts) && remoteRendererReady(facts)
        case .remoteOnly: remoteRendererReady(facts)
        case .localRenderer, .localDAC: dacArmed(facts)
        }
    }

    static func volumeHopDetail(usesLocalDAC: Bool) -> String? {
        usesLocalDAC ? nil : "Renderer"
    }

    static func headerRouteCaption(
        loopbackName: String,
        alertCaption: String,
        facts: Facts
    ) -> String {
        "\(named(loopbackName) ?? "Loopback") is System Default. \(alertCaption). \(headerSinkCaption(facts))."
    }

    static func loopbackRouteCaption(loopbackName: String) -> String {
        "Set \(named(loopbackName) ?? "the loopback") as System Default in System Settings → Sound → Output so Music routes into Quantap."
    }

    static func localMonitorCaption(facts: Facts, volumeUnknown: Bool) -> String? {
        guard facts.usesLocalDAC else { return nil }
        let name = named(facts.monitorName) ?? "This output"
        if volumeUnknown {
            return "\(name) is unmeasured. Volume stays on software until you pick USB. Analog level can spike."
        }
        if facts.usesLocalRenderer {
            return "Local renderer takes exclusive control of \(name) when started"
        }
        if facts.remoteMode {
            return "\(name) monitors the remote stream."
        }
        return nil
    }

    static func httpOutRendererRow(_ facts: Facts) -> String {
        httpRendererRow(facts, localFallback: "—")
    }

    static func httpInRendererRow(_ facts: Facts) -> String {
        httpRendererRow(facts, localFallback: named(facts.rendererName) ?? "None selected")
    }

    private static func httpRendererRow(_ facts: Facts, localFallback: String) -> String {
        if facts.usesLocalRenderer {
            return named(facts.rendererName) ?? "Local renderer"
        }
        if facts.remoteMode {
            return selectedRemoteRendererName(facts) ?? "None selected"
        }
        return localFallback
    }

    static func httpOutMissingRemoteLabel(facts: Facts, remoteListEmpty: Bool) -> String? {
        guard facts.remoteMode, !facts.remoteSelected else { return nil }
        return remoteListEmpty ? "No remote renderer" : "Pick remote renderer"
    }

    static func remoteRendererRowName(_ raw: String) -> String {
        named(raw) ?? "Remote renderer"
    }

    static func localMonitorToggleHelp(_ facts: Facts) -> String {
        guard let name = named(facts.monitorName), facts.monitorArmed else {
            return "Pick a Local DAC to monitor the remote stream."
        }
        return "Play the remote stream on \(name)."
    }

    static func diagnosticsLoopbackLabel(_ raw: String) -> String {
        named(raw) ?? "none"
    }

    static func headerSinkCaption(_ facts: Facts) -> String {
        if facts.topology == .localDAC, facts.usesLocalDAC {
            return "Local DAC \(named(facts.monitorName) ?? "—")"
        }
        return destinationLabel(facts)
    }

    static func setupVolumeLabel(
        showsDAC: Bool,
        dacMuted: Bool,
        dacPercent: Double,
        dacMode: String,
        showsRemote: Bool,
        remoteLoaded: Bool,
        remoteMuted: Bool,
        remotePercent: Int
    ) -> String {
        let dac: String? = showsDAC
            ? (dacMuted
                ? "Muted · \(dacMode)"
                : String(format: "%.0f%% · %@", dacPercent, dacMode))
            : nil
        let remote: String? = showsRemote
            ? RemoteRendererVolumeChrome.rowCaption(
                percent: remotePercent,
                muted: remoteMuted,
                loaded: remoteLoaded
            )
            : nil
        switch (dac, remote) {
        case (let dac?, let remote?):
            return "\(dac) · \(remote)"
        case (let dac?, nil):
            return dac
        case (nil, let remote?):
            return remote
        case (nil, nil):
            return "—"
        }
    }

    static func diagnosticsOutputLine(
        facts: Facts,
        integerClient: Bool,
        hardwareVolume: Bool,
        exclusive: Bool
    ) -> String {
        if facts.usesLocalDAC {
            let dac = named(facts.monitorName) ?? "—"
            let client = integerClient ? "Integer mode" : "Float32 mode"
            let volume = hardwareVolume ? "USB hardware volume" : "Software volume"
            let hog = exclusive ? "Exclusive" : "Shared"
            if facts.remoteMode {
                let renderer = selectedRemoteRendererName(facts) ?? "Remote renderer"
                return "Output: \(renderer) · \(dac) · \(client) · \(volume) · \(hog)"
            }
            return "Output: \(dac) · \(client) · \(volume) · \(hog)"
        }
        let renderer = selectedRemoteRendererName(facts) ?? "None"
        return "Output: Remote renderer · Renderer: \(renderer)"
    }

    static func checklistOutputName(_ facts: Facts) -> String {
        let label = destinationLabel(facts)
        return label == "—" ? "" : label
    }

    static func checklistMatchesLoopback(
        usesLocalDAC: Bool,
        monitorID: UInt32,
        loopbackID: UInt32
    ) -> Bool {
        usesLocalDAC && monitorID != 0 && monitorID == loopbackID
    }

    static func startBlockedHover(facts: Facts) -> String {
        switch facts.topology {
        case .remoteWithLocalMonitor: "Waiting for a remote renderer and Local DAC monitor."
        case .remoteOnly: "Waiting for a remote renderer."
        case .localRenderer, .localDAC: "Waiting for a Local DAC or renderer."
        }
    }

    static func menuBarClientSymbol(showsDAC: Bool) -> String {
        showsDAC ? DashboardSymbol.dac : DashboardSymbol.remoteRenderer
    }

    static func menuBarClientTone(
        showsDAC: Bool,
        remoteSelected: Bool,
        client: MenuBarStatus.Client
    ) -> CaptureChrome.Tone {
        if showsDAC { return client.tone }
        return remoteSelected ? .green : .gray
    }

    static func menuBarAllGreen(
        showsDAC: Bool,
        remoteSelected: Bool = true,
        grid: MenuBarStatus.Grid,
        rate: MenuBarStatus.Rate,
        client: MenuBarStatus.Client
    ) -> Bool {
        if showsDAC {
            return MenuBarStatus.allGreen(grid: grid, rate: rate, client: client)
        }
        return remoteSelected && grid.tone == .green && rate.tone == .green
    }

    static func menuBarAccessibility(
        grid: MenuBarStatus.Grid,
        rate: MenuBarStatus.Rate,
        sampleRate: Double,
        client: MenuBarStatus.Client,
        holdCause: LocalDACHoldCause,
        showsDAC: Bool,
        remoteSelected: Bool,
        rendererName: String
    ) -> String {
        let head = "\(grid.label(holdCause: holdCause)). \(rate.label(sampleRate: sampleRate))"
        if showsDAC {
            return "\(head). \(client.label)"
        }
        let renderer = remoteSelected ? (named(rendererName) ?? "Remote renderer") : "Remote renderer"
        return "\(head). \(renderer)"
    }

    static func diagnosticsPathSink(facts: Facts, dacExclusive: Bool) -> String? {
        if facts.usesLocalDAC {
            let hog = dacExclusive ? "DAC exclusive" : "DAC shared"
            if facts.remoteMode {
                let renderer = selectedRemoteRendererName(facts) ?? "Remote renderer"
                return "\(renderer) · \(hog)"
            }
            if facts.usesLocalRenderer {
                return "Local renderer · \(hog)"
            }
            return hog
        }
        if facts.remoteMode {
            return selectedRemoteRendererName(facts) ?? "Remote renderer"
        }
        return nil
    }

    static let diagnosticsSummaryCopyHelp =
        "Copy a shareable plain-text report (signal path, output, timing table, and recent events) with home-folder paths redacted to ~."
}
