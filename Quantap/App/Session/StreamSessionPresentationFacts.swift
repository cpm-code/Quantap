import AppKit
import CoreAudio
import Foundation
import Network
import Observation

extension StreamSession {
    /// Reads session mirrors only (`capture` is `@ObservationIgnored`).
    var firstRunFacts: FirstRunFacts {
        playbackEngine.firstRunFacts()
    }

    var hasCurrentTrackRateIdentity: Bool {
        gridHunt.trackIdentity != nil
    }

    func latchFirstRunChecklistIfComplete() {
        guard !firstRunChecklistDismissed else { return }
        if FirstRunChecklist.isComplete(firstRunFacts) {
            firstRunChecklistDismissed = true
        }
    }

    /// Apple Music depth for display. Confirmed sliding-grid bits win over the held play depth,
    /// which stays 24 after a 24-bit window and is published as 24 when the depth is unknown.
    func musicSourceDisplayBits(confirmBits: Int32) -> Int {
        if confirmBits == 16 || confirmBits == 24 {
            music.lastConfirmedMusicBits = Int(confirmBits)
            return Int(confirmBits)
        }
        if music.lastConfirmedMusicBits == 16 || music.lastConfirmedMusicBits == 24 {
            return music.lastConfirmedMusicBits
        }
        if case .ready(let format) = analyser.lockedMusicSeed(), format.bitDepth == 16 || format.bitDepth == 24 {
            return format.bitDepth
        }
        if let bits = inputFormat?.bitDepth, bits == 16 || bits == 24 {
            return bits
        }
        let remembered = music.lastMusicFormat.bitDepth
        return remembered == 16 || remembered == 24 ? remembered : 16
    }

    func musicSourceDisplayFormat(_ format: StreamFormat, confirmBits: Int32? = nil) -> StreamFormat {
        guard playbackEngine.usesHostPackedPipe else { return format }
        let confirm: Int32
        if let confirmBits {
            confirm = confirmBits
        } else {
            var chrome = QuantapSourceToSinkSourceChrome()
            confirm = output.copySourceToSinkSourceChrome(&chrome) ? chrome.confirmBits : 0
        }
        let bits = musicSourceDisplayBits(confirmBits: confirm)
        guard bits != format.bitDepth else { return format }
        return StreamFormat(
            sampleRate: format.sampleRate,
            bitDepth: bits,
            channels: format.channels,
            isFloat: format.isFloat
        )
    }

    var setupLiveFacts: SetupLiveFacts {
        let music = inputFormat?.shortLabel ?? music.lastMusicFormat.shortLabel
        let tap = tapIOFormat?.shortLabel ?? (devices.tapSampleRate >= StreamFormat.minRate
            ? StreamFormat.rateLabel(for: devices.tapSampleRate)
            : "—")
        let pipe = format.sampleRate >= StreamFormat.minRate ? format.shortLabel : "—"
        let dsp = if dsp.isUpsamplingEnabled {
            "On · L=\(dsp.upsampleMultiplier)"
        } else {
            "Off"
        }
        let facts = outputSinkFacts
        return SetupLiveFacts(
            musicLabel: music,
            tapLabel: tap,
            pipeLabel: pipe,
            dspLabel: dsp,
            volumeLabel: OutputSinkChrome.setupVolumeLabel(
                showsDAC: showsDAC,
                dacMuted: volume.outputMuted,
                dacPercent: volume.outputVolume * 100,
                dacMode: volume.outputVolumeMode.pickerLabel,
                showsRemote: showsRemoteRendererVolume,
                remoteLoaded: volume.remoteRendererVolumeLoaded,
                remoteMuted: volume.remoteRendererMuted,
                remotePercent: volume.remoteRendererVolumePercent
            ),
            destinationLabel: OutputSinkChrome.destinationLabel(facts),
            outputModeLabel: lan.outputMode.title,
            loopbackLabel: OutputSinkChrome.displayName(devices.loopbackDeviceName),
            huntOrderLabel: GridHuntOrder.label(for: GridSession.huntRates),
            streaming: enginePlaying
        )
    }

    var selectedMonitorUIDString: String? {
        let uid = devices.monitorUID(for: devices.selectedMonitorID)
        return uid.isEmpty ? nil : uid
    }

    func performSetupClear(_ action: SetupClearAction) {
        SetupSettingsBridge.perform(action, session: self)
    }

    var liveChainHealthFacts: LiveChainHealthFacts {
        let clockMatches = !telemetry.tapCadenceLost
            && (telemetry.tapCadenceExpectedHz <= 0
                || telemetry.tapCadenceMeasuredHz <= 0
                || abs(telemetry.tapCadenceMeasuredHz - telemetry.tapCadenceExpectedHz)
                <= max(telemetry.tapCadenceExpectedHz * 0.005, 50.0))
        return LiveChainHealthFacts(
            isStreaming: isStreaming,
            isPreview: isPreview,
            phase: phase,
            mic: CaptureMicrophoneGate.permission(),
            tccMinted: captureModel.tapTCCClientMinted,
            tapInstalled: captureModel.isTapAllowed,
            usesProcessTap: playbackEngine.usesProcessTapCapture,
            musicPlaying: isSourcePlaying,
            tapSilent: telemetry.tapSilent,
            gridConfirmed: isTapSlidingOnGrid,
            modified24: telemetry.tapModified24,
            clockMatches: clockMatches,
            localDACHolding: captureModel.mixLocalDACHolding,
            usesHTTPOut: usesHTTPOut,
            httpSinkIdle: output.httpSinkIdle,
            reclockPhase: reclockPhase,
            holdExpired: mixLocalDACHoldCause == .waitExpired,
            usesLocalDAC: usesLocalDAC,
            usesLocalRenderer: usesLocalRenderer,
            remoteMode: lan.outputMode == .remoteRenderer
        )
    }

    var isSourcePlaying: Bool {
        playbackEngine.isSourcePlaying
    }

    var isMusicSource: Bool {
        playbackEngine.activeSourceKind == .appleMusic
    }

    var supportsOffGridMeasurement: Bool {
        playbackEngine.activeSource.supportsOffGridMeasurement
    }

    var captureSourceName: String {
        "Music"
    }

    var musicCardTrackName: String {
        CaptureChrome.musicCardTrackName(
            trackName: music.track?.name,
            trackArtist: music.track?.artist,
            fallbackTitle: music.musicTrackTitle
        )
    }

    var musicCardTrackHelp: String {
        guard let kind = music.track?.kind, !kind.isEmpty else { return "" }
        return kind
    }

    var musicLogFormat: StreamFormat? {
        MusicCardLogPaint.rateFormat
    }

    var allowedMultipliers: [Int] {
        allowedMultiplierModes.map { Int($0.rawValue) }
    }

    var allowedMultiplierModes: [DSPMultiplierMode] {
        let caps = analyser.endpointCaps()
        if caps.isUnknown || caps.rates.isEmpty || caps.pcmRateOpen {
            return DSPMultiplierMode.manualCases
        }
        let legal = caps.legalMultipliers(nativeRate: resolvedTapHz, allowed: DSPLive.allowedMultipliers)
        return [.times1] + DSPMultiplierMode.upsamplingCases.filter { legal.contains(Int($0.rawValue)) }
    }

    /// Includes the stored pick when missing from the grid so the picker never shows an empty selection.
    var multiplierPickerRows: [DSPMultiplierPickerRow] {
        DSPMultiplierPickerRow.rows(current: dsp.upsampleMultiplierMode, allowed: allowedMultiplierModes, resolved: resolvedDSPLiveL())
    }

    var isDSPAllowed: Bool {
        dspEnableBlock() == nil
    }

    var signalPathSnapshot: SignalPathSnapshot {
        signalPathSnapshot(chrome: captureChrome)
    }

    func signalPathSnapshot(
        chrome: CaptureChrome,
        generation precomputedGeneration: UInt64? = nil,
        dacChrome: QuantapSourceToSinkDACChrome? = nil
    ) -> SignalPathSnapshot {
        let hunting = signalPathIsHunting(chrome)
        let sourceProven = signalPathSourceProven(chrome, hunting: hunting)
        let mixDetail = signalPathMixDetail(chrome: chrome, hunting: hunting)
        let sourceDetail = signalPathSourceDetail(chrome: chrome, hunting: hunting)
        let egressDetail = signalPathEgressDetail(hunting: hunting, dacChrome: dacChrome)
        let sinkFacts = outputSinkFacts
        let sinkArmed = OutputSinkChrome.sinkArmed(sinkFacts)
        let volumeIsDAC = DACVolumeMode.isLive(mode: volume.outputVolumeMode, hardwareAvailable: volume.hardwareVolumeAvailable)
        let filterName = QuantapSignalPathPresentation.dspFilterName(
            matchedPreset: dsp.matchedDSPUserConfig?.name,
            convolve: dsp.dspConvolve,
            phase: dsp.dspPhase,
            multiplier: dsp.upsampleMultiplier
        )
        let snapshot = QuantapSignalPathPresentation.make(
            generation: precomputedGeneration ?? signalPathGeneration(chrome: chrome, dacChrome: dacChrome),
            hunting: hunting,
            musicConflicts: playbackEngine.activeSource.showsSettingsConflictBadge ? music.musicPlaybackConflicts : [],
            musicSnapshot: playbackEngine.activeSource.showsSettingsConflictBadge ? music.lastMusicPlaybackSnapshot : nil,
            mixDetail: mixDetail,
            sourceDetail: sourceDetail,
            sourceProven: sourceProven,
            dspOn: quantap_signal_path_dsp_presents_live(
                signalPathDSPOn ? 1 : 0,
                hunting ? 1 : 0,
                (dacChrome.map { $0.egressAccepting != 0 } ?? output.sourceToSinkEgressAccepting) ? 1 : 0
            ) != 0,
            dspMultiplier: dsp.upsampleMultiplier,
            dspFilterName: filterName,
            convolutionName: (dsp.dspTone.usesConvolution && dsp.dspTone.on)
                ? dsp.dspTone.convolution?.name
                : nil,
            egressDetail: egressDetail,
            sinkDetail: OutputSinkChrome.sinkHopDetail(sinkFacts),
            sinkArmed: sinkArmed,
            volumeIsDAC: volumeIsDAC
        )
        var painted = snapshot
        if let volumeDetail = OutputSinkChrome.volumeHopDetail(usesLocalDAC: showsDAC) {
            let current = painted.hopsList.first { $0.hopID == .volume }?.tone
            let tone: Int32? = current == Int32(quantapSignalPathToneAmber)
                ? Int32(quantapSignalPathToneGreen)
                : current
            painted.replaceHop(.volume, detail: volumeDetail, tone: tone)
        }
        playbackEngine.applySignalPathOverlay(&painted)
        return painted
    }

    private func signalPathPhaseCode(_ phase: GridSessionPhase) -> Int32 {
        switch phase {
        case .idle: Int32(quantapSignalPathPhaseIdle)
        case .hunting: Int32(quantapSignalPathPhaseHunting)
        case .held: Int32(quantapSignalPathPhaseHeld)
        case .handingOff: Int32(quantapSignalPathPhaseHandingOff)
        case .playing: Int32(quantapSignalPathPhasePlaying)
        }
    }

    private func signalPathIsHunting(_ chrome: CaptureChrome) -> Bool {
        guard playbackEngine.activeSource.usesMixerRateFeedback else { return false }
        return quantap_signal_path_is_hunting(chrome.streaming ? 1 : 0, signalPathPhaseCode(chrome.gridPhase)) != 0
    }

    private func signalPathSourceProven(_ chrome: CaptureChrome, hunting: Bool) -> Bool {
        if !playbackEngine.activeSource.usesMixerRateFeedback {
            return chrome.streaming && playbackEngine.activeSource.isRateProven
        }
        return quantap_signal_path_source_proven(
            hunting ? 1 : 0,
            chrome.showsBitPerfect ? 1 : 0,
            chrome.streaming ? 1 : 0,
            signalPathParkKnown(chrome) ? 1 : 0
        ) != 0
    }

    private func signalPathParkKnown(_ chrome: CaptureChrome) -> Bool {
        if chrome.showsBitPerfect {
            gridHunt.signalPathHadProvenLock = true
        }
        let sinkArmed = OutputSinkChrome.sinkArmed(outputSinkFacts)
        return quantap_signal_path_park_known(
            sinkArmed ? 1 : 0,
            chrome.clockHz,
            devices.loopbackSampleRate,
            StreamFormat.minRate,
            gridHunt.signalPathHadProvenLock ? 1 : 0
        ) != 0
    }

    private func signalPathGeneration(
        chrome: CaptureChrome,
        dacChrome: QuantapSourceToSinkDACChrome? = nil
    ) -> UInt64 {
        var hasher = Hasher()
        hasher.combine(chrome.streaming)
        hasher.combine(chrome.gridPhase)
        hasher.combine(chrome.slidingOn)
        hasher.combine(chrome.silent)
        hasher.combine(chrome.qualityLabel)
        hasher.combine(Int(chrome.clockHz.rounded()))
        hasher.combine(chrome.nativeBits)
        hasher.combine(chrome.showsBitPerfect)
        hasher.combine(chrome.payloadKind.cleanHopWord)
        hasher.combine(Int(devices.loopbackSampleRate.rounded()))
        hasher.combine(Int(format.sampleRate.rounded()))
        hasher.combine(signalPathDSPOn)
        hasher.combine(captureModel.signalPathDSPLiveAttached)
        hasher.combine(dsp.isUpsamplingEnabled)
        hasher.combine(dsp.upsampleMultiplier)
        hasher.combine(dsp.dspPhase)
        hasher.combine(dsp.dspConvolve)
        hasher.combine(dsp.matchedDSPUserConfig?.name ?? "")
        hasher.combine(volume.outputVolumeMode.rawValue)
        hasher.combine(volume.hardwareVolumeAvailable)
        hasher.combine(volume.isDoPSoftwareVolumeLocked)
        if playbackEngine.activeSource.showsSettingsConflictBadge {
            for conflict in music.musicPlaybackConflicts {
                hasher.combine(conflict.id)
            }
            hasher.combine(music.lastMusicPlaybackSnapshot?.losslessEnabled)
            hasher.combine(music.lastMusicPlaybackSnapshot?.streamQuality?.rawValue)
            hasher.combine(music.lastMusicPlaybackSnapshot?.downloadQuality?.rawValue)
            hasher.combine(music.lastMusicPlaybackSnapshot?.atmos?.rawValue)
            hasher.combine(music.lastMusicPlaybackSnapshot?.soundCheck)
            hasher.combine(music.lastMusicPlaybackSnapshot?.soundEnhancer)
            hasher.combine(music.lastMusicPlaybackSnapshot?.transitions)
            hasher.combine(music.lastMusicPlaybackSnapshot?.eqEnabled)
            hasher.combine(music.lastMusicPlaybackSnapshot?.soundVolume)
        }
        hasher.combine(dsp.dspPipeGeneration)
        hasher.combine(gridHunt.signalPathHadProvenLock)
        hasher.combine(Int(pipeModeEgressRate().rounded()))
        hasher.combine(Int((dacChrome?.physicalHz ?? output.sourceToSinkPhysicalHz).rounded()))
        let io = snapshotSourceToSinkIOPhase()
        hasher.combine(io.phase)
        hasher.combine(Int(io.targetHz.rounded()))
        hasher.combine(devices.monitorOutputName)
        hasher.combine(devices.selectedMonitorID)
        hasher.combine(lan.outputMode.rawValue)
        hasher.combine(lan.lanMonitorEnabled)
        hasher.combine(lan.selectedRenderer?.id)
        hasher.combine(lan.selectedRenderer?.name ?? "")
        hasher.combine(usesLocalDAC)
        hasher.combine(usesRemoteHTTP)
        hasher.combine(dacChrome.map { $0.egressAccepting != 0 } ?? output.sourceToSinkEgressAccepting)
        hasher.combine(dsp.dspTone.usesConvolution)
        hasher.combine(dsp.dspTone.convolution?.id)
        hasher.combine(dsp.dspTone.convolution?.name ?? "")
        hasher.combine(dsp.dspTone.on)
        hasher.combine(inputSource.rawValue)
        hasher.combine(localLibrary.isPlaying)
        hasher.combine(localLibrary.isPaused)
        hasher.combine(localLibrary.isDoPActive)
        hasher.combine(localLibrary.activeCodecLabel)
        hasher.combine(Int((localLibrary.currentTrack?.info?.sampleRate ?? 0).rounded()))
        hasher.combine(localLibrary.currentTrack?.info?.bitsPerSample ?? 0)
        return UInt64(bitPattern: Int64(hasher.finalize()))
    }

    private func signalPathMixDetail(chrome: CaptureChrome, hunting: Bool) -> String {
        let clock = chrome.clockHz >= StreamFormat.minRate ? StreamFormat.rateLabel(for: chrome.clockHz) : ""
        let loop = devices.loopbackSampleRate >= StreamFormat.minRate ? loopbackRateLabel : ""
        return QuantapCString.fill(80) { buf, cap in
            clock.withCString { c in
                loop.withCString { l in
                    quantap_signal_path_mix_detail(
                        hunting ? 1 : 0,
                        chrome.clockHz >= StreamFormat.minRate ? 1 : 0, c,
                        devices.loopbackSampleRate >= StreamFormat.minRate ? 1 : 0, l,
                        buf, cap
                    )
                }
            }
        }
    }

    private func signalPathSourceDetail(chrome: CaptureChrome, hunting: Bool) -> String {
        QuantapCString.fill(80) { buf, cap in
            chrome.payloadKind.cleanHopWord.withCString { hop in
                chrome.qualityLabel.withCString { quality in
                    quantap_signal_path_source_detail(
                        hunting ? 1 : 0,
                        chrome.showsBitPerfect ? 1 : 0,
                        Int32(chrome.nativeBits),
                        hop,
                        quality,
                        chrome.streaming ? 1 : 0,
                        signalPathParkKnown(chrome) ? 1 : 0,
                        buf, cap
                    )
                }
            }
        }
    }

    private func signalPathEgressDetail(
        hunting: Bool,
        dacChrome: QuantapSourceToSinkDACChrome? = nil
    ) -> String {
        let io = snapshotSourceToSinkIOPhase()
        let phys = dacChrome?.physicalHz ?? output.sourceToSinkPhysicalHz
        let physicalHz: Double? = phys >= StreamFormat.minRate ? phys : nil
        let logicalHz = playbackEngine.activeSource.usesMixerRateFeedback ? pipeModeEgressRate() : format.sampleRate
        return StreamFormat.egressDetail(
            hunting: hunting,
            logicalHz: logicalHz,
            physicalHz: physicalHz,
            phase: io.phase,
            targetHz: io.targetHz,
            fallbackFormatHz: physicalHz != nil ? format.sampleRate : 0
        )
    }

    var signalPathDSPOn: Bool {
        QuantapSignalPathPresentation.paintsOn(
            sessionEnabled: dsp.isUpsamplingEnabled,
            livePipelineAttached: captureModel.signalPathDSPLiveAttached
        )
    }

    func refreshSignalPathChrome(
        chrome preloaded: CaptureChrome? = nil,
        dacChrome: QuantapSourceToSinkDACChrome? = nil
    ) {
        guard LiveScroll.allowsPaint else { return }
        let chrome = preloaded ?? (dacChrome.map { captureChromeSnapshot(musicIO: $0.musicIO != 0) } ?? captureChrome)
        if chrome.showsBitPerfect {
            gridHunt.signalPathHadProvenLock = true
        }
        let generation = signalPathGeneration(chrome: chrome, dacChrome: dacChrome)
        if generation != 0, generation == captureModel.signalPathChrome.generation {
            return
        }
        setIfChanged(
            \.captureModel.signalPathChrome,
            signalPathSnapshot(chrome: chrome, generation: generation, dacChrome: dacChrome)
        )
    }
}
