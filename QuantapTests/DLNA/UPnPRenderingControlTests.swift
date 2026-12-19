@testable import Quantap
import Testing

@MainActor
final class UPnPRenderingControlTests {
    @Test func renderingControlSOAPBodiesAndReplyParseCoverEveryBranch() {
        #expect(UPnPIdentity.renderingControl == "urn:schemas-upnp-org:service:RenderingControl:1")
        #expect(RenderingControl.clampPercent(-4) == 0)
        #expect(RenderingControl.clampPercent(0) == 0)
        #expect(RenderingControl.clampPercent(40) == 40)
        #expect(RenderingControl.clampPercent(100) == 100)
        #expect(RenderingControl.clampPercent(140) == 100)

        #expect(
            RenderingControl.soapBody(action: .getVolume)
                == "<InstanceID>0</InstanceID><Channel>Master</Channel>"
        )
        #expect(
            RenderingControl.soapBody(action: .getMute)
                == "<InstanceID>0</InstanceID><Channel>Master</Channel>"
        )
        #expect(
            RenderingControl.soapBody(action: .setVolume, volume: 40)
                == "<InstanceID>0</InstanceID><Channel>Master</Channel><DesiredVolume>40</DesiredVolume>"
        )
        #expect(
            RenderingControl.soapBody(action: .setVolume, volume: 140)
                == "<InstanceID>0</InstanceID><Channel>Master</Channel><DesiredVolume>100</DesiredVolume>"
        )
        #expect(
            RenderingControl.soapBody(action: .setMute, muted: true)
                == "<InstanceID>0</InstanceID><Channel>Master</Channel><DesiredMute>1</DesiredMute>"
        )
        #expect(
            RenderingControl.soapBody(action: .setMute, muted: false)
                == "<InstanceID>0</InstanceID><Channel>Master</Channel><DesiredMute>0</DesiredMute>"
        )

        let volumeXML = "<s:Envelope><s:Body><u:GetVolumeResponse><CurrentVolume>37</CurrentVolume></u:GetVolumeResponse></s:Body></s:Envelope>"
        #expect(RenderingControl.parseVolume(volumeXML) == 37)
        #expect(RenderingControl.parseVolume("<CurrentVolume>0</CurrentVolume>") == 0)
        #expect(RenderingControl.parseVolume("<CurrentVolume>100</CurrentVolume>") == 100)
        #expect(RenderingControl.parseVolume("<CurrentVolume> 12 </CurrentVolume>") == 12)
        #expect(RenderingControl.parseVolume("<CurrentVolume>101</CurrentVolume>") == nil)
        #expect(RenderingControl.parseVolume("<CurrentVolume>-1</CurrentVolume>") == nil)
        #expect(RenderingControl.parseVolume("<CurrentVolume>loud</CurrentVolume>") == nil)
        #expect(RenderingControl.parseVolume("<GetVolumeResponse/>") == nil)

        #expect(RenderingControl.parseMute("<CurrentMute>1</CurrentMute>") == true)
        #expect(RenderingControl.parseMute("<CurrentMute>0</CurrentMute>") == false)
        #expect(RenderingControl.parseMute("<CurrentMute>true</CurrentMute>") == true)
        #expect(RenderingControl.parseMute("<CurrentMute>false</CurrentMute>") == false)
        #expect(RenderingControl.parseMute("<CurrentMute>TRUE</CurrentMute>") == true)
        #expect(RenderingControl.parseMute("<CurrentMute>FALSE</CurrentMute>") == false)
        #expect(RenderingControl.parseMute("<CurrentMute>True</CurrentMute>") == true)
        #expect(RenderingControl.parseMute("<CurrentMute>False</CurrentMute>") == false)
        #expect(RenderingControl.parseMute("<CurrentMute>yes</CurrentMute>") == nil)
        #expect(RenderingControl.parseMute("<GetMuteResponse/>") == nil)
    }

    @Test func remoteRendererVolumeChromeDoesNotAttenuateHTTPPCM() throws {
        let rc = try #require(URL(string: "http://192.168.1.9:9000/RenderingControl/ctrl"))
        let quantap = try #require(URL(string: "quantap://local-renderer/RenderingControl"))
        #expect(RemoteRendererVolumeChrome.showsRow(remoteSelected: true, renderingControlURL: rc))
        #expect(!RemoteRendererVolumeChrome.showsRow(remoteSelected: false, renderingControlURL: rc))
        #expect(!RemoteRendererVolumeChrome.showsRow(remoteSelected: true, renderingControlURL: nil))
        #expect(!RemoteRendererVolumeChrome.showsRow(remoteSelected: true, renderingControlURL: quantap))
        #expect(!RemoteRendererVolumeChrome.attenuatesHTTPPPCM())
        #expect(RemoteRendererVolumeChrome.rowCaption(percent: 40, muted: false) == "40%")
        #expect(RemoteRendererVolumeChrome.rowCaption(percent: 40, muted: true) == "Mute")
        #expect(RemoteRendererVolumeChrome.rowCaption(percent: 140, muted: false) == "100%")
        #expect(RemoteRendererVolumeChrome.help(rendererName: "LSX") == "Sets volume on LSX. HTTP PCM stays full-scale.")
        #expect(RemoteRendererVolumeChrome.help(rendererName: "  ") == "Sets volume on the selected remote renderer. HTTP PCM stays full-scale.")
        #expect(RemoteRendererVolumeChrome.muteHelp(muted: false, rendererName: "LSX") == "Mute LSX")
        #expect(RemoteRendererVolumeChrome.muteHelp(muted: true, rendererName: "LSX") == "Unmute LSX")
        #expect(RemoteRendererVolumeChrome.muteHelp(muted: false, rendererName: "") == "Mute remote renderer")
        #expect(RemoteRendererVolumeChrome.muteHelp(muted: true, rendererName: " ") == "Unmute remote renderer")
    }

    @Test func selectedRemoteRendererShowsVolumeOnlyWhenRenderingControlExists() throws {
        let session = StreamSession(preview: .idle)
        #expect(!session.showsRemoteRendererVolume)
        #expect(session.showsVolumeControls == session.showsDAC)

        session.lan.outputMode = .remoteRenderer
        session.lan.lanMonitorEnabled = false
        let noRC = try DLNARenderer(
            name: "Plain",
            location: #require(URL(string: "http://192.168.1.9:9000/desc.xml")),
            controlURL: URL(string: "http://192.168.1.9:9000/AVTransport/ctrl"),
            connectionManagerURL: nil,
            kind: .remoteRenderer
        )
        session.lan.selectedRenderer = noRC
        #expect(!session.showsDAC)
        #expect(!session.showsRemoteRendererVolume)
        #expect(!session.showsVolumeControls)
        session.volume.setRemoteRendererVolume(20)
        #expect(session.volume.remoteRendererVolumePercent == 100)
        session.volume.toggleRemoteRendererMute()
        #expect(!session.volume.remoteRendererMuted)
        session.volume.nudgeOutputVolume(-1)
        #expect(session.volume.remoteRendererVolumePercent == 100)

        let withRC = try DLNARenderer(
            name: "LSX",
            location: #require(URL(string: "http://192.168.86.200:9000/DeviceDescription.xml")),
            controlURL: URL(string: "http://192.168.86.200:9000/AVTransport/ctrl"),
            connectionManagerURL: nil,
            renderingControlURL: URL(string: "http://192.168.86.200:9000/RenderingControl/ctrl"),
            kind: .remoteRenderer
        )
        session.lan.selectedRenderer = withRC
        #expect(session.showsRemoteRendererVolume)
        #expect(session.showsVolumeControls)
        #expect(!session.showsDAC)
        session.volume.setRemoteRendererVolume(33)
        #expect(session.volume.remoteRendererVolumePercent == 33)
        #expect(session.volume.remoteRendererVolumeRow == "33%")
        session.volume.toggleRemoteRendererMute()
        #expect(session.volume.remoteRendererMuted)
        #expect(session.volume.remoteRendererVolumeRow == "Mute")
        session.volume.setRemoteRendererVolume(50)
        #expect(!session.volume.remoteRendererMuted)
        session.volume.nudgeRemoteRendererVolume(2)
        #expect(session.volume.remoteRendererVolumePercent == 52)
        session.volume.nudgeOutputVolume(-2)
        #expect(session.volume.remoteRendererVolumePercent == 50)
        session.volume.setRemoteRendererVolume(200)
        #expect(session.volume.remoteRendererVolumePercent == 100)
        session.volume.nudgeRemoteRendererVolume(1)
        #expect(session.volume.remoteRendererVolumePercent == 100)
        session.volume.triggerPanicMute()
        #expect(session.volume.remoteRendererMuted)

        session.lan.selectedRenderer = noRC
        #expect(!session.showsRemoteRendererVolume)
        #expect(session.volume.remoteRendererVolumePercent == 100)
        #expect(!session.volume.remoteRendererMuted)

        session.lan.outputMode = .localDAC
        session.lan.selectedRenderer = .localDAC
        #expect(!session.showsRemoteRendererVolume)
        #expect(session.showsVolumeControls == session.showsDAC)
    }

    @Test func remoteRendererNudgeWaitsForVolumeLoadAndOutputModeResyncs() throws {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        let withRC = try DLNARenderer(
            name: "LSX",
            location: #require(URL(string: "http://127.0.0.1:9/DeviceDescription.xml")),
            controlURL: URL(string: "http://127.0.0.1:9/AVTransport/ctrl"),
            connectionManagerURL: nil,
            renderingControlURL: URL(string: "http://127.0.0.1:9/RenderingControl/ctrl"),
            kind: .remoteRenderer
        )
        session.lan.outputMode = .remoteRenderer
        session.lan.lanMonitorEnabled = false
        session.lan.selectedRenderer = withRC

        #expect(!session.volume.remoteRendererVolumeLoaded)
        session.volume.nudgeRemoteRendererVolume(-1)
        session.volume.nudgeOutputVolume(-1)
        #expect(session.volume.remoteRendererVolumePercent == 100)

        session.volume.setRemoteRendererVolume(40)
        #expect(session.volume.remoteRendererVolumeLoaded)
        #expect(session.volume.remoteRendererVolumePercent == 40)
        session.volume.nudgeRemoteRendererVolume(-1)
        #expect(session.volume.remoteRendererVolumePercent == 39)

        session.lan.outputMode = .localDAC
        #expect(!session.volume.remoteRendererVolumeLoaded)
        #expect(session.volume.remoteRendererVolumePercent == 100)
    }
}
