import AppKit
import SwiftUI

enum TapLifecycleStartChrome {
    enum BlockReason: Equatable, Hashable, CaseIterable, Sendable {
        case waitSheet
        case tapMissing
        case ioUnarmed
    }

    static let preMintNativeLog =
        "Start so Quantap can mint System Audio Recording"
    static let postMintArmIO =
        "Start so Quantap can arm Source IO"
    static let waitSheet =
        "Source not ready — allow Microphone / System Audio Recording"
    static let tapMissingPreMint =
        "Source not ready — open Music and allow System Audio Recording"
    static let tapMissingPostMint =
        "Source not ready — open Music (System Audio Recording already Allowed)"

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
        let text = status.trimmingCharacters(in: .whitespacesAndNewlines)
        switch text {
        case preMintNativeLog, postMintArmIO, waitSheet,
             tapMissingPreMint, tapMissingPostMint:
            return true
        default:
            return false
        }
    }

    static func isWaitingForOutput(_ status: String) -> Bool {
        let text = status.trimmingCharacters(in: .whitespacesAndNewlines)
        return text == "Waiting for Media Renderer or DAC…" || text == "Waiting for an output sink"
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
            let next = "Monitoring Music — Start streams to \(rendererName)"
            return current == next ? nil : next
        }
        guard isStartBlockedWait(current) else { return nil }
        if ioStartArmed {
            let next = canStart
                ? "Monitoring Music — Start streams to \(rendererName)"
                : "Waiting for an output sink"
            return current == next ? nil : next
        }
        if tccMinted {
            let next = blockedStatus(reason: .ioUnarmed, tccMinted: true)
            return current == next ? nil : next
        }
        return nil
    }
}

enum HTTPBodyFooter {
    static func toggleEnabled(body: HTTPStreamBody) -> Bool {
        body.sendsWAVHeader
    }

    static func caption(body: HTTPStreamBody, unknownLength: Bool) -> String {
        guard body.sendsWAVHeader else {
            return "Raw PCM has no header — length is not advertised."
        }
        return unknownLength
            ? "Unknown-length header (0xFFFFFFFF) — try if the box stops at ~2 GiB."
            : "Header advertises ~2 GiB (Signature Rendu SE default)."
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
        facts _: LiveChainBoringFacts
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
        case .auto: "Auto"
        case .hz30: "30"
        case .hz60: "60"
        case .hz120: "120"
        }
    }

    static let title = "VU and spectrum refresh"
    static let help = "How often the VU meters and the spectrum draw. Auto follows this screen, up to 120. A rate faster than this screen is unavailable."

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
    @AppStorage(DisplayPaintRateStore.defaultsKey) private var storedRate = 0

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
        case .musicContent: "File"
        case .musicMix, .tapHandoff, .dspOut, .httpOutOut, .httpInOut: "Handoff"
        case .tapIn: "Source In"
        case .tapOut: CaptureChrome.GridVoteHop.hopTitle
        case .dspIn: "DSP In"
        case .dspProcess: "Process"
        case .httpOutIn, .httpInIn: "In"
        case .dacPacked: "Packed"
        case .dacAUHAL: "AUHAL"
        case .dacDevice: "Device"
        }
    }
}
