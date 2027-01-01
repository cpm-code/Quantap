import AppKit
import SwiftUI

struct DSPSetupView: View {
    var session: StreamSession
    @State var showKernelGuide = false
    @State var showSaveDSPConfig = false
    @State var dspConfigName = ""
    @State var dspConfigSaveFailed = false
    @AppStorage("quantap.crossfeedLastPreset", store: AppSettingsStore.defaults) private var lastCrossfeedPreset: Int = 2
    @AppStorage("quantap.binauralLastPreset", store: AppSettingsStore.defaults) private var lastBinauralPreset: Int = 1
    @AppStorage("quantap.binauralLastReflections", store: AppSettingsStore.defaults) private var lastBinauralReflections: Bool = true
    @AppStorage("quantap.headphoneStageMode", store: AppSettingsStore.defaults) private var headphoneStageMode: Int = 0

    private var resolvedLastCrossfeedPreset: Int32 {
        (1...3).contains(lastCrossfeedPreset) ? Int32(lastCrossfeedPreset) : 2
    }

    private var resolvedLastBinauralPreset: Int32 {
        (1...3).contains(lastBinauralPreset) ? Int32(lastBinauralPreset) : 1
    }

    private var dsp: SessionDSPModel {
        session.dsp
    }

    var body: some View {
        DashboardPanel(
            .dsp,
            title: "DSP",
            systemImage: DashboardSymbol.dsp,
            padding: 16,
            defaultExpanded: false,
            accessory: { dspToggle },
            toolbar: { EmptyView() }
        ) {
            let snap = dsp.dspComboSnapshot
            let live = snap.setupLive
            let sectionBody = dsp.dspSectionBody
            let caption = dsp.dspEndpointCaption
            return VStack(alignment: .leading, spacing: 6) {
                if !caption.isEmpty {
                    Text(caption)
                        .font(.caption)
                        .foregroundStyle(.secondary)
                        .fixedSize(horizontal: false, vertical: true)
                    Divider()
                }
                DSPToneSetupView(session: session)
                Divider()
                loudnessSection
                Divider()
                crossfeedSection
                Divider()
                interpolatorSection(snap: snap, live: live, state: sectionBody)
                Divider()
                abSection(state: sectionBody)
                Divider()
                outputSection(state: sectionBody)
            }
            .frame(maxWidth: .infinity, alignment: .leading)
            .animation(nil, value: snap.enabled)
            .animation(nil, value: sectionBody)
        }
        .sheet(isPresented: $showKernelGuide) {
            DSPKernelGuideView(session: session)
        }
        .presetSaveAlerts(
            title: loc("Save DSP preset"),
            message: loc("Saves the current parameters. Shipped names are reserved."),
            gateKey: "dspPresetName",
            maxCount: DSPUserConfig.maxCount,
            isPresented: $showSaveDSPConfig,
            name: $dspConfigName,
            saveFailed: $dspConfigSaveFailed,
            onSave: { session.saveDSPUserConfig(named: $0) }
        )
    }

    var dspToggle: some View {
        DashboardHeaderSwitch(
            isOn: Binding(
                get: { dsp.isUpsamplingEnabled },
                set: { session.setUpsamplingEnabled($0) }
            ),
            help: dsp.dspToggleHelp,
            title: "DSP"
        )
        .disabled(DSPSectionBody.toggleDisabled(
            allowed: session.isDSPAllowed,
            enabled: dsp.isUpsamplingEnabled,
            diagnosticHold: session.diagnostics.bitExactDiagnosticActive
        ))
    }

    var headerToolbar: some View {
        HStack(alignment: .center, spacing: 10) {
            presetsMenu
            Button {
                showKernelGuide = true
            } label: {
                Image(systemName: "questionmark.circle")
            }
            .buttonStyle(.bordered)
            .infoHover(loc("Delay, ring, and cutoff — longer guide."), title: loc("DSP guide"))
            .accessibilityLabel("DSP kernel guide")
        }
    }

    var abToggle: some View {
        HStack(alignment: .center, spacing: 8) {
            DashboardHeaderSwitch(
                isOn: Binding(
                    get: { session.dspAB.dspABGateOn },
                    set: { session.setDSPABGate($0) }
                ),
                help: session.dspAB.dspABGateHelp,
                title: DSPABCopy.gateLabel
            )
            .disabled(!BitExactChrome.abEnabled(
                canAB: session.dspAB.canDSPAB,
                diagnosticHold: session.diagnostics.bitExactDiagnosticActive
            ))
            if session.dspAB.dspABReminderTriangle, !session.dspAB.abxBlindActive {
                Image(systemName: "exclamationmark.triangle.fill")
                    .foregroundStyle(Color.orange)
                    .imageScale(.medium)
                    .accessibilityLabel("Second interpolator running")
                    .infoHover(DSPABCopy.secondInterpolatorWarning, title: DSPABCopy.gateLabel)
            }
        }
    }

    var abModeToolbar: some View {
        Picker("", selection: Binding(
            get: { session.dspAB.abMode },
            set: { session.setDSPABMode($0) }
        )) {
            ForEach(DSPABMode.allCases) { mode in
                Text(mode.rawValue).tag(mode)
            }
        }
        .pickerStyle(.segmented)
        .controlSize(.small)
        .frame(width: 112)
        .labelsHidden()
        .disabled(!session.dspAB.abArmed)
        .infoHover(loc("Switch between A|B and blind ABX (arm A|B first)."), title: loc("Compare mode"))
    }

    func abSection(state: DSPSectionBody) -> some View {
        DashboardNestedSection.panel(
            .abCompare,
            title: DSPABCopy.outlineTitle,
            systemImage: DashboardSymbol.abCompare,
            spacing: 12,
            defaultExpanded: false,
            accessory: { abToggle },
            toolbar: { abModeToolbar }
        ) {
            if let notice = state.notice {
                DashboardSectionNoticeView(notice: notice.chrome(for: .abCompare))
            } else {
                DSPABOutlineBox(session: session)
            }
        }
    }

    /// When DSP is off the body says why and what brings controls back; the 1× case keeps the L picker.
    func interpolatorSection(snap: DSPComboSnapshot, live: DSPSetupLive, state: DSPSectionBody) -> some View {
        DashboardNestedSection.panel(
            .interpolator,
            systemImage: DashboardSymbol.dsp,
            spacing: 12,
            defaultExpanded: false,
            accessory: { EmptyView() },
            toolbar: { headerToolbar }
        ) {
            DSPExplainerLiveCard(session: session, snap: snap)
            let oneXLive = state == .controls && session.resolvedDSPLiveL() == 1
            if let notice = state.notice {
                DashboardSectionNoticeView(notice: notice.chrome(for: .interpolator))
            } else if oneXLive {
                DashboardSectionNoticeView(notice: DSPSectionNotice.oneX.chrome(for: .interpolator))
            }
            if oneXLive {
                controlGroup("Oversampling") {
                    controlGrid {
                        oversamplingLPicker
                            .disabled(dsp.upsampleMultiplierMode == .times1)
                    }
                }
            }
            if state == .controls, !oneXLive {
                interpolatorControls(live: live)
                DSPFillRowView(session: session, split: live.split)
            }
        }
    }

    func outputSection(state: DSPSectionBody) -> some View {
        DashboardNestedSection.panel(
            .dspOutput,
            systemImage: DashboardSymbol.dspOutput,
            spacing: 8,
            defaultExpanded: false
        ) {
            if let notice = state.notice {
                DashboardSectionNoticeView(notice: notice.chrome(for: .output))
            } else {
                outputControls
            }
        }
    }

    var loudnessToggle: some View {
        DashboardHeaderSwitch(
            isOn: .mainActor(
                get: { dsp.dspLoudnessEnabled },
                set: { session.setDSPLoudness(enabled: $0) }
            ),
            help: LoudnessChrome.toggleHelp(showsDAC: session.showsDAC),
            title: loc("ISO 226 Equal-Loudness")
        )
        .disabled(!LoudnessChrome.toggleEnabled(
            dspOn: BitExactChrome.dspControlsLive(
                dspOn: dsp.isUpsamplingEnabled,
                diagnosticHold: session.diagnostics.bitExactDiagnosticActive
            ),
            showsDAC: session.showsDAC
        ))
    }

    var loudnessHeaderSummary: some View {
        LoudnessStatusText(session: session, font: .caption.monospacedDigit())
            .lineLimit(1)
            .truncationMode(.tail)
    }

    static func loudnessStatusLine(session: StreamSession) -> String {
        let dsp = session.dsp
        if !dsp.isUpsamplingEnabled {
            return loc("Off (DSP off)")
        }
        if !dsp.dspLoudnessEnabled {
            return loc("Off")
        }
        if !session.showsDAC {
            return loc("Inactive (external renderer volume)")
        }
        if dsp.dspLoudnessStrength <= 0 {
            return loc("Strength 0% — flat (0.0 dB)")
        }
        let rate = max(session.resolvedTapHz, StreamFormat.cdRate)
        var design = QuantapLoudnessDesign()
        quantap_loudness_design(session.currentLoudnessCode(), rate, &design)
        if design.active == 0 {
            return loc("At or above reference — flat (0.0 dB)")
        }
        return loc("−\(String(format: "%.1f", design.attenDb)) dB below ref · +\(String(format: "%.1f", design.bassBoostDb)) dB bass · +\(String(format: "%.1f", design.trebleBoostDb)) dB treble (\(String(format: "%.1f", design.headroomDb)) dB headroom)")
    }

    var loudnessSection: some View {
        DashboardNestedSection.panel(
            .loudness,
            systemImage: DashboardSymbol.loudness,
            spacing: 8,
            defaultExpanded: false,
            accessory: { loudnessToggle },
            toolbar: { loudnessHeaderSummary }
        ) {
            VStack(alignment: .leading, spacing: 8) {
                if dsp.dspLoudnessEnabled {
                    Grid(alignment: .leading, horizontalSpacing: 8, verticalSpacing: 8) {
                        GridRow {
                            Text("Reference")
                                .font(.caption)
                                .foregroundStyle(.secondary)
                                .frame(width: 64, alignment: .leading)
                            Slider(
                                value: .mainActor(
                                    get: { dsp.dspLoudnessRefDb },
                                    set: { session.setDSPLoudness(refDb: $0) }
                                ),
                                in: -50...0,
                                step: 0.5
                            )
                            .controlSize(.small)
                            Text(String(format: "%.1f dB", dsp.dspLoudnessRefDb))
                                .font(.caption.monospacedDigit())
                                .frame(width: 56, alignment: .trailing)
                            Button("Use current") {
                                let currentDb = Double(session.volume.analogVolumeDecibels())
                                let snappedDb = (currentDb * 2.0).rounded() / 2.0
                                session.setDSPLoudness(refDb: snappedDb)
                            }
                            .buttonStyle(.bordered)
                            .controlSize(.mini)
                        }
                        GridRow {
                            Text("Strength")
                                .font(.caption)
                                .foregroundStyle(.secondary)
                                .frame(width: 64, alignment: .leading)
                            Slider(
                                value: .mainActor(
                                    get: { dsp.dspLoudnessStrength },
                                    set: { session.setDSPLoudness(strength: $0) }
                                ),
                                in: 0...1,
                                step: 0.05
                            )
                            .controlSize(.small)
                            Text("\(Int((dsp.dspLoudnessStrength * 100).rounded()))%")
                                .font(.caption.monospacedDigit())
                                .frame(width: 56, alignment: .trailing)
                            Color.clear
                                .frame(width: 1, height: 1)
                        }
                    }
                    LoudnessStatusText(session: session, font: .caption2.monospacedDigit())
                } else {
                    Text(LoudnessChrome.idleCopy(dspOn: dsp.isUpsamplingEnabled, showsDAC: session.showsDAC))
                        .font(.caption2)
                        .foregroundStyle(.secondary)
                }
            }
            .disabled(!LoudnessChrome.toggleEnabled(
                dspOn: BitExactChrome.dspControlsLive(
                    dspOn: dsp.isUpsamplingEnabled,
                    diagnosticHold: session.diagnostics.bitExactDiagnosticActive
                ),
                showsDAC: session.showsDAC
            ))
        }
    }

    func crossfeedToggle(
        preset: Int32,
        bassCentre: Bool,
        binauralPreset: Int32,
        earlyReflections: Bool
    ) -> some View {
        let isOn = preset != 0 || binauralPreset != 0
        return DashboardHeaderSwitch(
            isOn: .mainActor(
                get: { isOn },
                set: { on in
                    if on {
                        if headphoneStageMode == 1 {
                            session.setDSPBinaural(preset: resolvedLastBinauralPreset, earlyReflections: lastBinauralReflections)
                        } else {
                            session.setDSPCrossfeed(preset: resolvedLastCrossfeedPreset, bassCentre: bassCentre)
                        }
                    } else {
                        if preset != 0 {
                            headphoneStageMode = 0
                            lastCrossfeedPreset = Int(preset)
                        }
                        if binauralPreset != 0 {
                            headphoneStageMode = 1
                            lastBinauralPreset = Int(binauralPreset)
                            lastBinauralReflections = earlyReflections
                        }
                        session.setDSPCrossfeed(preset: 0, bassCentre: bassCentre)
                        session.setDSPBinaural(preset: 0, earlyReflections: earlyReflections)
                    }
                }
            ),
            help: loc("For headphones. Choose Meier crossfeed or diffuse-field-compensated HRTF speaker virtualization for a natural front soundstage. Saved per output."),
            title: loc("Crossfeed")
        )
        .disabled(!BitExactChrome.dspControlsLive(
            dspOn: dsp.isUpsamplingEnabled,
            diagnosticHold: session.diagnostics.bitExactDiagnosticActive
        ))
    }

    func crossfeedHeaderSummary(
        preset: Int32,
        bassCentre: Bool,
        binauralPreset: Int32,
        earlyReflections: Bool
    ) -> some View {
        let text: String
        if !dsp.isUpsamplingEnabled {
            text = loc("Off (DSP off)")
        } else if binauralPreset != 0 {
            let label = DSPBinauralCode.presets.first { $0.code == binauralPreset }?.label ?? loc("30° Studio")
            text = earlyReflections ? loc("HRTF \(label) · Room") : loc("HRTF \(label)")
        } else if preset == 0 {
            text = loc("Off")
        } else {
            let label = DSPCrossfeedCode.presets.first { $0.code == preset }?.label ?? loc("Off")
            text = bassCentre ? loc("\(label) · Bass centre") : label
        }
        return Text(text)
            .font(.caption)
            .foregroundStyle(.secondary)
            .lineLimit(1)
            .truncationMode(.tail)
    }

    var crossfeedSection: some View {
        let code = dsp.dspCrossfeed
        let preset = DSPCrossfeedCode.preset(code)
        let bassCentre = DSPCrossfeedCode.bassCentre(code)
        let bCode = dsp.dspBinaural
        let bPreset = DSPBinauralCode.preset(bCode)
        let bRefl = DSPBinauralCode.earlyReflections(bCode)
        let active = preset != 0 || bPreset != 0
        let currentMode = bPreset != 0 ? 1 : (preset != 0 ? 0 : headphoneStageMode)
        return DashboardNestedSection.panel(
            .crossfeed,
            systemImage: DashboardSymbol.crossfeed,
            spacing: 8,
            defaultExpanded: false,
            accessory: { crossfeedToggle(preset: preset, bassCentre: bassCentre, binauralPreset: bPreset, earlyReflections: bRefl) },
            toolbar: { crossfeedHeaderSummary(preset: preset, bassCentre: bassCentre, binauralPreset: bPreset, earlyReflections: bRefl) }
        ) {
            Group {
                Picker("", selection: .mainActor(
                    get: { currentMode },
                    set: { mode in
                        headphoneStageMode = mode
                        if active {
                            if mode == 1 {
                                session.setDSPBinaural(preset: resolvedLastBinauralPreset, earlyReflections: lastBinauralReflections)
                            } else {
                                session.setDSPCrossfeed(preset: resolvedLastCrossfeedPreset, bassCentre: bassCentre)
                            }
                        }
                    }
                )) {
                    Text("Meier Crossfeed").tag(0)
                    Text("HRTF Virtual Speakers").tag(1)
                }
                .pickerStyle(.segmented)
                .labelsHidden()
                .infoHover(
                    loc("Meier Crossfeed: classic head-shadow low-pass + ITD.\nHRTF Virtual Speakers: diffuse-field-compensated 30° stereo HRTF with pinna diffraction and optional subtle early reflections."),
                    title: loc("Headphone stage model")
                )
                if currentMode == 1 {
                    Picker("", selection: .mainActor(
                        get: { bPreset != 0 ? bPreset : resolvedLastBinauralPreset },
                        set: {
                            lastBinauralPreset = Int($0)
                            session.setDSPBinaural(preset: $0, earlyReflections: bPreset != 0 ? bRefl : lastBinauralReflections)
                        }
                    )) {
                        ForEach(DSPBinauralCode.presets.filter { $0.code != 0 }, id: \.code) {
                            Text($0.label).tag($0.code)
                        }
                    }
                    .pickerStyle(.segmented)
                    .labelsHidden()
                    .disabled(bPreset == 0)
                    .infoHover(
                        loc("30° Studio: nearfield monitor triangle (261 µs ITD, diffuse-field compensated).\n25° Intimate: narrower stage (219 µs ITD).\n40° Wide: wider studio soundstage (342 µs ITD)."),
                        title: loc("HRTF speaker angle")
                    )
                    Toggle(isOn: .mainActor(
                        get: { bPreset != 0 ? bRefl : lastBinauralReflections },
                        set: {
                            lastBinauralReflections = $0
                            if bPreset != 0 {
                                session.setDSPBinaural(preset: bPreset, earlyReflections: $0)
                            }
                        }
                    )) {
                        Text("Subtle early reflections").font(.caption)
                    }
                    .toggleStyle(.checkbox)
                    .disabled(bPreset == 0)
                    .infoHover(
                        loc("Adds 6 air-damped nearfield control-room early reflections (3–14 ms, −19 to −22.5 dB) with diffuse-field energy normalization for out-of-head externalization without reverb wash."),
                        title: loc("Subtle early reflections")
                    )
                } else {
                    Picker("", selection: .mainActor(
                        get: { preset != 0 ? preset : resolvedLastCrossfeedPreset },
                        set: {
                            lastCrossfeedPreset = Int($0)
                            session.setDSPCrossfeed(preset: $0, bassCentre: bassCentre)
                        }
                    )) {
                        ForEach(DSPCrossfeedCode.presets.filter { $0.code != 0 }, id: \.code) {
                            Text($0.label).tag($0.code)
                        }
                    }
                    .pickerStyle(.segmented)
                    .labelsHidden()
                    .disabled(preset == 0)
                    .infoHover(
                        loc("Subtle: minimal fatigue relief (−9 dB, 220 µs).\nNatural: Meier-style ~30° studio monitors (−6.5 dB, 261 µs).\nSpeaker: stronger nearfield acoustic blend (−5 dB, 310 µs).\n2nd-order head-shadow filter; mono passes unchanged."),
                        title: loc("Crossfeed presets")
                    )
                    Toggle(isOn: .mainActor(
                        get: { bassCentre },
                        set: { session.setDSPCrossfeed(preset: preset, bassCentre: $0) }
                    )) {
                        Text("Centre vintage bass").font(.caption)
                    }
                    .toggleStyle(.checkbox)
                    .disabled(preset == 0)
                    .infoHover(
                        loc("For hard-panned old stereo: moves deep bass toward the centre (about −11 dB of side at 20 Hz, −3 dB at 100 Hz, flat above 500 Hz). Mono-safe."),
                        title: loc("Centre vintage bass")
                    )
                }
            }
            .disabled(!BitExactChrome.dspControlsLive(
                dspOn: dsp.isUpsamplingEnabled,
                diagnosticHold: session.diagnostics.bitExactDiagnosticActive
            ))
        }
    }

    var oversamplingLPicker: some View {
        pickerColumn(title: loc("How much (L)")) {
            Picker("", selection: .mainActor(
                get: { dsp.upsampleMultiplierMode },
                set: { session.setUpsampleMultiplierMode($0) }
            )) {
                Text("Auto (\(dsp.upsampleMultiplier)×)").tag(DSPMultiplierMode.auto)
                ForEach(session.multiplierPickerRows) { row in
                    Text(row.label).tag(row.mode)
                }
            }
        }
    }
}

/// Isolated so 10 Hz fill updates do not rebuild the DSP parameters.
private struct DSPFillRowView: View {
    var session: StreamSession
    var split: Bool

    var body: some View {
        HStack(alignment: .center, spacing: 12) {
            DSPTapFillView(session: session)
            if split {
                Toggle(isOn: .mainActor(
                    get: { session.dsp.dspSoloDelta },
                    set: { session.dsp.applyDSPSoloDelta($0) }
                )) {
                    Text("Hear ring only (delta)")
                        .font(.caption)
                }
                .toggleStyle(.checkbox)
                .controlSize(.small)
                .textSelection(.disabled)
                .infoHover(
                    session.dsp.dspSoloDelta
                        ? loc("Diagnostic: you hear the ring difference, not the music.")
                        : loc("Hear the ringing difference between the two interpolator paths, not the music."),
                    title: loc("Hear ring only")
                )
            }
        }
    }
}

struct DashboardHeaderSwitch: View {
    @Binding var isOn: Bool
    let help: String
    let title: String

    var body: some View {
        Toggle(isOn: .snapped(
            get: { isOn },
            set: { isOn = $0 }
        )) {
            EmptyView()
        }
        .labelsHidden()
        .toggleStyle(.switch)
        .controlSize(.regular)
        .infoHover(help, title: title)
        .accessibilityLabel(title)
    }
}

extension View {
    func presetSaveAlerts(
        title: String,
        message: String,
        gateKey: String,
        maxCount: Int,
        isPresented: Binding<Bool>,
        name: Binding<String>,
        saveFailed: Binding<Bool>,
        onSave: @escaping (String) -> Bool
    ) -> some View {
        alert(title, isPresented: isPresented) {
            TextField("Name", text: name)
            Button("Save") {
                saveFailed.wrappedValue = !onSave(name.wrappedValue)
            }
            Button("Cancel", role: .cancel) {}
        } message: {
            Text(message)
        }
        .textEntryPresentedGate(gateKey, isPresented: isPresented.wrappedValue)
        .alert("Could not save preset", isPresented: saveFailed) {
            Button("OK", role: .cancel) {}
        } message: {
            Text("Enter a unique name (not a shipped preset), or delete a saved preset first (maximum \(maxCount)).")
        }
    }

    func okAlert(_ title: String, isPresented: Binding<Bool>, message: String) -> some View {
        alert(title, isPresented: isPresented) {
            Button("OK", role: .cancel) {}
        } message: {
            Text(message)
        }
    }
}

private struct LoudnessStatusText: View {
    var session: StreamSession
    var font: Font

    var body: some View {
        Text(DSPSetupView.loudnessStatusLine(session: session))
            .font(font)
            .foregroundStyle(.secondary)
    }
}
