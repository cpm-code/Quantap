import AppKit
import Foundation

extension LocalLibraryController {
    var isCurrentTrackDecimatedDSD: Bool {
        currentTrack?.info?.isDSD == true && !isDoPActive
    }

    func resolvedPipeFormat(for info: LocalAudioFileInfo, config: DownstreamPlaybackConfig) -> StreamFormat {
        if config.dopEnabled {
            let rate = info.dopCarrierRate ?? info.sampleRate
            let bits = config.always32BitPipe ? 32 : 24
            return StreamFormat(sampleRate: rate, bitDepth: bits, channels: info.channels, isFloat: false)
        }
        let rate = config.dspOn
            ? info.sampleRate * Double(max(Int(config.multiplier), 1))
            : info.sampleRate
        let bits: Int = {
            if config.dspOn {
                return session?.liveDSPOutputBits ?? Int(config.endpointBits)
            }
            if session?.dsp.always32BitPipe == true { return 32 }
            if session?.dsp.always24BitPipe == true { return 24 }
            return max(info.bitsPerSample, 16)
        }()
        return StreamFormat(sampleRate: rate, bitDepth: bits, channels: info.channels, isFloat: false)
    }

    func refreshIdlePipeFormatChrome() {
        guard !isPlaying, let info = currentTrack?.info else { return }
        let inputFmt = StreamFormat(
            sampleRate: info.sampleRate,
            bitDepth: info.bitsPerSample,
            channels: info.channels,
            isFloat: false
        )
        let cfg = activeConfig ?? currentPlaybackConfig(forSampleRate: info.sampleRate, codec: info.codec)
        let pipeFmt = resolvedPipeFormat(for: info, config: cfg)
        session?.inputFormat = inputFmt
        session?.format = pipeFmt
        session?.lan.setDLNAFormat(pipeFmt)
    }

    func flushDeferredVolumeSyncIfNeeded() {
        guard pendingDeferredVolumeSync else { return }
        pendingDeferredVolumeSync = false
        session?.volume.applyOutputVolume(allowClientRestart: false)
    }

    func reconfigureActivePlaybackIfNeeded() {
        guard isPlaying, let idx = currentIndex, queue.indices.contains(idx) else {
            flushDeferredVolumeSyncIfNeeded()
            return
        }
        let item = queue[idx]
        let prevConfig = activeConfig
        var next = currentPlaybackConfig(forSampleRate: item.info?.sampleRate, codec: item.info?.codec)
        if let prev = prevConfig, next.outputDevice != prev.outputDevice {
            dopFallbackGeneration = nil
        }
        if dopFallbackGeneration == startGeneration {
            next = withDoPDisabled(next)
        }
        if let prev = prevConfig, prev == next {
            syncPreArmedNext()
            if next.dspOn {
                session?.playbackEngine.applyLiveDSPSettingsToActiveFilePlayback()
            }
            flushDeferredVolumeSyncIfNeeded()
            return
        }
        if session?.isPreview == true {
            setActiveConfig(next)
            syncPreArmedNext()
            noteLiveReconfigure()
            updateNowPlayingChrome(for: item, config: next)
            flushDeferredVolumeSyncIfNeeded()
            return
        }
        if session?.usesLocalDAC == true, next.outputDevice == 0 {
            let resumeSeconds = currentSeconds
            let wasPaused = isPaused
            startQueueItem(at: idx, resumeSeconds: resumeSeconds, startPaused: wasPaused)
            return
        }
        let isDSDDecimated = item.info?.isDSD == true && !next.dopEnabled
        if prevConfig?.dopEnabled != next.dopEnabled
            || (item.info?.isDSD == true && isDoPActive != next.dopEnabled)
            || (isDSDDecimated
                && (prevConfig?.dsdLowPassHz != next.dsdLowPassHz || prevConfig?.dsdGainDb != next.dsdGainDb)) {
            startQueueItem(at: idx, resumeSeconds: currentSeconds, startPaused: isPaused)
            return
        }
        if let prev = prevConfig, !isDSDDecimated, prev.equalsIgnoringDSDPCM(next) {
            setActiveConfig(next)
            syncPreArmedNext()
            flushDeferredVolumeSyncIfNeeded()
            return
        }
        let gen = startGeneration
        let reconfGen = bumpReconfigureGeneration()
        let prevStop = stopTask
        let prevStart = startTask
        let prevReconfigure = reconfigureTask
        let prevFormatSwitch = formatSwitchTask
        prevReconfigure?.cancel()
        let startEpoch = session?.captureAsyncEpoch()
        reconfigureTask = Task { @MainActor [weak self] in
            await prevStop?.value
            await prevStart?.value
            await prevReconfigure?.value
            await prevFormatSwitch?.value
            guard let self else { return }
            defer {
                if gen == startGeneration, reconfGen == reconfigureGeneration {
                    reconfigureTask = nil
                }
            }
            guard gen == startGeneration, reconfGen == reconfigureGeneration, !Task.isCancelled,
                  matchesAsyncEpoch(startEpoch) else { return }
            if !isPlaying {
                flushDeferredVolumeSyncIfNeeded()
                return
            }
            if currentIndex != idx {
                reconfigureActivePlaybackIfNeeded()
                return
            }
            guard queue.indices.contains(idx) else {
                flushDeferredVolumeSyncIfNeeded()
                return
            }

            if let info = queue[idx].info {
                await prepareHTTPOutput(for: info, config: next, generation: gen)
                guard gen == startGeneration, reconfGen == reconfigureGeneration, !Task.isCancelled,
                      matchesAsyncEpoch(startEpoch) else { return }
            }

            session?.stageSourceToSinkControlDSPIfOwned(dspOn: next.dspOn, dopActiveOverride: next.dopEnabled)
            let bridge = fileBridge
            let resolvedNext = next
            let ok = await runFileControl {
                bridge.reconfigure(
                    resolvedNext.outputDevice,
                    resolvedNext.endpointBits,
                    resolvedNext.dspOn,
                    resolvedNext.multiplier,
                    resolvedNext.dopEnabled
                )
            }
            guard gen == startGeneration, reconfGen == reconfigureGeneration, !Task.isCancelled,
                  matchesAsyncEpoch(startEpoch) else { return }
            guard ok else {
                startQueueItem(at: idx, resumeSeconds: currentSeconds, startPaused: isPaused)
                return
            }

            lastError = nil
            setActiveConfig(next)
            pendingDeferredVolumeSync = false
            session?.volume.applyOutputVolume(allowClientRestart: false)
            syncPreArmedNext()
            noteLiveReconfigure()
            updateNowPlayingChrome(for: queue[idx], config: next)
            let outputChanged = prevConfig?.outputMode != next.outputMode
                || prevConfig?.remoteRendererID != next.remoteRendererID
                || prevConfig?.dspOn != next.dspOn
                || prevConfig?.multiplier != next.multiplier
                || prevConfig?.endpointBits != next.endpointBits
            if outputChanged {
                await startHTTPOutput(play: !isPaused, generation: gen)
                guard gen == startGeneration, reconfGen == reconfigureGeneration, !Task.isCancelled,
                      matchesAsyncEpoch(startEpoch) else { return }
            }
            session?.log(
                .stream,
                "Library reconfigure — out=\(next.outputDevice) endpointBits=\(next.endpointBits) dsp=\(next.dspOn) mult=\(next.multiplier)"
            )
            publishNowPlaying(force: true)
        }
    }

    func matchesAsyncEpoch(_ epoch: SessionAsyncEpoch?) -> Bool {
        epoch.map { session?.matchesAsyncEpoch($0) == true } ?? true
    }

    func currentPlaybackConfig(forSampleRate sampleRate: Double? = nil, codec: String? = nil) -> DownstreamPlaybackConfig {
        session?.playbackEngine.resolveFilePlaybackConfig(forSampleRate: sampleRate, codec: codec)
            ?? DownstreamPlaybackConfig(outputDevice: 0, endpointBits: 24, dspOn: false, multiplier: 1)
    }

    func startQueueItem(at index: Int, resumeSeconds: Double = 0, startPaused: Bool = false) {
        guard queue.indices.contains(index) else {
            flushDeferredVolumeSyncIfNeeded()
            return
        }
        if let session, session.inputSource != .localFiles {
            session.setInputSource(.localFiles)
        }
        dopFallbackGeneration = nil
        clearRecoveryState()
        let gen = bumpStartGeneration()
        cueAdvanceTriggeredGen = nil
        let prevStop = stopTask
        let prevStart = startTask
        let prevReconfigure = reconfigureTask
        let prevFormatSwitch = formatSwitchTask
        prevStart?.cancel()
        prevReconfigure?.cancel()
        reconfigureTask = nil
        prevFormatSwitch?.cancel()
        formatSwitchTask = nil
        coverLoadTask?.cancel()
        cancelHTTPOutputTask()

        let item = queue[index]
        let previewNextArm = resolveNextPreArm(forCurrentItem: item, currentIndex: index)

        if session?.isPreview == true {
            let cfg = currentPlaybackConfig(forSampleRate: item.info?.sampleRate, codec: item.info?.codec)
            currentIndex = index
            setCurrentCoverData(item.metadata?.coverData)
            setPlaybackActive(playing: true, paused: startPaused, config: cfg)
            currentSeconds = resumeSeconds
            durationSeconds = item.effectiveDurationSeconds
            preArmedNext = previewNextArm
            updateNowPlayingChrome(for: item, config: cfg)
            flushDeferredVolumeSyncIfNeeded()
            return
        }

        let path = item.url.path
        let needProbe = item.info == nil
        let startEpoch = session?.captureAsyncEpoch()
        startTask = Task { @MainActor [weak self] in
            await prevStop?.value
            await prevStart?.value
            await prevReconfigure?.value
            await prevFormatSwitch?.value
            guard let self, gen == startGeneration, !Task.isCancelled,
                  matchesAsyncEpoch(startEpoch) else { return }
            defer {
                if gen == startGeneration { startTask = nil }
            }
            var resolvedItem = item
            if needProbe {
                let probed = await runDetachedCancellable(priority: .userInitiated) {
                    FilePlaybackBridge.probeMetadata(path: path, loadCover: true)
                }
                guard gen == startGeneration, !Task.isCancelled,
                      matchesAsyncEpoch(startEpoch) else { return }
                if let probed {
                    resolvedItem.mergeProbed(info: probed.info, metadata: probed.metadata)
                    if let liveIdx = queue.firstIndex(where: { $0.id == item.id }) {
                        queue[liveIdx] = resolvedItem
                    }
                }
            }
            guard queue.firstIndex(where: { $0.id == item.id }) != nil else {
                flushDeferredVolumeSyncIfNeeded()
                return
            }

            var cfg = currentPlaybackConfig(forSampleRate: resolvedItem.info?.sampleRate, codec: resolvedItem.info?.codec)
            if session?.usesLocalDAC == true, cfg.outputDevice == 0 {
                let msg = loc("Select a Local DAC in Outputs")
                lastError = msg
                session?.log(.error, "Library play failed — \(msg)")
                setPlaybackRunning(playing: false, paused: false)
                flushDeferredVolumeSyncIfNeeded()
                return
            }

            if let info = resolvedItem.info {
                await prepareHTTPOutput(for: info, config: cfg, generation: gen)
                guard gen == startGeneration, !Task.isCancelled,
                      matchesAsyncEpoch(startEpoch) else { return }
            }

            guard let preStartIdx = queue.firstIndex(where: { $0.id == item.id }) else {
                flushDeferredVolumeSyncIfNeeded()
                return
            }
            session?.stageSourceToSinkControlDSPIfOwned(dspOn: cfg.dspOn, dopActiveOverride: cfg.dopEnabled)
            session?.syncReplayGain(
                tags: resolvedItem.metadata?.replayGain,
                adjacentSameAlbum: isTrackInAlbumSequence(at: preStartIdx),
                isDecimatedDSD: resolvedItem.info?.isDSD == true && !cfg.dopEnabled
            )
            let effectiveRate = (cfg.dopEnabled ? resolvedItem.info?.dopCarrierRate : nil) ?? resolvedItem.info?.sampleRate ?? 0
            let startFrame: UInt64 = if cfg.dopEnabled, effectiveRate > 0 {
                UInt64(max(0, (resolvedItem.cueOffsetSeconds + resumeSeconds) * effectiveRate).rounded(.down))
            } else {
                resolvedItem.info?.frame(atSeconds: resolvedItem.cueOffsetSeconds + resumeSeconds) ?? 0
            }
            let nextArm = resolveNextPreArm(forCurrentItem: resolvedItem, currentIndex: preStartIdx)
            session?.stageSourceToSinkTrackPreGain(nextOverride: (hasNext: nextArm != nil, nextDb: nextArm?.preGainDb))
            let bridge = fileBridge
            let initialCfg = cfg
            var started = await runFileControl {
                bridge.start(
                    path, nextArm?.path, initialCfg.outputDevice,
                    initialCfg.endpointBits, initialCfg.dspOn, initialCfg.multiplier,
                    startFrame, startPaused, initialCfg.dopEnabled, nextArm?.dopEnabled ?? false,
                    initialCfg.dsdLowPassHz, initialCfg.dsdGainDb
                )
            }
            guard gen == startGeneration, !Task.isCancelled,
                  matchesAsyncEpoch(startEpoch) else {
                if started {
                    await runFileControl { bridge.stop() }
                }
                return
            }
            var activeNextArm = nextArm
            if cfg.dopEnabled, !started {
                guard let retryIdx = queue.firstIndex(where: { $0.id == item.id }) else {
                    flushDeferredVolumeSyncIfNeeded()
                    return
                }
                guard let pcmCfg = await stageDoPFallbackToPCM(
                    from: cfg,
                    item: resolvedItem,
                    at: retryIdx,
                    generation: gen,
                    epoch: startEpoch,
                    logPrefix: "DoP open failed"
                ) else { return }
                let pcmStartFrame = resolvedItem.info?.frame(atSeconds: resolvedItem.cueOffsetSeconds + resumeSeconds) ?? 0
                cfg = pcmCfg
                guard let postStageIdx = queue.firstIndex(where: { $0.id == item.id }) else {
                    flushDeferredVolumeSyncIfNeeded()
                    return
                }
                let retryNextArm = resolveNextPreArm(forCurrentItem: resolvedItem, currentIndex: postStageIdx)
                activeNextArm = retryNextArm
                session?.stageSourceToSinkTrackPreGain(
                    nextOverride: (hasNext: retryNextArm != nil, nextDb: retryNextArm?.preGainDb)
                )
                started = await runFileControl {
                    bridge.start(
                        path, retryNextArm?.path, pcmCfg.outputDevice,
                        pcmCfg.endpointBits, pcmCfg.dspOn, pcmCfg.multiplier,
                        pcmStartFrame, startPaused, false, retryNextArm?.dopEnabled ?? false,
                        pcmCfg.dsdLowPassHz, pcmCfg.dsdGainDb
                    )
                }
                guard gen == startGeneration, !Task.isCancelled,
                      matchesAsyncEpoch(startEpoch) else {
                    if started {
                        await runFileControl { bridge.stop() }
                    }
                    return
                }
            }
            guard started else {
                guard let liveIdx = queue.firstIndex(where: { $0.id == item.id }) else {
                    flushDeferredVolumeSyncIfNeeded()
                    return
                }
                let reason = resolvedItem.info?.unsupportedReason ?? "out=\(cfg.outputDevice) bits=\(cfg.endpointBits) dsp=\(cfg.dspOn) mult=\(cfg.multiplier)"
                handleTrackOpenFailure(at: liveIdx, fileName: resolvedItem.url.lastPathComponent, reason: reason)
                flushDeferredVolumeSyncIfNeeded()
                return
            }
            guard let liveIdx = queue.firstIndex(where: { $0.id == item.id }) else {
                await runFileControl { bridge.stop() }
                guard gen == startGeneration, !Task.isCancelled,
                      matchesAsyncEpoch(startEpoch) else { return }
                setPlaybackActive(playing: false, paused: false, config: nil)
                preArmedNext = nil
                session?.syncReplayGainForActiveTrack()
                session?.stageSourceToSinkTrackPreGain()
                session?.playbackEngine.noteSourceStopped(.localFiles)
                flushDeferredVolumeSyncIfNeeded()
                return
            }
            consecutiveSkipFailures = 0
            session?.log(
                .stream,
                "Library play — \(resolvedItem.url.lastPathComponent) (\(resolvedItem.formatSummary)) out=\(cfg.outputDevice) endpointBits=\(cfg.endpointBits) dsp=\(cfg.dspOn) mult=\(cfg.multiplier)"
            )
            lastError = nil
            currentIndex = liveIdx
            setCurrentCoverData(resolvedItem.metadata?.coverData)
            preArmedNext = activeNextArm
            setLastObservedTransitionGen(bridge.status().transitionGen)
            setPlaybackActive(playing: true, paused: startPaused, config: cfg)
            flushDeferredVolumeSyncIfNeeded()
            syncPreArmedNext()
            currentSeconds = resumeSeconds
            durationSeconds = resolvedItem.effectiveDurationSeconds
            session?.setIsStreaming(true)
            updateNowPlayingChrome(for: resolvedItem, config: cfg)
            if resolvedItem.metadata?.coverData == nil {
                loadCoverArtAsync(for: liveIdx, path: path)
            }
            await startHTTPOutput(play: !startPaused, generation: gen)
            guard gen == startGeneration, !Task.isCancelled,
                  matchesAsyncEpoch(startEpoch) else { return }
            persistQueueState()
            publishNowPlaying(force: true)
        }
    }

    func stageDoPFallbackToPCM(
        from cfg: DownstreamPlaybackConfig,
        item: LocalQueueItem,
        at index: Int,
        generation: UInt64,
        epoch: SessionAsyncEpoch?,
        logPrefix: String
    ) async -> DownstreamPlaybackConfig? {
        dopFallbackGeneration = generation
        let pcmCfg = withDoPDisabled(cfg)
        session?.log(.stream, "\(logPrefix) for \(item.url.lastPathComponent) — falling back to PCM")
        if let info = item.info {
            await prepareHTTPOutput(for: info, config: pcmCfg, generation: generation)
            guard generation == startGeneration, !Task.isCancelled, matchesAsyncEpoch(epoch) else {
                return nil
            }
        }
        session?.stageSourceToSinkControlDSPIfOwned(dspOn: pcmCfg.dspOn, dopActiveOverride: false)
        let liveIdx = queue.firstIndex(where: { $0.id == item.id }) ?? index
        session?.syncReplayGain(
            tags: item.metadata?.replayGain,
            adjacentSameAlbum: isTrackInAlbumSequence(at: liveIdx),
            isDecimatedDSD: item.info?.isDSD == true
        )
        return pcmCfg
    }

    func withDoPDisabled(_ cfg: DownstreamPlaybackConfig) -> DownstreamPlaybackConfig {
        DownstreamPlaybackConfig(
            outputDevice: cfg.outputDevice,
            endpointBits: cfg.endpointBits,
            always24BitPipe: cfg.always24BitPipe,
            always32BitPipe: cfg.always32BitPipe,
            dspOn: cfg.dspOn,
            multiplier: cfg.multiplier,
            outputMode: cfg.outputMode,
            usesLocalDAC: cfg.usesLocalDAC,
            remoteRendererID: cfg.remoteRendererID,
            dspKernel: cfg.dspKernel,
            dopEnabled: false,
            dsdLowPassHz: cfg.dsdLowPassHz,
            dsdGainDb: cfg.dsdGainDb
        )
    }

    func updateNowPlayingChrome(for item: LocalQueueItem, config: DownstreamPlaybackConfig? = nil) {
        if let info = item.info {
            let inputFmt = StreamFormat(
                sampleRate: info.sampleRate,
                bitDepth: info.bitsPerSample,
                channels: info.channels,
                isFloat: false
            )
            let cfg = config ?? activeConfig ?? currentPlaybackConfig(forSampleRate: info.sampleRate, codec: info.codec)
            let pipeFmt = resolvedPipeFormat(for: info, config: cfg)
            session?.inputFormat = inputFmt
            session?.format = pipeFmt
            session?.lan.setDLNAFormat(pipeFmt)
            let trackDuration = item.effectiveDurationSeconds
            durationSeconds = trackDuration > 0 ? trackDuration : info.durationSeconds
        }
        let artist = item.displayArtist
        let title = item.displayTitle
        let cardLine = artist.isEmpty ? title : "\(artist) — \(title)"
        session?.playbackEngine.publishTrackMetadata(
            AudioSourceMetadata(
                title: cardLine,
                album: item.displayAlbum,
                trackKey: item.url.path
            )
        )
        session?.syncReplayGainForActiveTrack()
        publishNowPlaying(force: true)
    }
}
