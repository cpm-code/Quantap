@testable import Quantap
import Testing

struct CaseIterableCoverageTests {
    @Test func pipeTopologyHopAndModeTargetStayLocked() {
        #expect(PipeTopologyHop.allCases == [.tapPack, .dspOrNoop, .egressPack, .fanOut])
        #expect(PipeTopologyHop.allCases.map(\.rawValue) == ["tapPack", "dspOrNoop", "egressPack", "fanOut"])
        #expect(PipeCoordinator.topology == PipeTopologyHop.allCases)
        #expect(PipeModeTarget.allCases == [.mix, .mixTimesL])
        for target in PipeModeTarget.allCases {
            #expect(target.readyState.isReady)
            #expect(!target.transitioningState.isReady)
            #expect(target.wantsDSPOn == (target == .mixTimesL))
        }
    }

    @Test func remainingProductionCaseIterableEnumsStayLocked() {
        #expect(MusicAudioQuality.allCases == [.highQuality, .lossless, .hiResLossless])
        #expect(MusicAudioQuality.allCases.map(\.rawValue) == [10, 15, 20])
        #expect(MusicAudioQuality.allCases.map(\.label) == ["High Quality", "Lossless", "Hi-Res Lossless"])
        #expect(AlbumBadgeHint.allCases == [.none, .lossless, .hiResLossless])
        #expect(AlbumBadgeHint.allCases.map(\.rawValue) == [0, 1, 2])

        #expect(MusicAtmosMode.allCases == [.automatic, .alwaysOn, .off])
        #expect(MusicAtmosMode.allCases.map(\.rawValue) == [10, 20, 30])
        #expect(MusicAtmosMode.allCases.map(\.label) == ["Automatic", "Always On", "Off"])

        #expect(MusicInsightFeedback.Verdict.allCases == [.wrong, .right])
        #expect(MusicInsightFeedback.Verdict.allCases.map(\.rawValue) == ["wrong", "right"])

        #expect(BitPerfectChecklist.Group.allCases == [.music, .route])
        #expect(BitPerfectChecklist.Group.allCases.map(\.rawValue) == ["Apple Music", "Audio Route"])

        #expect(DSPABMode.allCases == [.ab, .abx])
        #expect(DSPABMode.allCases.map(\.rawValue) == ["A | B", "ABX"])
        #expect(DSPABListenTarget.allCases == [.a, .b, .x])
        #expect(DSPABListenTarget.allCases.map(\.rawValue) == ["A", "B", "X"])

        #expect(IOProcDial.allCases == [.huntWait, .cleanLock, .scrub, .noGapWait])
        #expect(IOProcDial.allCases.map(\.rawValue) == [0, 1, 2, 3])
        #expect(IOProcDial.allCases.map(\.title) == [
            "Wait before next rate",
            "Clean blocks to lock",
            "Scrub allowance",
            "Gapless track-change wait",
        ])

        #expect(DSPToneImport.Format.allCases == [.apoFilters, .graphicEQ, .json])
        #expect(DSPToneImport.Format.allCases.map(\.rawValue) == ["apoFilters", "graphicEQ", "json"])
        #expect(Set(DSPToneImport.Format.allCases.map(\.bridgeCode)).count == DSPToneImport.Format.allCases.count)

        #expect(PipeCeilingOwners.allCases == [.unknown, .dac, .remote, .dacAndRemote, .none])
        #expect(PipeCeilingOwners.allCases.map(\.persistName) == [
            "unknown", "dac", "remote", "dacAndRemote", "none",
        ])

        #expect(DACIOPhaseMachine.Downstream.allCases == [.absent, .present])
        #expect(DACIOPhaseMachine.ClockDecision.allCases == [
            .skipReadyMatched, .skipSettlingSame, .skipMixPendingFinal, .program,
        ])
        #expect(DACIOPhase.allCases == [.ready, .reopening, .settling])
        #expect(DACIOPhase.allCases.map(\.rawValue) == ["ready", "reopening", "settling"])

        #expect(QuantapLogComponent.allCases.map(\.rawValue) == [
            "source", "dac", "dsp", "hunt", "http", "mixClock", "music", "settings", "cpu", "file",
        ])
        #expect(QuantapLogComponent.allCases.map(\.label) == [
            "Source", "DAC", "DSP", "Hunt", "HTTP", "Mix-clock", "Music", "Settings", "CPU", "File / Library",
        ])
        #expect(Set(QuantapLogComponent.allCases.map(\.mask)).count == QuantapLogComponent.allCases.count)
    }
}
