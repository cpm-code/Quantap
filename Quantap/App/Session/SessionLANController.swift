import Foundation
import Network
import Observation
import os

@MainActor
@Observable
final class SessionLANController {
    @ObservationIgnored weak var session: StreamSession?

    @ObservationIgnored let ssdp = SSDPAdvertiser()
    @ObservationIgnored let browser = SSDPBrowser()
    @ObservationIgnored let teardownBag = DeinitTeardownBag()

    var renderers: [DLNARenderer] = []
    private(set) var selectedRenderer: DLNARenderer? {
        didSet {
            noteHTTPIdleRearmOutput()
            if oldValue?.id != selectedRenderer?.id {
                session?.bumpRendererEpoch()
            }
            let sameBox: Bool = if let previous = oldValue, let next = selectedRenderer {
                previous.sameRemoteBox(as: next)
            } else {
                false
            }
            if !sameBox {
                session?.output.setRemoteHTTPSawGet(false)
                if oldValue?.isRemoteRenderer == true,
                   !(outputMode == .remoteRenderer && lanMonitorEnabled) {
                    session?.output.setMonitorLive(false)
                }
            }
            if !sameBox
                || oldValue?.renderingControlURL != selectedRenderer?.renderingControlURL {
                session?.volume.syncRemoteRendererVolumeFromSelection()
            }
        }
    }

    private(set) var outputMode: OutputMode = .localDAC {
        didSet {
            noteHTTPIdleRearmOutput()
            if oldValue != outputMode {
                session?.bumpRendererEpoch()
                session?.volume.syncRemoteRendererVolumeFromSelection()
            }
        }
    }

    private(set) var lanMonitorEnabled = true {
        didSet {
            noteHTTPIdleRearmOutput()
            if oldValue != lanMonitorEnabled {
                session?.bumpRendererEpoch()
            }
        }
    }

    var lanAdapters: [LANIPv4Interface] = []
    var selectedLANAdapterName = ""
    @ObservationIgnored var cachedLANIPv4 = "127.0.0.1"

    private(set) var dlnaFormat: StreamFormat?
    private(set) var dlnaStatus: DLNATransportStatus = .idle
    var dmrState: DMRTransportState = .stopped
    var serverDescriptionURL: URL?
    var serverLANURL: URL?
    var dmrURI = ""
    var streamURL: URL?
    var httpStreamBody: HTTPStreamBody = .default
    var httpWAVUnknownLength = false

    var remoteCaps = RendererCapabilities.unknown {
        didSet { session?.output.refreshHTTPIdleRearmFacts() }
    }

    var advertisedRemoteCaps = RendererCapabilities.unknown
    @ObservationIgnored var remoteCapsRendererID: String?
    var rendererProfiles: [String: RendererProfile] = [:]
    var remoteRendererMaxRateChoice: Double?
    var remoteRendererMaxDepthChoice: Int?
    @ObservationIgnored var applyingRendererProfile = false

    init() {
        noteHTTPIdleRearmOutput()
    }

    deinit {
        teardownBag.tearDown()
        ssdp.stop()
        browser.stop()
    }

    func setDLNAFormat(_ next: StreamFormat?) {
        if dlnaFormat != next {
            dlnaFormat = next
        }
    }

    func setDLNAStatus(_ next: DLNATransportStatus) {
        if dlnaStatus != next {
            dlnaStatus = next
        }
    }

    func setSelectedRenderer(_ next: DLNARenderer?) {
        if selectedRenderer != next {
            selectedRenderer = next
        }
    }

    func setOutputModeState(_ next: OutputMode) {
        if outputMode != next {
            outputMode = next
        }
    }

    func setLANMonitorEnabledState(_ next: Bool) {
        if lanMonitorEnabled != next {
            lanMonitorEnabled = next
        }
    }

    func noteHTTPIdleRearmOutput() {
        quantap_http_idle_rearm_note_output(
            Int32(outputMode.rawValue),
            lanMonitorEnabled ? 1 : 0,
            (selectedRenderer?.isRemoteRenderer == true) ? 1 : 0
        )
    }

    func wireDiscovery(session: StreamSession) {
        browser.onUpdate = { [weak session] list in
            guard let session else { return }
            Task { @MainActor in
                session.lan.mergeRenderers(list)
                session.log(.info, "Found \(list.count) remote renderer\(list.count == 1 ? "" : "s")")
            }
        }
        browser.onSearch = { [weak session] line in
            Task { @MainActor in
                session?.log(.stream, line)
            }
        }
        let browser = browser
        ssdp.onDatagram = { data, host in
            browser.ingestPacket(data, sourceHost: host)
        }
    }

    func restoreStartupSettings(isPreview: Bool, defaults: UserDefaults = AppSettingsStore.defaults) {
        if let stored = defaults.object(forKey: StreamSession.httpStreamBodyKey) as? String,
           let body = HTTPStreamBody(rawValue: stored) {
            httpStreamBody = body
        }
        if let stored = defaults.object(forKey: StreamSession.httpWAVUnknownLengthKey) as? Bool {
            httpWAVUnknownLength = stored
        }
        if let stored = defaults.object(forKey: StreamSession.lanMonitorEnabledKey) as? Bool {
            setLANMonitorEnabledState(stored)
        }
        if let stored = defaults.string(forKey: StreamSession.lanAdapterBSDNameKey) {
            selectedLANAdapterName = stored
        }
        loadRendererProfiles(defaults: defaults)
        LANAddress.preferredBSDName = selectedLANAdapterName.isEmpty ? nil : selectedLANAdapterName
        refreshLANAdapters()
        startLANPathMonitor(isPreview: isPreview)
    }

    func refreshLANAdapters() {
        let nextAdapters = LANAddress.multicastIPv4Interfaces()
        if lanAdapters != nextAdapters {
            lanAdapters = nextAdapters
        }
        let nextIP = LANAddress.ipv4()
        if cachedLANIPv4 != nextIP {
            cachedLANIPv4 = nextIP
        }
    }

    func startLANPathMonitor(isPreview: Bool) {
        guard !isPreview else { return }
        let monitor = NWPathMonitor()
        teardownBag.setCustomTeardown(forKey: "lanPathMonitor") {
            monitor.cancel()
        }
        monitor.pathUpdateHandler = { [weak self] _ in
            let adapters = LANAddress.multicastIPv4Interfaces()
            let ip = LANAddress.ipv4()
            Task { @MainActor [weak self] in
                guard let self else { return }
                let prevIP = cachedLANIPv4
                let prevAdapters = lanAdapters
                let ipChanged = prevIP != ip
                let adaptersChanged = prevAdapters != adapters
                if ipChanged {
                    cachedLANIPv4 = ip
                }
                if adaptersChanged {
                    lanAdapters = adapters
                }
                guard ipChanged || adaptersChanged else { return }
                let pinned = selectedLANAdapterName
                let pinnedChanged = !pinned.isEmpty && (
                    prevAdapters.first(where: { $0.name == pinned })?.ip != adapters.first(where: { $0.name == pinned })?.ip
                )
                scheduleLANPathRebind(ipChanged: ipChanged, pinnedAdapterChanged: pinnedChanged)
            }
        }
        monitor.start(queue: DispatchQueue(label: "com.quantap.network.path"))
    }

    private func scheduleLANPathRebind(ipChanged: Bool, pinnedAdapterChanged: Bool) {
        guard session?.bringUpStarted == true else { return }
        let task = Task { @MainActor [weak self] in
            let result = await SessionExecutionControl.active.wait(timeout: 400_000_000)
            guard result != .cancelled, let self, session != nil else { return }
            teardownBag.storeTask(nil, forKey: "lanPathRebind")
            let previousURL = streamURL
            publishLANStreamEndpoints()
            if outputMode == .remoteRenderer || pinnedAdapterChanged {
                browser.search(reset: pinnedAdapterChanged)
            }
            if ipChanged || streamURL != previousURL {
                scheduleRemoteRendererRearmIfStreaming()
            }
        }
        teardownBag.replaceTask(task, forKey: "lanPathRebind")
    }

    func mergeRenderers(_ discovered: [DLNARenderer], localDevice: DLNARenderer?) {
        let local = localDevice ?? .localRenderer
        let filtered = discovered.filter { $0.isRemoteRenderer && $0.id != local.id && $0.id != DLNARenderer.localDACID }
        let nextRenderers = [.localDAC, local] + filtered
        if renderers != nextRenderers {
            renderers = nextRenderers
        }
        switch outputMode {
        case .localDAC:
            if selectedRenderer?.isLocalDAC != true {
                setSelectedRenderer(.localDAC)
            }
        case .localRenderer:
            if selectedRenderer != local {
                setSelectedRenderer(local)
            }
        case .remoteRenderer:
            if let selected = selectedRenderer, selected.isRemoteRenderer,
               let match = remoteRendererMatch(in: filtered, selected: selected) {
                keepRemoteRendererMatch(match, previous: selected, logOutput: false)
            } else if let stored = AppSettingsStore.defaults.string(forKey: StreamSession.lastRemoteRendererProfileKey),
                      let match = filtered.last(where: { $0.matchesRemoteProfileKey(stored) }) {
                retargetRemoteRendererProfile(fromKey: stored, to: match)
                let pickedNew = selectedRenderer?.sameRemoteBox(as: match) != true
                if pickedNew {
                    adoptRemoteRenderer(match, previous: selectedRenderer, logOutput: true)
                } else {
                    keepRemoteRendererMatch(match, previous: selectedRenderer, logOutput: false)
                }
            } else if !keepsLiveRemoteSelection {
                setSelectedRenderer(nil)
            }
        @unknown default:
            break
        }
    }

    private var keepsLiveRemoteSelection: Bool {
        session?.isPreview != true
            && session?.isStreaming == true
            && selectedRenderer?.isRemoteRenderer == true
    }

    private func remoteRendererMatch(in filtered: [DLNARenderer], selected: DLNARenderer) -> DLNARenderer? {
        if selected.noUDNHostName != nil {
            return filtered.last(where: { $0.noUDNHostName == selected.noUDNHostName })
                ?? filtered.first(where: { $0.id == selected.id })
        }
        return filtered.last(where: { $0.profileKey == selected.profileKey })
            ?? filtered.first(where: { $0.id == selected.id })
    }

    private func keepRemoteRendererMatch(_ match: DLNARenderer, previous: DLNARenderer?, logOutput: Bool) {
        if let previous, previous.profileKey != match.profileKey {
            retargetRemoteRendererProfile(fromKey: previous.profileKey, to: match)
        }
        if previous?.controlURL != match.controlURL {
            adoptRemoteRenderer(match, previous: previous, logOutput: logOutput)
            return
        }
        if selectedRenderer != match {
            setSelectedRenderer(match)
        }
        loadRemoteRendererCeilingChoices()
    }

    func setLANAdapter(_ name: String) {
        let next = name.trimmingCharacters(in: .whitespacesAndNewlines)
        guard next != selectedLANAdapterName else {
            refreshLANAdapters()
            return
        }
        selectedLANAdapterName = next
        LANAddress.preferredBSDName = next.isEmpty ? nil : next
        if session?.isPreview != true {
            AppSettingsStore.defaults.set(next, forKey: StreamSession.lanAdapterBSDNameKey)
        }
        refreshLANAdapters()
        retargetLANOnAdapter()
        updateSelectedRemoteRendererProfile { $0.adapterBSDName = next }
    }

    func publishLANStreamEndpoints() {
        guard let session else { return }
        ssdp.refreshMembership()
        ssdp.setServer(location: session.http.descriptionURL)
        ssdp.setRenderer(location: session.localRenderer.lanLocation)
        session.setIfChanged(\.lan.streamURL, session.usesRemoteHTTP ? session.http.lanStreamURL : session.http.loopbackStreamURL)
        session.setIfChanged(\.lan.serverDescriptionURL, session.http.descriptionURL)
        session.setIfChanged(\.lan.serverLANURL, session.http.lanStreamURL)
    }

    func rearmRemoteRendererIfStreaming() async {
        guard let session, session.isStreaming, session.usesRemoteHTTP else { return }
        session.output.cancelBindTask()
        await session.output.armRendererURILoggingFailure(play: true)
    }

    func scheduleRemoteRendererRearmIfStreaming() {
        guard let session, session.isStreaming, session.usesRemoteHTTP else { return }
        session.output.cancelBindTask()
        session.output.armRendererURITask.run { [weak self] _ in
            await self?.rearmRemoteRendererIfStreaming()
        }
    }

    func rearmRemoteRendererIfStreamURLChanged(from previous: URL?) {
        guard !applyingRendererProfile, streamURL != previous else { return }
        scheduleRemoteRendererRearmIfStreaming()
    }

    func retargetLANOnAdapter() {
        let previousURL = streamURL
        publishLANStreamEndpoints()
        rearmRemoteRendererIfStreamURLChanged(from: previousURL)
        if ProcessInfo.processInfo.environment["XCTestConfigurationFilePath"] == nil {
            browser.search(reset: true)
        }
        if selectedLANAdapterName.isEmpty {
            session?.log(.stream, "Network → all attached (\(lanAdapters.count) IPv4). Find remote renderers.")
        } else if session?.isLANAdapterMissing == true {
            session?.log(.stream, "Network → \(selectedLANAdapterName) (unplugged). Plug the USB dongle, then Find remote renderers.")
        } else {
            let ip = LANAddress.ipv4()
            let pretty = LANAddress.displayName(bsd: selectedLANAdapterName)
            session?.log(.stream, "Network → \(pretty) (\(selectedLANAdapterName) · \(ip)). SSDP and stream URL stay on this NIC.")
        }
    }

    func handleSystemDidWake() {
        guard session?.bringUpStarted == true else { return }
        refreshLANAdapters()
        let previousURL = streamURL
        publishLANStreamEndpoints()
        rearmRemoteRendererIfStreamURLChanged(from: previousURL)
        if outputMode == .remoteRenderer {
            browser.search(reset: false)
        }
    }
}

extension SessionLANController {
    func mergeRenderers(_ discovered: [DLNARenderer]) {
        mergeRenderers(discovered, localDevice: session?.localRenderer.device)
    }
}
