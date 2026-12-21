import Foundation

enum RenderingControl {
    static let masterChannel = "Master"

    static func clampPercent(_ value: Int) -> Int {
        min(100, max(0, value))
    }

    static func soapBody(action: UPnPSOAPAction, volume: Int? = nil, muted: Bool? = nil) -> String {
        var body = "<InstanceID>0</InstanceID><Channel>\(masterChannel)</Channel>"
        switch action {
        case .setVolume:
            body += "<DesiredVolume>\(clampPercent(volume ?? 0))</DesiredVolume>"
        case .setMute:
            body += "<DesiredMute>\((muted ?? false) ? "1" : "0")</DesiredMute>"
        default:
            break
        }
        return body
    }

    static func parseVolume(_ xml: String) -> Int? {
        guard let raw = UPnPSOAPAction.element(xml, localName: "CurrentVolume") else { return nil }
        let trimmed = raw.trimmingCharacters(in: .whitespacesAndNewlines)
        guard let value = Int(trimmed), (0...100).contains(value) else { return nil }
        return value
    }

    static func parseMute(_ xml: String) -> Bool? {
        guard let raw = UPnPSOAPAction.element(xml, localName: "CurrentMute") else { return nil }
        switch raw.trimmingCharacters(in: .whitespacesAndNewlines) {
        case "1", "true", "True", "TRUE":
            return true
        case "0", "false", "False", "FALSE":
            return false
        default:
            return nil
        }
    }

    static func getVolume(controlURL: URL) async throws -> Int {
        let xml = try await invoke(controlURL, .getVolume)
        guard let volume = parseVolume(xml) else { throw UPnPSOAP.SOAPError.unreadable }
        return volume
    }

    static func getMute(controlURL: URL) async throws -> Bool {
        let xml = try await invoke(controlURL, .getMute)
        guard let muted = parseMute(xml) else { throw UPnPSOAP.SOAPError.unreadable }
        return muted
    }

    static func setVolume(controlURL: URL, percent: Int) async throws {
        _ = try await invoke(controlURL, .setVolume, volume: percent)
    }

    static func setMute(controlURL: URL, muted: Bool) async throws {
        _ = try await invoke(controlURL, .setMute, muted: muted)
    }

    private static func invoke(
        _ controlURL: URL,
        _ action: UPnPSOAPAction,
        volume: Int? = nil,
        muted: Bool? = nil
    ) async throws -> String {
        try await UPnPSOAP.invoke(
            controlURL: controlURL,
            service: UPnPIdentity.renderingControl,
            action: action,
            body: soapBody(action: action, volume: volume, muted: muted)
        )
    }
}

enum RemoteRendererVolumeChrome {
    static func showsRow(remoteSelected: Bool, renderingControlURL: URL?) -> Bool {
        remoteSelected && renderingControlURL != nil && renderingControlURL?.scheme != "quantap"
    }

    static func attenuatesHTTPPPCM() -> Bool {
        false
    }

    static func rowCaption(percent: Int, muted: Bool, loaded: Bool = true) -> String {
        guard loaded else { return "—" }
        return muted ? "Mute" : "\(clampCaptionPercent(percent))%"
    }

    static func controlsEnabled(loaded: Bool) -> Bool {
        loaded
    }

    static func commandNudgeEnabled(showsDAC: Bool, showsRemote: Bool, loaded: Bool) -> Bool {
        if showsDAC { return true }
        return showsRemote && loaded
    }

    static func help(rendererName: String) -> String {
        let label = OutputSinkChrome.named(rendererName) ?? "the selected remote renderer"
        return "Sets volume on \(label). HTTP PCM stays full-scale."
    }

    static func muteHelp(muted: Bool, rendererName: String) -> String {
        let label = OutputSinkChrome.named(rendererName) ?? "remote renderer"
        return muted ? "Unmute \(label)" : "Mute \(label)"
    }

    private static func clampCaptionPercent(_ percent: Int) -> Int {
        RenderingControl.clampPercent(percent)
    }
}
