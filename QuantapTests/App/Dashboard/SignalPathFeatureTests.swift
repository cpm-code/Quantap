@testable import Quantap
import Testing

@MainActor
struct SignalPathFeatureTests {
    let sinkKA3 = "FiiO KA3"
    let mix96 = 96_000.0

    func assertUnreadEgress(
        _ path: SignalPathSnapshot,
        sourceLocation: SourceLocation = #_sourceLocation
    ) {
        guard let egress = path.hopsList.first(where: { $0.hopID == .egress }) else {
            Issue.record("missing egress", sourceLocation: sourceLocation)
            return
        }
        #expect(egress.detailText == "—", "USB unread", sourceLocation: sourceLocation)
        #expect(egress.tone == Int32(quantapSignalPathToneNeutral), "USB unread", sourceLocation: sourceLocation)
        #expect(!(egress.showsTick), sourceLocation: sourceLocation)
    }

    @Test func mHuntingNeutralMutedNoTicks() {
        let h = SignalPathFeatureHarness(layout: .streaming)
            .givenMixRate(mix96)
            .givenHunting()
            .givenMusicLossless100()
            .givenDSPOff()
            .givenVolumeDAC()
            .givenSink(name: sinkKA3)

        h.whenSyncChrome(sinkName: sinkKA3)

        let path = h.path
        let music = path.hopsList[0]
        #expect(music.hopID == .music)
        #expect(music.tone == Int32(quantapSignalPathToneGreen), "Music hygiene is independent of the hunt")
        #expect(music.showsTick)
        for hop in path.hopsList where hop.hopID != .music {
            #expect(hop.tone == Int32(quantapSignalPathToneNeutral), "\(hop.label)")
            #expect(!(hop.showsTick), "\(hop.label)")
        }
        #expect(!(path.hopsList.contains(where: { $0.hopID == .dsp })))
        #expect(path.hopsList[0].detailText == "")
        #expect(path.hopsList[1].detailText == "Cadence")
        #expect(path.hopsList[2].detailText == "muted · hunting")
        #expect(path.hopsList[3].detailText == "—")
        #expect(path.hopsList[4].detailText == "DAC · KA3")
    }

    @Test func multiSinkPipeCeilingDACIntersectRemoteCopy() {
        let dac = RendererCapabilities.make(rates: [StreamFormat.cdRate, StreamFormat.dvdRate, 88_200, 96_000, 176_400, 192_000])
        let remote = RendererCapabilities.make(rates: [StreamFormat.cdRate, StreamFormat.dvdRate, 88_200, 96_000])
        let h = SignalPathFeatureHarness(layout: .streaming)
            .givenMixRate(mix96)
            .givenPlayingLock()
            .givenMusicLossless100()
            .givenDSPOff()
            .givenVolumeDAC()
            .givenSink(name: sinkKA3)
            .givenPipeCeiling(
                dac: dac,
                remote: remote,
                remoteArmed: true,
                localDACArmed: true,
                remoteName: "KEF LSX",
                dacName: sinkKA3
            )

        h.whenSyncChrome(sinkName: sinkKA3)

        let ceiling = h.session.output.pipeCeiling
        #expect(ceiling.owners == .dacAndRemote)
        #expect(ceiling.ownerLabel.contains("∩"), "\(ceiling.ownerLabel)")
        #expect(ceiling.ownerLabel.contains("KA3"), "\(ceiling.ownerLabel)")
        #expect(ceiling.ownerLabel.contains("KEF"), "\(ceiling.ownerLabel)")
        #expect(!(ceiling.caps.rates.contains(192_000)), "∩ drops DAC-only 192")
        #expect(ceiling.caps.rates.contains(96_000))
        #expect(h.path.hopsList.first { $0.hopID == .sink }?.detailText == "DAC · KA3")
    }
}
