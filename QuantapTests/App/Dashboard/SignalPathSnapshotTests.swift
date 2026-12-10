@testable import Quantap
import XCTest

final class SignalPathSnapshotTests: XCTestCase {
    func testMockLAllGreenWithTicksDSPOffVolumeDAC() {
        let snap = SignalPathSnapshot.mockL()
        // DSP off → hop omitted (6 hops, no DSP · Off).
        XCTAssertEqual(snap.hopsList.count, 6)
        XCTAssertFalse(snap.hopsList.contains(where: { $0.hopID == .dsp }))
        for hop in snap.hopsList {
            XCTAssertEqual(hop.tone, Int32(quantapSignalPathToneGreen), hop.label)
            XCTAssertTrue(hop.showsTick, hop.label)
        }
        XCTAssertEqual(snap.hopsList[0].label, "Music")
        XCTAssertEqual(snap.hopsList[1].detailText, "96 kHz")
        XCTAssertEqual(snap.hopsList[2].detailText, "bit-perfect")
        XCTAssertEqual(snap.hopsList[3].detailText, "96 kHz") // egress
        XCTAssertEqual(snap.hopsList[4].detailText, "DAC · KA3")
        XCTAssertEqual(snap.hopsList[5].detailText, "DAC")
        XCTAssertFalse(snap.hopsList[4].detailText.localizedCaseInsensitiveContains("Local DAC"))
        XCTAssertFalse(snap.hopsList[5].detailText.localizedCaseInsensitiveContains("USB"))
    }

    func testMockMHuntingNeutralNoTicks() {
        let snap = SignalPathSnapshot.mockM()
        XCTAssertFalse(snap.hopsList.contains(where: { $0.hopID == .dsp }))
        let music = snap.hopsList[0]
        XCTAssertEqual(music.hopID, .music)
        XCTAssertEqual(music.tone, Int32(quantapSignalPathToneGreen), "Music hygiene is independent of the hunt")
        XCTAssertTrue(music.showsTick)
        for hop in snap.hopsList where hop.hopID != .music {
            XCTAssertEqual(hop.tone, Int32(quantapSignalPathToneNeutral), hop.label)
            XCTAssertFalse(hop.showsTick, hop.label)
        }
        XCTAssertEqual(snap.hopsList[0].detailText, "")
        XCTAssertEqual(snap.hopsList[1].detailText, "Cadence")
        XCTAssertEqual(snap.hopsList[2].detailText, "muted · hunting")
        XCTAssertEqual(snap.hopsList[3].detailText, "—") // egress (DSP omitted)
    }

    func testMockNBlueDSPWithBlueTickNoFIRWording() {
        let snap = SignalPathSnapshot.mockN()
        let dsp = snap.hopsList[3]
        XCTAssertEqual(dsp.tone, Int32(quantapSignalPathToneBlue))
        XCTAssertTrue(dsp.showsTick)
        XCTAssertTrue(dsp.isGood)
        XCTAssertEqual(dsp.detailText, "×4 MQT")
        XCTAssertFalse(dsp.detailText.localizedCaseInsensitiveContains("FIR"))
        XCTAssertFalse(dsp.detailText.localizedCaseInsensitiveContains("half-band"))
        XCTAssertFalse(dsp.detailText.localizedCaseInsensitiveContains("PEQ"))
        // Proven hops stay green with ticks; Volume · DAC green.
        for hop in snap.hopsList where hop.hopID != .dsp {
            XCTAssertEqual(hop.tone, Int32(quantapSignalPathToneGreen), hop.label)
            XCTAssertTrue(hop.showsTick, hop.label)
        }
        XCTAssertEqual(snap.hopsList[2].detailText, "24-bit lock")
        XCTAssertEqual(snap.hopsList[4].detailText, "384 kHz")
        XCTAssertEqual(snap.hopsList[6].detailText, "DAC")
    }

    func testMockOSoftwareVolumeAmberQuietMarkNoTick() throws {
        let snap = SignalPathSnapshot.mockO()
        XCTAssertFalse(snap.hopsList.contains(where: { $0.hopID == .dsp }))
        let volume = try XCTUnwrap(snap.hopsList.first { $0.hopID == .volume })
        XCTAssertEqual(volume.tone, Int32(quantapSignalPathToneAmber))
        XCTAssertFalse(volume.showsTick)
        XCTAssertTrue(volume.showsQuietMark)
        XCTAssertEqual(volume.detailText, "Software")
        XCTAssertEqual(volume.label, "Volume · Software")
        XCTAssertEqual(snap.hopsList[2].tone, Int32(quantapSignalPathToneGreen))
        XCTAssertEqual(snap.hopsList[2].detailText, "bit-perfect")
    }

    func testMockPUnsafeMusicRedNoGreenElsewhere() {
        let snap = SignalPathSnapshot.mockP()
        XCTAssertEqual(snap.hopsList[0].tone, Int32(quantapSignalPathToneRed))
        XCTAssertFalse(snap.hopsList[0].showsTick)
        XCTAssertTrue(snap.hopsList[0].detailText.contains("Sound Check"))
        for hop in snap.hopsList.dropFirst() {
            XCTAssertNotEqual(hop.tone, Int32(quantapSignalPathToneGreen), hop.label)
            XCTAssertFalse(hop.showsTick, hop.label)
        }
    }

    func testSinkDetailNeverLocalDAC() {
        XCTAssertEqual(SignalPathSnapshot.sinkDetail(deviceName: "FiiO KA3"), "DAC · KA3")
        XCTAssertEqual(SignalPathSnapshot.sinkDetail(deviceName: "KA3"), "DAC · KA3")
        XCTAssertEqual(SignalPathSnapshot.sinkDetail(deviceName: "—"), "—")
        XCTAssertEqual(SignalPathSnapshot.sinkDetail(deviceName: ""), "—")
    }

    func testNoPEQInPathChrome() {
        for snap in [
            SignalPathSnapshot.mockL(),
            .mockM(),
            .mockN(),
            .mockO(),
            .mockP(),
        ] {
            let ids = snap.hopsList.map(\.hopID)
            let hasDSP = snap.hopsList.contains(where: { $0.hopID == .dsp })
            // DSP hop only when on (mockN); off mocks omit it.
            if hasDSP {
                XCTAssertEqual(ids, SignalPathHopID.allCases)
            } else {
                XCTAssertEqual(ids, SignalPathHopID.allCases.filter { $0 != .dsp })
            }
            for hop in snap.hopsList {
                XCTAssertFalse(hop.label.localizedCaseInsensitiveContains("PEQ"), hop.label)
                XCTAssertFalse(hop.detailText.localizedCaseInsensitiveContains("Bypass"), hop.detailText)
                XCTAssertFalse(
                    hop.detailText.localizedCaseInsensitiveContains("Off") && hop.hopID == .dsp,
                    "DSP · Off must not appear: \(hop.label)"
                )
            }
        }
    }

    func testTicksQuietMarkAndIsGoodFollowTone() {
        for snap in [
            SignalPathSnapshot.mockL(),
            .mockM(),
            .mockN(),
            .mockO(),
            .mockP(),
        ] {
            for hop in snap.hopsList {
                let expectTick = hop.tone == Int32(quantapSignalPathToneGreen) || hop.tone == Int32(quantapSignalPathToneBlue)
                XCTAssertEqual(hop.showsTick, expectTick, "\(hop.label) tone=\(hop.tone)")
                XCTAssertEqual(
                    hop.showsQuietMark,
                    hop.tone == Int32(quantapSignalPathToneAmber),
                    "\(hop.label) quietMark tone=\(hop.tone)"
                )
                XCTAssertEqual(hop.isGood, expectTick, "\(hop.label) isGood tone=\(hop.tone)")
            }
        }
    }

    func testDSPFilterNameAndStatusDetailNoFIR() {
        let name = SignalPathSnapshot.dspFilterName(matchedPreset: "MQT", convolve: .halfband, phase: .linear, multiplier: 4)
        XCTAssertEqual(name, "MQT half-band")
        XCTAssertEqual(SignalPathSnapshot.dspStatusFilterShort(name), "MQT")
        XCTAssertEqual(SignalPathSnapshot.dspStatusFilterShort("Live"), "Live")
        XCTAssertEqual(SignalPathSnapshot.dspStatusFilterShort(""), "")
        for L in [2, 4, 8, 16] {
            let snap = SignalPathSnapshot.make(
                generation: UInt64(L),
                hunting: false,
                musicConflicts: [],
                musicSnapshot: nil,
                mixDetail: "96 kHz",
                sourceDetail: "bit-perfect",
                sourceProven: true,
                dspOn: true,
                dspMultiplier: L,
                dspFilterName: "MQT half-band",
                egressDetail: "96 kHz",
                sinkDetail: "DAC · KA3",
                sinkArmed: true,
                volumeIsDAC: true
            )
            let dsp = snap.hopsList[3]
            XCTAssertEqual(dsp.detailText, "×\(L) MQT", dsp.detailText)
            XCTAssertFalse(dsp.detailText.localizedCaseInsensitiveContains("FIR"))
            XCTAssertFalse(dsp.detailText.localizedCaseInsensitiveContains("half-band"))
        }
    }

    func testSoftwareVolumeWhileHuntingStaysNeutral() throws {
        let snap = SignalPathSnapshot.make(
            generation: 9,
            hunting: true,
            musicConflicts: [],
            musicSnapshot: nil,
            mixDetail: "Cadence",
            sourceDetail: "muted · hunting",
            sourceProven: false,
            dspOn: false,
            dspMultiplier: 1,
            dspFilterName: "",
            egressDetail: "—",
            sinkDetail: "DAC · KA3",
            sinkArmed: true,
            volumeIsDAC: false
        )
        XCTAssertFalse(snap.hopsList.contains(where: { $0.hopID == .dsp }))
        let volume = try XCTUnwrap(snap.hopsList.first { $0.hopID == .volume })
        XCTAssertEqual(volume.tone, Int32(quantapSignalPathToneNeutral))
        XCTAssertEqual(volume.detailText, "Software")
    }

    @MainActor
    func testHandingOffIsHuntingInSessionPath() {
        let session = StreamSession(preview: .idle)
        defer {
            session.http.stop()
            session.isStreaming = false
        }
        session.isStreaming = true
        for phase in GridSessionPhase.allCases {
            session.gridHuntState = phase
            let mix = session.signalPathSnapshot.hopsList.first { $0.hopID == .mix }
            let hunting = phase != .playing
            if hunting {
                XCTAssertEqual(mix?.detailText, "Cadence", "\(phase)")
                XCTAssertTrue(
                    session.signalPathSnapshot.hopsList
                        .filter { $0.hopID != .music }
                        .allSatisfy { $0.tone != Int32(quantapSignalPathToneGreen) },
                    "\(phase) must not paint green on hops that still depend on the lock"
                )
            } else {
                XCTAssertNotEqual(mix?.detailText, "Cadence")
            }
        }
        session.isStreaming = false
        for phase in GridSessionPhase.allCases {
            session.gridHuntState = phase
            let mix = session.signalPathSnapshot.hopsList.first { $0.hopID == .mix }
            XCTAssertNotEqual(mix?.detailText, "Cadence", "stopped \(phase) is parked")
        }
    }
}
