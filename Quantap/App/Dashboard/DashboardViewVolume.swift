import SwiftUI

struct VolumePEQCapChrome: Equatable, Sendable {
    var note: String
    var markPercent: Int?
}

enum VolumeRowChrome {
    enum SpeakerSymbol: String, CaseIterable, Equatable, Sendable {
        case muted = "speaker.slash.fill"
        case low = "speaker.wave.1.fill"
        case mid = "speaker.wave.2.fill"
        case high = "speaker.wave.3.fill"

        static let quietThreshold = 0.5
        static let midThreshold = 33.0
        static let loudThreshold = 66.0

        static func resolve(muted: Bool, percent: Double) -> SpeakerSymbol {
            if muted || percent < quietThreshold { return .muted }
            if percent < midThreshold { return .low }
            if percent < loudThreshold { return .mid }
            return .high
        }

        var systemName: String {
            rawValue
        }
    }

    static let speakerIconWidth: CGFloat = 24
    static let speakerIconHeight: CGFloat = 16

    static func modePickerHelp(hardwareAvailable: Bool, deviceName: String, help: String) -> String {
        guard !hardwareAvailable else { return help }
        let name = deviceName.trimmingCharacters(in: .whitespacesAndNewlines)
        return "\(name.isEmpty ? "This output" : name) has no device volume. \(help)"
    }

    static let balanceHelp = "Device balance. PCM is unchanged."
    static let noBalanceHelp = "This output has no balance control. PCM is unchanged."

    static func balanceHelp(hasStereoPan: Bool) -> String {
        hasStereoPan ? balanceHelp : noBalanceHelp
    }

    static func balanceCaption(hasStereoPan: Bool, balance: Int) -> String {
        guard hasStereoPan else { return "—" }
        return balance == 0 ? "C" : String(format: "%+d", balance)
    }

    static func peqCapNote(pinsDecibels: Bool) -> String {
        pinsDecibels ? "PEQ fills this cap. A higher percent will not raise the dB." : ""
    }

    static func markFraction(markPercent: Int?, capPercent: Int) -> Double? {
        guard let markPercent, capPercent > 0, markPercent >= 0, markPercent < capPercent else { return nil }
        return Double(markPercent) / Double(capPercent)
    }

    static func decibelAccent(atPEQCap: Bool, decibels: String?) -> String? {
        guard atPEQCap, let decibels, !decibels.isEmpty else { return nil }
        return decibels
    }

    static func rowHelp(base: String, note: String) -> String {
        note.isEmpty ? base : "\(base) \(note)"
    }
}

private struct PEQCapMark: View {
    var fraction: Double

    var body: some View {
        GeometryReader { geo in
            let inset: CGFloat = 6
            let track = max(0, geo.size.width - inset * 2)
            let x = inset + track * CGFloat(fraction)
            Rectangle()
                .fill(Color.blue)
                .frame(width: 2, height: max(8, geo.size.height - 6))
                .position(x: x, y: geo.size.height / 2)
        }
        .allowsHitTesting(false)
        .accessibilityHidden(true)
    }
}

struct LocalDACVolumeView: View {
    var session: StreamSession
    var menuBar: Bool = false
    @State private var isEditing = false
    @State private var draft: Double = .init(HALDeviceVolume.safetyPercent)

    var body: some View {
        let shown = isEditing ? draft : sliderPosition
        let peq = session.volume.volumePEQCapChrome
        VStack(alignment: .leading, spacing: menuBar ? 6 : 4) {
            if menuBar {
                VStack(alignment: .leading, spacing: 6) {
                    HStack(alignment: .center, spacing: 8) {
                        Text("Mode")
                            .font(.caption)
                            .foregroundStyle(.secondary)
                        Spacer(minLength: 8)
                        volumeModePicker
                    }
                    HStack(alignment: .center, spacing: 8) {
                        Text("Cap")
                            .font(.caption)
                            .foregroundStyle(.secondary)
                        Spacer(minLength: 8)
                        volumeCapPicker(draft: $draft)
                    }
                }
            } else {
                HStack(alignment: .firstTextBaseline, spacing: 8) {
                    volumeModePicker
                    volumeCapPicker(draft: $draft)
                    Text(session.volume.outputVolumePathCaption)
                        .font(.caption2)
                        .foregroundStyle(.secondary)
                        .lineLimit(1)
                        .truncationMode(.tail)
                        .infoHover(session.volume.outputVolumeModeHelp, title: "Volume")
                }
            }
            HStack(spacing: 8) {
                Button(action: session.volume.toggleOutputMute) {
                    let symbol = VolumeRowChrome.SpeakerSymbol.resolve(muted: session.volume.outputMuted, percent: shown)
                    ZStack {
                        ForEach(VolumeRowChrome.SpeakerSymbol.allCases, id: \.self) { candidate in
                            Image(systemName: candidate.systemName)
                                .hidden()
                                .accessibilityHidden(true)
                        }
                        Image(systemName: symbol.systemName)
                    }
                    .frame(
                        width: VolumeRowChrome.speakerIconWidth,
                        height: VolumeRowChrome.speakerIconHeight
                    )
                }
                .buttonStyle(.borderless)
                .infoHover(session.volume.outputMuted ? "Unmute Local DAC" : "Mute Local DAC")
                Button {
                    nudgeVolume(-1)
                } label: {
                    Image(systemName: "minus")
                }
                .buttonStyle(.borderless)
                .controlSize(.small)
                .infoHover(nudgeHelp(down: true))
                Slider(
                    value: Binding(
                        get: { isEditing ? draft : sliderPosition },
                        set: { value in
                            draft = value
                            applyDraft(value)
                        }
                    ),
                    in: 0...sliderMax,
                    step: 1
                ) { editing in
                    isEditing = editing
                    if editing {
                        draft = sliderPosition
                    }
                    applyDraft(draft)
                }
                .overlay {
                    if let fraction = VolumeRowChrome.markFraction(
                        markPercent: peq.markPercent,
                        capPercent: session.volume.outputVolumeSafetyPercent
                    ) {
                        PEQCapMark(fraction: fraction)
                    }
                }
                .infoHover(peq.note.isEmpty ? volumeHelp : peq.note, title: "Volume")
                Button {
                    nudgeVolume(1)
                } label: {
                    Image(systemName: "plus")
                }
                .buttonStyle(.borderless)
                .controlSize(.small)
                .disabled(louderBlocked)
                .infoHover(nudgeHelp(down: false))
                Text(volumeCaption(shown))
                    .font(.caption.monospaced())
                    .frame(width: menuBar ? 84 : 92, alignment: .trailing)
                    .infoHover(peq.note, title: "Volume")
            }
            .accessibilityElement(children: .combine)
            .accessibilityLabel("Local DAC volume")
            .accessibilityValue(Text(volumeAccessibilityValue(shown, note: peq.note)))
            .accessibilityAdjustableAction { direction in
                switch direction {
                case .increment:
                    if !louderBlocked { nudgeVolume(1) }
                case .decrement: nudgeVolume(-1)
                default: break
                }
            }
            if session.volume.hardwareExtras.hasStereoPan {
                HStack(spacing: 8) {
                    Text("L")
                        .font(.caption2)
                        .foregroundStyle(.secondary)
                    Slider(
                        value: Binding(
                            get: { Double(session.volume.outputBalance) },
                            set: { value in
                                Task { @MainActor in
                                    session.volume.setOutputBalance(Int(value.rounded()))
                                }
                            }
                        ),
                        in: -50...50,
                        step: 1
                    )
                    .infoHover(VolumeRowChrome.balanceHelp, title: "Balance")
                    Text("R")
                        .font(.caption2)
                        .foregroundStyle(.secondary)
                    Text(VolumeRowChrome.balanceCaption(hasStereoPan: true, balance: session.volume.outputBalance))
                        .font(.caption.monospaced())
                        .frame(width: 28, alignment: .trailing)
                }
                .accessibilityElement(children: .combine)
                .accessibilityLabel("Local DAC balance")
                .accessibilityValue(VolumeRowChrome.balanceCaption(hasStereoPan: true, balance: session.volume.outputBalance))
            }
        }
        .onAppear { draft = sliderPosition }
        .onChange(of: session.volume.outputVolume) { _, _ in
            if !isEditing {
                draft = sliderPosition
            }
        }
    }

    private var volumeModePicker: some View {
        Picker("Volume", selection: .mainActor(
            get: { session.volume.outputVolumeMode },
            set: { session.volume.setOutputVolumeMode($0) }
        )) {
            Text("Software").tag(DACVolumeMode.software)
            Text(session.volume.hardwareVolumePickerLabel).tag(DACVolumeMode.hardware)
        }
        .pickerStyle(.segmented)
        .controlSize(.small)
        .labelsHidden()
        .fixedSize(horizontal: true, vertical: false)
        .disabled(!session.volume.hardwareVolumeAvailable)
        .infoHover(
            VolumeRowChrome.modePickerHelp(
                hardwareAvailable: session.volume.hardwareVolumeAvailable,
                deviceName: session.devices.monitorOutputName,
                help: session.volume.outputVolumeModeHelp
            ),
            title: "Volume"
        )
    }

    private func volumeCapPicker(draft: Binding<Double>) -> some View {
        Picker("Volume cap", selection: Binding(
            get: { session.volume.outputVolumeSafetyPercent },
            set: { percent in
                session.volume.setOutputVolumeSafetyPercent(percent)
                draft.wrappedValue = sliderPosition
            }
        )) {
            Text("40%").tag(40)
            Text("60%").tag(60)
            Text("80%").tag(80)
            Text("100%").tag(100)
        }
        .pickerStyle(.segmented)
        .controlSize(.small)
        .labelsHidden()
        .fixedSize(horizontal: true, vertical: false)
        .infoHover(
            "Stops the slider at this level. Does not change the audio itself.",
            title: "Volume cap"
        )
    }

    private var sliderPosition: Double {
        min(sliderMax, max(0, session.volume.outputVolume * 100))
    }

    private var sliderMax: Double {
        Double(session.volume.outputVolumeSafetyPercent)
    }

    private var louderBlocked: Bool {
        sliderPosition >= Double(session.volume.outputVolumeSafetyPercent) - 0.05
    }

    private var volumeHelp: String {
        let cap = session.volume.outputVolumeSafetyPercent
        let whereStopped = menuBar ? "Menu stops" : "Stops"
        let step = session.volume.usesHardwareVolume ? session.volume.hardwareVolumeStep : HALDeviceVolume.defaultDecibelResolution
        let db = String(format: "%.1f", step)
        return "\(session.volume.outputVolumeModeHelp) \(whereStopped) at \(cap)%. The cap does not change the audio. Up/down arrows adjust by \(db) dB."
    }

    private func applyDraft(_ value: Double) {
        let next = min(sliderMax, max(0, value))
        guard abs(next - sliderPosition) > 0.01 else { return }
        if session.volume.usesHardwareVolume {
            session.volume.setOutputVolume(next / 100, snapToPercent: false)
        } else {
            session.volume.setOutputVolume(next / 100)
        }
    }

    private func nudgeVolume(_ steps: Int) {
        if menuBar, steps > 0 {
            let safety = HALDeviceVolume.safetyScalar(percent: session.volume.outputVolumeSafetyPercent)
            if VolumeNudgeCap.louderBlocked(
                scalar: session.volume.outputVolume, safetyPercent: session.volume.outputVolumeSafetyPercent
            ) { return }
            session.volume.nudgeOutputVolume(steps)
            if session.volume.outputVolume > safety {
                session.volume.setOutputVolume(safety, snapToPercent: true)
            }
            draft = sliderPosition
            return
        }
        session.volume.nudgeOutputVolume(steps)
        draft = sliderPosition
    }

    private func nudgeHelp(down: Bool) -> String {
        let step = session.volume.usesHardwareVolume ? session.volume.hardwareVolumeStep : HALDeviceVolume.defaultDecibelResolution
        let db = String(format: "%.1f", step)
        if down { return "Quieter (↓ \(db) dB)" }
        if louderBlocked {
            return "At \(session.volume.outputVolumeSafetyPercent)%."
        }
        return "Louder (↑ \(db) dB)"
    }

    private func volumeCaption(_ shown: Double) -> String {
        if session.volume.outputMuted { return "Mute" }
        if let db = session.volume.hardwareVolumeDecibels {
            return String(format: "%d%% %+.1f dB", Int(shown.rounded()), db)
        }
        return String(format: "%.0f%%", shown)
    }

    private func volumeAccessibilityValue(_ shown: Double, note: String) -> String {
        let caption = volumeCaption(shown)
        guard !note.isEmpty else { return caption }
        return "\(caption). \(note)"
    }
}

struct SyncOffsetView: View {
    var session: StreamSession
    @State private var isEditing = false
    @State private var draft: Double = 0

    var body: some View {
        let shown = isEditing ? draft : session.telemetry.syncOffsetMs
        VStack(alignment: .leading, spacing: 4) {
            HStack(spacing: 8) {
                Text("SYNC")
                    .font(.caption.weight(.semibold))
                    .foregroundStyle(.secondary)
                    .infoHover("Adds delay to Local DAC output to align audio with external displays or AirPlay/LAN speakers.", title: "Sync")
                Spacer()
                Button("Match Music") { session.output.matchMusicTiming() }
                    .buttonStyle(.bordered)
                    .controlSize(.mini)
                    .disabled(abs(shown) < 0.5)
                    .infoHover("Resets the sync offset to 0 ms.", title: "Match Music")
            }
            HStack(spacing: 10) {
                Button("−") { session.output.setSyncOffsetMs(shown - 50) }
                    .buttonStyle(.bordered)
                    .controlSize(.small)
                    .disabled(shown < 0.5)
                Slider(value: $draft, in: 0...2_000, step: 10) { editing in
                    isEditing = editing
                    if !editing {
                        session.output.setSyncOffsetMs(draft)
                    }
                }
                .infoHover("Adjusts Local DAC delay in 10 ms steps (0–2000 ms).", title: "Sync offset")
                Button("+") { session.output.setSyncOffsetMs(shown + 50) }
                    .buttonStyle(.bordered)
                    .controlSize(.small)
                Text(offsetLabel(shown))
                    .font(.caption.monospaced())
                    .frame(width: 72, alignment: .trailing)
            }
        }
        .onAppear { draft = session.telemetry.syncOffsetMs }
        .onChange(of: draft) { _, newValue in
            guard isEditing else { return }
            session.output.setSyncOffsetMs(newValue)
        }
        .onChange(of: session.telemetry.syncOffsetMs) { _, newValue in
            if !isEditing {
                draft = newValue
            }
        }
    }

    private func offsetLabel(_ value: Double) -> String {
        if abs(value) < 0.5 { return "0 ms" }
        return String(format: "%+.0f ms", value)
    }
}
