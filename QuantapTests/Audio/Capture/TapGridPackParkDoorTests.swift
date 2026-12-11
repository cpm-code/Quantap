@testable import Quantap
import Testing

/// Pack, park, and hunt doors still answer after the unused Swift shells
/// (TapGridVote, TapHuntGrid, TapFloatPacker, TapGridWindowVoter,
/// MixHuntPackGate, CaptureTCCMixHuntPark) were removed.
struct TapGridPackParkDoorTests {
    @Test func packParkAndHuntDoorsAnswer() {
        #expect(quantap_mix_hunt_pack_grid_bits(24) == 24)
        #expect(quantap_mix_hunt_pack_matches(96_000, 24, 96_000, 24) != 0)
        #expect(quantap_tap_grid_may_absorb(1, StreamFormat.cdRate) != 0)
        #expect(quantap_tap_grid_should_park_confirm(1, 0, StreamFormat.dvdRate) == 1)
        #expect(quantap_tap_hunt_grid_path(StreamFormat.cdRate, StreamFormat.dvdRate, StreamFormat.dvdRate, 0) == Int32(quantapTapHuntPathHuntVoteOnly))
        var voter = QuantapTapGridWindowVoter()
        quantap_tap_grid_window_voter_clear(&voter)
        #expect(Int(voter.sampleAcc) == 0)
        #expect(quantap_tap_hunt_should_clear_sticky_modified_on_hunt_arm() == 1)
        #expect(GridSession.parkCandidateHz(
            preselectedHz: nil,
            forceColdStart: true,
            dbSeedHz: nil,
            tapNativeHz: StreamFormat.cdRate
        ) == GridSession.huntOrderFirstHz)
        #expect(GridSession.holdsUntilLock(phase: .hunting))
        #expect(quantap_grid_hunt_pack_match_early_go_applies(policyCode(GridSessionPhase.hunting)) == 1)
    }
}
