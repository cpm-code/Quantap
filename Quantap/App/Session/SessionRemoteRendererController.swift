import Foundation

extension SessionLANController {
    func rendererProfileSummary(for renderer: DLNARenderer) -> String? {
        rendererProfiles[renderer.profileKey]?.summary
    }

    func selectedRemoteRendererProfile() -> RendererProfile? {
        guard let key = selectedRenderer?.profileKey, selectedRenderer?.isRemoteRenderer == true else { return nil }
        return rendererProfiles[key]
    }

    func ceilingForSelectedRemoteRenderer() -> RendererUserCeiling? {
        selectedRemoteRendererProfile()?.ceiling
    }

    func loadRemoteRendererCeilingChoices() {
        if let profile = selectedRemoteRendererProfile() {
            remoteRendererMaxRateChoice = profile.maxRate
            remoteRendererMaxDepthChoice = profile.maxDepth
        } else {
            remoteRendererMaxRateChoice = nil
            remoteRendererMaxDepthChoice = nil
        }
    }

    func loadRendererProfiles(defaults: UserDefaults = AppSettingsStore.defaults) {
        guard let data = defaults.data(forKey: StreamSession.rendererProfilesKey), !data.isEmpty else {
            rendererProfiles = [:]
            loadRemoteRendererCeilingChoices()
            return
        }
        let decoded = RendererProfile.decodeMap(from: data)
        if !decoded.isEmpty || (QuantapJSON.decode([String: RendererProfile].self, from: data) != nil) {
            rendererProfiles = decoded
        }
        loadRemoteRendererCeilingChoices()
    }

    func persistRendererProfiles(isPreview: Bool, defaults: UserDefaults = AppSettingsStore.defaults) {
        guard !isPreview else { return }
        if let data = RendererProfile.encodeMap(rendererProfiles) {
            defaults.set(data, forKey: StreamSession.rendererProfilesKey)
        }
    }

    func updateSelectedRemoteRendererProfile(_ body: (inout RendererProfile) -> Void) {
        guard !applyingRendererProfile, let renderer = selectedRenderer, renderer.isRemoteRenderer else { return }
        var profile = rendererProfiles[renderer.profileKey] ?? snapshotRemoteRendererProfile(for: renderer)
        profile.name = renderer.name
        body(&profile)
        rendererProfiles[renderer.profileKey] = profile
        persistRendererProfiles(isPreview: session.isPreview)
        if !session.isPreview {
            AppSettingsStore.defaults.set(renderer.profileKey, forKey: StreamSession.lastRemoteRendererProfileKey)
        }
    }

    /// First time we see a box: copy current HTTP/DSP/NIC, not another renderer's ceiling.
    func snapshotRemoteRendererProfile(for renderer: DLNARenderer) -> RendererProfile {
        RendererProfile(
            key: renderer.profileKey,
            name: renderer.name,
            maxRate: nil,
            maxDepth: RendererProfile.defaultMaxDepth,
            streamBody: httpStreamBody,
            wavUnknownLength: httpWAVUnknownLength,
            adapterBSDName: selectedLANAdapterName,
            dspEnabled: session.dsp.isUpsamplingEnabled,
            dspMultiplierMode: session.dsp.upsampleMultiplierMode,
            always24BitPipe: session.dsp.always24BitPipe,
            always32BitPipe: session.dsp.always32BitPipe,
            dspOutputBits: session.dsp.dspOutputBits.storedInt,
            dspLimitCeilingDb: session.dsp.dspLimitCeiling.db,
            lanMonitorEnabled: lanMonitorEnabled
        )
    }

    func ensureRemoteRendererProfile(_ renderer: DLNARenderer) -> RendererProfile {
        if var existing = rendererProfiles[renderer.profileKey] {
            if existing.name != renderer.name {
                existing.name = renderer.name
                rendererProfiles[renderer.profileKey] = existing
                persistRendererProfiles(isPreview: session.isPreview)
            }
            return existing
        }
        let created = snapshotRemoteRendererProfile(for: renderer)
        rendererProfiles[renderer.profileKey] = created
        persistRendererProfiles(isPreview: session.isPreview)
        session.log(.stream, "\(renderer.name) profile created — \(RendererProfile.defaultMaxDepth)-bit max, set max PCM rate")
        return created
    }

    func applyRemoteRendererProfileSettings(_ profile: RendererProfile) {
        let session: StreamSession = session
        applyingRendererProfile = true
        remoteRendererMaxRateChoice = profile.maxRate
        func syncPref<V: Equatable>(
            _ current: inout V, _ next: V, key: String, store: (V) -> Any = { $0 }
        ) -> Bool {
            guard current != next else { return false }
            current = next
            if !session.isPreview { AppSettingsStore.defaults.set(store(next), forKey: key) }
            return true
        }
        remoteRendererMaxDepthChoice = profile.maxDepth
        if syncPref(&httpStreamBody, profile.streamBody, key: StreamSession.httpStreamBodyKey, store: \.rawValue) {
            session.http.setStreamBody(profile.streamBody)
        }
        if syncPref(&httpWAVUnknownLength, profile.wavUnknownLength, key: StreamSession.httpWAVUnknownLengthKey) {
            session.http.setWAVUnknownLength(profile.wavUnknownLength)
        }
        _ = syncPref(&session.dsp.always24BitPipe, profile.always24BitPipe, key: StreamSession.always24BitPipeKey)
        _ = syncPref(&session.dsp.always32BitPipe, profile.always32BitPipe, key: StreamSession.always32BitPipeKey)
        let profileBits = DSPOutputPick.clamped(profile.dspOutputBits, rendererMax: 32)
        _ = syncPref(&session.dsp.dspOutputBits, profileBits, key: StreamSession.dspOutputBitsKey, store: \.storedInt)
        let profileCeiling = DSPLimitCeiling.clamped(profile.dspLimitCeilingDb)
        if syncPref(&session.dsp.dspLimitCeiling, profileCeiling, key: StreamSession.dspLimitCeilingDbKey, store: \.db) {
            session.postSourceToSinkControlSettingsIfOwned()
        }
        if syncPref(&lanMonitorEnabled, profile.lanMonitorEnabled, key: StreamSession.lanMonitorEnabledKey),
           !profile.lanMonitorEnabled {
            fadeOutAndReleaseLocalDACMonitor()
        }
        let mode = DSPMultiplierMode.clamped(profile.dspMultiplierMode)
        _ = syncPref(&session.dsp.upsampleMultiplierMode, mode, key: StreamSession.upsampleMultiplierModeKey, store: \.rawValue)
        let adapter = profile.adapterBSDName
        applyingRendererProfile = false
        if adapter != selectedLANAdapterName {
            applyingRendererProfile = true
            setLANAdapter(adapter)
            applyingRendererProfile = false
        }
        streamURL = session.usesRemoteHTTP ? session.http.lanStreamURL : session.http.loopbackStreamURL
    }

    func setRemoteRendererMaxPCMRate(_ rate: Double) {
        guard selectedRenderer?.isRemoteRenderer == true,
              StreamFormat.usbPCMRates.contains(where: { LocalDACClock.rateMatches($0, rate) }) else { return }
        remoteRendererMaxRateChoice = rate
        updateSelectedRemoteRendererProfile { $0.maxRate = rate }
        logRemoteRendererCeilingIfComplete()
        applyRemoteRendererEndpointChange()
    }

    func setRemoteRendererMaxPCMDepth(_ depth: Int) {
        guard selectedRenderer?.isRemoteRenderer == true else { return }
        remoteRendererMaxDepthChoice = StreamFormat.pcmWidth(depth)
        updateSelectedRemoteRendererProfile { $0.maxDepth = remoteRendererMaxDepthChoice }
        session.followDSPOutputBits(remoteRendererMaxDepthChoice ?? RendererProfile.defaultMaxDepth)
        logRemoteRendererCeilingIfComplete()
        applyRemoteRendererEndpointChange()
    }

    func logRemoteRendererCeilingIfComplete() {
        guard let renderer = selectedRenderer, renderer.isRemoteRenderer,
              let ceiling = ceilingForSelectedRemoteRenderer() else { return }
        session.log(.stream, "\(renderer.name) max PCM \(ceiling.maxDepth)-bit \(StreamFormat.rateLabel(for: ceiling.maxRate))")
    }

    private func armRendererLogging() async {
        do {
            try await session.output.armRendererURI(play: session.enginePlaying)
        } catch {
            if AVTransport.isCancellationError(error) { return }
            session.log(.stream, "Renderer arm failed: \(error.localizedDescription)")
        }
    }

    private func stopRendererLogging(controlURL: URL) async {
        do {
            try await AVTransport.stop(controlURL: controlURL)
        } catch {
            if AVTransport.isCancellationError(error) { return }
            session.log(.stream, "Renderer stop failed: \(error.localizedDescription)")
        }
    }

    private func fadeOutAndReleaseLocalDACMonitor() {
        session.volume.sourceToSinkFadeOutThenHold(frames: StreamSession.dacSwitchFadeOut)
        session.localRenderer.wipePlayRing()
        session.output.monitorLive = false
    }

    private func remoteStopControlURL(previous: DLNARenderer?, next: DLNARenderer) -> URL? {
        guard let previous, previous.isRemoteRenderer, previous.id != next.id,
              let control = previous.controlURL, control.scheme != "quantap" else {
            return nil
        }
        return control
    }

    private func scheduleRendererTransition(
        stopControlURL: URL? = nil,
        applyProfileIntent: Bool = false,
        fadeOutLocalDAC: Bool = false
    ) {
        session?.teardownBag.cancelTask(forKey: "playRemoteHTTP")
        let task = Task { @MainActor [weak self, weak session] in
            guard let self, let session else { return }
            if fadeOutLocalDAC {
                fadeOutAndReleaseLocalDACMonitor()
            }
            if let stopControlURL {
                await stopRendererLogging(controlURL: stopControlURL)
                guard !Task.isCancelled else { return }
            }
            await session.output.handshakeRendererCaps()
            guard !Task.isCancelled else { return }
            if applyProfileIntent {
                session.applyProfileDSPIntent()
            }
            session.applyRememberedMusicChain()
            await armRendererLogging()
        }
        teardownBag.replaceTask(task, forKey: "rendererTransition")
    }

    func applyRemoteRendererEndpointChange() {
        scheduleRendererTransition(applyProfileIntent: true)
    }

    func adoptRemoteRenderer(_ renderer: DLNARenderer, previous: DLNARenderer?, logOutput: Bool) {
        selectedRenderer = renderer
        if !session.isPreview {
            AppSettingsStore.defaults.set(renderer.profileKey, forKey: StreamSession.lastRemoteRendererProfileKey)
        }
        let profile = ensureRemoteRendererProfile(renderer)
        applyRemoteRendererProfileSettings(profile)
        if logOutput {
            session.log(.stream, "Output → \(renderer.name)")
        }
        scheduleRendererTransition(
            stopControlURL: remoteStopControlURL(previous: previous, next: renderer),
            applyProfileIntent: true
        )
    }

    func setLANMonitorEnabled(_ on: Bool) {
        guard lanMonitorEnabled != on else { return }
        lanMonitorEnabled = on
        if !session.isPreview {
            AppSettingsStore.defaults.set(on, forKey: StreamSession.lanMonitorEnabledKey)
        }
        updateSelectedRemoteRendererProfile { $0.lanMonitorEnabled = on }
        session.pushLoudnessToLiveDSP()
        session.log(.stream, on
            ? "Remote monitor on — Local DAC on \(session.devices.monitorOutputName)"
            : "Remote monitor off — HTTP only, Local DAC released")
        scheduleRendererTransition(fadeOutLocalDAC: !on)
    }

    func selectRenderer(_ renderer: DLNARenderer) {
        guard selectedRenderer?.id != renderer.id else {
            if renderer.isRemoteRenderer { loadRemoteRendererCeilingChoices() }
            return
        }
        let previous = selectedRenderer
        if renderer.isRemoteRenderer {
            adoptRemoteRenderer(renderer, previous: previous, logOutput: true)
            return
        }
        selectedRenderer = renderer
        loadRemoteRendererCeilingChoices()
        session.log(.stream, "Output → \(renderer.name)")
        scheduleRendererTransition(stopControlURL: remoteStopControlURL(previous: previous, next: renderer))
    }
}

extension SessionLANController {
    func selectRemoteRendererPCMRateMenu(_ selection: RemoteRendererPCMRateMenuSelection) {
        guard selection.isChoose == 0 else { return }
        setRemoteRendererMaxPCMRate(Double(selection.hertz))
    }

    func selectRemoteRendererPCMDepthMenu(_ selection: RemoteRendererPCMDepthMenuSelection) {
        guard selection.isChoose == 0 else { return }
        setRemoteRendererMaxPCMDepth(Int(selection.bits))
    }

    func loadRendererProfiles() {
        loadRendererProfiles(defaults: AppSettingsStore.defaults)
    }
}
