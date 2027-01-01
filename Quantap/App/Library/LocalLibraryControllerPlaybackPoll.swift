import AppKit
import Foundation

extension LocalLibraryController {
    func pollPlaybackStatus() {
        guard isPlaying else { return }
        let st = fileBridge.status()
        if !st.active {
            if formatSwitchTask != nil || startTask != nil { return }
            recordUnexpectedStop()
            pendingResumeSeconds = currentSeconds
            setPlaybackActive(playing: false, paused: false, config: nil)
            flushDeferredVolumeSyncIfNeeded()
            persistPlaybackPosition()
            publishNowPlaying(force: true)
            session?.playbackEngine.noteSourceStopped(.localFiles)
            return
        }
        setPausedState(st.paused)
        isDoPActive = st.isDoP
        let cueOffset = currentTrack?.cueOffsetSeconds ?? 0
        let trackDuration = currentTrack?.effectiveDurationSeconds ?? 0
        currentSeconds = max(0, st.currentSeconds - cueOffset)
        if trackDuration > 0 {
            durationSeconds = trackDuration
        } else if st.durationSeconds > 0 {
            durationSeconds = max(0, st.durationSeconds - cueOffset)
        }
        if abs(currentSeconds - lastPersistedSeconds) >= 5.0 {
            persistPlaybackPosition()
        }
        if st.transitionGen != lastObservedTransitionGen, startTask == nil {
            setLastObservedTransitionGen(st.transitionGen)
            // C++ GaplessFileStream has consumed mNext and promoted next pre-gain; clear before re-arming.
            preArmedNext = nil
            if let idx = currentIndex, let nextIdx = nextAutoAdvanceIndex(after: idx) {
                currentIndex = nextIdx
                setCurrentCoverData(queue[nextIdx].metadata?.coverData)
                updateNowPlayingChrome(for: queue[nextIdx])
                loadCoverArtAsync(for: nextIdx, path: queue[nextIdx].url.path)
                // C++ already promoted this track's pre-gain at the boundary.
                // Update the stored gain only. syncReplayGain would push the tone now
                // and drop a boundary change that has not reached the DSP yet.
                session?.adoptPromotedReplayGain(
                    tags: queue[nextIdx].metadata?.replayGain,
                    adjacentSameAlbum: isTrackInAlbumSequence(at: nextIdx),
                    isDecimatedDSD: queue[nextIdx].info?.isDSD == true && !isDoPActive
                )
                syncPreArmedNext()
                persistQueueState()
            }
            return
        }
        if st.formatSwitchPending, formatSwitchTask == nil, startTask == nil {
            guard let idx = currentIndex, let nextIdx = nextAutoAdvanceIndex(after: idx) else {
                stop()
                return
            }
            let nextItemID = queue[nextIdx].id
            let nextPath = queue[nextIdx].url.path
            let gen = startGeneration
            let prevReconfigure = reconfigureTask
            let switchEpoch = session?.captureAsyncEpoch()
            formatSwitchTask = Task { @MainActor [weak self] in
                await prevReconfigure?.value
                guard let self else { return }
                defer { if gen == startGeneration { formatSwitchTask = nil } }
                guard gen == startGeneration, !Task.isCancelled,
                      matchesAsyncEpoch(switchEpoch),
                      let probedIdx = queue.firstIndex(where: { $0.id == nextItemID }) else { return }
                if queue[probedIdx].info == nil {
                    let probed = await runDetachedCancellable(priority: .userInitiated) {
                        FilePlaybackBridge.probeMetadata(path: nextPath, loadCover: false)
                    }
                    if let probed {
                        guard gen == startGeneration, !Task.isCancelled,
                              matchesAsyncEpoch(switchEpoch),
                              let mergeIdx = queue.firstIndex(where: { $0.id == nextItemID }) else { return }
                        queue[mergeIdx].mergeProbed(info: probed.info, metadata: probed.metadata)
                    }
                }
                guard gen == startGeneration, !Task.isCancelled,
                      matchesAsyncEpoch(switchEpoch),
                      let preSwitchIdx = queue.firstIndex(where: { $0.id == nextItemID }) else { return }
                let nextCfg = currentPlaybackConfig(forSampleRate: queue[preSwitchIdx].info?.sampleRate, codec: queue[preSwitchIdx].info?.codec)
                if let info = queue[preSwitchIdx].info {
                    await prepareHTTPOutput(for: info, config: nextCfg, generation: gen)
                    guard gen == startGeneration, !Task.isCancelled,
                          matchesAsyncEpoch(switchEpoch) else { return }
                }
                guard let stageIdx = queue.firstIndex(where: { $0.id == nextItemID }) else { return }
                session?.stageSourceToSinkControlDSPIfOwned(dspOn: nextCfg.dspOn, dopActiveOverride: nextCfg.dopEnabled)
                session?.syncReplayGain(
                    tags: queue[stageIdx].metadata?.replayGain,
                    adjacentSameAlbum: isTrackInAlbumSequence(at: stageIdx),
                    isDecimatedDSD: queue[stageIdx].info?.isDSD == true && !nextCfg.dopEnabled
                )
                session?.stageSourceToSinkTrackPreGain(nextOverride: (hasNext: false, nextDb: nil))
                let bridge = fileBridge
                var switched = await runFileControl {
                    bridge.advanceFormatSwitch(nextCfg.endpointBits, nextCfg.multiplier, nextCfg.dopEnabled)
                }
                guard gen == startGeneration, !Task.isCancelled,
                      matchesAsyncEpoch(switchEpoch) else {
                    if switched {
                        await runFileControl { bridge.stop() }
                    }
                    return
                }
                if switched {
                    // advanceFormatSwitch consumed mNext; clear so syncPreArmedNext re-arms even same-path next tracks.
                    preArmedNext = nil
                }
                var resolvedCfg = nextCfg
                if nextCfg.dopEnabled, !switched,
                   let fallbackIdx = queue.firstIndex(where: { $0.id == nextItemID }) {
                    let nextItem = queue[fallbackIdx]
                    guard let pcmCfg = await stageDoPFallbackToPCM(
                        from: nextCfg,
                        item: nextItem,
                        at: fallbackIdx,
                        generation: gen,
                        epoch: switchEpoch,
                        logPrefix: "DoP format-switch failed"
                    ), let postStageIdx = queue.firstIndex(where: { $0.id == nextItemID }) else { return }
                    let nextArm = resolveNextPreArm(forCurrentItem: nextItem, currentIndex: postStageIdx)
                    session?.stageSourceToSinkTrackPreGain(
                        nextOverride: (hasNext: nextArm != nil, nextDb: nextArm?.preGainDb)
                    )
                    let startFrame = nextItem.info?.frame(atSeconds: nextItem.cueOffsetSeconds) ?? 0
                    let pausedNow = isPaused
                    switched = await runFileControl {
                        bridge.start(
                            nextPath, nextArm?.path, pcmCfg.outputDevice,
                            pcmCfg.endpointBits, pcmCfg.dspOn, pcmCfg.multiplier,
                            startFrame, pausedNow, false, nextArm?.dopEnabled ?? false,
                            pcmCfg.dsdLowPassHz, pcmCfg.dsdGainDb
                        )
                    }
                    guard gen == startGeneration, !Task.isCancelled,
                          matchesAsyncEpoch(switchEpoch) else {
                        if switched {
                            await runFileControl { bridge.stop() }
                        }
                        return
                    }
                    if switched {
                        resolvedCfg = pcmCfg
                        preArmedNext = nextArm
                        setLastObservedTransitionGen(bridge.status().transitionGen)
                        currentSeconds = 0
                    }
                }
                if switched, let liveIdx = queue.firstIndex(where: { $0.id == nextItemID }) {
                    consecutiveSkipFailures = 0
                    setPlaybackActive(playing: true, paused: isPaused, config: resolvedCfg)
                    session?.setIsStreaming(true)
                    currentIndex = liveIdx
                    setCurrentCoverData(queue[liveIdx].metadata?.coverData)
                    updateNowPlayingChrome(for: queue[liveIdx], config: resolvedCfg)
                    loadCoverArtAsync(for: liveIdx, path: nextPath)
                    syncPreArmedNext()
                    await startHTTPOutput(play: !isPaused, generation: gen)
                    guard gen == startGeneration, !Task.isCancelled,
                          matchesAsyncEpoch(switchEpoch) else { return }
                    persistQueueState()
                } else if switched {
                    await runFileControl { bridge.stop() }
                    guard gen == startGeneration, !Task.isCancelled,
                          matchesAsyncEpoch(switchEpoch) else { return }
                    setPlaybackActive(playing: false, paused: false, config: nil)
                    preArmedNext = nil
                    session?.syncReplayGainForActiveTrack()
                    session?.stageSourceToSinkTrackPreGain()
                    session?.playbackEngine.noteSourceStopped(.localFiles)
                } else {
                    let failureIdx = queue.firstIndex(where: { $0.id == nextItemID }) ?? nextIdx
                    let name = queue.indices.contains(failureIdx) ? queue[failureIdx].url.lastPathComponent : URL(fileURLWithPath: nextPath).lastPathComponent
                    handleTrackOpenFailure(at: failureIdx, fileName: name, reason: "format-switch failed")
                }
            }
        }
        if st.active, !st.paused,
           startTask == nil,
           cueAdvanceTriggeredGen != startGeneration,
           let idx = currentIndex,
           let current = currentTrack,
           let cueEnd = current.cueEndSeconds,
           st.currentSeconds >= cueEnd - 0.05 {
            guard let nextIdx = nextAutoAdvanceIndex(after: idx) else {
                cueAdvanceTriggeredGen = startGeneration
                pendingResumeSeconds = 0
                currentSeconds = 0
                stop()
                return
            }
            let nextItem = queue[nextIdx]
            let isContiguousSameFile = nextIdx != idx
                && repeatMode != .one
                && nextItem.url == current.url
                && abs((nextItem.cueStartSeconds ?? 0) - cueEnd) < 0.15
            if isContiguousSameFile {
                if queue[nextIdx].info == nil {
                    queue[nextIdx].info = current.info
                }
                if queue[nextIdx].metadata?.replayGain == nil, let rg = current.metadata?.replayGain {
                    queue[nextIdx].metadata?.replayGain = rg
                }
                currentIndex = nextIdx
                currentSeconds = max(0, st.currentSeconds - nextItem.cueOffsetSeconds)
                durationSeconds = queue[nextIdx].effectiveDurationSeconds
                updateNowPlayingChrome(for: queue[nextIdx])
                syncPreArmedNext()
                persistQueueState()
            } else {
                cueAdvanceTriggeredGen = startGeneration
                startQueueItem(at: nextIdx)
                persistQueueState()
            }
            return
        }
        if st.reachedEOF, !st.formatSwitchPending, startTask == nil {
            if let idx = currentIndex, let nextIdx = nextAutoAdvanceIndex(after: idx) {
                startQueueItem(at: nextIdx)
                persistQueueState()
            } else {
                pendingResumeSeconds = 0
                currentSeconds = 0
                stop()
            }
        } else {
            publishNowPlaying(force: false)
        }
    }
}
