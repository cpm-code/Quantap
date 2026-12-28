import Foundation
import Observation

@MainActor
@Observable
final class SessionDiagnosticsModel {
    @ObservationIgnored weak var session: StreamSession?

    private(set) var bitExactDiagnosticActive = false

    func setBitExactDiagnosticActive(_ value: Bool) {
        guard bitExactDiagnosticActive != value else { return }
        bitExactDiagnosticActive = value
    }

    var bitExactDiagnosticDepth: SyntheticBitDepth = .int24
    var bitExactDiagnosticStereo: SyntheticStereoMode = .identical
    @ObservationIgnored let teardownBag = DeinitTeardownBag()
    @ObservationIgnored var bitExactDiagnosticGeneration: UInt64 = 0
    var bitExactDiagnosticSnapshot: EngineDiagnosticSnapshot?
    var bitExactDiagnosticPipeFormat: StreamFormat?
    var bitExactDiagnosticEndsAt: Date?
    var bitExactDiagnosticSourceLabel = ""
    var bitExactDiagnosticSource: BitExactDiagnosticSourceKind?
    var bitExactDiagnosticLastResult = ""
    var bitExactLastWAVURL: URL? = {
        guard let path = AppSettingsStore.defaults.string(forKey: StreamSession.bitExactLastWAVPathKey),
              !path.isEmpty,
              FileManager.default.fileExists(atPath: path)
        else { return nil }
        return URL(fileURLWithPath: path)
    }()

    var tapPCMTraceEnabled = false
    var tapPackTraceEnabled = false
    var keepDigTracesWhileLive = false
    var logAmount: QuantapLogAmount = .general
    var logComponents: UInt32 = 0
    var events: [SessionEvent] = []
}
