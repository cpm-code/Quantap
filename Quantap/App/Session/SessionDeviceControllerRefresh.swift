import CoreAudio
import Foundation

extension SessionDeviceController {
    func refreshAudioDevices() {
        guard let session, !session.isPreview else { return }
        let job = supersedeDACRetargetJobs(.deviceList)
        let selectedLoop = selectedLoopbackID
        let selectedMon = selectedMonitorID
        let excludeLoopback = session.playbackEngine.capturesFromLoopback
        let storedMonitorUID = AppSettingsStore.defaults.string(forKey: StreamSession.selectedMonitorUIDKey)
        deviceListRefreshTask = Task.detached(priority: .userInitiated) { [weak session] in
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
                session.devices.setSelectedLoopbackID(pick)
                session.setIfChanged(\.devices.loopbackDeviceName, loopName)
                session.setIfChanged(\.devices.monitorDevices, monitors)
                session.devices.setSelectedMonitorID(chosen)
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
                    session.applySavedOutputProfileIfBound()
                    session.devices.retargetLocalDACSinkIfStreaming()
                }
            case .none:
                break
            }
        }
    }

    func startHardwareDeviceWatcher() {
        guard let session else { return }
        startHardwareDeviceWatcher(isPreview: session.isPreview) { [weak self] in
            self?.scheduleHardwareDeviceRefresh()
        }
    }

    func scheduleHardwareDeviceRefresh() {
        guard session != nil else { return }
        scheduleHardwareDeviceRefresh { [weak self] in
            self?.refreshAudioDevices()
        }
    }

    func handleMonitorUnplugged(replacement: AudioObjectID) async {
        guard let session else { return }
        session.log(.stream, "Local DAC disconnected — refreshed device list")
        let adopted = quantap_sourcesink_unplug_recovery_device()
        if adopted != 0 {
            session.devices.setSelectedMonitorID(adopted)
            session.localRenderer.outputDeviceID = adopted
            let adoptedName = monitorDevices.first { $0.id == adopted }?.displayName ?? monitorOutputName
            session.setIfChanged(\.devices.monitorOutputName, adoptedName)
            clearStaleDACCardClock()
            if adopted != replacement {
                session.volume.resetDevicePickState()
                session.output.refreshUSBChainForSelectedMonitor()
                session.volume.refreshHardwareVolumeSupport()
            }
            session.applySavedOutputProfileIfBound()
            session.playbackEngine.activeSource.noteStoppedForDeviceChange(in: session.playbackEngine)
            let retargetGen = dacRetargetGeneration
            await session.output.handshakeRendererCaps()
            guard !Task.isCancelled,
                  let session = self.session,
                  session.devices.selectedMonitorID == adopted,
                  dacRetargetGeneration == retargetGen else { return }
            session.playbackEngine.activeSource.handleDACUnplugRecovery(
                shouldResume: shouldResumeAfterDeviceChange(),
                in: session.playbackEngine
            )
            session.syncCaptureUI()
            return
        }
        if session.output.sourceToSinkLive || session.output.sourceToSinkExclusive {
            session.volume.sourceToSinkFadeOutThenHold(frames: StreamSession.dacSwitchFadeOut)
        }
        let replacementDevice = monitorDevices.first(where: { $0.id == replacement })
        let unsafe = replacementDevice.map { HALAudioDevice.outputIsUnsafe($0) } ?? true
        if quantap_hal_monitor_may_adopt_replacement(replacement, unsafe ? 1 : 0) == 0 {
            session.output.setMonitorLive(false)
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
        session.applySavedOutputProfileIfBound()
        session.log(.stream, "Local DAC → \(monitorOutputName)")
        retargetLocalDACSinkIfStreaming()
    }

    func handleMonitorReplugged(replacement: AudioObjectID) async {
        guard let session else { return }
        session.log(.stream, "Local DAC returned — \(monitorOutputName)")
        if session.output.sourceToSinkLive || session.output.sourceToSinkExclusive {
            session.volume.sourceToSinkFadeOutThenHold(frames: StreamSession.dacSwitchFadeOut)
        }
        session.localRenderer.outputDeviceID = replacement
        session.applySavedOutputProfileIfBound()
        retargetLocalDACSinkIfStreaming()
    }

    func retargetLocalDACSinkIfStreaming() {
        guard let session, session.usesLocalDAC else { return }
        let job = supersedeDACRetargetJobs(.pipeRetarget)
        clearStaleDACCardClock()
        dacRetargetTask = Task { @MainActor [weak self] in
            guard let self, await runDACRetargetHead(job) else { return }
            await finishLocalDACRetarget(job: job, reason: "DAC retarget")
        }
    }

    func persistSelectedMonitorUID(_ id: AudioObjectID) {
        guard let session else { return }
        persistSelectedMonitorUID(id, isPreview: session.isPreview)
    }

    func uidList(_ key: String) -> [String] {
        AppSettingsStore.defaults.stringArray(forKey: key) ?? []
    }

    func insertUID(_ uid: String, key: String) {
        guard let session, !session.isPreview, !uid.isEmpty else { return }
        var ids = uidList(key)
        if !ids.contains(uid) {
            ids.append(uid)
            AppSettingsStore.defaults.set(ids, forKey: key)
        }
    }

    func stopStreamingForDACChange() async {
        guard let session else { return }
        session.output.cancelBindTask()
        if session.isPreview {
            session.playbackEngine.activeSource.noteStoppedForDeviceChange(in: session.playbackEngine)
            guard session.isStreaming else { return }
            session.setIsStreaming(false)
            session.phase = .monitoring
            session.reclockPhase = .matching
            session.captureModel.status = "Preview idle — no HAL"
            return
        }
        quantap_sourcesink_note_device_change_stop()
        session.playbackEngine.activeSource.noteStoppedForDeviceChange(in: session.playbackEngine)
        guard session.isStreaming else { return }
        session.setIsStreaming(false)
        session.phase = .monitoring
        session.output.noteStreamingStopped()
        await session.output.stopHTTPRendererTransportJoiningChrome()
        guard !Task.isCancelled, let session = self.session else { return }
        if session.lan.dlnaStatus.kind != Int32(quantapDLNATransportFailed) {
            session.captureModel.status = session.output.canStartTap
                ? "Switching output — \(session.output.outputSinkName)"
                : OutputSinkChrome.startBlockedLine
        }
    }

    func selectedMonitorOutputIsUnsafe() -> Bool {
        guard selectedMonitorID != 0 else { return false }
        guard let device = monitorDevices.first(where: { $0.id == selectedMonitorID }) else { return true }
        return HALAudioDevice.outputIsUnsafe(device)
    }

    func shouldResumeAfterDeviceChange() -> Bool {
        let device = monitorDevices.first(where: { $0.id == selectedMonitorID })
        let unsafe = device.map { HALAudioDevice.outputIsUnsafe($0) } ?? true
        return quantap_sourcesink_device_change_should_resume(selectedMonitorID, unsafe ? 1 : 0) != 0
    }

    /// After the shared retarget head, Start only when C++ still wants the resume.
    private func finishLocalDACRetarget(job: UInt64, reason: String) async {
        guard let session else { return }
        let resume = shouldResumeAfterDeviceChange()
        await session.playbackEngine.activeSource.finishLocalDACRetarget(
            job: job,
            resume: resume,
            reason: reason,
            in: session.playbackEngine
        )
    }

    /// Devices the Local DAC menu shows. Display and wireless outputs stay out of the list.
    var listedMonitorDevices: [HALAudioDevice] {
        monitorDevices.filter(HALAudioDevice.mayPickAsMonitor)
    }

    func setMonitorOutput(_ id: AudioObjectID) {
        guard let session, id != 0, id != selectedMonitorID else { return }
        if session.playbackEngine.capturesFromLoopback, id == selectedLoopbackID { return }
        guard let device = monitorDevices.first(where: { $0.id == id }) else {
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
        guard let session,
              let device = monitorDevices.first(where: { $0.id == id }),
              HALAudioDevice.mayPickAsMonitor(device) else { return }
        if quantap_hal_monitor_pick_should_retarget(selectedMonitorID, id) == 0 { return }
        session.volume.resetDevicePickState()
        session.devices.setSelectedMonitorID(id)
        let monitorName = monitorDevices.first(where: { $0.id == id })?.displayName ?? "—"
        session.setIfChanged(\.devices.monitorOutputName, monitorName)
        session.output.refreshUSBChainForSelectedMonitor()
        persistSelectedMonitorUID(id)
        clearStaleDACCardClock()
        if session.isPreview {
            session.applySavedOutputProfileIfBound()
            return
        }
        let job = supersedeDACRetargetJobs(.dacPick)
        if session.output.sourceToSinkLive || session.output.sourceToSinkExclusive {
            session.volume.sourceToSinkFadeOutThenHold(frames: StreamSession.dacSwitchFadeOut)
        }
        session.log(.stream, "Local DAC → \(monitorOutputName)")
        session.localRenderer.outputDeviceID = selectedMonitorID
        session.volume.refreshHardwareVolumeSupport()
        dacRetargetTask = Task { @MainActor [weak self] in
            guard let self, await runDACRetargetHead(job) else { return }
            await finishLocalDACRetarget(job: job, reason: "DAC max depth")
        }
    }

    /// Shared head of a DAC retarget job; false once a newer job supersedes it.
    private func runDACRetargetHead(_ job: UInt64) async -> Bool {
        guard !localDACRetargetJobShouldAbort(job), session != nil else { return false }
        await stopStreamingForDACChange()
        guard let session else { return false }
        await session.output.stopLocalDACIfBoundToOtherDevice()
        guard !localDACRetargetJobShouldAbort(job), let session = self.session else { return false }
        await session.output.handshakeRendererCaps()
        guard !localDACRetargetJobShouldAbort(job), let session = self.session else { return false }
        pendingBoundProfileMonitorID = nil
        session.applySavedOutputProfileIfBound()
        session.playbackEngine.activeSource.prepareForDACRetarget(in: session.playbackEngine)
        return true
    }

    /// Rebuilds the packed pipe when the DAC no longer matches it or lags its rate; false once superseded.
    func rebuildPipeIfDACMismatch(_ pipe: StreamFormat, job: UInt64, reason: String) async -> Bool {
        guard let session else { return false }
        let dacRateLags = await session.output.localDACNominalLagsPipeAsync(pipe)
        guard !Task.isCancelled, !localDACRetargetJobShouldAbort(job), let session = self.session else { return false }
        guard pipe.sampleRate >= StreamFormat.minRate, !session.analyser.outputPipeMatches(pipe) || dacRateLags else { return true }
        await session.rebuildPackedPipeNow(reason: dacRateLags && session.analyser.outputPipeMatches(pipe) ? "DAC rate reopen" : reason)
        return !localDACRetargetJobShouldAbort(job)
    }

    func applyMonitorDevices(_ list: [HALAudioDevice], handshake: Bool = true) {
        guard let session else { return }
        let previousID = selectedMonitorID
        session.setIfChanged(\.devices.monitorDevices, list)
        let preferredUID = HALAudioDevice.usablePreferredUID(
            stored: AppSettingsStore.defaults.string(forKey: StreamSession.selectedMonitorUIDKey),
            in: list
        )
        let resolvedID = HALAudioDevice.resolvedMonitorID(
            previous: selectedMonitorID,
            devices: list,
            preferredUID: preferredUID
        )
        session.devices.setSelectedMonitorID(resolvedID)
        let resolvedName = list.first(where: { $0.id == selectedMonitorID })?.displayName ?? "—"
        session.setIfChanged(\.devices.monitorOutputName, resolvedName)
        session.output.refreshUSBChainForSelectedMonitor()
        session.localRenderer.outputDeviceID = selectedMonitorID
        session.volume.refreshHardwareVolumeSupport()
        if handshake {
            if resolvedID != previousID {
                pendingBoundProfileMonitorID = resolvedID != 0 ? resolvedID : nil
            }
            let task = Task { @MainActor [weak session] in
                guard let session else { return }
                let completed = await session.output.handshakeRendererCaps()
                guard completed, !Task.isCancelled,
                      session.devices.selectedMonitorID == resolvedID,
                      session.devices.pendingBoundProfileMonitorID == resolvedID else { return }
                session.devices.pendingBoundProfileMonitorID = nil
                session.applySavedOutputProfileIfBound()
            }
            session.teardownBag.replaceTask(task, forKey: "handshakeCaps")
        } else {
            pendingBoundProfileMonitorID = nil
        }
    }

    func setSelectedLoopback(_ id: AudioObjectID) {
        guard let session else { return }
        if !session.playbackEngine.capturesFromLoopback,
           !MixDumpHAL.mayRememberLoopback(tapMinted: session.captureModel.tapTCCClientMinted, ioStartArmed: session.captureModel.tapIOStartArmed) {
            session.log(.info, "Mix dump is locked after Allow.")
            return
        }
        session.devices.setSelectedLoopbackID(id)
        let loopName = loopbackDevices.first(where: { $0.id == id })?.name ?? "—"
        session.setIfChanged(\.devices.loopbackDeviceName, loopName)
        if session.isPreview { return }
        let shouldRefreshMonitors = selectedMonitorID == id
        guard session.playbackEngine.capturesFromLoopback else {
            let task = Task { [weak session] in
                if shouldRefreshMonitors {
                    let monitors = await runDetachedCancellable(priority: .userInitiated) {
                        HALMainSignpost.measure("monitors") { HALAudioDevice.monitors(excluding: id) }
                    }
                    guard let session, !Task.isCancelled, session.devices.selectedLoopbackID == id else { return }
                    session.devices.applyMonitorDevices(monitors)
                }
                guard let session, !Task.isCancelled, session.devices.selectedLoopbackID == id else { return }
                await session.hijackLoopback(to: id)
            }
            session.teardownBag.replaceTask(task, forKey: "selectLoopback")
            return
        }
        let task = Task { [weak session] in
            if shouldRefreshMonitors {
                let monitors = await runDetachedCancellable(priority: .userInitiated) {
                    HALMainSignpost.measure("monitors") { HALAudioDevice.monitors(excluding: id) }
                }
                guard let session, !Task.isCancelled, session.devices.selectedLoopbackID == id else { return }
                session.devices.applyMonitorDevices(monitors)
            }
            guard let session, !Task.isCancelled, session.playbackEngine.usesTapCapture, session.devices.selectedLoopbackID == id else { return }
            if session.enginePlaying {
                await session.output.stopStreaming()
                guard !Task.isCancelled, session.playbackEngine.usesTapCapture else { return }
                await session.output.startStreaming()
            } else if session.captureModel.isTapAllowed {
                session.output.armTap(force: true)
            }
        }
        session.teardownBag.replaceTask(task, forKey: "selectLoopback")
    }
}
