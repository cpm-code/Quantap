import AppKit
import SwiftUI

struct DSPSetupView: View {
    var session: StreamSession
    @Environment(\.dspModel) private var envDSP
    @State var showKernelGuide = false
    @State var showSaveDSPConfig = false
    @State var dspConfigName = ""
    @State var dspConfigSaveFailed = false

    private var dsp: SessionDSPModel {
        envDSP ?? session.dsp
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
            title: "Save DSP preset",
            message: "Saves the current knobs. Shipped names are reserved.",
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
            enabled: dsp.isUpsamplingEnabled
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
            .infoHover("Delay, ring, and cutoff — longer guide.", title: "DSP guide")
            .accessibilityLabel("DSP kernel guide")
        }
    }

    var abToggle: some View {
        HStack(alignment: .center, spacing: 8) {
            if session.dspAB.abArmed {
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
            } else {
                Spacer(minLength: 0)
                    .frame(width: 112)
            }
            DashboardHeaderSwitch(
                isOn: Binding(
                    get: { session.dspAB.dspABGateOn },
                    set: { session.setDSPABGate($0) }
                ),
                help: session.dspAB.dspABGateHelp,
                title: DSPABCopy.gateLabel
            )
            .disabled(!session.dspAB.canDSPAB)
            if session.dspAB.dspABReminderTriangle, !session.dspAB.abxBlindActive {
                Image(systemName: "exclamationmark.triangle.fill")
                    .foregroundStyle(Color.orange)
                    .imageScale(.medium)
                    .accessibilityLabel("Second interpolator running")
                    .infoHover(DSPABCopy.secondInterpolatorWarning, title: DSPABCopy.gateLabel)
            }
        }
    }

    func abSection(state: DSPSectionBody) -> some View {
        DashboardNestedSection.panel(
            .abCompare,
            title: DSPABCopy.outlineTitle,
            systemImage: DashboardSymbol.abCompare,
            spacing: 12,
            defaultExpanded: false,
            accessory: { abToggle },
            toolbar: { EmptyView() }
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
            DSPHearingLiveCard(session: session, snap: snap)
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

    var crossfeedSection: some View {
        let code = dsp.dspCrossfeed
        let preset = DSPCrossfeedCode.preset(code)
        let bassCentre = DSPCrossfeedCode.bassCentre(code)
        return DashboardNestedSection.panel(
            .crossfeed,
            systemImage: DashboardSymbol.crossfeed,
            spacing: 8,
            defaultExpanded: false
        ) {
            Group {
                Picker("", selection: .mainActor(
                    get: { preset },
                    set: { session.setDSPCrossfeed(preset: $0, bassCentre: bassCentre) }
                )) {
                    ForEach(DSPCrossfeedCode.presets, id: \.code) { Text($0.label).tag($0.code) }
                }
                .pickerStyle(.segmented)
                .labelsHidden()
                .infoHover(
                    "Headphones only. Feeds a delayed, low-passed share of each side into the other so the stereo "
                        + "image sits in front of you. Mono content passes unchanged. Saved per output.",
                    title: "Crossfeed"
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
                    "For hard-panned old stereo: moves deep bass toward the centre (about −11 dB of side at 20 Hz, "
                        + "−3 dB at 100 Hz, flat above 500 Hz). Mono-safe.",
                    title: "Centre vintage bass"
                )
            }
            .disabled(!dsp.isUpsamplingEnabled)
        }
    }

    var oversamplingLPicker: some View {
        pickerColumn(title: "How much (L)") {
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

/// Isolated so 10 Hz fill updates do not rebuild the DSP knobs.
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
                        ? "Diagnostic: you hear the ring difference, not the music."
                        : "Hear the ringing difference between the two interpolator paths, not the music.",
                    title: "Hear ring only"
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
        Toggle(isOn: Binding(
            get: { isOn },
            set: { newValue in DashboardLayout.snap { isOn = newValue } }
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
