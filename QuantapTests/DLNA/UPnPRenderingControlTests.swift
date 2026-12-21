@testable import Quantap
import Testing

@MainActor
final class UPnPRenderingControlTests {
    @Test(arguments: [(-4, 0), (0, 0), (40, 40), (100, 100), (140, 100)])
    func renderingControlClampsPercent(_ pair: (Int, Int)) {
        #expect(RenderingControl.clampPercent(pair.0) == pair.1)
    }

    @Test func renderingControlServiceURNIsStable() {
        #expect(UPnPIdentity.renderingControl == "urn:schemas-upnp-org:service:RenderingControl:1")
    }

    struct SOAPBodyCase: Sendable, CustomTestStringConvertible {
        var action: UPnPSOAPAction
        var volume: Int?
        var muted: Bool?
        var expected: String
        var testDescription: String {
            expected
        }
    }

    @Test(arguments: [
        SOAPBodyCase(action: .getVolume, volume: nil, muted: nil, expected: "<InstanceID>0</InstanceID><Channel>Master</Channel>"),
        SOAPBodyCase(action: .getMute, volume: nil, muted: nil, expected: "<InstanceID>0</InstanceID><Channel>Master</Channel>"),
        SOAPBodyCase(action: .setVolume, volume: 40, muted: nil, expected: "<InstanceID>0</InstanceID><Channel>Master</Channel><DesiredVolume>40</DesiredVolume>"),
        SOAPBodyCase(action: .setVolume, volume: 140, muted: nil, expected: "<InstanceID>0</InstanceID><Channel>Master</Channel><DesiredVolume>100</DesiredVolume>"),
        SOAPBodyCase(action: .setMute, volume: nil, muted: true, expected: "<InstanceID>0</InstanceID><Channel>Master</Channel><DesiredMute>1</DesiredMute>"),
        SOAPBodyCase(action: .setMute, volume: nil, muted: false, expected: "<InstanceID>0</InstanceID><Channel>Master</Channel><DesiredMute>0</DesiredMute>"),
    ])
    func renderingControlSOAPBodiesCoverEveryAction(_ c: SOAPBodyCase) {
        #expect(RenderingControl.soapBody(action: c.action, volume: c.volume, muted: c.muted) == c.expected)
    }

    @Test(arguments: [
        ("<s:Envelope><s:Body><u:GetVolumeResponse><CurrentVolume>37</CurrentVolume></u:GetVolumeResponse></s:Body></s:Envelope>", 37),
        ("<CurrentVolume>0</CurrentVolume>", 0),
        ("<CurrentVolume>100</CurrentVolume>", 100),
        ("<CurrentVolume> 12 </CurrentVolume>", 12),
        ("<CurrentVolume>101</CurrentVolume>", nil),
        ("<CurrentVolume>-1</CurrentVolume>", nil),
        ("<CurrentVolume>loud</CurrentVolume>", nil),
        ("<GetVolumeResponse/>", nil),
    ] as [(String, Int?)])
    func renderingControlParseVolumeCoversEveryBranch(_ xml: String, _ want: Int?) {
        #expect(RenderingControl.parseVolume(xml) == want)
    }

    @Test(arguments: [
        ("<CurrentMute>1</CurrentMute>", true),
        ("<CurrentMute>0</CurrentMute>", false),
        ("<CurrentMute>true</CurrentMute>", true),
        ("<CurrentMute>false</CurrentMute>", false),
        ("<CurrentMute>TRUE</CurrentMute>", true),
        ("<CurrentMute>FALSE</CurrentMute>", false),
        ("<CurrentMute>True</CurrentMute>", true),
        ("<CurrentMute>False</CurrentMute>", false),
        ("<CurrentMute>yes</CurrentMute>", nil),
        ("<GetMuteResponse/>", nil),
    ] as [(String, Bool?)])
    func renderingControlParseMuteCoversEveryBranch(_ xml: String, _ want: Bool?) {
        #expect(RenderingControl.parseMute(xml) == want)
    }

    struct ShowsRowCase: Sendable, CustomTestStringConvertible {
        var remoteSelected: Bool
        var url: String?
        var shows: Bool

        var testDescription: String {
            "selected=\(remoteSelected) url=\(url ?? "nil")"
        }
    }

    private nonisolated static let showsRowCases: [ShowsRowCase] = [
        ShowsRowCase(remoteSelected: true, url: "http://192.168.1.9:9000/RenderingControl/ctrl", shows: true),
        ShowsRowCase(remoteSelected: false, url: "http://192.168.1.9:9000/RenderingControl/ctrl", shows: false),
        ShowsRowCase(remoteSelected: true, url: nil, shows: false),
        ShowsRowCase(remoteSelected: false, url: nil, shows: false),
        ShowsRowCase(remoteSelected: true, url: "quantap://local-renderer/RenderingControl", shows: false),
        ShowsRowCase(remoteSelected: false, url: "quantap://local-renderer/RenderingControl", shows: false),
    ]

    @Test(arguments: showsRowCases)
    func remoteRendererVolumeRowFollowsSelectionAndControlURL(_ c: ShowsRowCase) throws {
        let url = try c.url.map { try #require(URL(string: $0)) }
        #expect(RemoteRendererVolumeChrome.showsRow(remoteSelected: c.remoteSelected, renderingControlURL: url) == c.shows)
        #expect(!RemoteRendererVolumeChrome.attenuatesHTTPPPCM())
    }

    struct VolumeCaptionCase: Sendable, CustomTestStringConvertible {
        var percent: Int
        var muted: Bool
        var loaded: Bool
        var expected: String

        var testDescription: String {
            "percent=\(percent) muted=\(muted) loaded=\(loaded)"
        }
    }

    private nonisolated static let volumeCaptionCases: [VolumeCaptionCase] = [
        VolumeCaptionCase(percent: 40, muted: false, loaded: true, expected: "40%"),
        VolumeCaptionCase(percent: 40, muted: true, loaded: true, expected: "Mute"),
        VolumeCaptionCase(percent: 0, muted: false, loaded: true, expected: "0%"),
        VolumeCaptionCase(percent: 100, muted: false, loaded: true, expected: "100%"),
        VolumeCaptionCase(percent: 140, muted: false, loaded: true, expected: "100%"),
        VolumeCaptionCase(percent: -4, muted: false, loaded: true, expected: "0%"),
        VolumeCaptionCase(percent: 40, muted: false, loaded: false, expected: "—"),
        VolumeCaptionCase(percent: 40, muted: true, loaded: false, expected: "—"),
        VolumeCaptionCase(percent: 140, muted: true, loaded: false, expected: "—"),
    ]

    struct NudgeCase: Sendable, CustomTestStringConvertible {
        var showsDAC: Bool
        var showsRemote: Bool
        var loaded: Bool
        var enabled: Bool

        var testDescription: String {
            "dac=\(showsDAC) remote=\(showsRemote) loaded=\(loaded)"
        }
    }

    private nonisolated static let nudgeCases: [NudgeCase] = [
        NudgeCase(showsDAC: true, showsRemote: false, loaded: false, enabled: true),
        NudgeCase(showsDAC: true, showsRemote: false, loaded: true, enabled: true),
        NudgeCase(showsDAC: true, showsRemote: true, loaded: false, enabled: true),
        NudgeCase(showsDAC: true, showsRemote: true, loaded: true, enabled: true),
        NudgeCase(showsDAC: false, showsRemote: true, loaded: true, enabled: true),
        NudgeCase(showsDAC: false, showsRemote: true, loaded: false, enabled: false),
        NudgeCase(showsDAC: false, showsRemote: false, loaded: true, enabled: false),
        NudgeCase(showsDAC: false, showsRemote: false, loaded: false, enabled: false),
    ]

    struct VolumeHelpCase: Sendable, CustomTestStringConvertible {
        var rendererName: String
        var muted: Bool
        var help: String
        var muteHelp: String

        var testDescription: String {
            "\(rendererName.isEmpty ? "<empty>" : rendererName) muted=\(muted)"
        }
    }

    private nonisolated static let volumeHelpCases: [VolumeHelpCase] = [
        VolumeHelpCase(rendererName: "LSX", muted: false, help: "Sets volume on LSX. HTTP PCM stays full-scale.", muteHelp: "Mute LSX"),
        VolumeHelpCase(rendererName: "LSX", muted: true, help: "Sets volume on LSX. HTTP PCM stays full-scale.", muteHelp: "Unmute LSX"),
        VolumeHelpCase(rendererName: "  ", muted: false, help: "Sets volume on the selected remote renderer. HTTP PCM stays full-scale.", muteHelp: "Mute remote renderer"),
        VolumeHelpCase(rendererName: "  ", muted: true, help: "Sets volume on the selected remote renderer. HTTP PCM stays full-scale.", muteHelp: "Unmute remote renderer"),
        VolumeHelpCase(rendererName: "", muted: false, help: "Sets volume on the selected remote renderer. HTTP PCM stays full-scale.", muteHelp: "Mute remote renderer"),
        VolumeHelpCase(rendererName: " ", muted: true, help: "Sets volume on the selected remote renderer. HTTP PCM stays full-scale.", muteHelp: "Unmute remote renderer"),
        VolumeHelpCase(rendererName: "—", muted: false, help: "Sets volume on the selected remote renderer. HTTP PCM stays full-scale.", muteHelp: "Mute remote renderer"),
        VolumeHelpCase(rendererName: " — ", muted: true, help: "Sets volume on the selected remote renderer. HTTP PCM stays full-scale.", muteHelp: "Unmute remote renderer"),
        VolumeHelpCase(rendererName: " LSX ", muted: false, help: "Sets volume on LSX. HTTP PCM stays full-scale.", muteHelp: "Mute LSX"),
    ]

    @Test(arguments: volumeCaptionCases)
    func remoteRendererVolumeCaptionCoversLoadedMuteAndClamp(_ c: VolumeCaptionCase) {
        #expect(RemoteRendererVolumeChrome.rowCaption(percent: c.percent, muted: c.muted, loaded: c.loaded) == c.expected)
        #expect(RemoteRendererVolumeChrome.controlsEnabled(loaded: c.loaded) == c.loaded)
    }

    @Test(arguments: nudgeCases)
    func commandNudgeFollowsDACRemoteAndLoaded(_ c: NudgeCase) {
        #expect(
            RemoteRendererVolumeChrome.commandNudgeEnabled(
                showsDAC: c.showsDAC,
                showsRemote: c.showsRemote,
                loaded: c.loaded
            ) == c.enabled
        )
    }

    @Test(arguments: volumeHelpCases)
    func remoteRendererVolumeHelpNamesTheRenderer(_ c: VolumeHelpCase) {
        #expect(RemoteRendererVolumeChrome.help(rendererName: c.rendererName) == c.help)
        #expect(RemoteRendererVolumeChrome.muteHelp(muted: c.muted, rendererName: c.rendererName) == c.muteHelp)
    }
}
