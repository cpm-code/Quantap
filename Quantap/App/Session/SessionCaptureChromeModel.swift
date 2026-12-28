import Foundation
import Observation

@MainActor
@Observable
final class SessionCaptureChromeModel {
    @ObservationIgnored weak var session: StreamSession?

    var status: String = "Idle — start Music and pick a renderer"
    var captureState: CaptureState = .idle
    var tapDescription = "Not installed"
    var tapLooksInteger = false
    var tapPayloadKind: TapPayloadKind = .unknown
    var tapHandoff = TapHandoff.catap
    var formatRaceSummary = ""
    var mixHopWatchBadgeSuppressUntil: Date?
    var huntCadenceChrome: MixHuntCadenceSnapshot = .inactive
    var signalPathDSPLiveAttached = false
    var signalPathChrome: SignalPathSnapshot = .idle
    var isTapAllowed = false
    var tapTCCClientMinted = false
    var tapIOStartArmed = false

    func resetIdleChrome() {
        status = "Idle — start Music and pick a renderer"
        captureState = .idle
        tapDescription = "Not installed"
        tapLooksInteger = false
        tapPayloadKind = .unknown
        tapHandoff = .catap
        formatRaceSummary = ""
        mixHopWatchBadgeSuppressUntil = nil
        huntCadenceChrome = .inactive
        signalPathDSPLiveAttached = false
        signalPathChrome = .idle
    }
}

extension SessionCaptureChromeModel {
    var tapPayloadBadge: String {
        tapPayloadKind.badge
    }

    var mixLocalDACHolding: Bool {
        session?.mixLocalDACHoldCause.isHolding ?? false
    }
}

extension SessionCaptureChromeModel {
    /// Microphone sheet only while idle. After Allow, HAL starts must not request again.
    static let microphoneGate = CaptureMicrophoneGate()

    func preflightMicrophoneAccess() async {
        _ = await Self.microphoneGate.resolve(allowPrompt: true)
    }
}
