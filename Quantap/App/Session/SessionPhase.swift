import Foundation
import SwiftUI

enum SessionPhaseRepair {
    static func leavePreparingWhenNotStreaming(
        isStreaming: Bool,
        isMonitoring: Bool,
        phase: SessionPhase
    ) -> SessionPhase? {
        guard !isStreaming, phase == .preparing else { return nil }
        return isMonitoring ? .monitoring : .idle
    }
}

enum SessionPhase: Equatable, CaseIterable {
    case idle
    case monitoring
    case preparing
    case playing
    case failed

    /// Source badge while the play latch is on. Hold and reclock chatter do not demote it.
    static func playingSourceBadge() -> SessionPhase {
        .playing
    }

    var isLiveIngest: Bool {
        self == .preparing || self == .playing
    }

    var badgeTitle: String {
        switch self {
        case .idle: "Idle"
        case .monitoring: "Monitoring"
        case .preparing: "Preparing"
        case .playing: "Playing"
        case .failed: "Error"
        }
    }

    static var badgeTitles: [String] {
        allCases.map(\.badgeTitle)
    }

    var sourceCardBadgeColor: Color {
        switch self {
        case .idle: .gray
        case .monitoring: .blue
        case .preparing: .blue
        case .playing: .green
        case .failed: .red
        }
    }
}

enum SessionStatus: Equatable, Sendable {
    case empty
    case idle
    case monitoring(String)
    case opening(String)
    case switchingOutput(String)
    case waitingForOutput
    case waitingForSource(source: String, raw: String)
    case streaming(String)
    case localDACConnected(String)
    case startingMediaServer(String)
    case preview(String)
    case library(String)
    case startBlocked(String)
    case localDACFailed
    case sinkFailed(String)
    case other(String)

    static func parse(_ status: String) -> SessionStatus {
        let text = status.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !text.isEmpty else { return .empty }
        if text.hasPrefix("Idle —") { return .idle }
        if text.hasPrefix("Monitoring Music") { return .monitoring(text) }
        if text.hasPrefix("Opening "), text.hasSuffix("…") { return .opening(text) }
        if text.hasPrefix("Switching output — ") { return .switchingOutput(text) }
        if text == "Waiting for Media Renderer or DAC…" || text == OutputSinkChrome.startBlockedLine {
            return .waitingForOutput
        }
        if text.hasPrefix("Waiting for "), text.hasSuffix(" armed"),
           let dash = text.range(of: " — ") {
            return .waitingForSource(source: String(text[..<dash.upperBound]), raw: text)
        }
        if text.hasPrefix("Streaming") { return .streaming(text) }
        if text.hasPrefix("Local DAC exclusive") || text.hasPrefix("Local DAC connected") {
            return .localDACConnected(text)
        }
        if text.hasPrefix("Starting MediaServer") { return .startingMediaServer(text) }
        if text.hasPrefix("Preview") { return .preview(text) }
        if text.hasPrefix("Library — ") || text == "Open Library (⌘L)" { return .library(text) }
        switch text {
        case TapLifecycleStartChrome.preMintNativeLog,
             TapLifecycleStartChrome.postMintArmIO,
             TapLifecycleStartChrome.waitSheet,
             TapLifecycleStartChrome.tapMissingPreMint,
             TapLifecycleStartChrome.tapMissingPostMint:
            return .startBlocked(text)
        default:
            break
        }
        if text.hasPrefix("Local DAC failed on ") { return .localDACFailed }
        if text.hasPrefix("Remote renderer failed")
            || text.hasPrefix("Renderer failed")
            || text.hasPrefix("Output failed") {
            return .sinkFailed(text)
        }
        return .other(text)
    }

    var isRoutine: Bool {
        switch self {
        case .empty, .idle, .monitoring, .streaming, .localDACConnected, .startingMediaServer, .preview, .library:
            true
        case .opening, .switchingOutput, .waitingForOutput, .waitingForSource, .startBlocked,
             .localDACFailed, .sinkFailed, .other:
            false
        }
    }

    var isLiveTransitionSource: Bool {
        switch self {
        case .opening, .monitoring, .waitingForOutput, .waitingForSource, .streaming:
            true
        default:
            false
        }
    }

    var isWaitingEligible: Bool {
        switch self {
        case .opening, .streaming:
            true
        default:
            false
        }
    }

    var isStartBlocked: Bool {
        if case .startBlocked = self { return true }
        return false
    }

    var isWaitingForOutput: Bool {
        self == .waitingForOutput
    }

    var isSinkFailure: Bool {
        switch self {
        case .localDACFailed, .sinkFailed:
            true
        default:
            false
        }
    }

    var isFailure: Bool {
        switch self {
        case .localDACFailed, .sinkFailed:
            return true
        case .empty:
            return false
        case .other(let text):
            let lowered = text.lowercased()
            return lowered.contains("failed") || lowered.contains("error")
        default:
            return false
        }
    }
}

enum DashboardStatusBadge {
    static func label(_ status: String) -> String? {
        let parsed = SessionStatus.parse(status)
        guard !parsed.isRoutine else { return nil }
        return status.trimmingCharacters(in: .whitespacesAndNewlines)
    }

    static func isFailure(_ status: String) -> Bool {
        SessionStatus.parse(status).isFailure
    }
}

final class MixClockFollowSnapshot: Sendable {
    private let stateHandle = SendableOpaquePointer(
        OpaquePointer(UnsafeMutablePointer<QuantapMixClockFollowState>.allocate(capacity: 1))
    )
    private var state: UnsafeMutablePointer<QuantapMixClockFollowState> {
        UnsafeMutablePointer(stateHandle.pointer)
    }

    init() {
        state.initialize(to: QuantapMixClockFollowState(followsMusic: 1))
        bindFollow(true)
    }

    deinit {
        unbindFollow()
        state.deallocate()
    }

    func bindFollow(_ on: Bool) {
        quantap_mix_clock_follow_bind(on ? state : nil)
    }

    private func unbindFollow() {
        quantap_mix_clock_follow_unbind(state)
    }

    func reads() -> Bool {
        quantap_mix_clock_follow_reads(state) != 0
    }

    func publish(_ followsMusic: Bool) {
        quantap_mix_clock_follow_publish(state, followsMusic ? 1 : 0)
    }
}

enum HostWait {
    enum Kind: Int32 {
        case musicLaunch = 0
        case deviceRefresh = 1
        case liveScrollTrackChange = 2
        case liveScrollIdle = 3
        case liveScrollWatchdog = 4
    }

    static func state(_ kind: Kind, startNs: UInt64 = 0, nowNs: UInt64 = 0) -> QuantapHostWaitState {
        quantap_host_wait_state(kind.rawValue, startNs, nowNs)
    }

    static func nanoseconds(_ kind: Kind) -> UInt64 {
        state(kind).delayNs
    }

    static func seconds(_ kind: Kind) -> TimeInterval {
        Double(nanoseconds(kind)) / 1_000_000_000.0
    }
}
