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
        DashboardNestedSection.panel(.remoteRenderers, systemImage: DashboardSymbol.remoteRenderer, spacing: 8, defaultExpanded: false) {
            networkSearchGroup
            if lan.outputMode == .remoteRenderer {
                HStack(alignment: .firstTextBaseline, spacing: 8) {
                    DashboardIcon(
                        name: networkSearchSymbol,
                        size: 12,
                        color: session.isLANAdapterMissing ? Color.orange : Color.secondary
                    )
                    Text(lan.selectedLANAdapterName.isEmpty
                        ? "Searching all attached networks."
                        : session.isLANAdapterMissing
                        ? "\(lan.selectedLANAdapterName) is unplugged."
                        : "Searching \(session.lanAdapterPickerItems.first(where: { $0.name == lan.selectedLANAdapterName })?.pickerLabel ?? lan.selectedLANAdapterName).")
                        .dashboardSecondaryCaption()
                }
                remoteRendererList
                lanMonitorToggle
            }
        }
    }

    private var networkSearchGroup: some View {
        HStack(alignment: .center, spacing: 8) {
            lanAdapterPicker
            Button {
                output.startMonitoring()
            } label: {
                Label("Find remote renderers", systemImage: DashboardSymbol.findRenderers)
            }
            .controlSize(DashboardChrome.headerControlSize)
            .infoHover("Search for remote renderers on this network.", title: "Find remote renderers")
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
            .fixedSize(horizontal: true, vertical: false)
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
                HStack(alignment: .top, spacing: 10) {
                    DashboardIcon(name: DashboardSymbol.remoteRenderer, size: 18, color: Color.secondary.opacity(0.45))
                    Text(session.isLANAdapterMissing
                        ? "\(lan.selectedLANAdapterName) is unplugged. Plug the USB dongle (or pick All attached networks), then Find remote renderers."
                        : "No remote renderer yet. Find remote renderers searches the selected network.")
                        .dashboardSecondaryCaption()
                }
                .padding(.vertical, 6)
            } else {
                ForEach(session.remoteRenderers) { renderer in
                    let selected = lan.selectedRenderer?.id == renderer.id
                    let detail = RemoteRendererRowDetail.line(
                        selected: selected,
                        capsSummary: selected ? session.dsp.remoteCapsSummary : "",
                        profileSummary: selected ? nil : lan.rendererProfileSummary(for: renderer)
                    )
                    Button {
                        lan.selectRenderer(renderer)
                    } label: {
                        HStack(alignment: .center, spacing: 10) {
                            DashboardIcon(
                                name: DashboardSymbol.remoteRenderer,
                                size: 16,
                                color: selected ? Color.accentColor : Color.secondary
                            )
                            VStack(alignment: .leading, spacing: 2) {
                                Text(renderer.name)
                                    .foregroundStyle(.primary)
                                Text(renderer.location.host ?? renderer.location.absoluteString)
                                    .font(.caption)
                                    .foregroundStyle(.secondary)
                                Text(detail ?? " ")
                                    .font(.caption)
                                    .foregroundStyle(.secondary)
                                    .lineLimit(1)
                                    .frame(minHeight: DashboardReserve.captionLineMinHeight, alignment: .leading)
                                    .opacity(detail == nil ? 0 : 1)
                                    .accessibilityHidden(detail == nil)
                            }
                            Spacer()
                            if selected {
                                DashboardIcon(name: DashboardSymbol.selected, size: 14, color: Color.accentColor)
                            }
                            DashboardCapsuleBadge(text: "Remote", color: .teal, fillOpacity: 0.2)
                        }
                        .padding(.horizontal, 8)
                        .padding(.vertical, 6)
                        .background(
                            RoundedRectangle(cornerRadius: 6)
                                .fill(selected ? Color.accentColor.opacity(0.16) : Color.clear)
                        )
                        .contentShape(Rectangle())
                    }
                    .buttonStyle(.plain)
                    .accessibilityAddTraits(selected ? [.isSelected] : [])
                    if selected {
                        remoteRendererProfile
                    }
                }
            }
        }
    }

    private var remoteRendererProfile: some View {
        VStack(alignment: .leading, spacing: 6) {
            Label("Remote renderer profile", systemImage: DashboardSymbol.remoteRenderer)
                .font(.caption.weight(.semibold))
                .foregroundStyle(.secondary)
                .labelStyle(.titleAndIcon)
            HStack(spacing: 12) {
                Picker("Max PCM", selection: Binding(
                    get: { session.dsp.remoteRendererPCMRateMenuSelection },
                    set: { selection in lan.selectRemoteRendererPCMRateMenu(selection) }
                )) {
                    Text("Choose max rate").tag(RemoteRendererPCMRateMenuSelection.choose)
                    ForEach(StreamFormat.usbPCMRates, id: \.self) { rate in
                        let title = StreamFormat.rateLabel(for: rate)
                        Text(title).tag(RemoteRendererPCMRateMenuSelection.hertz(Int(rate.rounded())))
                    }
                }
                .pickerStyle(.menu)
                .frame(maxWidth: 200, alignment: .leading)
                Picker("Max bits", selection: Binding(
                    get: { session.dsp.remoteRendererPCMDepthMenuSelection },
                    set: { selection in lan.selectRemoteRendererPCMDepthMenu(selection) }
                )) {
                    Text("Choose depth").tag(RemoteRendererPCMDepthMenuSelection.choose)
                    ForEach(RemoteRendererPCMDepthMenuSelection.legalBits, id: \.self) { bits in
                        Text("\(bits)-bit").tag(RemoteRendererPCMDepthMenuSelection.bits(bits))
                    }
                }
                .pickerStyle(.menu)
                .frame(maxWidth: 140, alignment: .leading)
            }
            Picker("DSP", selection: Binding(
                get: { session.dsp.remoteRendererDSPMenuSelection },
                set: { selection in session.setRemoteRendererDSPMenu(selection) }
            )) {
                Text("Off").tag(DSPRemoteRendererMenuSelection.off)
                Text("Auto").tag(DSPRemoteRendererMenuSelection.mode(.auto))
                Text("1×").tag(DSPRemoteRendererMenuSelection.mode(.times1))
                ForEach(DSPLive.allowedMultipliers, id: \.self) { m in
                    Text("\(m)×").tag(DSPRemoteRendererMenuSelection.mode(DSPMultiplierMode.clamped(m)))
                }
            }
            .pickerStyle(.segmented)
            .infoHover("Per renderer. 1× is passthrough; Auto upsamples up to max PCM. PEQ, Equal-Loudness, crossfeed and the limiter still run.", title: "DSP")
        }
        .padding(.horizontal, 8)
        .padding(.bottom, 6)
    }

    private var lanMonitorToggle: some View {
        VStack(alignment: .leading, spacing: 4) {
            Toggle("Monitor on the Local DAC", isOn: .snapped(
                get: { lan.lanMonitorEnabled },
                set: { lan.setLANMonitorEnabled($0) }
            ))
            .toggleStyle(.checkbox)
            .infoHover("Play the remote stream on the Local DAC too.", title: "Local monitor")
        }
    }

    private var httpBodyPicker: some View {
        VStack(alignment: .leading, spacing: 4) {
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
            Text(HTTPBodyFooter.caption(body: lan.httpStreamBody, unknownLength: lan.httpWAVUnknownLength))
                .dashboardSecondaryCaption()
                .lineLimit(1)
                .frame(maxWidth: .infinity, minHeight: DashboardReserve.captionLineMinHeight, alignment: .leading)
        }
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
