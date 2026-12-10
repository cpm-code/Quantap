import SwiftUI

/// Settings live here, not in the icon window; these actions never touch HAL, TCC, AllowOnce, or tap Destroy.
@MainActor
enum SetupSettingsBridge {
    static var clearAPIReady = true

    static func perform(_ action: SetupClearAction, session: StreamSession) {
        guard clearAPIReady else { return }
        switch action {
        case .resetListeningDefaults:
            _ = session.applySettingsManager(.resetListeningDefaults)
        case .forgetThisDAC:
            _ = session.applySettingsManager(.forgetLocalDAC)
        case .forgetAllDACs:
            _ = session.applySettingsManager(.forgetAllLocalDACs)
        case .clearTrackSampleRateHistory:
            _ = session.applySettingsManager(.clearTrackSampleRateHistory)
        case .clearCurrentTrackSampleRate:
            _ = session.applySettingsManager(.clearCurrentTrackSampleRate)
        }
    }
}

struct SetupView: View {
    var session: StreamSession
    @AppStorage(QuantapChrome.defaultsKey) private var prefersGlassChrome = QuantapChrome.defaultPrefersGlass
    @Environment(\.diagnosticsModel) private var envDiagnostics
    @Environment(\.analyserModel) private var envAnalyser

    private var diagnostics: SessionDiagnosticsModel {
        envDiagnostics ?? session.diagnostics
    }

    private var analyser: SessionAnalyserModel {
        envAnalyser ?? session.analyser
    }

    var body: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 20) {
                ForEach(SetupWindowSection.allCases, id: \.self) { section in
                    if SetupWindowChrome.shows(
                        section,
                        firstRunFacts: session.firstRunFacts,
                        firstRunDismissed: session.firstRunChecklistDismissed,
                        liveChainFacts: session.liveChainBoringFacts
                    ) {
                        sectionBlock(section)
                    }
                }
            }
            .padding(24)
            .frame(maxWidth: .infinity, alignment: .leading)
        }
        .background(Color(nsColor: .windowBackgroundColor))
        .quantapChromeRoot()
        .frame(minWidth: 420, minHeight: 480)
        .navigationTitle(QuantapSetupWindow.title)
        .onAppear {
            session.latchFirstRunChecklistIfComplete()
        }
        .onChange(of: session.isStreaming) { _, _ in
            session.latchFirstRunChecklistIfComplete()
        }
    }

    private func sectionBlock(_ section: SetupWindowSection) -> some View {
        VStack(alignment: .leading, spacing: 10) {
            sectionTitle(section)
            switch section {
            case .firstListen:
                SetupChecklistView<FirstRunChecklist>(facts: session.firstRunFacts)
            case .liveChain:
                SetupChecklistView<LiveChainBoringChecklist>(facts: session.liveChainBoringFacts)
            case .settingsOverview:
                settingsOverview
            case .logging:
                loggingControls
            case .liveValues:
                liveValues
            case .clearActions:
                clearActions
            }
        }
    }

    @ViewBuilder
    private func sectionTitle(_ section: SetupWindowSection) -> some View {
        let title = SetupWindowChrome.title(for: section)
        let label = Text(title).font(.headline)
        if let help = SetupWindowChrome.help(for: section) {
            label.infoHover(help, title: title)
        } else {
            label
        }
    }

    private var settingsOverview: some View {
        VStack(alignment: .leading, spacing: 8) {
            DisplayPaintRatePicker()
            ForEach(SetupSettingsTopic.allCases, id: \.self) { topic in
                VStack(alignment: .leading, spacing: 2) {
                    Text(SetupSettingsOverview.title(for: topic))
                        .font(.subheadline.weight(.semibold))
                    Text(SetupSettingsOverview.caption(for: topic))
                        .font(.caption)
                        .foregroundStyle(.secondary)
                        .fixedSize(horizontal: false, vertical: true)
                }
                .infoHover(
                    SetupSettingsOverview.caption(for: topic),
                    title: SetupSettingsOverview.title(for: topic)
                )
            }
        }
    }

    private var loggingControls: some View {
        VStack(alignment: .leading, spacing: 8) {
            Picker("Log", selection: Binding(
                get: { diagnostics.logAmount },
                set: { analyser.setLogAmount($0) }
            )) {
                ForEach(QuantapLogAmount.allCases) { amount in
                    Text(amount.pickerLabel).tag(amount)
                }
            }
            .pickerStyle(.segmented)
            .accessibilityLabel("Log amount")
            Text("Tick an area to include its verbose Debug lines. Quiet and General leads stay on even when an area is off.")
                .font(.caption)
                .foregroundStyle(.secondary)
                .fixedSize(horizontal: false, vertical: true)
            LazyVGrid(columns: [GridItem(.adaptive(minimum: 120), spacing: 8)], alignment: .leading, spacing: 6) {
                ForEach(QuantapLogComponent.allCases) { component in
                    Toggle(component.label, isOn: Binding(
                        get: { diagnostics.logComponents & component.mask != 0 },
                        set: { analyser.setLogComponent(component, enabled: $0) }
                    ))
                    .toggleStyle(.switch)
                    .controlSize(.mini)
                }
            }
            Toggle("Pack Trace", isOn: Binding(
                get: { diagnostics.tapPackTraceEnabled },
                set: { analyser.setTapPackTraceEnabled($0) }
            ))
            .toggleStyle(.switch)
            .controlSize(.mini)
            Toggle("PCM Trace", isOn: Binding(
                get: { diagnostics.tapPCMTraceEnabled },
                set: { analyser.setTapPCMTraceEnabled($0) }
            ))
            .toggleStyle(.switch)
            .controlSize(.mini)
            .infoHover("Per-sample float/i24 rows appear in Diagnostics and tap-probe.log.", title: "PCM Trace")
            Toggle("Keep traces while live", isOn: Binding(
                get: { diagnostics.keepDigTracesWhileLive },
                set: { analyser.setKeepDigTracesWhileLive($0) }
            ))
            .toggleStyle(.switch)
            .controlSize(.mini)
            .infoHover(
                "When off, pack-trace and PCM Trace auto-pause during live Source pack so handoff slots are not starved.",
                title: "Keep traces while live"
            )
        }
    }

    private var liveValues: some View {
        let rows = SetupLiveOverview.rows(session.setupLiveFacts)
        return VStack(alignment: .leading, spacing: 4) {
            ForEach(Array(rows.enumerated()), id: \.offset) { _, row in
                DashboardCaptionRow(label: row.0, value: row.1, labelWidth: 88, labelSpacing: 12, valueSelection: true)
            }
        }
        .accessibilityElement(children: .combine)
        .accessibilityLabel(SetupLiveOverview.title)
    }

    private var clearActions: some View {
        let ready = session.setupClearAPIReady
        let uid = session.selectedMonitorUIDString
        let hasTrack = session.hasCurrentTrackRateIdentity
        return VStack(alignment: .leading, spacing: 8) {
            if let note = SetupClearChrome.unavailableHelp(clearAPIReady: ready) {
                Text(note)
                    .font(.caption)
                    .foregroundStyle(.secondary)
            }
            huntOrderControls(ready: ready)
            srcClearOutControls(ready: ready)
            Toggle(SetupClearChrome.useHistoryTitle, isOn: Binding(
                get: { session.gridHunt.useTrackSampleRateHistory },
                set: { session.setUseTrackSampleRateHistory($0) }
            ))
            .disabled(!ready)
            .controlSize(.regular)
            .infoHover(
                SetupClearChrome.useHistoryHelp,
                title: SetupClearChrome.useHistoryTitle
            )
            Toggle("Double device IO buffer", isOn: Binding(
                get: { session.tapIOBufferDoublePeriod },
                set: { session.setTapIOBufferDoublePeriod($0) }
            ))
            .controlSize(.regular)
            .infoHover(
                "Off keeps each IO cycle at about 11 ms. On doubles the device buffer at every sample rate, about 22 ms per cycle. A change takes effect at the next rate hop or when play starts.",
                title: "Double device IO buffer"
            )
            Toggle("Use audio workgroup", isOn: Binding(
                get: { session.useAudioWorkgroup },
                set: { session.setUseAudioWorkgroup($0) }
            ))
            .controlSize(.regular)
            .infoHover(
                "No thread joins the tap IO workgroup. The tap callback only copies. Packing on that deadline makes CoreAudio skip a Source cycle. Those samples never enter the ring the DAC plays from.",
                title: "Use audio workgroup"
            )
            Toggle(QuantapChrome.setupToggleTitle, isOn: $prefersGlassChrome)
                .controlSize(.regular)
                .infoHover(
                    QuantapChrome.setupToggleHelp,
                    title: QuantapChrome.setupToggleTitle
                )
            ForEach(SetupClearAction.allCases, id: \.self) { action in
                let enabled = SetupClearChrome.isEnabled(
                    action,
                    clearAPIReady: ready,
                    hasMonitorUID: !(uid?.isEmpty ?? true),
                    hasTrackIdentity: hasTrack
                )
                Button(SetupClearChrome.title(for: action)) {
                    session.performSetupClear(action)
                }
                .disabled(!enabled)
                .controlSize(.regular)
                .infoHover(
                    SetupClearChrome.help(for: action),
                    title: SetupClearChrome.title(for: action)
                )
            }
        }
    }

    private func huntOrderControls(ready: Bool) -> some View {
        VStack(alignment: .leading, spacing: 6) {
            Text(SetupClearChrome.huntOrderTitle)
                .font(.subheadline.weight(.semibold))
                .infoHover(SetupClearChrome.huntOrderHelp, title: SetupClearChrome.huntOrderTitle)
            Picker(
                SetupClearChrome.huntOrderTitle,
                selection: Binding(
                    get: { session.gridHunt.orderPreset },
                    set: { session.setGridHuntOrderPreset($0) }
                )
            ) {
                ForEach(GridHuntOrderPreset.allCases, id: \.self) { preset in
                    Text(preset.title).tag(preset)
                }
            }
            .labelsHidden()
            .disabled(!ready)
            Text(GridHuntOrder.label(for: GridSession.huntRates))
                .font(.caption.monospaced())
                .foregroundStyle(.secondary)
                .textSelection(.enabled)
            if session.gridHunt.orderPreset == .custom {
                HuntOrderCustomView(
                    order: Binding(
                        get: { session.gridHunt.orderCustom },
                        set: { session.setGridHuntOrderCustomOrder($0) }
                    ),
                    enabled: ready
                )
            }
            Button(SetupClearChrome.huntOrderResetTitle) {
                session.resetGridHuntOrderToProduction()
            }
            .disabled(!ready || session.gridHunt.orderPreset == .production
                && session.gridHunt.orderCustom == GridHuntOrder.productionRates)
            .controlSize(.regular)
            .infoHover(SetupClearChrome.huntOrderResetHelp, title: SetupClearChrome.huntOrderResetTitle)
        }
    }

    private func srcClearOutControls(ready: Bool) -> some View {
        VStack(alignment: .leading, spacing: 4) {
            Text(SetupClearChrome.srcClearOutTitle)
                .font(.subheadline.weight(.semibold))
                .infoHover(SetupClearChrome.srcClearOutHelp, title: SetupClearChrome.srcClearOutTitle)
            ForEach(IOProcFamily.allCases, id: \.self) { family in
                ForEach(IOProcDial.allCases, id: \.self) { dial in
                    let key = IOProcAllowance.key(family: family, dial: dial)
                    let count = session.gridHunt.srcClearOutWindows[key]
                        ?? IOProcAllowance.defaultCount(hz: family.anchor, dial: dial)
                    Stepper(
                        value: Binding(
                            get: {
                                session.gridHunt.srcClearOutWindows[key]
                                    ?? IOProcAllowance.defaultCount(hz: family.anchor, dial: dial)
                            },
                            set: { session.setIOProcAllowance(hz: family.anchor, dial: dial, count: $0) }
                        ),
                        in: IOProcAllowance.stepperRange(hz: family.anchor, dial: dial)
                    ) {
                        Text(IOProcAllowance.familyLabel(family: family, dial: dial, count: count))
                            .font(.caption.monospaced())
                    }
                    .disabled(!ready)
                    .controlSize(.small)
                    .accessibilityLabel("\(dial.title) \(family.label)")
                    .stepperFocusGate(key)
                }
            }
        }
    }
}

struct HuntOrderCustomView: View {
    @Binding var order: [GridHuntRate]
    var enabled: Bool

    var body: some View {
        VStack(alignment: .leading, spacing: 4) {
            Text(SetupClearChrome.huntOrderCustomTitle)
                .font(.caption.weight(.semibold))
                .infoHover(SetupClearChrome.huntOrderCustomHelp, title: SetupClearChrome.huntOrderCustomTitle)
            VStack(spacing: 2) {
                ForEach(Array(order.enumerated()), id: \.element) { index, rate in
                    HStack(spacing: 8) {
                        Text(StreamFormat.rateLabel(for: rate.hz))
                            .font(.caption.monospaced())
                            .frame(maxWidth: .infinity, alignment: .leading)
                        Button {
                            move(from: index, to: index - 1)
                        } label: {
                            Image(systemName: "chevron.up")
                        }
                        .buttonStyle(.borderless)
                        .disabled(!enabled || index == 0)
                        .accessibilityLabel("Move \(StreamFormat.rateLabel(for: rate.hz)) up")
                        Button {
                            move(from: index, to: index + 1)
                        } label: {
                            Image(systemName: "chevron.down")
                        }
                        .buttonStyle(.borderless)
                        .disabled(!enabled || index == order.count - 1)
                        .accessibilityLabel("Move \(StreamFormat.rateLabel(for: rate.hz)) down")
                    }
                }
            }
            .disabled(!enabled)
        }
    }

    private func move(from: Int, to: Int) {
        guard enabled, from != to, from >= 0, from < order.count, to >= 0, to < order.count else {
            return
        }
        var next = order
        next.move(fromOffsets: IndexSet(integer: from), toOffset: to > from ? to + 1 : to)
        order = next
    }
}
