import Foundation
import Network
import Observation
import os

@MainActor
@Observable
final class SessionLANController {
    @ObservationIgnored weak var session: StreamSession!

    @ObservationIgnored let ssdp = SSDPAdvertiser()
    @ObservationIgnored let browser = SSDPBrowser()
    @ObservationIgnored let teardownBag = DeinitTeardownBag()

    var renderers: [DLNARenderer] = []
    var selectedRenderer: DLNARenderer? {
        didSet {
            noteHTTPIdleRearmOutput()
            if oldValue?.id != selectedRenderer?.id
                || oldValue?.renderingControlURL != selectedRenderer?.renderingControlURL {
                session?.volume.syncRemoteRendererVolumeFromSelection()
            }
        }
    }

    var outputMode: OutputMode = .localDAC {
        didSet {
            noteHTTPIdleRearmOutput()
            if oldValue != outputMode {
                session?.volume.syncRemoteRendererVolumeFromSelection()
            }
        }
    }

    var lanMonitorEnabled = true {
        didSet { noteHTTPIdleRearmOutput() }
    }

    var lanAdapters: [LANIPv4Interface] = []
    var selectedLANAdapterName = ""
    @ObservationIgnored var cachedLANIPv4 = "127.0.0.1"

    var dlnaFormat: StreamFormat?
    var dlnaStatus: DLNATransportStatus = .idle
    var dmrState: DMRTransportState = .stopped
    var serverDescriptionURL: URL?
    var serverLANURL: URL?
    var rendererLocation: URL?
    var rendererControlURL: URL?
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
        browser.stop()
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
        ssdp.onDatagram = { [weak self] data, host in
            self?.browser.ingestPacket(data, sourceHost: host)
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
            lanMonitorEnabled = stored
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
        guard session.bringUpStarted else { return }
        let task = Task { @MainActor [weak self] in
            let result = await SessionExecutionControl.active.wait(timeout: 400_000_000)
            guard result != .cancelled, let self else { return }
            teardownBag.storeTask(nil, forKey: "lanPathRebind")
            ssdp.refreshMembership()
            ssdp.setServer(location: session.http.descriptionURL)
            ssdp.setRenderer(location: session.localRenderer.lanLocation)
            session.setIfChanged(\.lan.streamURL, session.usesRemoteHTTP ? session.http.lanStreamURL : session.http.loopbackStreamURL)
            session.setIfChanged(\.lan.serverDescriptionURL, session.http.descriptionURL)
            session.setIfChanged(\.lan.serverLANURL, session.http.lanStreamURL)
            if outputMode == .remoteRenderer || pinnedAdapterChanged {
                browser.search(reset: pinnedAdapterChanged)
            }
            if session.isStreaming, session.usesRemoteHTTP, ipChanged {
                try? await session.output.armRendererURI(play: true)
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
                selectedRenderer = .localDAC
            }
        case .localRenderer:
            if selectedRenderer != local {
                selectedRenderer = local
            }
        case .remoteRenderer:
            if let selected = selectedRenderer, selected.isRemoteRenderer,
               let match = filtered.first(where: { $0.id == selected.id })
               ?? filtered.first(where: { $0.profileKey == selected.profileKey }) {
                if selectedRenderer != match {
                    selectedRenderer = match
                }
                loadRemoteRendererCeilingChoices()
            } else if let stored = AppSettingsStore.defaults.string(forKey: StreamSession.lastRemoteRendererProfileKey),
                      let match = filtered.first(where: { $0.profileKey == stored }) {
                let pickedNew = selectedRenderer?.profileKey != match.profileKey
                if pickedNew {
                    adoptRemoteRenderer(match, previous: selectedRenderer, logOutput: true)
                } else {
                    if selectedRenderer != match {
                        selectedRenderer = match
                    }
                    loadRemoteRendererCeilingChoices()
                }
            } else if let first = filtered.first {
                let pickedNew = selectedRenderer?.id != first.id
                if pickedNew {
                    adoptRemoteRenderer(first, previous: selectedRenderer, logOutput: true)
                } else {
                    if selectedRenderer != first {
                        selectedRenderer = first
                    }
                    loadRemoteRendererCeilingChoices()
                }
            } else if selectedRenderer?.isRemoteRenderer != true {
                selectedRenderer = nil
            }
        @unknown default:
            break
        }
    }

    func setLANAdapter(_ name: String) {
        let next = name.trimmingCharacters(in: .whitespacesAndNewlines)
        guard next != selectedLANAdapterName else {
            refreshLANAdapters()
            return
        }
        selectedLANAdapterName = next
        LANAddress.preferredBSDName = next.isEmpty ? nil : next
        if !session.isPreview {
            AppSettingsStore.defaults.set(next, forKey: StreamSession.lanAdapterBSDNameKey)
        }
        refreshLANAdapters()
        retargetLANOnAdapter()
        updateSelectedRemoteRendererProfile { $0.adapterBSDName = next }
    }

    func retargetLANOnAdapter() {
        ssdp.refreshMembership()
        ssdp.setServer(location: session.http.descriptionURL)
        ssdp.setRenderer(location: session.localRenderer.lanLocation)
        browser.search(reset: true)
        mergeRenderers([], localDevice: session.localRenderer.device)
        if selectedLANAdapterName.isEmpty {
            session.log(.stream, "Network → all attached (\(lanAdapters.count) IPv4). Find remote renderers.")
        } else if session.isLANAdapterMissing {
            session.log(.stream, "Network → \(selectedLANAdapterName) (unplugged). Plug the USB dongle, then Find remote renderers.")
        } else {
            let ip = LANAddress.ipv4()
            let pretty = LANAddress.displayName(bsd: selectedLANAdapterName)
            session.log(.stream, "Network → \(pretty) (\(selectedLANAdapterName) · \(ip)). SSDP and stream URL stay on this NIC.")
        }
    }

    func handleSystemDidWake() {
        guard session.bringUpStarted else { return }
        refreshLANAdapters()
        ssdp.refreshMembership()
        ssdp.setServer(location: session.http.descriptionURL)
        ssdp.setRenderer(location: session.localRenderer.lanLocation)
        session.setIfChanged(\.lan.streamURL, session.usesRemoteHTTP ? session.http.lanStreamURL : session.http.loopbackStreamURL)
        session.setIfChanged(\.lan.serverDescriptionURL, session.http.descriptionURL)
        session.setIfChanged(\.lan.serverLANURL, session.http.lanStreamURL)
        if outputMode == .remoteRenderer {
            browser.search(reset: false)
        }
    }
}

extension SessionLANController {
    func mergeRenderers(_ discovered: [DLNARenderer]) {
        mergeRenderers(discovered, localDevice: session.localRenderer.device)
    }
}
