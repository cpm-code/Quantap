import AppKit
import Observation
import SwiftUI

struct OutputsPanel: View {
    var session: StreamSession
    @Environment(\.lanController) private var envLAN
    @Environment(\.outputController) private var envOutput

    private var lan: SessionLANController {
        envLAN ?? session.lan
    }

    private var output: SessionOutputController {
        envOutput ?? session.output
    }

    var body: some View {
        DashboardPanel(.outputs, title: DashboardPanelID.outputs.displayName, systemImage: DashboardSymbol.outputs, defaultExpanded: false) {
            VStack(alignment: .leading, spacing: 8) {
                OutputModePicker(session: session)
                if lan.outputMode == .remoteRenderer {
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
                if session.showsDAC {
                    SyncOffsetView(session: session)
                }
                if lan.outputMode != .localDAC {
                    httpStatusChrome
                }
            }
            .dashboardSnap()
            .animation(nil, value: lan.outputMode)
        }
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
        .infoHover("Search for remote renderers on this network.", title: "Find remote renderers")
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
        }
        .infoHover(StreamSession.lanAdapterPickerHelp, title: "Network")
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
                    Text(session.isLANAdapterMissing
                        ? "\(lan.selectedLANAdapterName) is unplugged. Plug the USB dongle (or pick All attached networks), then Find remote renderers."
                        : "No remote renderer yet. Find remote renderers searches the selected network.")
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
                                Text(renderer.name)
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
                    .accessibilityAddTraits(selected ? [.isSelected] : [])
                    .accessibilityLabel(renderer.name)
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
    }

    private var remoteRendererPCMPickers: some View {
        HStack(spacing: 12) {
            QuantapLabeledMenuPicker(
                title: "Max PCM",
                selection: Binding(
                    get: { session.dsp.remoteRendererPCMRateMenuSelection },
                    set: { selection in lan.selectRemoteRendererPCMRateMenu(selection) }
                ),
                help: "Ceiling for this renderer. Auto stays 1× until a max rate is set."
            ) {
                Text("Choose max rate").tag(RemoteRendererPCMRateMenuSelection.choose)
                ForEach(StreamFormat.usbPCMRates, id: \.self) { rate in
                    let title = StreamFormat.rateLabel(for: rate)
                    Text(title).tag(RemoteRendererPCMRateMenuSelection.hertz(Int(rate.rounded())))
                }
            }
            QuantapLabeledMenuPicker(
                title: "Max bits",
                selection: Binding(
                    get: { session.dsp.remoteRendererPCMDepthMenuSelection },
                    set: { selection in lan.selectRemoteRendererPCMDepthMenu(selection) }
                ),
                help: "Ceiling depth for this renderer."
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
            .infoHover("Per renderer. 1× is passthrough; Auto upsamples up to max PCM. PEQ, Equal-Loudness, crossfeed and the limiter still run.", title: "DSP")
            .accessibilityLabel("DSP")
        }
    }

    private var lanMonitorToggle: some View {
        Toggle("Monitor on the Local DAC", isOn: .snapped(
            get: { lan.lanMonitorEnabled },
            set: { lan.setLANMonitorEnabled($0) }
        ))
        .toggleStyle(.checkbox)
        .infoHover("Play the remote stream on the Local DAC too.", title: "Local monitor")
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
        .infoHover(HTTPStreamBody.pickerHelp, title: "HTTP body")
    }

    private var unknownLengthWAVToggle: some View {
        Toggle("Unknown-length WAV", isOn: .snapped(
            get: { lan.httpWAVUnknownLength },
            set: { output.setHTTPWAVUnknownLength($0) }
        ))
        .toggleStyle(.checkbox)
        .disabled(!HTTPBodyFooter.toggleEnabled(body: lan.httpStreamBody))
        .infoHover(
            HTTPBodyFooter.toggleEnabled(body: lan.httpStreamBody)
                ? "Unknown-length header. Use if the renderer stops mid-album at high rates."
                : "WAV only. Raw PCM has no header to mark.",
            title: "Unknown-length WAV"
        )
    }

    private var localDACRow: some View {
        VStack(alignment: .leading, spacing: 4) {
            HStack(alignment: .top, spacing: 12) {
                Picker("Local DAC", selection: Binding.mainActor(
                    get: { @MainActor in session.devices.selectedMonitorID },
                    set: { id in session.devices.setMonitorOutput(id) }
                )) {
                    ForEach(session.devices.listedMonitorDevices) { device in
                        Text(session.volume.monitorPickerLabel(device)).tag(device.id)
                    }
                }
                .pickerStyle(.menu)
                .fixedSize(horizontal: true, vertical: false)
                .infoHover("Local speakers, DAC, or headphones.", title: "Local DAC")
                if session.devices.listedMonitorDevices.isEmpty {
                    Text("No speakers or DAC found")
                        .dashboardSecondaryCaption(color: .orange)
                }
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
        if session.volume.selectedVolumeProfile.isUnknown {
            return "\(session.devices.monitorOutputName) is unmeasured. Volume stays on software until you pick USB. Analog level can spike."
        }
        switch lan.outputMode {
        case .localDAC:
            return nil
        case .localRenderer:
            return "Local renderer takes exclusive control of \(session.devices.monitorOutputName) when started"
        case .remoteRenderer:
            return "\(session.devices.monitorOutputName) monitors the remote stream."
        @unknown default:
            return nil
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
