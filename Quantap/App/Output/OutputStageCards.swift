import SwiftUI

extension StageStatusView {
    var dacPhysicalBitsPicker: some View {
        let choices = session.dacWirePickerChoices
        let advertised = session.dacAdvertisedBitDepths
        let packed = session.packedPipeBits
        let input = DACPhysicalDepth.following(packed, advertised: advertised)
        let wireTitle = OutputRouter.chainDepthTitle(Int32(quantapChainDepthWire))
        let wireHelp = OutputRouter.chainDepthHelp(
            Int32(quantapChainDepthWire),
            detail: "Auto follows the DAC input: 16 or 24, or 32 when DSP emits 32. A numbered width stays put."
        )
        return stageMetricRow(title: "Wire", help: wireHelp, accessibilityTitle: wireTitle) {
            WireBitSegments(
                selection: session.dacWirePickerSelection,
                followed: session.dacWireFollowsInput ? input : nil,
                choices: choices,
                label: { bits in
                    DACPhysicalDepth.pickerLabel(
                        bits,
                        followed: session.dacWireFollowsInput ? input : nil
                    )
                },
                isFollow: DACPhysicalDepth.isFollow,
                enabled: { DACPhysicalDepth.isEnabled($0, advertised: advertised, packedBits: packed) },
                onSelect: { bits in
                    session.volume.setDACPhysicalBits(bits)
                }
            )
        }
    }

    var httpOutCard: some View {
        StageCardScope { self.httpOutCardBody }
    }

    private var httpOutCardBody: some View {
        httpHopCard(
            title: "HTTP→",
            symbol: DashboardSymbol.httpOut,
            status: httpOutStatus,
            statusColor: httpOutColor,
            inHandoff: session.processHandoff,
            inID: .httpOutIn,
            outHelp: "Same PCM as the previous stage. Same rate — no SRC.",
            outID: .httpOutOut,
            rows: [
                StageCardRow("GET", httpOutGetRow),
                StageCardRow("TX", live: { session.lan.streamURL == nil ? "—" : session.httpTxRateLabel }),
                StageCardRow("Renderer", OutputSinkChrome.httpOutRendererRow(session.outputSinkFacts)),
                StageCardRow("Caps", session.dsp.remoteCapsSummary),
                StageCardRow("MIME", session.httpContentType),
                StageCardRow("Path", session.output.httpSinkIdle ? session.output.httpSinkIdleReason : httpGetPath),
            ] + (session.showsRemoteRendererVolume
                ? [StageCardRow("Volume", live: { session.volume.remoteRendererVolumeRow })]
                : []),
            meterKind: .httpTx
        )
    }

    var httpInCard: some View {
        StageCardScope { self.httpInCardBody }
    }

    private var httpInCardBody: some View {
        httpHopCard(
            title: "HTTP←",
            symbol: DashboardSymbol.httpIn,
            status: httpInStatus,
            statusColor: httpInColor,
            inHandoff: StageHandoff(
                width: session.processHandoff.width,
                rate: nil,
                help: "Same PCM as the previous stage."
            ),
            inID: .httpInIn,
            outHelp: "Same PCM as the previous stage. Same rate — no SRC.",
            outID: .httpInOut,
            rows: [
                StageCardRow("SOAP", session.lan.dmrState.chromeSOAPRow()),
                StageCardRow("RX", live: { session.httpRxRateLabel }),
                StageCardRow("Renderer", OutputSinkChrome.httpInRendererRow(session.outputSinkFacts)),
                StageCardRow("URI", httpInURIRow),
            ],
            meterKind: .httpRx
        )
    }

    private func httpHopCard(
        title: String,
        symbol: String,
        status: String,
        statusColor: Color,
        inHandoff: StageHandoff,
        inID: HopLaneID,
        outHelp: String,
        outID: HopLaneID,
        rows: [StageCardRow],
        meterKind: LiveMeterHop
    ) -> some View {
        StageCard(
            title: title,
            systemImage: symbol,
            status: status,
            statusColor: statusColor,
            format: session.lan.dlnaFormat,
            hopLanes: [
                HopLane.ingest(inHandoff, id: inID, showRate: false),
                HopLane.given(
                    StageHandoff(width: session.processHandoff.width, rate: nil, help: outHelp),
                    id: outID,
                    showRate: false
                ),
            ],
            liveRows: rows,
            extraBadge: nil,
            extraBadgeColor: .blue,
            extraBadgeHelp: nil,
            meter: stageMeter(meterKind),
            metersOn: session.hopCards.isStageMeterEnabled(meterKind),
            onToggleMeters: { session.hopCards.toggleStageMeter(meterKind) },
            meterDot: stageMeterDot(meterKind),
            collapsed: HopCardSlot(rawValue: meterKind.rawValue)
                .map { session.hopCards.isHopCardLayoutCollapsed($0) } ?? false,
            onToggleCollapsed: {
                guard let slot = HopCardSlot(rawValue: meterKind.rawValue) else { return }
                session.hopCards.toggleHopCardCollapsed(slot)
            }
        )
    }

    var dacCard: some View {
        StageCardScope { self.dacCardBody }
    }

    private var dacCardBody: some View {
        let silence = MixHuntChrome.silencePaint(session.telemetry.sourceToSinkSilence, card: Int32(quantapSilenceCardDAC))
        let dacHeader = DACCardChrome.paint(
            silence: silence,
            exclusive: session.devices.dacExclusive,
            live: session.devices.localDACLive
        )
        let peq = session.volume.volumePEQCapChrome
        let volumeHelp = OutputRouter.chainDepthLine(Int32(quantapChainDepthVolume))
        return StageCard(
            title: "DAC",
            systemImage: DashboardSymbol.dac,
            status: dacHeader.status,
            statusColor: dacHeader.color,
            statusHelp: dacHeader.help,
            format: session.dacCardFormat,
            hopLanes: [
                HopLane(
                    id: .dacPacked,
                    caption: "Packed",
                    width: session.processHandoff.width.significantBitsLabel,
                    rate: session.analyser.dacLaneRate(session.dacPackedSampleRate),
                    color: HopWordChrome.color(session.processHandoff.width),
                    help: session.processHandoff.help
                ),
                HopLane(
                    id: .dacAUHAL,
                    caption: "AUHAL",
                    width: session.dacAUHALWidth.significantBitsLabel,
                    rate: session.analyser.dacLaneRate(session.dacAUHALSampleRate),
                    color: HopWordChrome.color(session.dacAUHALWidth),
                    help: session.dacAUHALHopHelp
                ),
                HopLane(
                    id: .dacDevice,
                    caption: "Device",
                    width: session.devices.dacPhysicalWidth.cardLabel,
                    color: HopWordChrome.color(session.devices.dacPhysicalWidth),
                    help: (session.volume.usesHardwareVolume
                        ? "\(OutputRouter.chainDepthLine(Int32(quantapChainDepthWire))) Device alt-setting — USB wire width, not packed egress."
                        : "\(OutputRouter.chainDepthLine(Int32(quantapChainDepthWire))) Integer AUHAL when HAL accepts it.")
                        + " Read back from the DAC\(session.devices.dacPhysicalAlignedHigh ? ", aligned high" : "")."
                ),
            ],
            liveRows: {
                var rows: [StageCardRow] = [
                    StageCardRow("Device", OutputSinkChrome.displayName(session.devices.monitorOutputName)),
                    StageCardRow("Caps", session.dsp.dacCapsSummary),
                    StageCardRow("Volume", live: { session.volume.dacVolumeRow }),
                ]
                let uac = session.devices.dacCardUACRow
                if !uac.isEmpty {
                    rows.append(StageCardRow("UAC", uac))
                }
                if session.devices.dacHasDriftText {
                    rows.append(StageCardRow("Drift", live: { session.devices.dacCardDriftText }))
                }
                if session.devices.dacHasBufferText {
                    rows.append(StageCardRow("Buf", live: { session.devices.dacCardBufferText }))
                }
                return rows
            }(),
            rowHelps: [
                "Caps": session.dsp.dacCapsHelp,
                "Volume": VolumeRowChrome.rowHelp(
                    base: volumeHelp,
                    note: VolumeRowChrome.volumeNote(
                        capNote: peq.note,
                        boostDecibels: session.volume.dacVolumeBoostDecibels,
                        breakdown: session.volume.dacVolumeBoostBreakdown
                    )
                ),
            ].merging(session.devices.dacCardRowHelps) { $1 },
            rowAccentSuffixes: VolumeRowChrome.decibelAccent(
                atPEQCap: !peq.note.isEmpty,
                decibels: session.volume.dacVolumeDecibelText,
                boost: session.volume.dacVolumeBoostText
            ).map { ["Volume": $0] } ?? [:],
            extraBadge: session.volume.dacClientBadge,
            extraBadgeColor: DACClientBadgeTone.tone(
                client: session.devices.dacHALClientKind,
                integerDeclined: session.devices.dacIntegerClientDeclined
            ).color,
            extraBadgeHelp: session.volume.dacClientBadgeHelp,
            accessory: session.allowedDACPhysicalBits.isEmpty
                ? nil
                : VStack(alignment: .leading, spacing: 4) {
                    dacPhysicalBitsPicker
                },
            meter: stageMeter(.dac),
            metersOn: session.hopCards.isStageMeterEnabled(.dac),
            onToggleMeters: { session.hopCards.toggleStageMeter(.dac) },
            meterDot: stageMeterDot(.dac),
            collapsed: session.hopCards.isHopCardLayoutCollapsed(.dac),
            onToggleCollapsed: { session.hopCards.toggleHopCardCollapsed(.dac) }
        )
    }

    private var httpOutMissingRemoteLabel: String? {
        OutputSinkChrome.httpOutMissingRemoteLabel(
            facts: session.outputSinkFacts,
            remoteListEmpty: session.remoteRenderers.isEmpty
        )
    }

    var httpOutGetRow: String {
        if httpOutMissingRemoteLabel != nil || session.output.httpSinkIdle || session.lan.streamURL == nil {
            return "—"
        }
        if !session.outputRouter.usesHTTPOut { return "No GET" }
        return "\(session.telemetry.httpClientCount) client\(session.telemetry.httpClientCount == 1 ? "" : "s")"
    }

    var httpOutStatus: String {
        if let missing = httpOutMissingRemoteLabel { return missing }
        if session.output.httpSinkIdle { return "Idle" }
        if session.lan.streamURL == nil { return "Down" }
        if !session.outputRouter.usesHTTPOut { return "Idle" }
        if session.telemetry.httpClientCount == 0 { return "No GET" }
        return session.telemetry.httpTxActive ? "Sending" : "Waiting"
    }

    var httpOutColor: Color {
        if httpOutMissingRemoteLabel != nil { return .gray }
        if session.output.httpSinkIdle { return .orange }
        if session.lan.streamURL == nil || !session.outputRouter.usesHTTPOut { return .gray }
        return (session.telemetry.httpClientCount > 0 && session.telemetry.httpTxActive) ? .green : .orange
    }

    var httpInStatus: String {
        session.lan.dmrState.httpInStatus(
            rxBytesPerSecond: session.telemetry.httpRxActive ? 501.0 : 0.0,
            clientCount: session.telemetry.httpClientCount
        )
    }

    var httpInColor: Color {
        if session.lan.dmrState.httpInIsPlaying(rxBytesPerSecond: session.telemetry.httpRxActive ? 501.0 : 0.0) { return .green }
        if session.telemetry.httpClientCount > 0 { return .orange }
        switch session.lan.dlnaStatus.kind {
        case Int32(quantapDLNATransportFailed): return .red
        case Int32(quantapDLNATransportSettingURI),
             Int32(quantapDLNATransportSwitching),
             Int32(quantapDLNATransportServerOnly),
             Int32(quantapDLNATransportNoControlURL):
            return .orange
        default: return .gray
        }
    }

    enum DACCardChrome {
        static func paint(
            silence: (label: String, help: String, tone: CaptureChrome.Tone)?,
            exclusive: Bool,
            live: Bool
        ) -> (status: String, color: Color, help: String?, packedSignal: String?) {
            if let silence { return (silence.label, silence.tone.color, silence.help, nil) }
            if exclusive { return ("Exclusive", .green, nil, nil) }
            if live { return ("Shared", .orange, nil, nil) }
            return ("Idle", .gray, nil, nil)
        }
    }

    private func hostPortPath(_ url: URL) -> String? {
        guard let host = url.host else { return nil }
        return "\(host)\(url.port.map { ":\($0)" } ?? "")\(url.path)"
    }

    var httpGetPath: String {
        guard let url = session.lan.streamURL else { return "down" }
        return hostPortPath(url) ?? url.absoluteString
    }

    var httpInURIRow: String {
        let uri = session.lan.dmrURI
        if uri.isEmpty { return "—" }
        return URL(string: uri).flatMap(hostPortPath) ?? uri
    }
}
