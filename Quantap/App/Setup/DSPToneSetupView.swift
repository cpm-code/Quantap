import AppKit
import SwiftUI
import UniformTypeIdentifiers

struct OPRASheetSnapshot: Equatable {
    var curve: DSPToneCurve
    var userConfigs: [DSPToneUserConfig]
    var lastOPRAGhostCurve: DSPToneCurve?
    var toneUndoStack: DSPToneUndoStack
    var selectedBand: Int

    @MainActor
    static func capture(session: StreamSession, selectedBand: Int) -> Self {
        Self(
            curve: session.dsp.dspTone,
            userConfigs: session.dsp.dspToneUserConfigs,
            lastOPRAGhostCurve: session.dsp.lastOPRAGhostCurve,
            toneUndoStack: session.dsp.toneUndoStack,
            selectedBand: selectedBand
        )
    }

    @MainActor
    func restore(session: StreamSession, selectedBand: inout Int) {
        session.dsp.dspTone = curve.clamped(sampleRate: session.dsp.toneSampleRate)
        session.dsp.setLastOPRAGhostCurve(lastOPRAGhostCurve)
        session.dsp.setToneUndoStack(toneUndoStack)
        selectedBand = self.selectedBand
        var abChanged = false
        if session.dsp.dspToneUserConfigs != userConfigs {
            let abPresetID = session.dspAB.dspABPEQPresetID
            abChanged = abPresetID != nil && (
                session.dsp.dspToneUserConfigs.first(where: { $0.id == abPresetID })
                    != userConfigs.first(where: { $0.id == abPresetID })
            )
            session.dsp.setDSPToneUserConfigs(userConfigs)
            session.persistToneUserConfigs()
        }
        session.dsp.setToneSoloBandIndex(nil)
        session.pushToneLive()
        if abChanged {
            session.syncDSPABCompareAfterLiveChange()
        }
    }
}

struct DSPToneSetupView: View {
    var session: StreamSession
    @State var showSave = false
    @State var saveName = ""
    @State var saveFailed = false
    @State var importFailed = false
    @State var importFailMessage = ""
    @State var exportFailed = false
    @State var exportFailMessage = ""
    @State var importNote = false
    @State var importNoteMessage = ""
    @State var selectedBand = 0
    @State private var editGraphicBands = false
    /// Created on Browse so expanding PEQ does not construct the catalog store.
    @State var opraStore: OPRACatalogStore?
    @State var opraPreSheetSnapshot: OPRASheetSnapshot?
    @AppStorage("quantap.peqLiveSpectrum", store: AppSettingsStore.defaults) private var showLiveSpectrum = true
    @AppStorage("quantap.peqLiveSpectrumOpacity", store: AppSettingsStore.defaults) private var liveSpectrumOpacity: Double = 0.55
    @AppStorage(DashboardPanelID.tone.storageKey, store: AppSettingsStore.defaults) private var toneExpanded = false

    var body: some View {
        let live = BitExactChrome.dspControlsLive(
            dspOn: session.dsp.isUpsamplingEnabled,
            diagnosticHold: session.diagnostics.bitExactDiagnosticActive
        )
        let liveSpectrumActive = showLiveSpectrum && live && toneExpanded && session.analyser.spectrumEnable.runsFFT
        return tonePanel(live: live, liveSpectrumActive: liveSpectrumActive)
            .onAppear {
                session.analyser.setToneLiveSpectrumShown(liveSpectrumActive)
            }
            .onChange(of: liveSpectrumActive) { _, active in
                session.analyser.setToneLiveSpectrumShown(active)
            }
            .onDisappear {
                session.analyser.setToneLiveSpectrumShown(false)
            }
            .presetSaveAlerts(
                title: loc("Save PEQ preset"),
                message: loc("Saves the PEQ curve, not the interpolator. Shipped names are reserved."),
                gateKey: "peqPresetName",
                maxCount: DSPToneUserConfig.maxCount,
                isPresented: $showSave,
                name: $saveName,
                saveFailed: $saveFailed,
                onSave: { session.saveDSPToneUserConfig(named: $0) }
            )
            .okAlert(DSPToneSetupCopy.importFailTitle, isPresented: $importFailed, message: importFailMessage)
            .okAlert(DSPToneSetupCopy.exportFailTitle, isPresented: $exportFailed, message: exportFailMessage)
            .okAlert(loc("Imported with a note"), isPresented: $importNote, message: importNoteMessage)
            .sheet(item: $opraStore, onDismiss: {
                releaseOPRASheetProtection()
                opraPreSheetSnapshot = nil
            }) { store in
                OPRABrowserView(
                    store: store,
                    sampleRate: session.dsp.toneSampleRate,
                    nyquist: session.dsp.toneNyquist,
                    onApply: { config in
                        session.applyOPRAToneConfig(config)
                        selectedBand = session.dsp.dspTone.bands.firstIndex(where: \.shapes) ?? 0
                    },
                    onRevert: {
                        opraPreSheetSnapshot?.restore(session: session, selectedBand: &selectedBand)
                        releaseOPRASheetProtection()
                    }
                )
                .onDisappear {
                    releaseOPRASheetProtection()
                }
            }
    }

    private func tonePanel(live: Bool, liveSpectrumActive: Bool) -> some View {
        DashboardNestedSection.panel(
            .tone,
            title: session.dsp.dspTone.sectionTitle,
            systemImage: DashboardSymbol.tone,
            spacing: 12,
            defaultExpanded: false,
            accessory: { toneToggle },
            toolbar: { headerToolbar }
        ) {
            Group {
                if !live {
                    Text("Turn DSP on to shape playback.")
                        .font(.caption)
                        .foregroundStyle(.secondary)
                        .fixedSize(horizontal: false, vertical: true)
                }
                if !session.dspAB.abxBlindActive, session.dspAB.abArmed, session.dspAB.abEffectiveListenIsB {
                    if session.dspAB.dspABPEQSlot == .preset {
                        Text(DSPABCopy.peqCompareBanner(name: session.dspAB.dspABExplainerLabel(.peq)))
                            .font(.caption2)
                            .foregroundStyle(Color.orange)
                            .fixedSize(horizontal: false, vertical: true)
                    } else if session.dspAB.dspABPEQSlot == .bypass {
                        Text(DSPABCopy.curveOffBanner)
                            .font(.caption2)
                            .foregroundStyle(Color.orange)
                            .fixedSize(horizontal: false, vertical: true)
                    }
                }
                profileChip
                plotControlsRow(live: live)
                let matchedTone = session.dsp.matchedDSPToneUserConfig
                DSPToneMagnitudeSketch(
                    curve: session.dsp.dspTone,
                    sampleRate: session.dsp.toneSampleRate,
                    nyquist: session.dsp.toneNyquist,
                    selectedBand: selectedBand,
                    abBypass: (session.dspAB.abEffectiveListenIsB && session.dspAB.dspABPEQSlot == .bypass)
                        || session.dspAB.dspToneABBypass,
                    ghostCurve: session.dsp.lastOPRAGhostCurve
                        ?? ((matchedTone?.sourceKind == "opra" || matchedTone?.sourceKind == "autoeq" || session.dsp.dspTone.hasVoicing)
                            ? matchedTone?.curve
                            : nil),
                    spectrumStore: session.spectrumStore,
                    showLiveSpectrum: liveSpectrumActive,
                    liveSpectrumOpacity: liveSpectrumOpacity,
                    onSelectBand: { selectedBand = $0 },
                    onDragBand: { index, band in
                        selectedBand = index
                        session.setToneBand(index, band)
                    },
                    allowGraphicDrag: editGraphicBands,
                    onDragGraphicNodes: { updates in
                        session.setToneGraphicNodes(updates)
                    }
                )
                .frame(height: 156)
                .opacity(live ? 1 : 0.45)
                if live {
                    trimRow
                    voicingRow
                    dacBumpRow
                    TonePeakCaptionView(session: session)
                    if session.dsp.dspTone.usesConvolution {
                        convolutionSummary
                    } else if session.dsp.dspTone.usesGraphicEQ {
                        graphicSummary
                    } else {
                        bandTable
                    }
                }
            }
            .disabled(!live)
            .animation(nil, value: live)
            .animation(nil, value: session.dsp.dspTone.on)
        }
    }

    var toneToggle: some View {
        DashboardHeaderSwitch(
            isOn: Binding(
                get: { session.dsp.dspTone.on },
                set: { session.setToneOn($0) }
            ),
            help: DSPABCopy.peqToggleHelp,
            title: session.dsp.dspTone.shortBadge
        )
        .disabled(!BitExactChrome.dspControlsLive(
            dspOn: session.dsp.isUpsamplingEnabled,
            diagnosticHold: session.diagnostics.bitExactDiagnosticActive
        ))
    }

    var headerToolbar: some View {
        HStack(alignment: .center, spacing: 10) {
            presetsMenu
            Button("Browse headphones…") {
                let snapshot = OPRASheetSnapshot.capture(session: session, selectedBand: selectedBand)
                opraPreSheetSnapshot = snapshot
                session.dsp.setProtectedConvolutionIDs(
                    DSPConvolutionStore.referencedIDs(live: snapshot.curve, presets: [])
                        .union(snapshot.toneUndoStack.referencedConvolutionIDs)
                )
                opraStore = OPRACatalogStore.shared
            }
            .buttonStyle(.bordered)
            .disabled(!BitExactChrome.dspControlsLive(
                dspOn: session.dsp.isUpsamplingEnabled,
                diagnosticHold: session.diagnostics.bitExactDiagnosticActive
            ))
            .infoHover(
                loc("Search the OPRA headphone EQ catalogue and load a profile into PEQ (runs before upsampling)."),
                title: loc("Browse headphones")
            )
            Button("Flatten") {
                session.flattenTone()
            }
            .buttonStyle(.bordered)
            .disabled(!BitExactChrome.dspControlsLive(
                dspOn: session.dsp.isUpsamplingEnabled,
                diagnosticHold: session.diagnostics.bitExactDiagnosticActive
            ))
            .infoHover(flattenHelp, title: loc("Flatten"))
            let activeSolo = session.dsp.toneSoloBandIndex
            let soloLabel = if let activeSolo {
                activeSolo == selectedBand
                    ? loc("Solo ✓")
                    : loc("Solo B\(activeSolo + 1) ✓")
            } else {
                loc("Solo")
            }
            Button(soloLabel) {
                if activeSolo != nil {
                    session.setToneSoloBand(nil)
                } else {
                    session.setToneSoloBand(selectedBand)
                }
            }
            .buttonStyle(.bordered)
            .tint(activeSolo != nil ? .orange : nil)
            .disabled(!BitExactChrome.dspControlsLive(
                dspOn: session.dsp.isUpsamplingEnabled,
                diagnosticHold: session.diagnostics.bitExactDiagnosticActive
            ) || session.dsp.dspTone.usesGraphicEQ || session.dsp.dspTone.usesConvolution
                || (activeSolo == nil && !session.dsp.dspTone.bands.indices.contains(selectedBand)))
            .infoHover(loc("Hear only the selected band (linked stereo, Source-rate). Other bands mute."), title: loc("Solo"))
        }
    }

    private func plotControlsRow(live: Bool) -> some View {
        let typing = TextEntryFocus.shared.isTyping
        return HStack(alignment: .center, spacing: 8) {
            Button {
                session.undoTone()
            } label: {
                Image(systemName: "arrow.uturn.backward")
            }
            .buttonStyle(.bordered)
            .controlSize(.small)
            .disabled(!live || !session.dsp.toneUndoStack.canUndo)
            .keyboardShortcut(typing ? nil : KeyboardShortcut("z", modifiers: [.command]))
            .infoHover(loc("Undo the last PEQ change (⌘Z, up to 20 steps)."), title: loc("Undo"))
            .accessibilityLabel("Undo")
            Button {
                session.redoTone()
            } label: {
                Image(systemName: "arrow.uturn.forward")
            }
            .buttonStyle(.bordered)
            .controlSize(.small)
            .disabled(!live || !session.dsp.toneUndoStack.canRedo)
            .keyboardShortcut(typing ? nil : KeyboardShortcut("z", modifiers: [.command, .shift]))
            .infoHover(loc("Redo the last undone PEQ change (⇧⌘Z)."), title: loc("Redo"))
            .accessibilityLabel("Redo")
            Button(showLiveSpectrum ? loc("Live ✓") : loc("Live")) {
                showLiveSpectrum.toggle()
            }
            .buttonStyle(.bordered)
            .controlSize(.small)
            .disabled(!live)
            .infoHover(loc("Overlay live Source and post-PEQ spectra with boost/cut diff behind the EQ curve."), title: loc("Live spectrum"))
            if live, showLiveSpectrum {
                Image(systemName: "circle.lefthalf.filled")
                    .font(.caption2)
                    .foregroundStyle(.secondary)
                Slider(value: $liveSpectrumOpacity, in: 0.1...1.0)
                    .controlSize(.small)
                    .frame(width: 72)
                    .infoHover(loc("Adjust live spectrum overlay visibility."), title: loc("Spectrum opacity"))
                    .accessibilityLabel("Live spectrum opacity")
            }
            if live, !session.dsp.dspTone.usesConvolution {
                Picker(
                    "Phase",
                    selection: Binding(
                        get: { session.dsp.dspTone.linearPhase },
                        set: { session.setToneLinearPhase($0) }
                    )
                ) {
                    Text("Min").tag(false)
                    Text("Linear").tag(true)
                }
                .pickerStyle(.segmented)
                .labelsHidden()
                .controlSize(.small)
                .frame(width: 108)
                .disabled(!live)
                .infoHover(
                    loc("Min uses low-latency IIR biquads; Linear synthesises a symmetric zero-phase FIR with constant group delay."),
                    title: loc("PEQ Phase")
                )
            }
            Spacer(minLength: 8)
            if live, showLiveSpectrum {
                liveSpectrumLegend
            }
        }
    }

    @ViewBuilder
    private var liveSpectrumLegend: some View {
        if session.analyser.spectrumEnable.runsFFT {
            let tapInk = SpectrumLegendItem.tap.swatch
            let toneInk = SpectrumLegendItem.tone.swatch
            HStack(spacing: 12) {
                legendSwatch(loc("Source"), color: Color(red: tapInk.r, green: tapInk.g, blue: tapInk.b).opacity(0.7))
                legendSwatch(session.dsp.dspTone.shortBadge, color: Color(red: toneInk.r, green: toneInk.g, blue: toneInk.b).opacity(0.8))
                legendSwatch(loc("+Boost"), color: .green.opacity(0.65))
                legendSwatch(loc("−Cut"), color: .orange.opacity(0.65))
            }
            .font(.caption2)
            .foregroundStyle(.secondary)
        } else {
            HStack(spacing: 8) {
                Text("Turn Analyser on for live Source / PEQ spectrum.")
                    .font(.caption2)
                    .foregroundStyle(.secondary)
                Button("Enable") {
                    session.analyser.setSpectrumEnable(.on)
                }
                .buttonStyle(.link)
                .font(.caption2)
            }
        }
    }

    private func legendSwatch(_ title: String, color: Color) -> some View {
        HStack(spacing: 4) {
            RoundedRectangle(cornerRadius: 1.5)
                .fill(color)
                .frame(width: 10, height: 3)
            Text(title)
        }
    }

    var profileChip: some View {
        let matched = session.dsp.matchedDSPToneUserConfig
        return HStack(spacing: 8) {
            if let matched {
                Text(matched.displayLabelWithKind)
                    .font(.caption.weight(.semibold))
                    .lineLimit(1)
                if let author = matched.author, !author.isEmpty {
                    if !matched.displayLabelWithKind.contains("(\(author))") {
                        Text(author)
                            .font(.caption.weight(.semibold))
                            .foregroundStyle(.primary)
                    }
                    if matched.sourceKind == "opra" {
                        Text("via OPRA")
                            .font(.caption2)
                            .foregroundStyle(.secondary)
                    } else if matched.sourceKind == "autoeq" {
                        Text("via AutoEq")
                            .font(.caption2)
                            .foregroundStyle(.secondary)
                    }
                } else if matched.sourceKind == "import" {
                    Text("Imported")
                        .font(.caption2)
                        .foregroundStyle(.secondary)
                }
                let filterLabel = if session.dsp.dspTone.usesConvolution {
                    loc("Convolution")
                } else if session.dsp.dspTone.usesGraphicEQ {
                    session.dsp.dspTone.linearPhase ? loc("Graphic EQ · Linear") : loc("Graphic EQ")
                } else if session.dsp.dspTone.linearPhase {
                    loc("Linear-phase")
                } else if session.dsp.dspTone.bands.contains(where: { $0.enabled && $0.topology == .analogMatched }) {
                    loc("Analog-matched")
                } else {
                    loc("Cookbook")
                }
                Text(filterLabel)
                    .font(.caption2)
                    .foregroundStyle(.secondary)
                if session.dsp.dspTone.hasVoicing {
                    Text("· Voicing")
                        .font(.caption2)
                        .foregroundStyle(.secondary)
                }
            } else {
                Text("Live \(session.dsp.dspTone.shortBadge)")
                    .font(.caption)
                    .foregroundStyle(.secondary)
            }
            Text(String(format: "Source %.0f", session.dsp.toneSampleRate))
                .font(.caption2.monospacedDigit())
                .foregroundStyle(.secondary)
            Spacer(minLength: 0)
        }
        .accessibilityElement(children: .combine)
    }

    var trimRow: some View {
        VStack(alignment: .leading, spacing: 3) {
            HStack {
                Text("Trim")
                    .font(.caption)
                    .foregroundStyle(.secondary)
                if let bands = bandsPeakCaption {
                    Text(bands)
                        .font(.caption2.monospacedDigit())
                        .foregroundStyle(.secondary)
                }
                Spacer()
                Button("Trim to −peak") {
                    session.trimToneToMinusPeak()
                }
                .buttonStyle(.borderless)
                .font(.caption2)
                .disabled(!session.dsp.dspTone.isShaping)
                .infoHover(loc("Sets Trim to offset the highest EQ boost so the peak stays at 0 dB."), title: loc("Trim to −peak"))
                Text(session.dsp.dspTone.trimCaption)
                    .font(.caption.monospacedDigit())
                    .foregroundStyle(.secondary)
            }
            Slider(
                value: Binding(
                    get: { session.dsp.dspTone.trimDb },
                    set: { session.setToneTrim($0) }
                ),
                in: DSPToneCurve.minTrimDb...DSPToneCurve.maxTrimDb
            )
            .controlSize(.small)
            .infoHover(loc("Preamp gain applied before the EQ bands. Lower it to prevent clipping when boosting, or raise it after cuts."), title: loc("Trim"))
        }
    }

    var voicingRow: some View {
        VStack(alignment: .leading, spacing: 6) {
            HStack {
                Text("Voicing")
                    .font(.caption)
                    .foregroundStyle(.secondary)
                Spacer()
                if session.dsp.dspTone.hasVoicing {
                    Button("Reset voicing") {
                        session.resetToneVoicing()
                    }
                    .buttonStyle(.borderless)
                    .font(.caption2)
                    .infoHover(
                        loc("Zeroes Tilt, Bass, and Treble without modifying the underlying EQ preset."),
                        title: loc("Reset voicing")
                    )
                }
            }
            Grid(alignment: .leading, horizontalSpacing: 8, verticalSpacing: 4) {
                voicingSliderRow(
                    label: loc("Tilt"),
                    value: session.dsp.dspTone.tiltDb,
                    range: DSPToneCurve.minTiltDb...DSPToneCurve.maxTiltDb,
                    step: 0.25,
                    help: loc("Non-destructive 64-bit spectral tilt around 1 kHz layered on top of the active EQ curve (+ brighter, − warmer)."),
                    onChange: { session.setToneTilt($0) }
                )
                voicingSliderRow(
                    label: loc("Bass"),
                    value: session.dsp.dspTone.bassDb,
                    range: DSPToneCurve.minShelfDb...DSPToneCurve.maxShelfDb,
                    step: 0.25,
                    help: loc("Non-destructive 64-bit 105 Hz low shelf layered on top of the active EQ curve to match ear-pad seal and sub-bass preference."),
                    onChange: { session.setToneBass($0) }
                )
                voicingSliderRow(
                    label: loc("Treble"),
                    value: session.dsp.dspTone.trebleDb,
                    range: DSPToneCurve.minShelfDb...DSPToneCurve.maxShelfDb,
                    step: 0.25,
                    help: loc("Non-destructive 64-bit 5 kHz high shelf layered on top of the active EQ curve to fine-tune 3–10 kHz ear-canal brightness."),
                    onChange: { session.setToneTreble($0) }
                )
            }
        }
    }

    private func voicingSliderRow(
        label: String,
        value: Double,
        range: ClosedRange<Double>,
        step: Double,
        help: String,
        onChange: @escaping @MainActor @Sendable (Double) -> Void
    ) -> some View {
        GridRow {
            Text(label)
                .font(.caption2)
                .foregroundStyle(.secondary)
                .frame(width: 44, alignment: .leading)
            Slider(
                value: Binding(get: { value }, set: onChange),
                in: range,
                step: step
            )
            .controlSize(.small)
            .infoHover(help, title: label)
            Text(DSPToneCurve.trimCaption(value))
                .font(.caption2.monospacedDigit())
                .foregroundStyle(.secondary)
                .frame(width: 52, alignment: .trailing)
        }
    }

    var dacBumpRow: some View {
        Toggle(isOn: Binding(
            get: { session.volume.unitVolumeDACBumpEnabled },
            set: { on in session.volume.setUnitVolumeDACBumpEnabled(on) }
        )) {
            Text(session.volume.unitVolumeDACBumpCaption)
                .font(.caption2)
                .foregroundStyle(.secondary)
        }
        .toggleStyle(.checkbox)
        .controlSize(.small)
        .disabled(!DACBumpChrome.toggleEnabled(showsDAC: session.showsDAC))
        .infoHover(DACBumpChrome.help(showsDAC: session.showsDAC), title: UnitVolumeDACBump.title)
        .accessibilityLabel(UnitVolumeDACBump.title)
    }

    var convolutionSummary: some View {
        VStack(alignment: .leading, spacing: 6) {
            Text("Convolution")
                .font(.caption.weight(.semibold))
                .foregroundStyle(.secondary)
            if let meta = session.dsp.dspTone.convolution {
                Text(meta.chipCaption)
                    .font(.caption)
                    .foregroundStyle(.secondary)
                Text(meta.chipSubtitle(sourceRate: session.dsp.toneSampleRate))
                    .font(.caption)
                    .foregroundStyle(.secondary)
                Text("Imported · \(meta.fileName). Exclusive Curve engine — not stacked with PEQ / OPRA / GraphicEQ; applying bands clears this IR.")
                    .font(.caption)
                    .foregroundStyle(.secondary)
                    .fixedSize(horizontal: false, vertical: true)
            }
        }
        .frame(maxWidth: .infinity, alignment: .leading)
        .padding(.vertical, 4)
    }

    var graphicSummary: some View {
        VStack(alignment: .leading, spacing: 6) {
            HStack(spacing: 8) {
                Text("Graphic EQ")
                    .font(.caption.weight(.semibold))
                    .foregroundStyle(.secondary)
                Spacer()
                Toggle("Edit \(session.dsp.dspTone.graphicNodes.count) Bands", isOn: $editGraphicBands)
                    .toggleStyle(.switch)
                    .controlSize(.mini)
                    .font(.caption2)
                    .infoHover(
                        loc("Shows individual sliders for every Graphic EQ band and enables dragging directly on the frequency graph."),
                        title: loc("Edit Graphic EQ Bands")
                    )
            }
            let nodeCount = session.dsp.dspTone.graphicNodes.count
            let graphicSummaryText = if editGraphicBands {
                loc("Drag directly on the graph to shape multiple bands, or adjust individual sliders below. Double-tap a dB value to reset it to 0 dB.")
            } else if session.dsp.dspTone.linearPhase {
                loc("\(nodeCount)-point linear-phase Graphic EQ (every imported point is preserved).")
            } else {
                loc("\(nodeCount)-point minimum-phase Graphic EQ (every imported point is preserved).")
            }
            Text(graphicSummaryText)
                .font(.caption)
                .foregroundStyle(.secondary)
                .fixedSize(horizontal: false, vertical: true)
            if editGraphicBands {
                ScrollView {
                    LazyVStack(alignment: .leading, spacing: 4) {
                        ForEach(Array(session.dsp.dspTone.graphicNodes.enumerated()), id: \.offset) { index, node in
                            HStack(spacing: 8) {
                                Text(Self.formatGraphicHz(node.hz))
                                    .font(.caption2.monospacedDigit())
                                    .foregroundStyle(.secondary)
                                    .frame(width: 56, alignment: .trailing)
                                Slider(
                                    value: Binding(
                                        get: {
                                            session.dsp.dspTone.graphicNodes.indices.contains(index)
                                                ? session.dsp.dspTone.graphicNodes[index].db
                                                : 0
                                        },
                                        set: { session.setToneGraphicNode(index, db: $0) }
                                    ),
                                    in: DSPToneBand.minGainDb...DSPToneBand.maxGainDb
                                )
                                .controlSize(.mini)
                                Text(String(format: "%+.1f dB", node.db))
                                    .font(.caption2.monospacedDigit())
                                    .foregroundStyle(abs(node.db) > 0.05 ? .primary : .secondary)
                                    .frame(width: 54, alignment: .trailing)
                                    .contentShape(Rectangle())
                                    .onTapGesture(count: 2) {
                                        session.setToneGraphicNode(index, db: 0)
                                    }
                                    .help("Double-tap to reset band to 0 dB")
                            }
                        }
                    }
                    .padding(.vertical, 2)
                }
                .frame(maxHeight: 320)
            }
        }
    }

    private static func formatGraphicHz(_ hz: Double) -> String {
        if hz >= 1_000 {
            let khz = hz / 1_000
            if khz.truncatingRemainder(dividingBy: 1) == 0 {
                return String(format: "%.0f kHz", khz)
            }
            return khz < 10
                ? String(format: "%.2f kHz", khz)
                : String(format: "%.1f kHz", khz)
        }
        return hz.truncatingRemainder(dividingBy: 1) == 0
            ? String(format: "%.0f Hz", hz)
            : String(format: "%.1f Hz", hz)
    }

    var bandTable: some View {
        VStack(alignment: .leading, spacing: 8) {
            Text(session.dsp.dspTone.bands.count == DSPToneCurve.defaultSlotCount
                ? "Bands"
                : "Bands · \(session.dsp.dspTone.bands.filter(\.enabled).count)")
                .font(.caption.weight(.semibold))
                .foregroundStyle(.secondary)
            Text("Analog-matched reduces high-frequency cramping near Nyquist. Imported AutoEq curves use standard Cookbook filters unless Topology AnalogMatched is specified.")
                .font(.caption2)
                .foregroundStyle(.secondary)
                .fixedSize(horizontal: false, vertical: true)
            ScrollView {
                LazyVStack(alignment: .leading, spacing: 8) {
                    ForEach(Array(session.dsp.dspTone.bands.enumerated()), id: \.offset) { index, band in
                        DSPToneBandRow(
                            index: index,
                            band: band,
                            nyquist: session.dsp.toneNyquist,
                            selected: selectedBand == index,
                            soloed: session.dsp.toneSoloBandIndex == index,
                            onSelect: { selectedBand = index },
                            onChange: { selectedBand = index; session.setToneBand(index, $0) }
                        )
                        .equatable()
                    }
                }
            }
            .frame(maxHeight: session.dsp.dspTone.bands.count > 10 ? 420 : .infinity)
        }
    }

    private func releaseOPRASheetProtection() {
        let protected = session.dsp.clearProtectedConvolutionIDs()
        guard !protected.isEmpty else { return }
        for id in protected {
            session.releaseConvolutionIfOrphaned(id: id)
        }
    }
}

/// A write failure is not the import sheet.
enum DSPToneSetupCopy {
    static let importFailTitle = loc("Could not import curve")
    static let exportFailTitle = loc("Could not export curve")

    static func exportWriteFailed(fileName: String) -> String {
        loc("Could not write \(fileName).")
    }
}

private struct TonePeakCaptionView: View {
    var session: StreamSession

    var body: some View {
        if let peak = session.dsp.tonePeakCaption.nilIfEmpty {
            Text(peak)
                .font(.caption2.monospacedDigit())
                .foregroundStyle(session.telemetry.dspTonePeak >= 0.99 ? Color.orange : Color.secondary)
        }
    }
}

private extension String {
    var nilIfEmpty: String? {
        isEmpty ? nil : self
    }
}
