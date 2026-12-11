@testable import Quantap
import Testing

struct SignalPathSnapshotTests {
    @Test func mockLAllGreenWithTicksDSPOffVolumeDAC() {
        let snap = SignalPathSnapshot.mockL()
        // DSP off → hop omitted (6 hops, no DSP · Off).
        #expect(snap.hopsList.count == 6)
        #expect(!(snap.hopsList.contains(where: { $0.hopID == .dsp })))
        for hop in snap.hopsList {
            #expect(hop.tone == Int32(quantapSignalPathToneGreen), "\(hop.label)")
            #expect(hop.showsTick, "\(hop.label)")
        }
        #expect(snap.hopsList[0].label == "Music")
        #expect(snap.hopsList[1].detailText == "96 kHz")
        #expect(snap.hopsList[2].detailText == "bit-perfect")
        #expect(snap.hopsList[3].detailText == "96 kHz") // egress
        #expect(snap.hopsList[4].detailText == "DAC · KA3")
        #expect(snap.hopsList[5].detailText == "DAC")
        #expect(!(snap.hopsList[4].detailText.localizedCaseInsensitiveContains("Local DAC")))
        #expect(!(snap.hopsList[5].detailText.localizedCaseInsensitiveContains("USB")))
    }

    @Test func mockMHuntingNeutralNoTicks() {
        let snap = SignalPathSnapshot.mockM()
        #expect(!(snap.hopsList.contains(where: { $0.hopID == .dsp })))
        let music = snap.hopsList[0]
        #expect(music.hopID == .music)
        #expect(music.tone == Int32(quantapSignalPathToneGreen), "Music hygiene is independent of the hunt")
        #expect(music.showsTick)
        for hop in snap.hopsList where hop.hopID != .music {
            #expect(hop.tone == Int32(quantapSignalPathToneNeutral), "\(hop.label)")
            #expect(!(hop.showsTick), "\(hop.label)")
        }
        #expect(snap.hopsList[0].detailText == "")
        #expect(snap.hopsList[1].detailText == "Cadence")
        #expect(snap.hopsList[2].detailText == "muted · hunting")
        #expect(snap.hopsList[3].detailText == "—") // egress (DSP omitted)
    }

    @Test func mockNBlueDSPWithBlueTickNoFIRWording() {
        let snap = SignalPathSnapshot.mockN()
        let dsp = snap.hopsList[3]
        #expect(dsp.tone == Int32(quantapSignalPathToneBlue))
        #expect(dsp.showsTick)
        #expect(dsp.isGood)
        #expect(dsp.detailText == "×4 MQT")
        #expect(!(dsp.detailText.localizedCaseInsensitiveContains("FIR")))
        #expect(!(dsp.detailText.localizedCaseInsensitiveContains("half-band")))
        #expect(!(dsp.detailText.localizedCaseInsensitiveContains("PEQ")))
        // Proven hops stay green with ticks; Volume · DAC green.
        for hop in snap.hopsList where hop.hopID != .dsp {
            #expect(hop.tone == Int32(quantapSignalPathToneGreen), "\(hop.label)")
            #expect(hop.showsTick, "\(hop.label)")
        }
        #expect(snap.hopsList[2].detailText == "24-bit lock")
        #expect(snap.hopsList[4].detailText == "384 kHz")
        #expect(snap.hopsList[6].detailText == "DAC")
    }

    @Test func mockOSoftwareVolumeAmberQuietMarkNoTick() throws {
        let snap = SignalPathSnapshot.mockO()
        #expect(!(snap.hopsList.contains(where: { $0.hopID == .dsp })))
        let volume = try #require(snap.hopsList.first { $0.hopID == .volume })
        #expect(volume.tone == Int32(quantapSignalPathToneAmber))
        #expect(!(volume.showsTick))
        #expect(volume.showsQuietMark)
        #expect(volume.detailText == "Software")
        #expect(volume.label == "Volume · Software")
        #expect(snap.hopsList[2].tone == Int32(quantapSignalPathToneGreen))
        #expect(snap.hopsList[2].detailText == "bit-perfect")
    }

    @Test func mockPUnsafeMusicRedNoGreenElsewhere() {
        let snap = SignalPathSnapshot.mockP()
        #expect(snap.hopsList[0].tone == Int32(quantapSignalPathToneRed))
        #expect(!(snap.hopsList[0].showsTick))
        #expect(snap.hopsList[0].detailText.contains("Sound Check"))
        for hop in snap.hopsList.dropFirst() {
            #expect(hop.tone != Int32(quantapSignalPathToneGreen), "\(hop.label)")
            #expect(!(hop.showsTick), "\(hop.label)")
        }
    }

    @Test func sinkDetailNeverLocalDAC() {
        #expect(SignalPathSnapshot.sinkDetail(deviceName: "FiiO KA3") == "DAC · KA3")
        #expect(SignalPathSnapshot.sinkDetail(deviceName: "KA3") == "DAC · KA3")
        #expect(SignalPathSnapshot.sinkDetail(deviceName: "—") == "—")
        #expect(SignalPathSnapshot.sinkDetail(deviceName: "") == "—")
    }

    @Test func noPEQInPathChrome() {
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
                #expect(ids == SignalPathHopID.allCases)
            } else {
                #expect(ids == SignalPathHopID.allCases.filter { $0 != .dsp })
            }
            for hop in snap.hopsList {
                #expect(!(hop.label.localizedCaseInsensitiveContains("PEQ")), "\(hop.label)")
                #expect(!(hop.detailText.localizedCaseInsensitiveContains("Bypass")), "\(hop.detailText)")
                #expect(!(hop.detailText.localizedCaseInsensitiveContains("Off") && hop.hopID == .dsp), "DSP · Off must not appear: \(hop.label)")
            }
        }
    }

    @Test func ticksQuietMarkAndIsGoodFollowTone() {
        for snap in [
            SignalPathSnapshot.mockL(),
            .mockM(),
            .mockN(),
            .mockO(),
            .mockP(),
        ] {
            for hop in snap.hopsList {
                let expectTick = hop.tone == Int32(quantapSignalPathToneGreen) || hop.tone == Int32(quantapSignalPathToneBlue)
                #expect(hop.showsTick == expectTick, "\(hop.label) tone=\(hop.tone)")
                #expect(hop.showsQuietMark == (hop.tone == Int32(quantapSignalPathToneAmber)), "\(hop.label) quietMark tone=\(hop.tone)")
                #expect(hop.isGood == expectTick, "\(hop.label) isGood tone=\(hop.tone)")
            }
        }
    }

    @Test func dSPFilterNameAndStatusDetailNoFIR() {
        let name = SignalPathSnapshot.dspFilterName(matchedPreset: "MQT", convolve: .halfband, phase: .linear, multiplier: 4)
        #expect(name == "MQT half-band")
        #expect(SignalPathSnapshot.dspStatusFilterShort(name) == "MQT")
        #expect(SignalPathSnapshot.dspStatusFilterShort("Live") == "Live")
        #expect(SignalPathSnapshot.dspStatusFilterShort("") == "")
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
            #expect(dsp.detailText == "×\(L) MQT", "\(dsp.detailText)")
            #expect(!(dsp.detailText.localizedCaseInsensitiveContains("FIR")))
            #expect(!(dsp.detailText.localizedCaseInsensitiveContains("half-band")))
        }
    }

    @Test func softwareVolumeWhileHuntingStaysNeutral() throws {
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
        #expect(!(snap.hopsList.contains(where: { $0.hopID == .dsp })))
        let volume = try #require(snap.hopsList.first { $0.hopID == .volume })
        #expect(volume.tone == Int32(quantapSignalPathToneNeutral))
        #expect(volume.detailText == "Software")
    }

    @MainActor
    @Test func handingOffIsHuntingInSessionPath() {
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
                #expect(mix?.detailText == "Cadence", "\(phase)")
                #expect(session.signalPathSnapshot.hopsList
                    .filter { $0.hopID != .music }
                    .allSatisfy { $0.tone != Int32(quantapSignalPathToneGreen) }, "\(phase) must not paint green on hops that still depend on the lock")
            } else {
                #expect(mix?.detailText != "Cadence")
            }
        }
        session.isStreaming = false
        for phase in GridSessionPhase.allCases {
            session.gridHuntState = phase
            let mix = session.signalPathSnapshot.hopsList.first { $0.hopID == .mix }
            #expect(mix?.detailText != "Cadence", "stopped \(phase) is parked")
        }
    }
}
