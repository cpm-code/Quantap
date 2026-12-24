import CoreAudio
import Foundation

extension SessionDeviceController {
    func refreshAudioDevices() {
        guard let session, !session.isPreview else { return }
        let job = supersedeDACRetargetJobs(.deviceList)
        let selectedLoop = session.devices.selectedLoopbackID
        let selectedMon = session.devices.selectedMonitorID
        let excludeLoopback = session.usesLoopback
        let storedMonitorUID = AppSettingsStore.defaults.string(forKey: StreamSession.selectedMonitorUIDKey)
        session.devices.deviceListRefreshTask = Task.detached(priority: .userInitiated) { [weak session] in
            let allDevices = HALAudioDevice.all()
            let loopDevs = HALAudioDevice.loopbacks(from: allDevices)
            if Task.isCancelled { return }
            let pick: AudioObjectID = if selectedLoop != 0, loopDevs.contains(where: { $0.id == selectedLoop }) {
                selectedLoop
            } else {
                HALAudioDevice.pickLoopback(from: loopDevs)?.id ?? loopDevs.first?.id ?? 0
            }
            let loopName = loopDevs.first(where: { $0.id == pick })?.name ?? "—"
            let exclude: AudioObjectID? = excludeLoopback ? pick : nil
            let monitors = HALAudioDevice.pickableMonitors(from: allDevices, excluding: exclude)
            if Task.isCancelled { return }
            let preferredUID = HALAudioDevice.usablePreferredUID(stored: storedMonitorUID, in: monitors)
            let monPick = HALAudioDevice.resolvedMonitorID(previous: selectedMon, devices: monitors, preferredUID: preferredUID)
            let listed = monitors.map { ($0.id, $0.uid) }
            let previousGone = selectedMon != 0 && !HALMonitorList.contains(selectedMon, devices: listed)
            let uidReappeared = preferredUID.map { uid in
                !uid.isEmpty && monitors.contains(where: { $0.uid == uid })
            } ?? false
            let newUID = monitors.first(where: { $0.id == monPick })?.uid
            guard let session else { return }
            let refreshPlan = await MainActor.run { () -> (action: MonitorDeviceRefreshAction, chosen: AudioObjectID)? in
                guard !session.devices.deviceListJobShouldAbort(job) else { return nil }
                let live = session.devices.selectedMonitorID
                let previousUID = session.devices.monitorDevices.first(where: { $0.id == live })?.uid
                let liveUID = monitors.first(where: { $0.id == live })?.uid
                var chosen: UInt32 = 0
                var actionCode: Int32 = 0
                var resetVolumePick: Int32 = 0
                quantap_hal_monitor_refresh_plan(
                    live,
                    selectedMon,
                    monPick,
                    HALMonitorList.contains(live, devices: listed) ? 1 : 0,
                    previousGone ? 1 : 0,
                    uidReappeared ? 1 : 0,
                    session.usesLocalDAC ? 1 : 0,
                    (previousUID ?? "") != (newUID ?? "") ? 1 : 0,
                    (newUID ?? "").isEmpty ? 0 : 1,
                    (previousUID ?? "") != (liveUID ?? "") ? 1 : 0,
                    (previousUID ?? "") != (newUID ?? "") ? 1 : 0,
                    &chosen,
                    &actionCode,
                    &resetVolumePick
                )
                if resetVolumePick != 0 {
                    session.volume.resetDevicePickState()
                }
                session.setIfChanged(\.devices.loopbackDevices, loopDevs)
                session.setIfChanged(\.devices.selectedLoopbackID, pick)
                session.setIfChanged(\.devices.loopbackDeviceName, loopName)
                session.setIfChanged(\.devices.monitorDevices, monitors)
                session.setIfChanged(\.devices.selectedMonitorID, chosen)
                let chosenName = monitors.first { $0.id == chosen }?.displayName ?? "—"
                session.setIfChanged(\.devices.monitorOutputName, chosenName)
                session.output.refreshUSBChainForSelectedMonitor()
                session.localRenderer.outputDeviceID = chosen
                session.devices.refreshCaptureSources()
                session.volume.refreshHardwareVolumeSupport()
                session.syncCaptureUI()
                return (MonitorDeviceRefreshAction(cCode: actionCode), chosen)
            }
            guard let refreshPlan else { return }
            let stillCurrent = await MainActor.run { !session.devices.deviceListJobShouldAbort(job) }
            guard stillCurrent else { return }
            switch refreshPlan.action {
            case .unplug:
                await session.devices.handleMonitorUnplugged(replacement: refreshPlan.chosen)
            case .replug:
                await session.devices.handleMonitorReplugged(replacement: refreshPlan.chosen)
            case .preferredAppearHandshake:
                await MainActor.run {
                    guard !session.devices.deviceListJobShouldAbort(job) else { return }
                    session.devices.retargetLocalDACSinkIfStreaming()
                }
            case .none:
                break
            }
        }
    }

    func startHardwareDeviceWatcher() {
        session.devices.startHardwareDeviceWatcher(isPreview: session.isPreview) { [weak self] in
            self?.scheduleHardwareDeviceRefresh()
        }
    }

    func scheduleHardwareDeviceRefresh() {
        guard let session else { return }
        session.devices.scheduleHardwareDeviceRefresh { [weak self] in
            self?.refreshAudioDevices()
        }
    }

    func handleMonitorUnplugged(replacement: AudioObjectID) async {
        session.log(.stream, "Local DAC disconnected — refreshed device list")
        let adopted = quantap_sourcesink_unplug_recovery_device()
        if adopted != 0 {
            session.setIfChanged(\.devices.selectedMonitorID, adopted)
            session.localRenderer.outputDeviceID = adopted
            let adoptedName = session.devices.monitorDevices.first { $0.id == adopted }?.displayName ?? session.devices.monitorOutputName
            session.setIfChanged(\.devices.monitorOutputName, adoptedName)
            session.devices.clearStaleDACCardClock()
            if adopted != replacement {
                session.volume.resetDevicePickState()
                session.output.refreshUSBChainForSelectedMonitor()
                session.volume.refreshHardwareVolumeSupport()
            }
            await session.output.handshakeRendererCaps()
            if session.isMusicSource {
                session.applyRememberedMusicChain()
                if session.format.sampleRate >= StreamFormat.minRate {
                    session.httpAdoptPackedPipe(session.format)
                }
            } else if session.playbackEngine.activeSourceKind == .localFiles {
                if shouldResumeAfterDeviceChange(), session.localLibrary.wasPlayingBeforeDeviceChange {
                    session.localLibrary.resumeAfterDeviceChange()
                } else {
                    session.playbackEngine.applyDownstreamChange(reason: "DAC unplug recovery")
                }
            } else {
                session.playbackEngine.applyDownstreamChange(reason: "DAC unplug recovery")
            }
            session.syncCaptureUI()
            return
        }
        if session.output.sourceToSinkLive || session.output.sourceToSinkExclusive {
            session.volume.sourceToSinkFadeOutThenHold(frames: StreamSession.dacSwitchFadeOut)
        }
        let replacementDevice = session.devices.monitorDevices.first(where: { $0.id == replacement })
        let unsafe = replacementDevice.map { HALAudioDevice.outputIsUnsafe($0) } ?? true
        if quantap_hal_monitor_may_adopt_replacement(replacement, unsafe ? 1 : 0) == 0 {
            session.output.monitorLive = false
            if session.usesRemoteHTTP {
                session.syncCaptureUI()
                session.log(.stream, "Local DAC disconnected — remote renderer continues")
                return
            }
            session.log(.error, "No Local DAC after unplug — waiting for a device")
            await stopStreamingForDACChange()
            return
        }
        session.localRenderer.outputDeviceID = replacement
        session.log(.stream, "Local DAC → \(session.devices.monitorOutputName)")
        retargetLocalDACSinkIfStreaming()
    }

    func handleMonitorReplugged(replacement: AudioObjectID) async {
        session.log(.stream, "Local DAC returned — \(session.devices.monitorOutputName)")
        if session.output.sourceToSinkLive || session.output.sourceToSinkExclusive {
            session.volume.sourceToSinkFadeOutThenHold(frames: StreamSession.dacSwitchFadeOut)
        }
        session.localRenderer.outputDeviceID = replacement
        retargetLocalDACSinkIfStreaming()
    }

    func retargetLocalDACSinkIfStreaming() {
        guard session.usesLocalDAC else { return }
        let job = supersedeDACRetargetJobs(.pipeRetarget)
        clearStaleDACCardClock()
        session.devices.dacRetargetTask = Task { @MainActor [weak self] in
            guard let self, await runDACRetargetHead(job) else { return }
            await finishLocalDACRetarget(job: job, reason: "DAC retarget")
        }
    }

    func persistSelectedMonitorUID(_ id: AudioObjectID) {
        session.devices.persistSelectedMonitorUID(id, isPreview: session.isPreview)
    }

    func uidList(_ key: String) -> [String] {
        AppSettingsStore.defaults.stringArray(forKey: key) ?? []
    }

    func insertUID(_ uid: String, key: String) {
        guard !session.isPreview, !uid.isEmpty else { return }
        var ids = uidList(key)
        if !ids.contains(uid) {
            ids.append(uid)
            AppSettingsStore.defaults.set(ids, forKey: key)
        }
    }

    func stopStreamingForDACChange() async {
        session.output.cancelBindTask()
        if session.isPreview {
            if session.playbackEngine.activeSourceKind == .localFiles {
                session.localLibrary.noteStoppedForDeviceChange()
            }
            guard session.isStreaming else { return }
            session.isStreaming = false
            session.phase = .monitoring
            session.reclockPhase = .matching
            session.captureModel.status = "Preview idle — no HAL"
            return
        }
        quantap_sourcesink_note_device_change_stop()
        if session.playbackEngine.activeSourceKind == .localFiles {
            session.localLibrary.noteStoppedForDeviceChange()
        }
        guard session.isStreaming else { return }
        session.isStreaming = false
        session.phase = .monitoring
        session.output.noteStreamingStopped()
        await session.output.stopHTTPRendererTransportJoiningChrome()
        if session.lan.dlnaStatus.kind != Int32(quantapDLNATransportFailed) {
            session.captureModel.status = session.output.canStartTap
                ? "Switching output — \(session.output.outputSinkName)"
                : OutputSinkChrome.startBlockedLine
        }
    }

    func selectedMonitorOutputIsUnsafe() -> Bool {
        guard session.devices.selectedMonitorID != 0 else { return false }
        guard let device = session.devices.monitorDevices.first(where: { $0.id == session.devices.selectedMonitorID }) else { return true }
        return HALAudioDevice.outputIsUnsafe(device)
    }

    func shouldResumeAfterDeviceChange() -> Bool {
        let device = session.devices.monitorDevices.first(where: { $0.id == session.devices.selectedMonitorID })
        let unsafe = device.map { HALAudioDevice.outputIsUnsafe($0) } ?? true
        return quantap_sourcesink_device_change_should_resume(session.devices.selectedMonitorID, unsafe ? 1 : 0) != 0
    }

    /// After the shared retarget head, Start only when C++ still wants the resume.
    private func finishLocalDACRetarget(job: UInt64, reason: String) async {
        let resume = shouldResumeAfterDeviceChange()
        if session.playbackEngine.activeSourceKind == .localFiles {
            if resume {
                session.localLibrary.resumeAfterDeviceChange()
            } else if session.localLibrary.isPlaying {
                session.playbackEngine.applyDownstreamChange(reason: reason)
            }
            return
        }
        guard session.isMusicSource else { return }
        if !resume, !session.enginePlaying {
            session.output.prepareLocalDACSink(format: session.format)
            return
        }
        if session.dsp.isUpsamplingEnabled {
            guard !localDACRetargetJobShouldAbort(job) else { return }
        }
        session.output.prepareLocalDACSink(format: session.format)
        let pipe = session.analyser.pipeFormat(for: session.analyser.tapClockFormat())
        guard await rebuildPipeIfDACMismatch(pipe, job: job, reason: reason) else { return }
        if resume {
            await session.output.startStreaming()
            guard !localDACRetargetJobShouldAbort(job) else { return }
        }
        if session.output.serverReady {
            await session.output.armRendererURILoggingFailure(play: resume || session.enginePlaying)
            guard !localDACRetargetJobShouldAbort(job) else { return }
        }
        await session.output.reopenLocalDACIfNominalLagsPipe(pipe)
    }

    /// Devices the Local DAC menu shows. Display and wireless outputs stay out of the list.
    var listedMonitorDevices: [HALAudioDevice] {
        session.devices.monitorDevices.filter(HALAudioDevice.mayPickAsMonitor)
    }

    func setMonitorOutput(_ id: AudioObjectID) {
        guard id != 0, id != session.devices.selectedMonitorID else { return }
        if session.usesLoopback, id == session.devices.selectedLoopbackID { return }
        guard let device = session.devices.monitorDevices.first(where: { $0.id == id }) else {
            session.log(.error, "Local DAC is no longer available")
            refreshAudioDevices()
            return
        }
        guard HALAudioDevice.mayPickAsMonitor(device) else {
            session.log(.error, "Local DAC does not accept a display or wireless output")
            refreshAudioDevices()
            return
        }
        applyMonitorOutputSelection(id)
    }

    func applyMonitorOutputSelection(_ id: AudioObjectID) {
        guard let device = session.devices.monitorDevices.first(where: { $0.id == id }),
              HALAudioDevice.mayPickAsMonitor(device) else { return }
        if quantap_hal_monitor_pick_should_retarget(session.devices.selectedMonitorID, id) == 0 { return }
        session.volume.resetDevicePickState()
        session.setIfChanged(\.devices.selectedMonitorID, id)
        let monitorName = session.devices.monitorDevices.first(where: { $0.id == id })?.displayName ?? "—"
        session.setIfChanged(\.devices.monitorOutputName, monitorName)
        session.output.refreshUSBChainForSelectedMonitor()
        persistSelectedMonitorUID(id)
        clearStaleDACCardClock()
        if session.isPreview { return }
        let job = supersedeDACRetargetJobs(.dacPick)
        if session.output.sourceToSinkLive || session.output.sourceToSinkExclusive {
            session.volume.sourceToSinkFadeOutThenHold(frames: StreamSession.dacSwitchFadeOut)
        }
        session.log(.stream, "Local DAC → \(session.devices.monitorOutputName)")
        session.localRenderer.outputDeviceID = session.devices.selectedMonitorID
        session.volume.refreshHardwareVolumeSupport()
        session.devices.dacRetargetTask = Task { @MainActor [weak self] in
            guard let self, await runDACRetargetHead(job) else { return }
            await finishLocalDACRetarget(job: job, reason: "DAC max depth")
        }
    }

    /// Shared head of a DAC retarget job; false once a newer job supersedes it.
    private func runDACRetargetHead(_ job: UInt64) async -> Bool {
        guard !localDACRetargetJobShouldAbort(job) else { return false }
        await stopStreamingForDACChange()
        await session.output.stopLocalDACIfBoundToOtherDevice()
        guard !localDACRetargetJobShouldAbort(job) else { return false }
        await session.output.handshakeRendererCaps()
        guard !localDACRetargetJobShouldAbort(job) else { return false }
        if session.isMusicSource {
            session.applyRememberedMusicChain()
            if session.format.sampleRate >= StreamFormat.minRate {
                session.httpAdoptPackedPipe(session.format)
            }
        }
        return true
    }

    /// Rebuilds the packed pipe when the DAC no longer matches it or lags its rate; false once superseded.
    private func rebuildPipeIfDACMismatch(_ pipe: StreamFormat, job: UInt64, reason: String) async -> Bool {
        let dacRateLags = await session.output.localDACNominalLagsPipeAsync(pipe)
        guard !Task.isCancelled, !localDACRetargetJobShouldAbort(job) else { return false }
        guard pipe.sampleRate >= StreamFormat.minRate, !session.analyser.outputPipeMatches(pipe) || dacRateLags else { return true }
        await session.rebuildPackedPipeNow(reason: dacRateLags && session.analyser.outputPipeMatches(pipe) ? "DAC rate reopen" : reason)
        return !localDACRetargetJobShouldAbort(job)
    }

    func applyMonitorDevices(_ list: [HALAudioDevice], handshake: Bool = true) {
        session.setIfChanged(\.devices.monitorDevices, list)
        let preferredUID = HALAudioDevice.usablePreferredUID(
            stored: AppSettingsStore.defaults.string(forKey: StreamSession.selectedMonitorUIDKey),
            in: list
        )
        let resolvedID = HALAudioDevice.resolvedMonitorID(
            previous: session.devices.selectedMonitorID,
            devices: list,
            preferredUID: preferredUID
        )
        session.setIfChanged(\.devices.selectedMonitorID, resolvedID)
        let resolvedName = list.first(where: { $0.id == session.devices.selectedMonitorID })?.displayName ?? "—"
        session.setIfChanged(\.devices.monitorOutputName, resolvedName)
        session.output.refreshUSBChainForSelectedMonitor()
        session.localRenderer.outputDeviceID = session.devices.selectedMonitorID
        session.volume.refreshHardwareVolumeSupport()
        if handshake {
            let task = Task { @MainActor [weak session] in
                guard let session else { return }
                await session.output.handshakeRendererCaps()
            }
            session.teardownBag.replaceTask(task, forKey: "handshakeCaps")
        }
    }

    func setSelectedLoopback(_ id: AudioObjectID) {
        if !session.usesLoopback,
           !MixDumpHAL.mayRememberLoopback(tapMinted: session.captureModel.tapTCCClientMinted, ioStartArmed: session.captureModel.tapIOStartArmed) {
            session.log(.info, "Mix dump is locked after Allow.")
            return
        }
        session.setIfChanged(\.devices.selectedLoopbackID, id)
        let loopName = session.devices.loopbackDevices.first(where: { $0.id == id })?.name ?? "—"
        session.setIfChanged(\.devices.loopbackDeviceName, loopName)
        if session.isPreview { return }
        if session.devices.selectedMonitorID == id {
            applyMonitorDevices(HALMainSignpost.measure("monitors") { HALAudioDevice.monitors(excluding: id) })
        }
        guard session.usesLoopback else {
            let task = Task { [weak session] in
                guard let session else { return }
                await session.hijackLoopback(to: id)
            }
            session.teardownBag.replaceTask(task, forKey: "selectLoopback")
            return
        }
        let task = Task { [weak session] in
            guard let session else { return }
            if session.enginePlaying {
                await session.output.stopStreaming()
                guard !Task.isCancelled else { return }
                await session.output.startStreaming()
            } else if session.captureModel.isTapAllowed {
                session.output.armTap(force: true)
            }
        }
        session.teardownBag.replaceTask(task, forKey: "selectLoopback")
    }
}
