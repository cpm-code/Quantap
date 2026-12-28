import Testing

struct TapSlidingGridTests {
    @Test func keepProveReleaseUsesDyOnOnly() {
        #expect(GridProveMask.mayReleaseKeep(state: .idle, kind: .keep), "armed keep is idle+keep (playing)")
        #expect(GridProveMask.mayReleaseKeep(state: .proving, kind: .keep))
        #expect(!(GridProveMask.mayReleaseKeep(state: .idle, kind: .none)))
        #expect(!(GridProveMask.mayReleaseKeep(state: .proving, kind: .scrub)))
    }

    @Test func gaplessPreFenceArmSkipsGridReset() {
        #expect(GridProveMask.maySkipGridResetOnArm(gaplessPreFence: true))
        #expect(!(GridProveMask.maySkipGridResetOnArm(gaplessPreFence: false)))
        #expect(GridProveMask.mayUseGaplessPreFence(gaplessPreFence: true))
        #expect(!(GridProveMask.mayUseGaplessPreFence(gaplessPreFence: false)))
    }
}
