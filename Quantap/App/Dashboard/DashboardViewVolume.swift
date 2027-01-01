import SwiftUI

struct VolumePEQCapChrome: Equatable, Sendable {
    var note: String
    var markPercent: Int?
}

struct DACVolumeBoostBreakdown: Equatable, Sendable {
    var eqDb: Double
    var ispDb: Double

    var detailText: String {
        let eps = UnitVolumeDACBump.epsilonDb
        var parts: [String] = []
        if eqDb > eps {
            let eq = String(format: "%+.1f dB", eqDb)
            parts.append(loc("EQ \(eq)"))
        }
        if ispDb > eps {
            let isp = String(format: "%+.1f dB", ispDb)
            parts.append(loc("ISP \(isp)"))
        }
        return parts.joined(separator: ", ")
    }
}

enum VolumeRowChrome {
    enum SpeakerSymbol: String, CaseIterable, Equatable, Sendable {
        case muted = "speaker.slash.fill"
        case low = "speaker.wave.1.fill"
        case mid = "speaker.wave.2.fill"
        case high = "speaker.wave.3.fill"

        static let quietThreshold = HALDeviceVolume.chipMuteThreshold * 100.0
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
        let presented = presentedModeHelp(help, deviceName: deviceName)
        guard !hardwareAvailable else { return presented }
        let name = OutputSinkChrome.named(deviceName) ?? "This output"
        return "\(name) has no device volume. \(presented)"
    }

    static func presentedModeHelp(_ help: String, deviceName: String) -> String {
        guard OutputSinkChrome.named(deviceName) == nil else { return help }
        var next = help
        for token in [deviceName, deviceName.trimmingCharacters(in: .whitespacesAndNewlines)] where !token.isEmpty {
            next = next.replacingOccurrences(of: " on \(token)", with: " on This output")
        }
        return next
    }

    static func muteHelp(muted: Bool, deviceName: String) -> String {
        let name = OutputSinkChrome.named(deviceName) ?? "Local DAC"
        return muted ? "Unmute \(name)" : "Mute \(name)"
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
        pinsDecibels ? loc("Headroom compensation is active; raising the slider past this mark will not increase output level.") : ""
    }

    static func markFraction(markPercent: Int?, capPercent: Int) -> Double? {
        guard let markPercent, capPercent > 0, markPercent >= 0, markPercent < capPercent else { return nil }
        return Double(markPercent) / Double(capPercent)
    }

    static func boostNote(decibels: Double?, breakdown: DACVolumeBoostBreakdown? = nil) -> String {
        guard let decibels, decibels > 0 else { return "" }
        let boost = String(format: "%+.1f dB", decibels)
        let detail = breakdown?.detailText ?? ""
        if !detail.isEmpty {
            return loc("Headroom compensation is adding \(boost) (\(detail)) to match bypass loudness.")
        }
        return loc("Headroom compensation is adding \(boost) to match bypass loudness.")
    }

    static func volumeNote(
        capNote: String,
        boostDecibels: Double?,
        breakdown: DACVolumeBoostBreakdown? = nil
    ) -> String {
        let detail = breakdown?.detailText ?? ""
        if !capNote.isEmpty {
            if let boostDecibels, boostDecibels > 0 {
                let boost = String(format: "%+.1f dB", boostDecibels)
                if !detail.isEmpty {
                    return loc("Headroom compensation is adding \(boost) at the ceiling (\(detail) requested); raising the slider past this mark will not increase output level.")
                }
                return loc("Headroom compensation is adding \(boost) at the ceiling; raising the slider past this mark will not increase output level.")
            }
            if !detail.isEmpty {
                return loc("Headroom compensation is active (\(detail)); raising the slider past this mark will not increase output level.")
            }
            return capNote
        }
        return boostNote(decibels: boostDecibels, breakdown: breakdown)
    }

    static func decibelAccent(atPEQCap: Bool, decibels: String?, boost: String? = nil) -> String? {
        let cleanDecibels = decibels.flatMap { $0.isEmpty ? nil : $0 }
        let cleanBoost = boost.flatMap { $0.isEmpty ? nil : $0 }
        if atPEQCap {
            switch (cleanDecibels, cleanBoost) {
            case (let db?, let b?): return "\(db) \(b)"
            case (let db?, nil): return db
            case (nil, let b?): return b
            case (nil, nil): return nil
            }
        }
        return cleanBoost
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
            modeAndCapHeader
            HStack(spacing: 8) {
                muteButton(shown: shown)
                volumeNudgeButton(delta: -1, systemImage: "minus", disabled: session.volume.isDoPSoftwareVolumeLocked || shown <= 0, help: nudgeHelp(down: true))
                volumeSlider(peq: peq)
                    .disabled(session.volume.isDoPSoftwareVolumeLocked)
                volumeNudgeButton(delta: 1, systemImage: "plus", disabled: session.volume.isDoPSoftwareVolumeLocked || louderBlocked, help: nudgeHelp(down: false))
                Text(volumeCaption(shown))
                    .font(.caption.monospaced())
                    .frame(width: menuBar ? 84 : 92, alignment: .trailing)
                    .infoHover(peq.note, title: loc("Volume"))
            }
            .accessibilityElement(children: .combine)
            .accessibilityLabel(LocalMonitorChrome.volumeAccessibility(remoteMode: session.outputSinkFacts.remoteMode))
            .accessibilityValue(Text(volumeAccessibilityValue(shown, note: peq.note)))
            .accessibilityAdjustableAction { direction in
                guard !session.volume.isDoPSoftwareVolumeLocked else { return }
                switch direction {
                case .increment:
                    if !louderBlocked { nudgeVolume(1) }
                case .decrement: nudgeVolume(-1)
                default: break
                }
            }
            if session.volume.hardwareExtras.hasStereoPan || (!session.localLibrary.isDoPActive && (session.dsp.isUpsamplingEnabled || !session.volume.usesHardwareVolume)) {
                balanceRow
            }
        }
        .disabled(BitExactChrome.locksInteractiveSettings(session.diagnostics.bitExactDiagnosticActive))
        .infoHover(
            BitExactChrome.locksInteractiveSettings(session.diagnostics.bitExactDiagnosticActive)
                ? BitExactChrome.lockHelp
                : volumeHelp,
            title: loc("Volume")
        )
        .onAppear { draft = sliderPosition }
        .onChange(of: session.volume.outputVolume) { _, _ in
            if !isEditing {
                draft = sliderPosition
            }
        }
    }

    @ViewBuilder
    private var modeAndCapHeader: some View {
        if menuBar {
            VStack(alignment: .leading, spacing: 6) {
                HStack(alignment: .center, spacing: 8) {
                    Text("Mode").font(.caption).foregroundStyle(.secondary)
                    Spacer(minLength: 8)
                    volumeModePicker
                }
                HStack(alignment: .center, spacing: 8) {
                    Text("Cap").font(.caption).foregroundStyle(.secondary)
                    Spacer(minLength: 8)
                    volumeCapPicker(draft: $draft)
                }
            }
        } else {
            HStack(alignment: .firstTextBaseline, spacing: 8) {
                volumeModePicker
                volumeCapPicker(draft: $draft)
                if session.volume.isDoPSoftwareVolumeLocked {
                    DashboardCapsuleBadge(text: loc("Fixed (DoP)"), color: .blue, fillOpacity: 0.18)
                }
                Text(session.volume.outputVolumePathCaption)
                    .font(.caption2)
                    .foregroundStyle(.secondary)
                    .lineLimit(1)
                    .truncationMode(.tail)
                    .infoHover(
                        VolumeRowChrome.presentedModeHelp(
                            session.volume.outputVolumeModeHelp,
                            deviceName: session.devices.monitorOutputName
                        ),
                        title: loc("Volume")
                    )
            }
        }
    }

    private func muteButton(shown: Double) -> some View {
        VolumeMuteButton(
            muted: session.volume.outputMuted,
            percent: shown,
            help: VolumeRowChrome.muteHelp(
                muted: session.volume.outputMuted,
                deviceName: session.devices.monitorOutputName
            ),
            action: session.volume.toggleOutputMute
        )
    }

    private func volumeNudgeButton(delta: Int, systemImage: String, disabled: Bool, help: String) -> some View {
        VolumeNudgeButton(systemImage: systemImage, disabled: disabled, help: help) {
            nudgeVolume(delta, coarse: NSEvent.modifierFlags.contains(.shift))
        }
    }

    private func volumeSlider(peq: VolumePEQCapChrome) -> some View {
        Slider(
            value: Binding(
                get: { isEditing ? draft : sliderPosition },
                set: { value in
                    draft = value
                    applyDraft(value)
                }
            ),
            in: 0...sliderMax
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
        // Recreate NSSlider on cap changes so AppKit does not emit a rescaled Binding.set when 0...sliderMax mutates.
        .id(session.volume.outputVolumeSafetyPercent)
        .infoHover(peq.note.isEmpty ? volumeHelp : peq.note, title: loc("Volume"))
    }

    private var balanceRow: some View {
        HStack(spacing: 8) {
            Text("L").font(.caption2).foregroundStyle(.secondary)
            Slider(
                value: .mainActor(
                    get: { Double(session.volume.outputBalance) },
                    set: { session.volume.setOutputBalance(Int($0.rounded())) }
                ),
                in: -50...50,
                step: 1
            )
            .infoHover(VolumeRowChrome.balanceHelp, title: loc("Balance"))
            Text("R").font(.caption2).foregroundStyle(.secondary)
            Text(VolumeRowChrome.balanceCaption(hasStereoPan: true, balance: session.volume.outputBalance))
                .font(.caption.monospaced())
                .frame(width: 28, alignment: .trailing)
        }
        .accessibilityElement(children: .combine)
        .accessibilityLabel(LocalMonitorChrome.balanceAccessibility(remoteMode: session.outputSinkFacts.remoteMode))
        .accessibilityValue(VolumeRowChrome.balanceCaption(hasStereoPan: true, balance: session.volume.outputBalance))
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
        .disabled(!session.volume.hardwareVolumeAvailable || session.localLibrary.isDoPActive)
        .infoHover(
            session.localLibrary.isDoPActive
                ? loc("Volume mode is locked while DoP is active to avoid parking hardware volume at 0 dB.")
                : VolumeRowChrome.modePickerHelp(
                    hardwareAvailable: session.volume.hardwareVolumeAvailable,
                    deviceName: session.devices.monitorOutputName,
                    help: session.volume.outputVolumeModeHelp
                ),
            title: loc("Volume")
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
        .disabled(session.volume.isDoPSoftwareVolumeLocked)
        .infoHover(
            loc("Stops the slider at this level. Does not change the audio itself."),
            title: loc("Volume cap")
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
        let step = session.volume.usesHardwareVolume ? session.volume.hardwareVolumeStep : HALDeviceVolume.defaultDecibelResolution
        let db = String(format: "%.1f", step)
        let modeHelp = VolumeRowChrome.presentedModeHelp(
            session.volume.outputVolumeModeHelp,
            deviceName: session.devices.monitorOutputName
        )
        if menuBar {
            return loc("\(modeHelp) Menu stops at \(cap)%. The cap does not change the audio. Up/down arrows adjust by \(db) dB (⇧ for 1 dB).")
        }
        return loc("\(modeHelp) Stops at \(cap)%. The cap does not change the audio. Up/down arrows adjust by \(db) dB (⇧ for 1 dB).")
    }

    private func applyDraft(_ value: Double) {
        guard !session.volume.isDoPSoftwareVolumeLocked else { return }
        let next = min(sliderMax, max(0, value))
        let hitEndpoint = (next == 0 && sliderPosition > 0) || (next == sliderMax && sliderPosition < sliderMax)
        guard hitEndpoint || abs(next - sliderPosition) > 0.01 else { return }
        session.volume.setOutputVolume(next / 100, snapToPercent: false)
    }

    private func nudgeVolume(_ steps: Int, coarse: Bool = false) {
        guard !session.volume.isDoPSoftwareVolumeLocked else { return }
        session.volume.nudgeOutputVolume(steps, coarse: coarse)
        draft = sliderPosition
    }

    private func nudgeHelp(down: Bool) -> String {
        let step = session.volume.usesHardwareVolume ? session.volume.hardwareVolumeStep : HALDeviceVolume.defaultDecibelResolution
        let db = String(format: "%.1f", step)
        if down { return loc("Quieter (↓ \(db) dB · ⇧↓ 1 dB)") }
        if louderBlocked {
            return loc("At \(session.volume.outputVolumeSafetyPercent)%.")
        }
        return loc("Louder (↑ \(db) dB · ⇧↑ 1 dB)")
    }

    private func volumeCaption(_ shown: Double) -> String {
        if session.volume.isDoPSoftwareVolumeLocked {
            return loc("Fixed (DoP)")
        }
        if session.volume.outputMuted || HALDeviceVolume.chipMuted(scalar: shown / 100, muted: false) {
            return loc("Mute")
        }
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

struct RemoteRendererVolumeView: View {
    var session: StreamSession
    var menuBar: Bool = false
    @State private var isEditing = false
    @State private var draft: Double = 100

    var body: some View {
        let loaded = RemoteRendererVolumeChrome.controlsEnabled(loaded: session.volume.remoteRendererVolumeLoaded)
            && !session.diagnostics.bitExactDiagnosticActive
        let shown = isEditing ? draft : Double(session.volume.remoteRendererVolumePercent)
        VStack(alignment: .leading, spacing: menuBar ? 6 : 4) {
            if !menuBar {
                Text(session.volume.remoteRendererVolumeHelp)
                    .font(.caption2)
                    .foregroundStyle(.secondary)
                    .lineLimit(1)
                    .truncationMode(.tail)
                    .infoHover(session.volume.remoteRendererVolumeHelp, title: loc("Volume"))
            }
            HStack(spacing: 8) {
                muteButton(shown: shown)
                nudgeButton(delta: -1, systemImage: "minus", disabled: !loaded || shown <= 0, help: loc("Quieter"))
                Slider(
                    value: Binding(
                        get: { isEditing ? draft : Double(session.volume.remoteRendererVolumePercent) },
                        set: { value in
                            draft = value
                            applyDraft(value)
                        }
                    ),
                    in: 0...100
                ) { editing in
                    isEditing = editing
                    if editing {
                        draft = Double(session.volume.remoteRendererVolumePercent)
                    }
                    applyDraft(draft)
                }
                .disabled(!loaded)
                .infoHover(session.volume.remoteRendererVolumeHelp, title: loc("Volume"))
                nudgeButton(
                    delta: 1,
                    systemImage: "plus",
                    disabled: !loaded || shown >= 100,
                    help: shown >= 100 ? loc("At 100%.") : loc("Louder")
                )
                Text(volumeCaption(shown))
                    .font(.caption.monospaced())
                    .frame(width: menuBar ? 84 : 92, alignment: .trailing)
            }
            .disabled(!loaded)
            .accessibilityElement(children: .combine)
            .accessibilityLabel("Remote renderer volume")
            .accessibilityValue(Text(volumeCaption(shown)))
            .accessibilityAdjustableAction { direction in
                guard loaded else { return }
                switch direction {
                case .increment:
                    if session.volume.remoteRendererVolumePercent < 100 {
                        session.volume.nudgeRemoteRendererVolume(1)
                    }
                case .decrement:
                    session.volume.nudgeRemoteRendererVolume(-1)
                default:
                    break
                }
            }
        }
        .onAppear { draft = Double(session.volume.remoteRendererVolumePercent) }
        .onChange(of: session.volume.remoteRendererVolumePercent) { _, _ in
            if !isEditing {
                draft = Double(session.volume.remoteRendererVolumePercent)
            }
        }
    }

    private func muteButton(shown: Double) -> some View {
        VolumeMuteButton(
            muted: session.volume.remoteRendererMuted,
            percent: shown,
            help: RemoteRendererVolumeChrome.muteHelp(
                muted: session.volume.remoteRendererMuted,
                rendererName: session.lan.selectedRenderer?.name ?? ""
            ),
            action: session.volume.toggleRemoteRendererMute
        )
    }

    private func nudgeButton(delta: Int, systemImage: String, disabled: Bool, help: String) -> some View {
        VolumeNudgeButton(systemImage: systemImage, disabled: disabled, help: help) {
            session.volume.nudgeRemoteRendererVolume(delta)
            draft = Double(session.volume.remoteRendererVolumePercent)
        }
    }

    private func applyDraft(_ value: Double) {
        guard RemoteRendererVolumeChrome.controlsEnabled(loaded: session.volume.remoteRendererVolumeLoaded) else { return }
        let next = min(100, max(0, value))
        let current = Double(session.volume.remoteRendererVolumePercent)
        let hitEndpoint = (next == 0 && current > 0) || (next == 100 && current < 100)
        guard hitEndpoint || abs(next - current) > 0.01 else { return }
        session.volume.setRemoteRendererVolume(Int(next.rounded()))
    }

    private func volumeCaption(_ shown: Double) -> String {
        RemoteRendererVolumeChrome.rowCaption(
            percent: Int(shown.rounded()),
            muted: session.volume.remoteRendererMuted,
            loaded: session.volume.remoteRendererVolumeLoaded
        )
    }
}

private struct VolumeMuteButton: View {
    let muted: Bool
    let percent: Double
    let help: String
    let action: () -> Void

    var body: some View {
        Button(action: action) {
            let symbol = VolumeRowChrome.SpeakerSymbol.resolve(muted: muted, percent: percent)
            ZStack {
                ForEach(VolumeRowChrome.SpeakerSymbol.allCases, id: \.self) { candidate in
                    Image(systemName: candidate.systemName)
                        .hidden()
                        .accessibilityHidden(true)
                }
                Image(systemName: symbol.systemName)
            }
            .frame(width: VolumeRowChrome.speakerIconWidth, height: VolumeRowChrome.speakerIconHeight)
        }
        .buttonStyle(.borderless)
        .infoHover(help)
    }
}

private struct VolumeNudgeButton: View {
    let systemImage: String
    let disabled: Bool
    let help: String
    let action: () -> Void

    var body: some View {
        Button(action: action) {
            Image(systemName: systemImage)
                .frame(width: 20, height: 20)
                .contentShape(Rectangle())
        }
        .buttonStyle(.borderless)
        .controlSize(.small)
        .disabled(disabled)
        .infoHover(help)
    }
}

struct SyncOffsetView: View {
    var session: StreamSession
    @State private var isEditing = false
    @State private var draft: Double = 0

    var body: some View {
        let shown = isEditing ? draft : session.telemetry.syncOffsetMs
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
            .infoHover(LocalMonitorChrome.syncOffsetHelp(remoteMode: session.outputSinkFacts.remoteMode), title: loc("Sync offset"))
            Button("+") { session.output.setSyncOffsetMs(shown + 50) }
                .buttonStyle(.bordered)
                .controlSize(.small)
                .disabled(shown >= 2_000 - 0.5)
            Text(offsetLabel(shown))
                .font(.caption.monospaced())
                .frame(width: 72, alignment: .trailing)
        }
        .disabled(BitExactChrome.locksInteractiveSettings(session.diagnostics.bitExactDiagnosticActive))
        .infoHover(
            BitExactChrome.locksInteractiveSettings(session.diagnostics.bitExactDiagnosticActive)
                ? BitExactChrome.lockHelp
                : LocalMonitorChrome.syncOffsetHelp(remoteMode: session.outputSinkFacts.remoteMode),
            title: loc("Sync")
        )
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
