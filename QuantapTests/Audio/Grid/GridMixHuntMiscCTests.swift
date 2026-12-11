@testable import Quantap
import Testing

extension GridMixHuntTests {
    var gridFull: Int {
        AudioFormatAnalyzer.confirmWindows
    }

    var cadenceSettleWindows: Int {
        Int(quantap_grid_hunt_cadence_tight_windows())
    }

    var gridMaterialLSB: Float {
        Float(Double(0x12_3456) / Double(AudioFormatAnalyzer.scale24))
    }

    /// Test helpers call the C++ hunt policy directly.
    func huntShouldRejectAfterAlive(
        cadence: TapCadenceSnapshot,
        candidateHz: Double,
        silent: Bool,
        gridMayAbsorb: Bool
    ) -> Bool {
        quantap_grid_hunt_should_reject_after_alive(
            cadence.measuredHz,
            cadence.lost ? 1 : 0,
            candidateHz,
            silent ? 1 : 0,
            gridMayAbsorb ? 1 : 0
        ) != 0
    }

    func huntLockedMayRehunt(
        candidateHz: Double,
        packHz: Double,
        packBits: Int = 0,
        candidateBits: Int = 0
    ) -> Bool {
        quantap_grid_hunt_locked_may_rehunt(candidateHz, packHz, Int32(packBits), Int32(candidateBits)) != 0
    }

    func huntShouldRehunt(state: GridMixHuntState, packProvesWrong: Bool) -> Bool {
        GridSession.mayRehunt(phase: state) && packProvesWrong
    }

    @discardableResult
    func advanceCadenceTightWindows(
        _ hunt: OpaquePointer,
        candidateHz: Double,
        count: Int,
        startNs: UInt64,
        startSeq: UInt64 = 1,
        measuredHz: Double? = nil
    ) -> UInt64 {
        let hz = measuredHz ?? candidateHz
        for i in 0..<count {
            let sensors = QuantapGridHuntSensors.fixture(measuredHz: hz, packHz: candidateHz, musicIO: 1, absorb: 1, nowNs: startNs, cadenceSeq: startSeq + UInt64(i))
            _ = quantap_grid_hunt_on_window(hunt, sensors)
        }
        return startSeq + UInt64(count)
    }

    /// One tight cadence window. That opens the IOProc vote.
    @discardableResult
    func armHuntSettled(
        _ hunt: OpaquePointer,
        candidateHz: Double,
        startNs: UInt64,
        startSeq: UInt64 = 1,
        measuredHz: Double? = nil
    ) -> UInt64 {
        quantapArmHuntSettled(hunt, candidateHz: candidateHz, startNs: startNs, startSeq: startSeq, measuredHz: measuredHz)
    }

    /// Burn hunting Off grace after Cadence open (see quantapBurnHuntingOffGrace).
    @discardableResult
    func burnHuntingOffGrace(
        _ hunt: OpaquePointer,
        candidateHz: Double,
        startNs: UInt64,
        startSeq: UInt64,
        measuredHz: Double? = nil,
        noGapWait: Bool = false
    ) -> UInt64 {
        quantapBurnHuntingOffGrace(
            hunt,
            candidateHz: candidateHz,
            startNs: startNs,
            startSeq: startSeq,
            measuredHz: measuredHz,
            noGapWait: noGapWait
        )
    }

    /// Post-Cadence Wait IOProcs (2048 real frames each) before off-grid.
    /// After silence this is HuntWait. Continuous-energy / no-gap walks pass
    /// `noGapWait: true` for the No-gap dial (defaults 4/8/16).
    func huntingOffGraceWindows(candidateHz: Double, noGapWait: Bool = false) -> Int {
        let dial = noGapWait ? quantapIOProcDialNoGapWait : quantapIOProcDialHuntWait
        return max(1, Int(quantap_grid_ioproc_count(candidateHz, Int32(dial))))
    }

    /// 44.1 default (CD HuntWait dial) for fixtures that omit Hz.
    var huntingOffGraceWindows: Int {
        huntingOffGraceWindows(candidateHz: StreamFormat.cdRate)
    }

    func walkRateSlidingOffDwellBar(_ rate: GridHuntRate) -> Int {
        switch rate {
        case .hz44100, .hz48000: 2
        case .hz88200, .hz96000: 3
        case .hz176400, .hz192000: 4
        @unknown default: 4
        }
    }

    @Test func onOffGridUserModelMapsToLegacyFSM() {
        quantap_grid_hunt_reset_order()
        for phase in [GridMixHuntState.idle, .hunting, .held] {
            #expect(!(GridSession.ownsLockRate(phase)), "\(phase) = off → hunt")
        }
        for phase in [GridMixHuntState.playing, .handingOff] {
            #expect(GridSession.ownsLockRate(phase), "\(phase) = on → no hunt")
        }
        #expect(GridSession.startHz(dbHz: nil) == GridSession.huntOrderFirstHz, "off parks at gHuntOrder[0]")
        #expect(GridSession.parkSkip(.playing, park: 96_000, locked: 96_000, cand: 96_000, mix: 96_000, armed: false) == .preserveLock, "on straight-in skips hunt park")
    }

    @Test func scrubProvingMapsToProvingSameRate() {
        var snap = TapHopChromeSnapshot(
            huntCadence: .inactive,
            streaming: true,
            gridPhase: .playing,
            silent: false,
            slidingOn: false,
            slidingOff: true,
            slidingBuilding: false,
            scrubProving: true
        )
        #expect(MixHuntChrome.sourcePlaybackGate(snap) == .provingSameRate)
        snap.scrubProving = false
        #expect(MixHuntChrome.sourcePlaybackGate(snap) == nil)
    }

    @Test func gridOffMusicLiveMapsToReclockingWhenUnlocked() {
        let snap = TapHopChromeSnapshot(
            huntCadence: MixHuntCadenceSnapshot(
                huntActive: true,
                cadenceReady: false,
                gridOffMusicLive: true
            ),
            streaming: true,
            gridPhase: .hunting,
            silent: false,
            slidingOn: false,
            slidingOff: true,
            slidingBuilding: false
        )
        #expect(MixHuntChrome.sourcePlaybackGate(snap) == .reclocking)
    }

    @Test func queen44100At176400StepsAfterDyadicCheck() {
        withGridHunt { hunt in
            let startNs: UInt64 = 179_000_000_000
            let tried = quantap_grid_hunt_mask_insert(0, 96_000)
            quantap_grid_hunt_arm(hunt, Int32(quantapGridHuntStateHunting), 176_400, 176_400, tried, startNs, 0, 24)
            var seq = armHuntSettled(hunt, candidateHz: 176_400, startNs: startNs)
            let proveNeed = Int(quantap_grid_ioproc_count(176_400, Int32(quantapIOProcDialHuntWait)))
            var sensors = huntingArmedSensors(measuredHz: 176_400, packHz: 176_400, packBits: 24, candidateBits: 24, tapHz: 176_400)
            quantapFillOffPin(&sensors)
            sensors.nowNs = startNs
            var d = QuantapGridHuntDecision()
            for n in 1..<proveNeed {
                seq += 1
                sensors.cadenceSeq = seq
                sensors.nowNs = startNs + UInt64(n) * 40_000_000
                d = quantap_grid_hunt_on_window(hunt, sensors)
                #expect(d.action == Int32(quantapGridHuntActionWait), "window \(n)")
                #expect(d.mayPlay == 0)
            }
            seq += 1
            sensors.cadenceSeq = seq
            sensors.nowNs = startNs + UInt64(proveNeed) * 40_000_000
            d = quantap_grid_hunt_on_window(hunt, sensors)
            #expect(d.action == Int32(quantapGridHuntActionStep), "176.4 not dyadic → Step")
            #expect(d.apply == 1)
            #expect(d.mayPlay == 0)
            #expect(abs((d.nextHz) - 192_000) <= 0.5, "untried upward before wrap")
        }
    }

    @Test func huntingMusicIOZeroCadenceReadyThenLiveSteps() {
        withGridHunt { hunt in
            let startNs: UInt64 = 183_000_000_000
            let tried = quantap_grid_hunt_mask_insert(0, 176_400)
            quantap_grid_hunt_arm(hunt, Int32(quantapGridHuntStateHunting), 192_000, 192_000, tried, startNs, 0, 24)
            var seq = driveCadenceTightSettle(hunt: hunt, hz: 192_000, packBits: 24, startNs: startNs, musicIO: 0)
            #expect(quantap_grid_hunt_cadence_ready(hunt) == 1, "cad at cand + musicIO=0 must still settle while hunting")
            let proveNeed = Int(quantap_grid_ioproc_count(192_000, Int32(quantapIOProcDialHuntWait)))
            var sensors = huntingArmedSensors(
                measuredHz: 192_000,
                packHz: 192_000,
                packBits: 24,
                candidateBits: 24,
                tapHz: 192_000,
                musicIO: 0
            )
            sensors.ioprocBudget = 32
            sensors.ioprocBadCount = 0
            sensors.ioprocFrames = Int32(quantapGridHuntCadenceWindowSamples)
            sensors.ioprocFirstOff = -1
            sensors.nowNs = startNs
            var d = driveHuntOnWindowWaitLoop(
                hunt: hunt,
                sensors: &sensors,
                seq: &seq,
                startNs: startNs,
                through: proveNeed,
                nsStep: 30_000_000,
                message: { "post-settle musicIO=0 Wait \($0) (no Step)" }
            )
            #expect(quantap_grid_hunt_cadence_ready(hunt) == 1, "musicIO=0 Wait must keep settle open")
            sensors.musicIO = 1
            quantapFillOffPin(&sensors)
            let liveNeed = Int(quantap_grid_ioproc_count(192_000, Int32(quantapIOProcDialHuntWait)))
            for n in 1..<liveNeed {
                seq += 1
                sensors.cadenceSeq = seq
                sensors.nowNs = startNs + UInt64(proveNeed + n) * 30_000_000
                d = quantap_grid_hunt_on_window(hunt, sensors)
                #expect(d.action == Int32(quantapGridHuntActionWait), "live prove Wait \(n)/\(liveNeed)")
                #expect(d.mayPlay == 0)
                #expect(d.apply == 0)
            }
            seq += 1
            sensors.cadenceSeq = seq
            sensors.nowNs = startNs + UInt64(liveNeed * 2) * 30_000_000
            d = quantap_grid_hunt_on_window(hunt, sensors)
            #expect(d.action == Int32(quantapGridHuntActionStep), "live off IOProcs after the hunt-wait → Step")
            #expect(d.apply == 1)
            #expect(d.mayPlay == 0)
            #expect(abs((d.nextHz) - 96_000) <= 0.5)
        }
    }
}

extension GridMixHuntTests {
    @Test func mixHuntPackGateMatchesHzAndDepth() {
        #expect(quantap_mix_hunt_pack_matches(96_000, Int32(24), 96_000, Int32(24)) != 0)
        #expect(quantap_mix_hunt_pack_matches(StreamFormat.cdRate, Int32(16), StreamFormat.cdRate, Int32(16)) != 0)
        #expect(!(quantap_mix_hunt_pack_matches(StreamFormat.cdRate, Int32(24), 96_000, Int32(24)) != 0), "field #116: pack rate lag")
        #expect(!(quantap_mix_hunt_pack_matches(96_000, Int32(24), StreamFormat.cdRate, Int32(16)) != 0))
        #expect(!(quantap_mix_hunt_pack_matches(96_000, Int32(16), 96_000, Int32(24)) != 0), "depth lag holds restamp")
        #expect(!(quantap_mix_hunt_pack_matches(0, Int32(24), 96_000, Int32(24)) != 0))
        #expect(!(quantap_mix_hunt_pack_matches(7_999, Int32(24), 96_000, Int32(24)) != 0))
        #expect(Int(quantap_mix_hunt_pack_grid_bits(Int32(32))) == 24)
        #expect(Int(quantap_mix_hunt_pack_grid_bits(Int32(24))) == 24)
        #expect(Int(quantap_mix_hunt_pack_grid_bits(Int32(16))) == 16)
        #expect(Int(quantap_mix_hunt_pack_grid_bits(Int32(8))) == 0)
        #expect(abs(quantap_mix_hunt_pack_live_hz(96_000, StreamFormat.cdRate, 176_400, true ? 1 : 0) - 96_000) <= 0.5, "hunt vote pack wins over ingress / egress / requested stamp")
        #expect(abs(quantap_mix_hunt_pack_live_hz(0, StreamFormat.cdRate, 176_400, true ? 1 : 0) - (StreamFormat.cdRate)) <= 0.5, "DSP-on without hunt pack uses Mix ingress, not Mix×L egress")
        #expect(abs(quantap_mix_hunt_pack_live_hz(0, StreamFormat.cdRate, StreamFormat.cdRate, false ? 1 : 0) - (StreamFormat.cdRate)) <= 0.5)
        #expect(abs(quantap_mix_hunt_pack_live_hz(0, 0, StreamFormat.dvdRate, true ? 1 : 0) - (StreamFormat.dvdRate)) <= 0.5)
        #expect(MixSwitchPlaybackAction.from(unmute: MixHuntReady.localDACMayUnmute(
            tapCadenceMatches: true,
            cadenceLost: false,
            measuredHz: 96_000
        ), packMatch: false) == .holdMuted, "cadence match + pack lag must not USB restamp")
        #expect(MixSwitchPlaybackAction.from(unmute: MixHuntReady.localDACMayUnmute(
            tapCadenceMatches: true,
            cadenceLost: false,
            measuredHz: 96_000
        ), pipeMatch: false, dacRendering: false, silent: true) == .restampOutput)
    }

    @Test func resumeFromHeldNeedsDeliveringTap() {
        let alive = TapCadenceSnapshot(measuredHz: StreamFormat.dvdRate, lost: false)
        let lost = TapCadenceSnapshot(measuredHz: 0, lost: true)
        #expect(GridMixHunt.shouldResumeFromHeld(state: .held, cadence: alive, silent: false))
        #expect(!(GridMixHunt.shouldResumeFromHeld(state: .held, cadence: alive, silent: true)))
        #expect(!(GridMixHunt.shouldResumeFromHeld(state: .held, cadence: lost, silent: false)))
        for state in [GridMixHuntState.idle, .hunting, .playing] {
            #expect(!(GridMixHunt.shouldResumeFromHeld(state: state, cadence: alive, silent: false)), "\(state)")
        }
    }

    @Test func mayLockRequiresSlidingOnDepthAndAbsorb() {
        let alive = TapCadenceSnapshot(measuredHz: StreamFormat.cdRate, lost: false)
        let lost = TapCadenceSnapshot(measuredHz: StreamFormat.cdRate, lost: true)
        let wrong = TapCadenceSnapshot(measuredHz: StreamFormat.dvdRate, lost: false)

        #expect(GridMixHunt.mayPlay(
            candidateHz: StreamFormat.cdRate,
            cadence: alive,
            slidingOn: true,
            silent: false,
            gridMayAbsorb: true,
            depthFoldedBits: 16
        ))
        #expect(GridMixHunt.mayPlay(
            candidateHz: StreamFormat.cdRate,
            cadence: alive,
            slidingOn: true,
            silent: false,
            gridMayAbsorb: true,
            depthFoldedBits: 24
        ))
        #expect(!(GridMixHunt.mayPlay(
            candidateHz: StreamFormat.cdRate,
            cadence: lost,
            slidingOn: true,
            silent: false,
            gridMayAbsorb: true,
            depthFoldedBits: 16
        )))
        #expect(!(GridMixHunt.mayPlay(
            candidateHz: StreamFormat.cdRate,
            cadence: wrong,
            slidingOn: true,
            silent: false,
            gridMayAbsorb: true,
            depthFoldedBits: 16
        )), "wrongHz must not lock — wait for cadence on candidate")
        #expect(!(GridMixHunt.mayPlay(
            candidateHz: StreamFormat.cdRate,
            cadence: wrong,
            slidingOn: true,
            silent: false,
            gridMayAbsorb: false,
            depthFoldedBits: 16
        )), "wrongHz without absorb must not lock")
        #expect(!(GridMixHunt.mayPlay(
            candidateHz: StreamFormat.cdRate,
            cadence: alive,
            slidingOn: true,
            silent: true,
            gridMayAbsorb: true,
            depthFoldedBits: 16
        )))
        #expect(!(GridMixHunt.mayPlay(
            candidateHz: StreamFormat.cdRate,
            cadence: alive,
            slidingOn: true,
            silent: false,
            gridMayAbsorb: false,
            depthFoldedBits: 16
        )), "Start-hog park must not lock")
        #expect(!(GridMixHunt.mayPlay(
            candidateHz: StreamFormat.cdRate,
            cadence: alive,
            slidingOn: false,
            silent: false,
            gridMayAbsorb: true,
            depthFoldedBits: 24
        )), "slidingOff must not lock")
        #expect(!(GridMixHunt.mayPlay(
            candidateHz: StreamFormat.cdRate,
            cadence: alive,
            slidingOn: true,
            silent: false,
            gridMayAbsorb: true,
            depthFoldedBits: 0
        )), "unresolved depth must not lock")
    }

    @Test func huntMayAbsorbSettleVsHogAndLeftoverPack() {
        let atCand = TapCadenceSnapshot(measuredHz: 96_000, lost: false)
        let stale88 = TapCadenceSnapshot(measuredHz: 88_200, lost: false)
        let leftover44 = TapCadenceSnapshot(measuredHz: StreamFormat.cdRate, lost: false)
        let hog48 = TapCadenceSnapshot(measuredHz: StreamFormat.dvdRate, lost: false)
        let lost = TapCadenceSnapshot(measuredHz: 88_200, lost: true)
        #expect(GridSession.huntMayAbsorb(cadence: atCand, candidateHz: 96_000, packHz: StreamFormat.cdRate), "cadence at candidate absorbs")
        #expect(GridSession.huntMayAbsorb(cadence: stale88, candidateHz: 96_000, packHz: StreamFormat.cdRate), "pack-lag settle: measured matches neither → early grid vote")
        #expect(!(GridSession.huntMayAbsorb(cadence: leftover44, candidateHz: 96_000, packHz: StreamFormat.cdRate)), "leftover TAP at old pack Hz is mute/drop — not hunt settle absorb")
        #expect(!(GridSession.huntMayAbsorb(cadence: hog48, candidateHz: StreamFormat.cdRate, packHz: StreamFormat.cdRate)), "Start-hog pack==cand must not settle-absorb wrongHz")
        #expect(!(GridSession.huntMayAbsorb(cadence: lost, candidateHz: 96_000, packHz: StreamFormat.cdRate)))
        // Walk matrix: settle absorb only when pack lags and measured ≠ pack|cand.
        for cand in GridSession.huntRates {
            for pack in GridSession.huntRates {
                for measured in GridSession.huntRates {
                    let cad = TapCadenceSnapshot(measuredHz: measured, lost: false)
                    let want = GridSession.huntMayAbsorb(cadence: cad, candidateHz: cand, packHz: pack)
                    let atC = GridMixHunt.isAliveAtCandidate(cadence: cad, candidateHz: cand)
                    let atP = quantap_tap_pack_cadence_allows(measured, pack, 0) != 0
                    let packLag = abs(pack - cand) >= 1
                    if atC {
                        #expect(want, "atCand pack=\(pack) cand=\(cand) m=\(measured)")
                    } else if packLag, !atP {
                        #expect(want, "settle pack=\(pack) cand=\(cand) m=\(measured)")
                    } else {
                        #expect(!want, "no-absorb pack=\(pack) cand=\(cand) m=\(measured)")
                    }
                }
            }
        }
    }

    @Test func rehuntOnDrop() {
        #expect(huntShouldRehunt(state: .playing, packProvesWrong: true))
        #expect(!huntShouldRehunt(state: .playing, packProvesWrong: false), "cadence match is not a rehunt; only a grid drop is")
        #expect(!huntShouldRehunt(state: .hunting, packProvesWrong: true))
    }
}
