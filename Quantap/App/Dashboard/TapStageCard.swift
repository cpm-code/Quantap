import SwiftUI

enum SourceHuntSweepBadge {
    static let likelyAACThreshold = 2

    static func resolve(
        rateOrigin: CaptureChrome.RateOrigin?,
        sweeps: Int,
        active: Bool,
        musicSettingsClean: Bool = false
    ) -> (badge: String, color: Color, help: String)? {
        guard rateOrigin == nil, active, sweeps > 0 else { return nil }
        if musicSettingsClean, sweeps >= likelyAACThreshold {
            return (
                badge: loc("Likely AAC · \(sweeps)×"),
                color: .orange,
                help: loc("Music settings are bit-perfect, yet all sample rates missed the integer grid (\(sweeps) full sweeps). This track is likely playing as lossy AAC (cached, radio, or non-lossless stream) — still retrying.")
            )
        }
        return (
            badge: loc("All rates · \(sweeps)×"),
            color: .orange,
            help: sweeps == 1
                ? loc("Tried all sample rates (1 full sweep) without a bit-perfect lock — still cycling. Check Apple Music volume (100%), Sound Check (off), EQ (off), and Dolby Atmos (off).")
                : loc("Tried all sample rates (\(sweeps) full sweeps) without a bit-perfect lock — still cycling. Check Apple Music volume (100%), Sound Check (off), EQ (off), and Dolby Atmos (off).")
        )
    }
}

extension StageStatusView {
    var alwaysWidenPicker: some View {
        let allow32 = PackedPipe.always32Allowed(rendererMax: session.rendererMaxBitDepth)
        let choices = [0, 16, 24, 32]
        let selection = session.dsp.always32BitPipe ? 32 : session.dsp.always24BitPipe ? 24 : 0
        let followsNative = selection == 0
        let followed = followsNative ? session.packedSourceBits : nil
        let help: String = switch selection {
        case 24: PackedPipe.always24Help(dspOn: session.dsp.isUpsamplingEnabled)
        case 32: PackedPipe.always32Help(dspOn: session.dsp.isUpsamplingEnabled)
        default:
            loc("Auto follows the track's native 16- or 24-bit depth (updating on Stop or sample-rate changes). Choosing 24 or 32 pads the output to that bit depth; 16 returns to native depth.")
        }
        let title = loc("Always")
        return stageMetricRow(title: title, help: help) {
            WireBitSegments(
                selection: selection,
                followed: followed,
                choices: choices,
                label: { bits in bits == 0 ? loc("Auto") : String(bits) },
                isFollow: { $0 == 0 },
                enabled: { bits in
                    switch bits {
                    case 0: true
                    case 16: true
                    case 24: true
                    case 32: allow32 || session.dsp.always32BitPipe
                    default: false
                    }
                },
                onSelect: { bits in
                    switch bits {
                    case 24: session.setAlways24BitPipe(true)
                    case 32: session.setAlways32BitPipe(true)
                    default:
                        session.setAlways24BitPipe(false)
                        session.setAlways32BitPipe(false)
                    }
                }
            )
        }
    }

    func tapHopLanes(chrome: CaptureChrome) -> [HopLane] {
        [
            HopLane.ingest(session.tapIngest, id: .tapIn, showRate: false),
            HopLane(
                id: .tapOut,
                width: session.tapIdentifiedWidth.significantBitsLabel,
                signal: session.tapQualityLabel,
                scrubDot: CaptureChrome.showsScrubActivity(
                    sawOffUnitDyadic: session.telemetry.tapIoprocSawOffUnitDyadic,
                    tapHasGridLock: GridSession.ownsLockRate(session.gridHuntState),
                    slidingOff: chrome.slidingOff,
                    gridOffMusicLive: chrome.huntCadence.gridOffMusicLive,
                    scrubProving: chrome.scrubProving
                ),
                lossyIntroDot: session.lossyIntroActivityActive,
                color: chrome.qualityTone.color,
                help: CaptureChrome.GridVoteHop.hopHoverHelp(qualityDetail: chrome.qualityHelp(handoff24: session.showsHandoff24Badge))
            ),
            HopLane.given(session.tapPackedHandoff, id: .tapHandoff, showRate: false),
        ]
    }

    var tapCard: some View {
        StageCardScope {
            if session.playbackEngine.usesDirectSourceCard {
                self.localSourceCardBody
            } else {
                self.tapCardBody
            }
        }
    }

    private var localSourceCardBody: some View {
        let library = session.localLibrary
        let info = library.currentTrack?.info
        let isDSDDecimated = info?.isDSD == true && !library.isDoPActive
        let status: String = if library.isPlaying {
            library.isPaused
                ? loc("Paused")
                : (library.isDoPActive
                    ? loc("Direct DoP")
                    : (isDSDDecimated ? "DSD→PCM" : loc("Direct")))
        } else {
            loc("Idle")
        }
        let statusColor: Color = if library.isPlaying {
            library.isPaused ? .orange : .green
        } else {
            .gray
        }
        let format: StreamFormat? = info.map {
            StreamFormat(
                sampleRate: $0.sampleRate,
                bitDepth: $0.bitsPerSample,
                channels: $0.channels,
                isFloat: false
            )
        }
        let codecText: String = if let codec = info?.codec, !codec.isEmpty {
            codec.uppercased()
        } else {
            "—"
        }
        let trackText = library.currentTrack?.displayTitle ?? loc("No track loaded")
        return StageCard(
            title: loc("Source"),
            systemImage: DashboardSymbol.tap,
            status: status,
            statusColor: statusColor,
            statusHelp: loc("Direct file decode into Quantap's DSP/DAC pipeline (bypasses Apple Music and loopback)."),
            iconColor: statusColor,
            format: format,
            rows: [
                (
                    loc("Mode"),
                    library.isDoPActive
                        ? loc("DoP (DSD over PCM)")
                        : (isDSDDecimated
                            ? "DSD → PCM (Kaiser-15 · \(session.dsp.dsdPCMLowPass.shortLabel) · \(session.dsp.dsdPCMFilterPhase.shortLabel) · \(session.dsp.dsdPCMGain.shortLabel))"
                            : loc("Direct PCM"))
                ),
                (loc("Codec"), codecText),
                (loc("Track"), trackText),
            ],
            accessory: alwaysWidenPicker,
            meter: stageMeter(.tap),
            metersOn: session.hopCards.isStageMeterEnabled(.tap),
            onToggleMeters: { session.hopCards.toggleStageMeter(.tap) },
            meterDot: stageMeterDot(.tap),
            collapsed: session.hopCards.isHopCardLayoutCollapsed(.tap),
            onToggleCollapsed: { session.hopCards.toggleHopCardCollapsed(.tap) }
        )
    }

    private var tapCardBody: some View {
        let target = syncBufferTargetSeconds
        let dspCushion = session.dsp.isUpsamplingEnabled
            && target > PCMRingBuffer.minLiveSeconds + 0.005
        let showSyncFill = session.showsHTTPOut
            && !session.telemetry.bufferHolding
            && (session.telemetry.syncOffsetMs >= 0.5 || dspCushion)
        let chrome = session.captureChrome
        let sweepBadge = SourceHuntSweepBadge.resolve(
            rateOrigin: chrome.rateOrigin,
            sweeps: session.telemetry.tapHuntSweeps,
            active: session.isStreaming || session.captureModel.tapIOStartArmed,
            musicSettingsClean: session.music.lastMusicPlaybackSnapshot?.looksConfirmedLossless == true
        )
        return StageCard(
            title: session.playbackEngine.capturesFromLoopback ? "Loopback" : "Source",
            systemImage: DashboardSymbol.tap,
            status: tapStatus,
            statusColor: tapColor,
            statusHelp: chrome.statusHelp,
            iconColor: chrome.qualityTone.color,
            format: session.tapAudioFormat,
            hopLanes: tapHopLanes(chrome: chrome),
            liveRows: [
                StageCardRow("Buffer", live: { tapBufferRow }),
                StageCardRow("vs In", chrome.matchRow),
                StageCardRow(SourceIoprocRow.label, live: {
                    SourceIoprocRow.value(
                        taken: session.telemetry.tapOffIoprocRun,
                        used: session.telemetry.tapBudgetIoprocUsed,
                        budget: session.telemetry.tapIoprocBudget,
                        measuredHz: session.telemetry.tapCadenceMeasuredHz,
                        expectedHz: session.telemetry.tapCadenceExpectedHz,
                        lost: session.telemetry.tapCadenceLost
                    )
                }),
            ] + albumBadgeHuntRows,
            rowHelps: [
                "Buffer": TapBufferLine.help,
                SourceIoprocRow.label: SourceIoprocRow.help,
            ],
            rateOriginBadge: chrome.rateOrigin?.badge ?? sweepBadge?.badge,
            rateOriginBadgeColor: chrome.rateOrigin?.tone.color ?? sweepBadge?.color ?? .secondary,
            rateOriginBadgeHelp: chrome.rateOrigin?.help ?? sweepBadge?.help,
            extraBadge: session.alwaysWidenBadgeName,
            extraBadgeColor: .blue,
            extraBadgeHelp: session.alwaysWidenBadgeHelp,
            accessory: VStack(alignment: .leading, spacing: 6) {
                if showSyncFill {
                    SyncBufferFillView(
                        store: session.meterStore,
                        targetSeconds: target,
                        offsetMs: session.telemetry.syncOffsetMs
                    )
                }
                alwaysWidenPicker
            },
            meter: stageMeter(.tap),
            metersOn: session.hopCards.isStageMeterEnabled(.tap),
            onToggleMeters: { session.hopCards.toggleStageMeter(.tap) },
            meterDot: stageMeterDot(.tap),
            collapsed: session.hopCards.isHopCardLayoutCollapsed(.tap),
            onToggleCollapsed: { session.hopCards.toggleHopCardCollapsed(.tap) }
        )
    }

    var syncBufferTargetSeconds: Double {
        session.output.liveBufferTargetSeconds()
    }

    var tapBufferRow: String {
        TapBufferLine.caption(
            holding: session.telemetry.bufferHolding,
            queuedSeconds: session.telemetry.bufferSeconds,
            targetSeconds: syncBufferTargetSeconds
        )
    }

    var albumBadgeHuntRows: [StageCardRow] {
        guard session.gridHunt.useAlbumBadgeHuntHint,
              let line = CaptureChrome.albumBadgeHuntHintLine(session.gridHunt.albumBadgeHint) else {
            return []
        }
        return [StageCardRow("Hunt hint", line)]
    }

    var tapStatus: String {
        session.phase.badgeTitle
    }

    var tapColor: Color {
        session.phase.sourceCardBadgeColor
    }
}

extension CaptureChrome.Tone {
    var color: Color {
        switch self {
        case .secondary: .secondary
        case .orange: .orange
        case .yellow: .yellow
        case .green: .green
        case .gray: .gray
        case .blue: .blue
        case .red: .red
        }
    }
}
