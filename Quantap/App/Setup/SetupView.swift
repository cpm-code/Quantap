import SwiftUI

/// Settings live here, not in the icon window; these actions never touch HAL, TCC, AllowOnce, or tap Destroy.
@MainActor
enum SetupSettingsBridge {
    static func perform(_ action: SetupClearAction, session: StreamSession) {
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
    @Environment(\.appSettings) private var envSettings
    @State private var selectedTab: SetupSettingsTab
    @State private var hoveredTab: SetupSettingsTab?
    @State private var pendingClearAction: SetupClearAction?

    init(session: StreamSession, initialTab: SetupSettingsTab = .checklist) {
        self.session = session
        _selectedTab = State(initialValue: initialTab)
    }

    private var settings: AppSettingsStore {
        envSettings ?? .shared
    }

    private var diagnostics: SessionDiagnosticsModel {
        session.diagnostics
    }

    private var analyser: SessionAnalyserModel {
        session.analyser
    }

    var body: some View {
        VStack(spacing: 0) {
            tabBar
            Divider()
            tabContent
        }
        .background(Color(nsColor: .windowBackgroundColor))
        .quantapChromeRoot()
        .frame(minWidth: 520, minHeight: 520)
        .navigationTitle(QuantapSetupWindow.title)
        .onAppear {
            session.latchFirstRunChecklistIfComplete()
            session.music.refreshMusicPlaybackSettings(force: true)
        }
        .onChange(of: session.isStreaming) { _, _ in
            session.latchFirstRunChecklistIfComplete()
        }
    }

    private var tabBar: some View {
        HStack(spacing: 4) {
            ForEach(Array(SetupSettingsTab.allCases.enumerated()), id: \.element) { idx, tab in
                let selected = selectedTab == tab
                let hovered = hoveredTab == tab
                Button {
                    selectedTab = tab
                } label: {
                    VStack(spacing: 3) {
                        Image(systemName: tab.systemImage)
                            .font(.system(size: 14, weight: .medium))
                        Text(tab.title)
                            .font(.caption2.weight(selected ? .semibold : .regular))
                    }
                    .frame(minWidth: 68, minHeight: 42)
                    .padding(.horizontal, 6)
                    .background(
                        RoundedRectangle(cornerRadius: 7, style: .continuous)
                            .fill(
                                selected
                                    ? Color.accentColor.opacity(0.14)
                                    : (hovered ? Color.primary.opacity(0.06) : Color.clear)
                            )
                    )
                    .foregroundStyle(selected ? Color.accentColor : Color.secondary)
                    .contentShape(Rectangle())
                }
                .buttonStyle(.plain)
                .accessibilityAddTraits(selected ? .isSelected : [])
                .keyboardShortcut(KeyEquivalent(Character("\(idx + 1)")), modifiers: [.command])
                .onHover { inside in
                    hoveredTab = inside ? tab : (hoveredTab == tab ? nil : hoveredTab)
                }
            }
        }
        .padding(.horizontal, 16)
        .padding(.vertical, 8)
        .frame(maxWidth: .infinity)
        .background(.bar)
    }

    @ViewBuilder
    private var tabContent: some View {
        switch selectedTab {
        case .checklist:
            checklistTab
        case .general:
            generalTab
        case .capture:
            captureTab
        case .logging:
            loggingTab
        case .reset:
            resetTab
        }
    }

    private var checklistTab: some View {
        let outputName = OutputSinkChrome.checklistOutputName(session.outputSinkFacts)
        let outputMatchesLoopback = OutputSinkChrome.checklistMatchesLoopback(
            usesLocalDAC: session.usesLocalDAC,
            monitorID: session.devices.selectedMonitorID,
            loopbackID: session.devices.selectedLoopbackID
        )
        let summary = BitPerfectChecklist.evaluate(
            snapshot: session.music.lastMusicPlaybackSnapshot,
            loopbackName: OutputSinkChrome.displayName(session.devices.loopbackDeviceName),
            outputName: outputName,
            outputMatchesLoopback: outputMatchesLoopback
        )
        return Form {
            Section {
                checklistSummaryBanner(summary)
            }
            if SetupWindowChrome.shows(
                .firstListen,
                firstRunFacts: session.firstRunFacts,
                firstRunDismissed: session.firstRunChecklistDismissed,
                liveChainFacts: session.liveChainBoringFacts
            ) {
                Section(SetupWindowChrome.title(for: .firstListen)) {
                    SetupChecklistView<FirstRunChecklist>(facts: session.firstRunFacts)
                }
            }
            if SetupWindowChrome.shows(
                .liveChain,
                firstRunFacts: session.firstRunFacts,
                firstRunDismissed: session.firstRunChecklistDismissed,
                liveChainFacts: session.liveChainBoringFacts
            ) {
                Section(SetupWindowChrome.title(for: .liveChain)) {
                    SetupChecklistView<LiveChainBoringChecklist>(facts: session.liveChainBoringFacts)
                }
            }
            ForEach(BitPerfectChecklist.Group.allCases, id: \.self) { group in
                let groupItems = summary.items.filter { $0.group == group }
                Section(group.rawValue) {
                    ForEach(groupItems) { item in
                        checklistRow(item)
                    }
                }
            }
            Section(SetupWindowChrome.title(for: .liveValues)) {
                SetupLiveValuesSection(session: session)
            }
        }
        .formStyle(.grouped)
    }

    private func checklistTint(_ status: BitPerfectChecklist.Status) -> Color {
        switch status {
        case .pass: .green
        case .warn: .orange
        case .unverified: .secondary
        }
    }

    private func checklistSymbol(_ status: BitPerfectChecklist.Status, banner: Bool = false) -> String {
        switch status {
        case .pass: banner ? "checkmark.seal.fill" : "checkmark.circle.fill"
        case .warn: "exclamationmark.triangle.fill"
        case .unverified: "questionmark.circle.fill"
        }
    }

    private func checklistSummaryBanner(_ summary: BitPerfectChecklist.Summary) -> some View {
        let tint = checklistTint(summary.status)
        let symbol = checklistSymbol(summary.status, banner: true)
        return HStack(spacing: 12) {
            Image(systemName: symbol)
                .font(.title2)
                .foregroundStyle(tint)
            VStack(alignment: .leading, spacing: 2) {
                Text(summary.title)
                    .font(.headline)
                Text(summary.subtitle)
                    .font(.caption)
                    .foregroundStyle(.secondary)
                    .fixedSize(horizontal: false, vertical: true)
            }
            Spacer(minLength: 8)
            Button("Recheck") {
                session.music.refreshMusicPlaybackSettings(force: true)
            }
            .controlSize(.small)
        }
        .padding(.vertical, 4)
    }

    private func checklistRow(_ item: BitPerfectChecklist.Item) -> some View {
        let tint = checklistTint(item.status)
        let symbol = checklistSymbol(item.status)
        return HStack(alignment: .top, spacing: 10) {
            Image(systemName: symbol)
                .foregroundStyle(tint)
                .font(.body)
                .padding(.top, 1)
            VStack(alignment: .leading, spacing: 2) {
                Text(item.title)
                    .font(.body)
                if let hint = item.hint {
                    Text(hint)
                        .font(.caption)
                        .foregroundStyle(.secondary)
                        .fixedSize(horizontal: false, vertical: true)
                }
            }
            Spacer(minLength: 12)
            Text(item.detail)
                .font(.callout.monospacedDigit())
                .foregroundStyle(item.status == .pass ? Color.secondary : tint)
        }
        .padding(.vertical, 2)
    }

    private var generalTab: some View {
        Form {
            Section("Display & Appearance") {
                DisplayPaintRatePicker()
                Toggle(QuantapChrome.setupToggleTitle, isOn: Binding(
                    get: { settings.prefersGlassChrome },
                    set: { settings.prefersGlassChrome = $0 }
                ))
                .infoHover(QuantapChrome.setupToggleHelp, title: QuantapChrome.setupToggleTitle)
                Toggle("Show Test output", isOn: Binding(
                    get: { settings.showTestOutput },
                    set: { next in
                        settings.showTestOutput = next
                        if !next, session.lan.outputMode == .localRenderer {
                            session.output.setOutputMode(.localDAC)
                        }
                    }
                ))
                .infoHover(
                    "Shows the Test output mode (local HTTP loopback renderer → Local DAC) in Outputs for pipeline testing and bit capture.",
                    title: "Show Test output"
                )
            }
            Section("Audio Engine") {
                Toggle("Double device IO buffer", isOn: Binding(
                    get: { session.tapIOBufferDoublePeriod },
                    set: { session.setTapIOBufferDoublePeriod($0) }
                ))
                .infoHover(
                    "Off keeps each IO cycle at about 11 ms. On doubles the device buffer at every sample rate, about 22 ms per cycle. A change takes effect at the next sample-rate change or when play starts.",
                    title: "Double device IO buffer"
                )
                Toggle(SetupAudioEngineChrome.workgroupTitle(showsDAC: session.showsDAC), isOn: Binding(
                    get: { session.useAudioWorkgroup },
                    set: { session.setUseAudioWorkgroup($0) }
                ))
                .infoHover(
                    SetupAudioEngineChrome.workgroupHelp(showsDAC: session.showsDAC),
                    title: SetupAudioEngineChrome.workgroupTitle(showsDAC: session.showsDAC)
                )
                Toggle(SetupClearChrome.useHistoryTitle, isOn: Binding(
                    get: { session.gridHunt.useTrackSampleRateHistory },
                    set: { session.setUseTrackSampleRateHistory($0) }
                ))
                .infoHover(SetupClearChrome.useHistoryHelp, title: SetupClearChrome.useHistoryTitle)
                Toggle(SetupClearChrome.useAlbumBadgeTitle, isOn: Binding(
                    get: { session.gridHunt.useAlbumBadgeHuntHint },
                    set: { session.setUseAlbumBadgeHuntHint($0) }
                ))
                .infoHover(SetupClearChrome.useAlbumBadgeHelp, title: SetupClearChrome.useAlbumBadgeTitle)
                Toggle("Fade", isOn: Binding(
                    get: { !session.removeFade },
                    set: { session.setRemoveFade(!$0) }
                ))
                .infoHover(
                    "Off leaves samples bit-exact unchanged. On applies short clickless ramps on Local DAC output starts, pauses, seeks, stops, source/format switches, and splices. Remote Renderers without volume control do not apply output fades.",
                    title: "Fade"
                )
                LabeledContent("Fade-in") {
                    HStack(spacing: 8) {
                        Slider(
                            value: Binding(
                                get: { Double(session.outputFadeInMs) },
                                set: { session.setOutputFadeInMs(Int($0.rounded())) }
                            ),
                            in: Double(StreamSession.outputFadeMinMs)...Double(StreamSession.outputFadeMaxMs),
                            step: 1
                        )
                        .controlSize(.small)
                        .frame(maxWidth: 180)
                        Text("\(session.outputFadeInMs) ms")
                            .font(.caption.monospacedDigit())
                            .foregroundStyle(.secondary)
                            .frame(width: 48, alignment: .trailing)
                    }
                }
                .disabled(session.removeFade)
                .infoHover(
                    "Ramp-up duration on Local DAC output starts, resumes, seeks, and gap recovery (0 ms snaps immediately). Does not apply to Remote Renderers without volume control.",
                    title: "Fade-in"
                )
                LabeledContent("Fade-out") {
                    HStack(spacing: 8) {
                        Slider(
                            value: Binding(
                                get: { Double(session.outputFadeOutMs) },
                                set: { session.setOutputFadeOutMs(Int($0.rounded())) }
                            ),
                            in: Double(StreamSession.outputFadeMinMs)...Double(StreamSession.outputFadeMaxMs),
                            step: 1
                        )
                        .controlSize(.small)
                        .frame(maxWidth: 180)
                        Text("\(session.outputFadeOutMs) ms")
                            .font(.caption.monospacedDigit())
                            .foregroundStyle(.secondary)
                            .frame(width: 48, alignment: .trailing)
                    }
                }
                .disabled(session.removeFade)
                .infoHover(
                    "Ramp-down duration on Local DAC output pauses, seeks, stops, and source/format switches (0 ms snaps immediately). Does not apply to Remote Renderers without volume control.",
                    title: "Fade-out"
                )
                Text("Applies to Local DAC output only (Remote Renderers without volume control cannot fade).")
                    .font(.caption)
                    .foregroundStyle(.secondary)
                Toggle("Allow lossy intro", isOn: Binding(
                    get: { session.allowLossyIntro },
                    set: { session.setAllowLossyIntro($0) }
                ))
                .infoHover(
                    "On plays through Apple Music's cached lossy opening segment after locking a cold stream (marked off-grid until lossless arrives). Off stays muted until bit-perfect audio starts.",
                    title: "Allow lossy intro"
                )
            }
        }
        .formStyle(.grouped)
    }

    private var captureTab: some View {
        Form {
            Section {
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
                LabeledContent("Active order") {
                    Text(GridHuntOrder.label(for: GridSession.huntRates))
                        .font(.caption.monospaced())
                        .foregroundStyle(.secondary)
                        .textSelection(.enabled)
                }
                if session.gridHunt.orderPreset == .custom {
                    HuntOrderCustomView(
                        order: Binding(
                            get: { session.gridHunt.orderCustom },
                            set: { session.setGridHuntOrderCustomOrder($0) }
                        ),
                        enabled: true
                    )
                }
                HStack {
                    Spacer()
                    Button(SetupClearChrome.huntOrderResetTitle) {
                        session.resetGridHuntOrderToProduction()
                    }
                    .disabled(session.gridHunt.orderPreset == .production
                        && session.gridHunt.orderCustom == GridHuntOrder.productionRates)
                    .infoHover(SetupClearChrome.huntOrderResetHelp, title: SetupClearChrome.huntOrderResetTitle)
                }
            } header: {
                Text(SetupClearChrome.huntOrderTitle)
                    .infoHover(SetupClearChrome.huntOrderHelp, title: SetupClearChrome.huntOrderTitle)
            }

            ForEach(IOProcFamily.allCases, id: \.self) { family in
                Section {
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
                        .controlSize(.small)
                        .accessibilityLabel("\(dial.title) \(family.label)")
                        .stepperFocusGate(key)
                    }
                } header: {
                    Text("\(SetupClearChrome.srcClearOutTitle) · \(family.label)")
                        .infoHover(SetupClearChrome.srcClearOutHelp, title: SetupClearChrome.srcClearOutTitle)
                }
            }
        }
        .formStyle(.grouped)
    }

    private var loggingTab: some View {
        Form {
            Section {
                Picker("Log level", selection: Binding(
                    get: { diagnostics.logAmount },
                    set: { analyser.setLogAmount($0) }
                )) {
                    ForEach(QuantapLogAmount.allCases) { amount in
                        Text(amount.pickerLabel).tag(amount)
                    }
                }
                .pickerStyle(.segmented)
                .accessibilityLabel("Log amount")
            } header: {
                Text(SetupWindowChrome.title(for: .logging))
            } footer: {
                Text("Enable an area below to include verbose Debug logs. Essential and General messages are always recorded.")
            }

            Section("Debug Areas") {
                LazyVGrid(columns: [GridItem(.adaptive(minimum: 130), spacing: 10)], alignment: .leading, spacing: 8) {
                    ForEach(QuantapLogComponent.allCases) { component in
                        Toggle(component.label, isOn: Binding(
                            get: { diagnostics.logComponents & component.mask != 0 },
                            set: { analyser.setLogComponent(component, enabled: $0) }
                        ))
                        .toggleStyle(.switch)
                        .controlSize(.mini)
                    }
                }
                .padding(.vertical, 2)
            }

            Section("Traces") {
                Toggle("Pack trace", isOn: Binding(
                    get: { diagnostics.tapPackTraceEnabled },
                    set: { analyser.setTapPackTraceEnabled($0) }
                ))
                Toggle("PCM trace", isOn: Binding(
                    get: { diagnostics.tapPCMTraceEnabled },
                    set: { analyser.setTapPCMTraceEnabled($0) }
                ))
                .infoHover("Per-sample float/i24 rows appear in Diagnostics and tap-probe.log.", title: "PCM trace")
                Toggle("Keep traces while live", isOn: Binding(
                    get: { diagnostics.keepDigTracesWhileLive },
                    set: { analyser.setKeepDigTracesWhileLive($0) }
                ))
                .infoHover(
                    "When off, Pack and PCM traces pause automatically during live playback to avoid audio dropouts.",
                    title: "Keep traces while live"
                )
            }
        }
        .formStyle(.grouped)
    }

    private var resetTab: some View {
        let uid = session.selectedMonitorUIDString
        let hasTrack = session.hasCurrentTrackRateIdentity
        return Form {
            Section(SetupWindowChrome.title(for: .clearActions)) {
                ForEach(SetupClearAction.allCases, id: \.self) { action in
                    let enabled = SetupClearChrome.isEnabled(
                        action,
                        hasMonitorUID: !(uid?.isEmpty ?? true),
                        hasTrackIdentity: hasTrack
                    )
                    let destructive = action == .resetListeningDefaults
                        || action == .forgetAllDACs
                        || action == .clearTrackSampleRateHistory
                    HStack(alignment: .center, spacing: 12) {
                        VStack(alignment: .leading, spacing: 2) {
                            Text(SetupClearChrome.title(for: action))
                                .font(.body)
                            Text(SetupClearChrome.help(for: action))
                                .font(.caption)
                                .foregroundStyle(.secondary)
                                .fixedSize(horizontal: false, vertical: true)
                        }
                        Spacer(minLength: 8)
                        Button(clearButtonTitle(for: action), role: destructive ? .destructive : nil) {
                            if destructive {
                                pendingClearAction = action
                            } else {
                                session.performSetupClear(action)
                            }
                        }
                        .disabled(!enabled)
                    }
                    .padding(.vertical, 2)
                }
            }
            Section(SetupSettingsOverview.neverClearTitle) {
                Text(SetupSettingsOverview.neverClearCaption)
                    .font(.caption)
                    .foregroundStyle(.secondary)
            }
        }
        .formStyle(.grouped)
        .alert(
            pendingClearAction.map { SetupClearChrome.title(for: $0) } ?? "",
            isPresented: Binding(
                get: { pendingClearAction != nil },
                set: { if !$0 { pendingClearAction = nil } }
            ),
            presenting: pendingClearAction
        ) { action in
            Button("Cancel", role: .cancel) {}
            Button(SetupClearChrome.title(for: action), role: .destructive) {
                session.performSetupClear(action)
            }
        } message: { action in
            Text(SetupClearChrome.help(for: action))
        }
    }

    private func clearButtonTitle(for action: SetupClearAction) -> String {
        switch action {
        case .resetListeningDefaults: "Reset…"
        case .forgetThisDAC: "Forget"
        case .forgetAllDACs: "Forget all…"
        case .clearTrackSampleRateHistory: "Clear history…"
        case .clearCurrentTrackSampleRate: "Clear track"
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

private struct SetupLiveValuesSection: View {
    var session: StreamSession

    var body: some View {
        let rows = SetupLiveOverview.rows(session.setupLiveFacts)
        ForEach(Array(rows.enumerated()), id: \.offset) { _, row in
            LabeledContent(row.0) {
                Text(row.1)
                    .font(.callout.monospacedDigit())
                    .foregroundStyle(.secondary)
                    .textSelection(.enabled)
            }
        }
    }
}
