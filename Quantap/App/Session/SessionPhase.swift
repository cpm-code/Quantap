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

enum DashboardStatusBadge {
    static func label(_ status: String) -> String? {
        let text = status.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !text.isEmpty else { return nil }
        if text.hasPrefix("Idle —") { return nil }
        if text.hasPrefix("Monitoring Music") { return nil }
        if text.hasPrefix("Streaming") { return nil }
        if text.hasPrefix("Local DAC exclusive") { return nil }
        if text.hasPrefix("Local DAC connected") { return nil }
        if text.hasPrefix("Starting MediaServer") { return nil }
        if text.hasPrefix("Preview") { return nil }
        return text
    }

    static func isFailure(_ status: String) -> Bool {
        status.lowercased().contains("failed")
    }
}

final class MixClockFollowSnapshot: Sendable {
    private let stateBox = UncheckedSendableBox(
        UnsafeMutablePointer<QuantapMixClockFollowState>.allocate(capacity: 1)
    )
    private var state: UnsafeMutablePointer<QuantapMixClockFollowState> {
        stateBox.value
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

    static func isOver(_ kind: Kind, startNs: UInt64, nowNs: UInt64) -> Bool {
        state(kind, startNs: startNs, nowNs: nowNs).isOver != 0
    }

    static func seconds(nanoseconds: UInt64) -> TimeInterval {
        Double(nanoseconds) / 1_000_000_000.0
    }
}
