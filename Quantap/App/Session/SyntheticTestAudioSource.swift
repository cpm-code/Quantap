import Foundation

@MainActor
final class SyntheticTestAudioSource: AudioSource {
    let kind: AudioSourceKind = .syntheticTest

    private weak var engine: PlaybackEngine?
    private(set) var running = false
    private(set) var syntheticFormat: StreamFormat?

    func bind(engine: PlaybackEngine) {
        self.engine = engine
    }

    var isActivePlayback: Bool {
        running
    }

    func isCurrentlyPlaying(in _: PlaybackEngine) -> Bool {
        running
    }

    var sourceFormat: StreamFormat? {
        syntheticFormat ?? engine?.session?.format
    }

    var isRateProven: Bool {
        true
    }

    var didlMetadata: (title: String, artist: String) {
        let label = engine?.session?.diagnostics.bitExactDiagnosticSourceLabel ?? ""
        return (label, "")
    }

    func setSyntheticFormat(sampleRate: Double, bitDepth: Int = 24, channels: Int = 2) {
        guard sampleRate >= StreamFormat.minRate else {
            syntheticFormat = nil
            return
        }
        syntheticFormat = StreamFormat(sampleRate: sampleRate, bitDepth: bitDepth, channels: channels, isFloat: false)
    }

    var idleStatusLine: String {
        "Bit-exact synthetic test"
    }

    func activate(in _: PlaybackEngine) {
        running = true
    }

    func deactivate(in engine: PlaybackEngine) {
        running = false
        syntheticFormat = nil
        if let session = engine.session, !session.isPreview {
            SourceToSinkDeadlineBridge.endSyntheticTap()
        }
    }

    func pollStatus(in _: PlaybackEngine) {}

    func reconfigureForDownstreamChange(in _: PlaybackEngine) {}

    func applyPipeModeChange(
        dspOn: Bool,
        reason: String,
        persist: Bool,
        postControlSettings: Bool,
        in engine: PlaybackEngine
    ) {
        engine.appleMusicSource.applyPipeModeChange(
            dspOn: dspOn,
            reason: reason,
            persist: persist,
            postControlSettings: postControlSettings,
            in: engine
        )
    }

    func applyDownstreamSettingsChange(
        reason: String,
        dspOn: Bool?,
        multiplierMode: DSPMultiplierMode?,
        in engine: PlaybackEngine
    ) {
        engine.appleMusicSource.applyDownstreamSettingsChange(
            reason: reason,
            dspOn: dspOn,
            multiplierMode: multiplierMode,
            in: engine
        )
    }

    func syncFormatChain(
        reason: String,
        rebuildPackedPipe: Bool,
        rebuildKernel: Bool,
        postControlSettings: Bool,
        in engine: PlaybackEngine
    ) {
        engine.appleMusicSource.syncFormatChain(
            reason: reason,
            rebuildPackedPipe: rebuildPackedPipe,
            rebuildKernel: rebuildKernel,
            postControlSettings: postControlSettings,
            in: engine
        )
    }

    func prepareForDACRetarget(in engine: PlaybackEngine) {
        engine.appleMusicSource.prepareForDACRetarget(in: engine)
    }

    func noteLocalDACMonitorReleased(in engine: PlaybackEngine) {
        engine.appleMusicSource.noteLocalDACMonitorReleased(in: engine)
    }

    func isDisplayChromeLive(in _: PlaybackEngine) -> Bool {
        running
    }

    func paintSourceChrome(
        in engine: PlaybackEngine,
        anyWindowVisible: Bool?
    ) -> QuantapSourceToSinkSourceChrome? {
        engine.session?.paintAppleMusicTapSourceChrome(anyWindowVisible: anyWindowVisible)
    }

    func firstRunFacts(in engine: PlaybackEngine) -> FirstRunFacts {
        engine.appleMusicSource.firstRunFacts(in: engine)
    }

    func applySignalPathOverlay(_: inout SignalPathSnapshot, in _: PlaybackEngine) {}

    var usesAppIconCoverArt: Bool {
        true
    }

    var showsSettingsConflictBadge: Bool {
        false
    }

    func sourceCardTitle(in _: PlaybackEngine) -> String {
        "Bit-Exact Test"
    }

    func sourceCardSystemImage(in _: PlaybackEngine) -> String {
        "checkmark.seal"
    }

    func sourceStatusLabel(in _: PlaybackEngine, fallback _: String) -> String {
        running ? "Testing" : "Idle"
    }

    func sourceStatusTone(in _: PlaybackEngine) -> AudioSourceStatusTone {
        running ? .active : .idle
    }

    func sourceCardPresentation(in engine: PlaybackEngine) -> AudioSourceCardPresentation? {
        let diagnostics = engine.session?.diagnostics
        let source = diagnostics?.bitExactDiagnosticSource
        let formatText: String
        if let source, !source.wavFormatLabel.isEmpty {
            formatText = source.wavFormatLabel
        } else if let source, let depth = source.syntheticDepth {
            let rate = syntheticFormat?.rateLabel
                ?? (source.rateLabel.isEmpty ? (engine.session?.format.rateLabel ?? "") : source.rateLabel)
            formatText = rate.isEmpty ? "\(depth.rawValue)-bit" : "\(depth.rawValue)-bit · \(rate)"
        } else if let fmt = syntheticFormat {
            formatText = "\(fmt.bitDepth)-bit · \(fmt.rateLabel)"
        } else if let fmt = engine.session?.format {
            formatText = "\(fmt.bitDepth)-bit · \(fmt.rateLabel)"
        } else {
            formatText = ""
        }
        let rows: [AudioSourceCardRow]
        if let source, let depth = source.syntheticDepth, let stereo = source.syntheticStereo {
            rows = [
                AudioSourceCardRow(label: "Signal", value: "\(depth.rawValue)-bit \(stereo.bitTestLabel)"),
                AudioSourceCardRow(label: "Path", value: "DSP off · Unity vol"),
                AudioSourceCardRow(label: "Mode", value: "Timed safety cap"),
            ]
        } else if let source, !source.wavName.isEmpty {
            rows = [
                AudioSourceCardRow(label: "File", value: source.wavName),
                AudioSourceCardRow(label: "Path", value: "DSP off · Unity vol"),
                AudioSourceCardRow(label: "Mode", value: source.loopsUntilStop ? "Loops until Stop" : "Timed safety cap"),
            ]
        } else {
            let label = diagnostics?.bitExactDiagnosticSourceLabel ?? ""
            rows = [
                AudioSourceCardRow(label: "Signal", value: label.isEmpty ? "Bit-exact pattern" : label),
                AudioSourceCardRow(label: "Path", value: "DSP off · Unity vol"),
            ]
        }
        let hoverLabel = diagnostics?.bitExactDiagnosticSourceLabel ?? ""
        return AudioSourceCardPresentation(
            formatText: formatText,
            rows: rows,
            extraBadge: "Bit-Exact",
            extraBadgeHelp: "DSP, Always-24/32, and volume attenuation are parked during the bit-exact test.",
            statusHelp: "Quantap is injecting a known bit-exact test signal directly into the audio path.",
            hoverTitle: "Bit-Exact Test",
            hoverBody: hoverLabel.isEmpty ? "Injecting bit-exact test signal into the audio path." : hoverLabel
        )
    }
}
