import AppKit
import Observation
import SwiftUI

struct OutputsPanel: View {
    var session: StreamSession

    private var lan: SessionLANController {
        session.lan
    }

    private var output: SessionOutputController {
        session.output
    }

    var body: some View {
        DashboardPanel(.outputs, title: DashboardPanelID.outputs.displayName, systemImage: DashboardSymbol.outputs, defaultExpanded: false) {
            VStack(alignment: .leading, spacing: 8) {
                OutputModePicker(session: session)
                if lan.outputMode == .remoteRenderer {
                    Divider()
                    remoteRenderersSection
                }
                if session.showsRemoteRendererVolume {
                    RemoteRendererVolumeView(session: session)
                }
                if session.showsDAC {
                    localDACRow
                }
                if lan.outputMode != .localDAC {
                    httpBodyPicker
                }
                Divider()
                dsdSection
                if session.showsDAC {
                    Divider()
                    syncSection
                }
                if lan.outputMode != .localDAC {
                    httpStatusChrome
                }
            }
            .dashboardSnap()
            .animation(nil, value: lan.outputMode)
        }
    }

    private var routingLocked: Bool {
        BitExactChrome.locksInteractiveSettings(session.diagnostics.bitExactDiagnosticActive)
    }

    private var remoteRenderersSection: some View {
        DashboardNestedSection.panel(.remoteRenderers, systemImage: DashboardSymbol.remoteRenderer, spacing: 6, defaultExpanded: false) {
            networkSearchGroup
            remoteRendererList
            lanMonitorToggle
        }
    }

    private var networkSearchGroup: some View {
        ViewThatFits(in: .horizontal) {
            HStack(alignment: .center, spacing: 8) {
                lanAdapterPicker
                findRenderersButton
                Spacer(minLength: 8)
                networkSearchCaption
            }
            VStack(alignment: .leading, spacing: 4) {
                HStack(alignment: .center, spacing: 8) {
                    lanAdapterPicker
                    findRenderersButton
                    Spacer(minLength: 0)
                }
                networkSearchCaption
            }
        }
        .padding(.leading, 8)
        .padding(.trailing, 6)
        .padding(.vertical, 4)
        .overlay(
            RoundedRectangle(cornerRadius: 8)
                .strokeBorder(.separator, lineWidth: 1)
        )
        .accessibilityElement(children: .contain)
        .accessibilityLabel("Network and Find remote renderers")
    }

    private var findRenderersButton: some View {
        Button {
            output.startMonitoring()
        } label: {
            Label("Find remote renderers", systemImage: DashboardSymbol.findRenderers)
        }
        .controlSize(DashboardChrome.headerControlSize)
        .infoHover(
            loc("Search for remote renderers on this network."),
            title: loc("Find remote renderers")
        )
    }

    private var networkSearchCaption: some View {
        Text(RemoteRendererSearchCaption.line(
            adapterName: lan.selectedLANAdapterName,
            missing: session.isLANAdapterMissing,
            pickerLabel: session.lanAdapterPickerItems.first(where: { $0.name == lan.selectedLANAdapterName })?.pickerLabel
        ))
        .dashboardSecondaryCaption(color: session.isLANAdapterMissing ? Color.orange : Color.secondary)
        .accessibilityLabel("Network search status")
    }

    private var lanAdapterPicker: some View {
        HStack(spacing: 6) {
            DashboardIcon(name: networkSearchSymbol, size: 13, color: session.isLANAdapterMissing ? Color.orange : Color.secondary)
            Picker("Network", selection: Binding(
                get: { lan.selectedLANAdapterName },
                set: { name in lan.setLANAdapter(name) }
            )) {
                Label("All attached networks", systemImage: DashboardSymbol.network).tag("")
                ForEach(session.lanAdapterPickerItems) { nic in
                    Label(nic.pickerLabel, systemImage: nic.systemImage).tag(nic.name)
                }
                if session.isLANAdapterMissing {
                    Label(
                        "\(lan.selectedLANAdapterName) (unplugged)",
                        systemImage: DashboardSymbol.network(
                            adapterImage: LANAddress.systemImage(bsd: lan.selectedLANAdapterName),
                            missing: true
                        )
                    )
                    .tag(lan.selectedLANAdapterName)
                }
            }
            .labelsHidden()
            .frame(maxWidth: 280, alignment: .leading)
            .controlSize(DashboardChrome.headerControlSize)
            .disabled(routingLocked)
        }
        .infoHover(StreamSession.lanAdapterPickerHelp, title: loc("Network"))
        .accessibilityElement(children: .combine)
        .accessibilityLabel("Network")
    }

    @ViewBuilder
    private var httpStatusChrome: some View {
        let preferHops = OutputsHTTPStatus.preferHopCards(
            showsHTTPOut: session.showsHTTPOut,
            showsHTTPIn: session.showsHTTPIn,
            httpOutCollapsed: session.hopCards.isHopCardLayoutCollapsed(.httpTx),
            httpInCollapsed: session.hopCards.isHopCardLayoutCollapsed(.httpRx)
        )
        if preferHops {
            EmptyView()
        } else if let idleReason = OutputsHTTPStatus.idleLine(
            idle: output.httpSinkIdle,
            reason: output.httpSinkIdleReason
        ) {
            Text(idleReason)
                .dashboardSecondaryCaption(color: .orange)
                .lineLimit(1)
                .frame(maxWidth: .infinity, minHeight: DashboardReserve.captionLineMinHeight, alignment: .leading)
        }
    }

    private var remoteRendererList: some View {
        VStack(alignment: .leading, spacing: 2) {
            if session.remoteRenderers.isEmpty {
                HStack(alignment: .center, spacing: 8) {
                    DashboardIcon(name: DashboardSymbol.remoteRenderer, size: 16, color: Color.secondary.opacity(0.45))
                    Text(RemoteRendererSearchCaption.emptyList)
                        .dashboardSecondaryCaption()
                }
                .padding(.vertical, 2)
            } else {
                ForEach(session.remoteRenderers) { renderer in
                    let selected = lan.selectedRenderer?.id == renderer.id
                    let detail = RemoteRendererRowDetail.line(
                        selected: selected,
                        capsSummary: selected ? session.dsp.remoteCapsSummary : "",
                        profileSummary: selected ? nil : lan.rendererProfileSummary(for: renderer)
                    )
                    let host = renderer.location.host ?? renderer.location.absoluteString
                    Button {
                        lan.selectRenderer(renderer)
                    } label: {
                        HStack(alignment: .center, spacing: 8) {
                            DashboardIcon(
                                name: DashboardSymbol.remoteRenderer,
                                size: 16,
                                color: selected ? Color.accentColor : Color.secondary
                            )
                            VStack(alignment: .leading, spacing: 1) {
                                Text(OutputSinkChrome.remoteRendererRowName(renderer.name))
                                    .foregroundStyle(.primary)
                                Text(RemoteRendererRowDetail.subtitle(host: host, detail: detail))
                                    .font(.caption)
                                    .foregroundStyle(.secondary)
                                    .lineLimit(2)
                            }
                            Spacer(minLength: 8)
                            if selected {
                                DashboardIcon(name: DashboardSymbol.selected, size: 14, color: Color.accentColor)
                            }
                            DashboardCapsuleBadge(text: "Remote", color: .teal, fillOpacity: 0.2)
                        }
                        .padding(.horizontal, 8)
                        .padding(.vertical, 4)
                        .background(
                            RoundedRectangle(cornerRadius: 6)
                                .fill(selected ? Color.accentColor.opacity(0.16) : Color.clear)
                        )
                        .contentShape(Rectangle())
                    }
                    .buttonStyle(.plain)
                    .disabled(routingLocked)
                    .accessibilityAddTraits(selected ? [.isSelected] : [])
                    .accessibilityLabel(OutputSinkChrome.remoteRendererRowName(renderer.name))
                    .accessibilityValue(RemoteRendererRowDetail.subtitle(host: host, detail: detail))
                    if selected {
                        remoteRendererProfile
                    }
                }
            }
        }
    }

    private var remoteRendererProfile: some View {
        VStack(alignment: .leading, spacing: 4) {
            Text("Remote renderer profile")
                .font(.caption.weight(.semibold))
                .foregroundStyle(.secondary)
            ViewThatFits(in: .horizontal) {
                HStack(alignment: .center, spacing: 12) {
                    remoteRendererPCMPickers
                    remoteRendererDSPPicker
                }
                VStack(alignment: .leading, spacing: 4) {
                    remoteRendererPCMPickers
                    remoteRendererDSPPicker
                }
            }
        }
        .padding(.leading, 28)
        .padding(.trailing, 8)
        .padding(.bottom, 4)
        .disabled(routingLocked)
    }

    private var remoteRendererPCMPickers: some View {
        HStack(spacing: 12) {
            QuantapLabeledMenuPicker(
                title: loc("Max PCM"),
                selection: Binding(
                    get: { session.dsp.remoteRendererPCMRateMenuSelection },
                    set: { selection in lan.selectRemoteRendererPCMRateMenu(selection) }
                ),
                help: loc("Ceiling for this renderer. Auto stays 1× until a max rate is set.")
            ) {
                Text("Choose max rate").tag(RemoteRendererPCMRateMenuSelection.choose)
                ForEach(StreamFormat.usbPCMRates, id: \.self) { rate in
                    let title = StreamFormat.rateLabel(for: rate)
                    Text(title).tag(RemoteRendererPCMRateMenuSelection.hertz(Int(rate.rounded())))
                }
            }
            QuantapLabeledMenuPicker(
                title: loc("Max bits"),
                selection: Binding(
                    get: { session.dsp.remoteRendererPCMDepthMenuSelection },
                    set: { selection in lan.selectRemoteRendererPCMDepthMenu(selection) }
                ),
                help: loc("Ceiling depth for this renderer.")
            ) {
                Text("Choose depth").tag(RemoteRendererPCMDepthMenuSelection.choose)
                ForEach(RemoteRendererPCMDepthMenuSelection.legalBits, id: \.self) { bits in
                    Text("\(bits)-bit").tag(RemoteRendererPCMDepthMenuSelection.bits(bits))
                }
            }
        }
        .controlSize(.small)
    }

    private var remoteRendererDSPPicker: some View {
        HStack(spacing: 6) {
            Text("DSP")
                .font(.caption)
                .foregroundStyle(.secondary)
            Picker("DSP", selection: Binding(
                get: { session.dsp.remoteRendererDSPMenuSelection },
                set: { selection in session.setRemoteRendererDSPMenu(selection) }
            )) {
                Text("Off").tag(DSPRemoteRendererMenuSelection.off)
                Text("Auto").tag(DSPRemoteRendererMenuSelection.mode(.auto))
                Text("1×").tag(DSPRemoteRendererMenuSelection.mode(.times1))
                ForEach(DSPLive.allowedMultipliers, id: \.self) { multiplier in
                    Text("\(multiplier)×").tag(DSPRemoteRendererMenuSelection.mode(DSPMultiplierMode.clamped(multiplier)))
                }
            }
            .pickerStyle(.segmented)
            .labelsHidden()
            .controlSize(.small)
            .infoHover(
                loc("Per renderer. 1× keeps the source rate; Auto upsamples up to Max PCM. PEQ, Loudness, Crossfeed, and the limiter still apply."),
                title: "DSP"
            )
            .accessibilityLabel("DSP")
        }
    }

    private var lanMonitorToggle: some View {
        Toggle("Monitor on the Local DAC", isOn: .snapped(
            get: { lan.lanMonitorEnabled },
            set: { lan.setLANMonitorEnabled($0) }
        ))
        .toggleStyle(.checkbox)
        .disabled(routingLocked)
        .infoHover(OutputSinkChrome.localMonitorToggleHelp(session.outputSinkFacts), title: loc("Local monitor"))
    }

    private var httpBodyPicker: some View {
        VStack(alignment: .leading, spacing: 4) {
            ViewThatFits(in: .horizontal) {
                HStack(alignment: .center, spacing: 12) {
                    httpBodySegmentedPicker
                    unknownLengthWAVToggle
                    Spacer(minLength: 0)
                }
                VStack(alignment: .leading, spacing: 4) {
                    httpBodySegmentedPicker
                    unknownLengthWAVToggle
                }
            }
            Text(HTTPBodyFooter.caption(body: lan.httpStreamBody, unknownLength: lan.httpWAVUnknownLength))
                .dashboardSecondaryCaption()
                .lineLimit(1)
                .frame(maxWidth: .infinity, minHeight: DashboardReserve.captionLineMinHeight, alignment: .leading)
        }
    }

    private var httpBodySegmentedPicker: some View {
        Picker("HTTP body", selection: .snapped(
            get: { lan.httpStreamBody },
            set: { output.setHTTPStreamBody($0) }
        )) {
            ForEach(HTTPStreamBody.allCases) { body in
                Text(body.pickerLabel).tag(body)
            }
        }
        .pickerStyle(.segmented)
        .disabled(routingLocked)
        .infoHover(HTTPStreamBody.pickerHelp, title: loc("HTTP body"))
    }

    private var unknownLengthWAVToggle: some View {
        Toggle("Unknown-length WAV", isOn: .snapped(
            get: { lan.httpWAVUnknownLength },
            set: { output.setHTTPWAVUnknownLength($0) }
        ))
        .toggleStyle(.checkbox)
        .disabled(routingLocked || !HTTPBodyFooter.toggleEnabled(body: lan.httpStreamBody))
        .infoHover(
            HTTPBodyFooter.toggleEnabled(body: lan.httpStreamBody)
                ? loc("Unknown-length header. Use if the renderer stops mid-album at high rates.")
                : loc("WAV only. Raw PCM has no header to mark."),
            title: loc("Unknown-length WAV")
        )
    }

    private var localDACRow: some View {
        VStack(alignment: .leading, spacing: 4) {
            HStack(alignment: .top, spacing: 12) {
                Picker(LocalMonitorChrome.pickerTitle(remoteMode: session.outputSinkFacts.remoteMode, usesLocalDAC: session.showsDAC), selection: Binding.mainActor(
                    get: { @MainActor in session.devices.selectedMonitorID },
                    set: { id in session.devices.setMonitorOutput(id) }
                )) {
                    if let placeholder = DevicePickerChrome.monitorPlaceholder(
                        listedEmpty: session.devices.listedMonitorDevices.isEmpty,
                        selectedID: session.devices.selectedMonitorID,
                        remoteMonitor: session.outputSinkFacts.remoteMode && session.showsDAC
                    ) {
                        Text(placeholder).tag(AudioObjectID(0))
                    }
                    ForEach(session.devices.listedMonitorDevices) { device in
                        Text(DevicePickerChrome.listedMonitorLabel(
                            pickerLabel: device.pickerLabel,
                            deviceName: device.name,
                            unmeasured: device.volumeProfile.isUnknown
                        )).tag(device.id)
                    }
                    if DevicePickerChrome.keepsUnlistedSelection(
                        selectedID: session.devices.selectedMonitorID,
                        listedIDs: session.devices.listedMonitorDevices.map(\.id)
                    ) {
                        Text(OutputSinkChrome.displayName(session.devices.monitorOutputName)).tag(session.devices.selectedMonitorID)
                    }
                }
                .pickerStyle(.menu)
                .fixedSize(horizontal: true, vertical: false)
                .disabled(routingLocked)
                .infoHover(
                    LocalMonitorChrome.pickerHelp(remoteMode: session.outputSinkFacts.remoteMode, usesLocalDAC: session.showsDAC),
                    title: LocalMonitorChrome.pickerTitle(remoteMode: session.outputSinkFacts.remoteMode, usesLocalDAC: session.showsDAC)
                )
                LocalDACVolumeView(session: session)
                    .frame(maxWidth: .infinity, alignment: .leading)
            }
            if let caption = localDACCaption {
                Text(caption)
                    .font(.caption)
                    .foregroundStyle(.secondary)
            }
            if !session.devices.usbChainText.isEmpty {
                Text(session.devices.usbChainText)
                    .font(.system(.caption, design: .monospaced))
                    .foregroundStyle(.secondary)
                    .frame(maxWidth: .infinity, alignment: .leading)
                    .fixedSize(horizontal: false, vertical: true)
                    .infoHover(session.devices.usbChainWarning, title: "USB")
            }
        }
    }

    private var localDACCaption: String? {
        OutputSinkChrome.localMonitorCaption(
            facts: session.outputSinkFacts,
            volumeUnknown: session.volume.selectedVolumeProfile.isUnknown
        )
    }

    @ViewBuilder
    private var dsdSectionAccessory: some View {
        if lan.outputMode == .localDAC, session.isCurrentDACDoPEnabled {
            Text("DoP On")
                .font(.caption2.weight(.medium))
                .foregroundStyle(Color.green)
        } else {
            let lp = session.dsp.dsdPCMLowPass
            let gain = session.dsp.dsdPCMGain
            let phase = session.dsp.dsdPCMFilterPhase
            let parts = [
                lp != .auto ? lp.shortLabel : nil,
                phase != .linear ? phase.shortLabel : nil,
                gain != .db0 ? gain.shortLabel : nil,
            ].compactMap(\.self)
            let summary = parts.isEmpty ? loc("PCM · Auto") : "PCM · \(parts.joined(separator: " · "))"
            Text(summary)
                .font(.caption2.weight(.medium))
                .foregroundStyle(.secondary)
        }
    }

    private var dsdSection: some View {
        DashboardNestedSection.panel(
            .outputsDoP,
            systemImage: "opticaldisc",
            spacing: 8,
            defaultExpanded: false,
            accessory: { dsdSectionAccessory },
            toolbar: { EmptyView() }
        ) {
            if lan.outputMode == .localDAC {
                Toggle("Enable DoP 1.1 for this DAC", isOn: Binding(
                    get: { session.isCurrentDACDoPEnabled },
                    set: { session.setCurrentDACDoPEnabled($0) }
                ))
                .toggleStyle(.checkbox)
                .controlSize(.small)
                .disabled(routingLocked || session.selectedMonitorUIDString == nil)
                .infoHover(
                    loc("Sends bit-exact DSD64/128/256 over PCM when DSP is off. Bypasses DSP and software volume (hardware DAC volume still works). Enable only for DoP-capable DACs."),
                    title: loc("DoP (DSD over PCM)")
                )
                Text("Bit-exact DSD64/128/256 over PCM when DSP is off. Stored per DAC.")
                    .dashboardSecondaryCaption()
                Divider()
            }
            HStack(alignment: .firstTextBaseline) {
                Text("DSD → PCM")
                    .font(.caption.weight(.semibold))
                    .foregroundStyle(.secondary)
                Spacer()
                Text("When converting to PCM")
                    .font(.caption2)
                    .foregroundStyle(.secondary)
            }
            HStack(spacing: 12) {
                Text("Low-Pass")
                    .font(.caption)
                    .foregroundStyle(.secondary)
                    .frame(width: 60, alignment: .leading)
                Picker(
                    "Low-Pass",
                    selection: Binding(
                        get: { session.dsp.dsdPCMLowPass },
                        set: { session.setDSDPCMLowPass($0) }
                    )
                ) {
                    ForEach(DSDPCMLowPass.allCases) { option in
                        Text(option.shortLabel).tag(option)
                    }
                }
                .pickerStyle(.segmented)
                .labelsHidden()
                .controlSize(.small)
                .disabled(routingLocked)
            }
            HStack(spacing: 12) {
                Text("Phase")
                    .font(.caption)
                    .foregroundStyle(.secondary)
                    .frame(width: 60, alignment: .leading)
                Picker(
                    "Phase",
                    selection: Binding(
                        get: { session.dsp.dsdPCMFilterPhase },
                        set: { session.setDSDPCMFilterPhase($0) }
                    )
                ) {
                    ForEach(DSDPCMFilterPhase.allCases) { option in
                        Text(option.shortLabel).tag(option)
                    }
                }
                .pickerStyle(.segmented)
                .labelsHidden()
                .controlSize(.small)
                .disabled(routingLocked)
                .infoHover(
                    loc("Linear preserves phase symmetry across the band; Min removes pre-ringing on transients."),
                    title: loc("DSD → PCM Filter Phase")
                )
            }
            HStack(spacing: 12) {
                Text("Gain")
                    .font(.caption)
                    .foregroundStyle(.secondary)
                    .frame(width: 60, alignment: .leading)
                Picker(
                    "Gain",
                    selection: Binding(
                        get: { session.dsp.dsdPCMGain },
                        set: { session.setDSDPCMGain($0) }
                    )
                ) {
                    ForEach(DSDPCMGain.allCases) { option in
                        Text(option.shortLabel).tag(option)
                    }
                }
                .pickerStyle(.segmented)
                .labelsHidden()
                .controlSize(.small)
                .disabled(routingLocked)
            }
        }
    }

    private var syncSection: some View {
        let offsetMs = session.telemetry.syncOffsetMs
        let isZero = abs(offsetMs) < 0.5
        return DashboardNestedSection.panel(
            .outputsSync,
            systemImage: "clock.arrow.2.circlepath",
            spacing: 6,
            defaultExpanded: false,
            accessory: {
                Text(isZero ? "0 ms" : "+\(Int(offsetMs.rounded())) ms")
                    .font(.caption2.weight(.medium).monospacedDigit())
                    .foregroundStyle(isZero ? Color.secondary : Color.accentColor)
            },
            toolbar: {
                Button("Match Source") { session.output.matchMusicTiming() }
                    .buttonStyle(.bordered)
                    .controlSize(.mini)
                    .disabled(isZero || routingLocked)
                    .infoHover(loc("Resets the sync offset to 0 ms."), title: loc("Match Source"))
            }
        ) {
            SyncOffsetView(session: session)
        }
    }

    private var networkSearchSymbol: String {
        if lan.selectedLANAdapterName.isEmpty {
            return DashboardSymbol.network
        }
        let image = session.lanAdapterPickerItems
            .first(where: { $0.name == lan.selectedLANAdapterName })?
            .systemImage
            ?? LANAddress.systemImage(bsd: lan.selectedLANAdapterName)
        return DashboardSymbol.network(adapterImage: image, missing: session.isLANAdapterMissing)
    }
}
