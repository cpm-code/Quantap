@testable import Quantap
import XCTest

@MainActor
final class SignalPathFeatureTests: XCTestCase {
    let sinkKA3 = "FiiO KA3"
    let mix96 = 96_000.0

    func assertUnreadEgress(
        _ path: SignalPathSnapshot,
        file: StaticString = #filePath,
        line: UInt = #line
    ) {
        guard let egress = path.hopsList.first(where: { $0.hopID == .egress }) else {
            return XCTFail("missing egress", file: file, line: line)
        }
        XCTAssertEqual(egress.detailText, "—", "USB unread", file: file, line: line)
        XCTAssertEqual(egress.tone, Int32(quantapSignalPathToneNeutral), "USB unread", file: file, line: line)
        XCTAssertFalse(egress.showsTick, file: file, line: line)
    }

    func testMHuntingNeutralMutedNoTicks() {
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
        XCTAssertEqual(music.hopID, .music)
        XCTAssertEqual(music.tone, Int32(quantapSignalPathToneGreen), "Music hygiene is independent of the hunt")
        XCTAssertTrue(music.showsTick)
        for hop in path.hopsList where hop.hopID != .music {
            XCTAssertEqual(hop.tone, Int32(quantapSignalPathToneNeutral), hop.label)
            XCTAssertFalse(hop.showsTick, hop.label)
        }
        XCTAssertFalse(path.hopsList.contains(where: { $0.hopID == .dsp }))
        XCTAssertEqual(path.hopsList[0].detailText, "")
        XCTAssertEqual(path.hopsList[1].detailText, "Cadence")
        XCTAssertEqual(path.hopsList[2].detailText, "muted · hunting")
        XCTAssertEqual(path.hopsList[3].detailText, "—")
        XCTAssertEqual(path.hopsList[4].detailText, "DAC · KA3")
    }

    func testMultiSinkPipeCeilingDACIntersectRemoteCopy() {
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
        XCTAssertEqual(ceiling.owners, .dacAndRemote)
        XCTAssertTrue(ceiling.ownerLabel.contains("∩"), ceiling.ownerLabel)
        XCTAssertTrue(ceiling.ownerLabel.contains("KA3"), ceiling.ownerLabel)
        XCTAssertTrue(ceiling.ownerLabel.contains("KEF"), ceiling.ownerLabel)
        XCTAssertFalse(ceiling.caps.rates.contains(192_000), "∩ drops DAC-only 192")
        XCTAssertTrue(ceiling.caps.rates.contains(96_000))
        XCTAssertEqual(h.path.hopsList.first { $0.hopID == .sink }?.detailText, "DAC · KA3")
    }
}
