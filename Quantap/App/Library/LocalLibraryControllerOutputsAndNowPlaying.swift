import Foundation

extension LocalLibraryController {
    func prepareHTTPOutput(for info: LocalAudioFileInfo, config: DownstreamPlaybackConfig, generation: UInt64) async {
        guard let session, session.usesHTTPOut else { return }
        let pipeFmt = resolvedPipeFormat(for: info, config: config)
        session.format = pipeFmt
        session.lan.setDLNAFormat(pipeFmt)
        session.httpAdoptPackedPipe(pipeFmt)
        session.output.attachOutputRings(format: pipeFmt)
        do {
            try await session.output.ensureMediaServerRunning(format: pipeFmt)
        } catch {
            session.log(.error, "Library media server failed — \(error.localizedDescription)")
        }
        guard generation == startGeneration, !Task.isCancelled else { return }
    }

    func cancelHTTPOutputTask() {
        httpOutputLatestTask.cancel()
    }

    func scheduleHTTPOutputResume(generation: UInt64) {
        httpOutputLatestTask.run { [weak self] token in
            guard let self, httpOutputLatestTask.isCurrent(token) else { return }
            await startHTTPOutput(play: true, generation: generation)
        }
    }

    func startHTTPOutput(play: Bool, generation: UInt64) async {
        guard let session, session.usesHTTPOut, generation == startGeneration, !Task.isCancelled else { return }
        if play {
            guard isPlaying, !isPaused else { return }
        }
        session.output.noteHTTPIdleRearmMusic()
        if session.usesLocalRenderer {
            do {
                try await session.output.armLocalTestRenderer(play: play)
            } catch {
                if !AVTransport.isCancellationError(error) {
                    session.log(.error, "Library local renderer failed — \(error.localizedDescription)")
                }
            }
        } else if session.usesRemoteHTTP, play {
            if session.output.httpSinkIdle {
                let reason = session.output.httpSinkIdleReason
                if !reason.isEmpty {
                    session.log(.stream, reason)
                }
                setPausedState(true)
                let bridge = fileBridge
                enqueueFileControl {
                    bridge.setPaused(true)
                }
                session.output.beginChromeListenStop()
                persistPlaybackPosition()
                publishNowPlaying(force: true)
                return
            }
            await session.output.playRemoteHTTP()
        }
        if play, !isPlaying || isPaused {
            session.output.beginChromeListenStop()
            return
        }
        guard generation == startGeneration, !Task.isCancelled else { return }
    }

    func pauseOrStopHTTPOutput() {
        cancelHTTPOutputTask()
        guard let session, session.usesHTTPOut else { return }
        session.output.beginChromeListenStop()
    }

    func handleTrackOpenFailure(at index: Int, fileName: String, reason: String) {
        let msg = loc("Unable to play \(fileName)")
        lastError = msg
        session?.log(.error, "Library play failed — \(msg) (\(reason))")
        consecutiveSkipFailures += 1
        let canSkip = queue.count > 1 && consecutiveSkipFailures < queue.count
        if canSkip, let nextIdx = nextAutoAdvanceIndex(after: index), nextIdx != index {
            session?.captureModel.status = loc("Skipped \(fileName)")
            startQueueItem(at: nextIdx)
            return
        }
        stop()
        lastError = msg
        session?.captureModel.status = msg
    }

    func activateNowPlaying() {
        nowPlaying.activate { [weak self] action in
            guard let self else { return false }
            return handleRemoteCommand(action)
        }
        publishNowPlaying(force: true)
    }

    func deactivateNowPlaying() {
        nowPlaying.deactivate()
    }

    func publishNowPlaying(force: Bool = false) {
        guard nowPlaying.isActive else { return }
        guard let track = currentTrack else {
            nowPlaying.clear()
            return
        }
        let snapshot = NowPlayingSnapshot(
            title: track.displayTitle,
            artist: track.displayArtist,
            album: track.displayAlbum,
            durationSeconds: durationSeconds > 0 ? durationSeconds : track.effectiveDurationSeconds,
            elapsedSeconds: currentSeconds,
            isPlaying: isPlaying,
            isPaused: isPaused,
            artworkData: currentCoverData ?? track.metadata?.coverData,
            canPlayNext: canPlayNext,
            canPlayPrevious: canPlayPrevious
        )
        nowPlaying.publish(snapshot, force: force)
    }

    func handleRemoteCommand(_ action: NowPlayingRemoteAction) -> Bool {
        switch action {
        case .play:
            if isPlaying {
                if isPaused { togglePlayPause() }
                return true
            }
            guard !queue.isEmpty else { return false }
            togglePlayPause()
            return true
        case .pause:
            guard isPlaying else { return false }
            if !isPaused { togglePlayPause() }
            return true
        case .togglePlayPause:
            guard isPlaying || !queue.isEmpty else { return false }
            togglePlayPause()
            return true
        case .nextTrack:
            guard canPlayNext else { return false }
            playNext()
            return true
        case .previousTrack:
            guard canPlayPrevious else { return false }
            playPrevious()
            return true
        case .seek(let seconds):
            guard isPlaying, durationSeconds > 0 else { return false }
            seek(toSeconds: seconds)
            return true
        }
    }
}
