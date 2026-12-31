#include "HuntPackParkState.h"

#include "CaptureChromePresentationBridge.h"
#include "PlayPathFacts.h"
#include "NativeTestAssert.hpp"
#include "ReclockState.h"
#include "TrackRateNotify.h"
#include "HuntPackFormat.h"
#include "HuntPackRebuildBridge.h"

namespace sub_HuntPackFormatRebuildBridgePolicyTests {
namespace {

void testNativeAndPipe() {
    QuantapHuntPackFormatFactsLive saved{};
    const int had = quantap_hunt_pack_format_facts_copy(&saved);
    QuantapHuntPackFormatFactsLive flags{};
    flags.isStreaming = 1;
    flags.liveFormat.sampleRate = kPCMRate44100;
    flags.liveFormat.bitDepth = 16;
    flags.liveFormat.channels = 2;
    flags.tapNativeBits = 16;
    flags.liveDSPOutputBits = 24;

    QuantapHuntPackCapsArgs caps{};
    caps.isUnknown = 1;
    caps.channels = 2;

    QuantapHuntPackFormat music{};
    music.sampleRate = kPCMRate44100;
    music.bitDepth = 24;
    music.channels = 2;

    QuantapHuntPackFormat native{};
    quantap_hunt_pack_native_format_bind(&flags, &caps, &caps, &caps, &music, &native);
    QUANTAP_NATIVE_EXPECT(native.sampleRate == kPCMRate44100);
    QUANTAP_NATIVE_EXPECT(native.bitDepth == 24);
    QUANTAP_NATIVE_EXPECT(native.channels == 2);

    QuantapHuntPackFormat pipe{};
    quantap_hunt_pack_pipe_format_bind(&flags, &caps, &caps, &caps, &music, 1, &pipe);
    QUANTAP_NATIVE_EXPECT(pipe.sampleRate == kPCMRate44100);
    QUANTAP_NATIVE_EXPECT(pipe.bitDepth == 16);

    quantap_hunt_pack_format_facts_publish(had != 0 ? &saved : nullptr);
}

void testRebuildPlanRows() {
    struct Row {
        int dspOn;
        int packMatch;
        int egressMatch;
        int bufferMatch;
        int lockOwns;
        int want;
    };
    static const Row kRows[] = {
        {1, 1, 1, 1, 0, quantapHuntPackPlanSkipDone},
        {1, 1, 1, 1, 1, quantapHuntPackPlanSkipDone},
        {1, 1, 1, 0, 0, quantapHuntPackPlanStampOnly},
        {1, 0, 1, 1, 0, quantapHuntPackPlanStampOnly},
        {1, 0, 0, 0, 0, quantapHuntPackPlanRebuild},
        {1, 1, 0, 1, 0, quantapHuntPackPlanRebuild},
        {1, 0, 0, 0, 1, quantapHuntPackPlanStampOnly},
        {1, 1, 0, 0, 1, quantapHuntPackPlanStampOnly},
        {0, 1, 1, 0, 0, quantapHuntPackPlanSkipDone},
        {0, 0, 1, 0, 0, quantapHuntPackPlanRebuild},
        {0, 1, 0, 0, 0, quantapHuntPackPlanRebuild},
        {0, 0, 0, 0, 1, quantapHuntPackPlanStampOnly},
        {0, 1, 0, 0, 1, quantapHuntPackPlanStampOnly},
    };
    for (const auto& row : kRows) {
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_hunt_pack_rebuild_plan(
                row.dspOn, row.packMatch, row.egressMatch, row.bufferMatch, row.lockOwns),
            row.want);
    }
}

void testApplySteps() {
    QuantapHuntPackApplySteps steps{};
    quantap_hunt_pack_apply_steps(quantapHuntPackPlanSkipDone, &steps);
    QUANTAP_NATIVE_EXPECT_EQ(steps.rebuild, 0);
    QUANTAP_NATIVE_EXPECT_EQ(steps.stamp, 0);
    quantap_hunt_pack_apply_steps(quantapHuntPackPlanStampOnly, &steps);
    QUANTAP_NATIVE_EXPECT_EQ(steps.rebuild, 0);
    QUANTAP_NATIVE_EXPECT_EQ(steps.stamp, 1);
    quantap_hunt_pack_apply_steps(quantapHuntPackPlanRebuild, &steps);
    QUANTAP_NATIVE_EXPECT_EQ(steps.rebuild, 1);
    QUANTAP_NATIVE_EXPECT_EQ(steps.stamp, 1);
    quantap_hunt_pack_apply_steps(99, &steps);
    QUANTAP_NATIVE_EXPECT_EQ(steps.rebuild, 0);
    QUANTAP_NATIVE_EXPECT_EQ(steps.stamp, 0);
    quantap_hunt_pack_apply_steps(quantapHuntPackPlanRebuild, nullptr);
}

} // namespace

int runHuntPackFormatRebuildBridgePolicyTests() {
    const int start = quantap::native_test::failureCount();
    testNativeAndPipe();
    testRebuildPlanRows();
    testApplySteps();
    return quantap::native_test::failureCount() - start;
}
} // namespace sub_HuntPackFormatRebuildBridgePolicyTests

namespace {

void testInitClearsPendingAndSeed() {
    QuantapHuntPackParkState state{};
    state.hasPendingLock = 1;
    state.pendingLockHz = 96000;
    state.hasParkSeed = 1;
    state.parkSeedHz = kPCMRate48000;
    quantap_hunt_pack_park_state_init(&state);
    QUANTAP_NATIVE_EXPECT_EQ(state.hasPendingLock, 0);
    QUANTAP_NATIVE_EXPECT_EQ(state.hasParkSeed, 0);
    QUANTAP_NATIVE_EXPECT(state.pendingLockHz == 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_pack_park_state_has_seed(&state), 0);
}

void testClearPending() {
    QuantapHuntPackParkState state{};
    quantap_hunt_pack_park_state_init(&state);
    state.hasPendingLock = 1;
    state.pendingLockHz = 192000;
    quantap_hunt_pack_park_state_clear_pending(&state);
    QUANTAP_NATIVE_EXPECT_EQ(state.hasPendingLock, 0);
    QUANTAP_NATIVE_EXPECT(state.pendingLockHz == 0);
}

void testResolveForceColdClearsSeed() {
    QuantapHuntPackParkState state{};
    quantap_hunt_pack_park_state_init(&state);
    state.hasParkSeed = 1;
    state.parkSeedHz = 192000;
    state.hasMusicFileSeed = 1;
    state.musicFileSeedHz = 192000;
    double hz = 0;
    int32_t seeded = 1;
    quantap_hunt_pack_park_state_resolve_seed(&state, 1, &hz, &seeded);
    QUANTAP_NATIVE_EXPECT_EQ(state.hasParkSeed, 0);
    QUANTAP_NATIVE_EXPECT(state.parkSeedHz == 0);
    QUANTAP_NATIVE_EXPECT_EQ(seeded, 0);
    QUANTAP_NATIVE_EXPECT(hz >= kPCMRate44100);
}

void testResolveMusicFileSeed() {
    QuantapHuntPackParkState state{};
    quantap_hunt_pack_park_state_init(&state);
    state.hasMusicFileSeed = 1;
    state.musicFileSeedHz = kPCMRate48000;
    state.historyEnabled = 1;
    state.hasIdentity = 1;
    state.identityTrusted = 1;
    state.hasDbLookup = 1;
    state.dbLookupHz = kPCMRate44100;
    state.tapNativeHz = 96000;
    double hz = 0;
    int32_t seeded = 0;
    quantap_hunt_pack_park_state_resolve_seed(&state, 0, &hz, &seeded);
    QUANTAP_NATIVE_EXPECT_EQ(state.hasParkSeed, 1);
    QUANTAP_NATIVE_EXPECT(state.parkSeedHz == kPCMRate48000);
    QUANTAP_NATIVE_EXPECT(hz == kPCMRate48000);
    QUANTAP_NATIVE_EXPECT_EQ(seeded, quantapCaptureRateOriginFile);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_pack_park_state_has_seed(&state), 1);

    state = QuantapHuntPackParkState{};
    quantap_hunt_pack_park_state_init(&state);
    state.hasMusicFileSeed = 1;
    state.musicFileSeedHz = 768000;
    hz = 0;
    seeded = 0;
    quantap_hunt_pack_park_state_resolve_seed(&state, 0, &hz, &seeded);
    QUANTAP_NATIVE_EXPECT(hz == 768000);
    QUANTAP_NATIVE_EXPECT_EQ(seeded, quantapCaptureRateOriginFile);

    state = QuantapHuntPackParkState{};
    quantap_hunt_pack_park_state_init(&state);
    state.historyEnabled = 1;
    state.hasIdentity = 1;
    state.identityTrusted = 1;
    state.hasDbLookup = 1;
    state.dbLookupHz = 768000;
    hz = 0;
    seeded = 1;
    quantap_hunt_pack_park_state_resolve_seed(&state, 0, &hz, &seeded);
    QUANTAP_NATIVE_EXPECT(hz == kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_EQ(seeded, 0);
}

void testApplyPhaseWritesParkScalars() {
    QuantapHuntPackParkState state{};
    quantap_hunt_pack_park_state_init(&state);
    state.candidateHz = kPCMRate44100;
    state.aliveWindows = 4;
    quantap_hunt_pack_park_state_apply_phase(&state, 96000);
    QUANTAP_NATIVE_EXPECT(quantap_hunt_pack_park_state_candidate(&state) == 96000);
    QUANTAP_NATIVE_EXPECT_EQ(state.aliveWindows, 0);
    QUANTAP_NATIVE_EXPECT_EQ(state.sessionPhase, quantapMixFollowSessionPreparing);
    QUANTAP_NATIVE_EXPECT_EQ(state.reclockPhase, quantapReclockReclocking);
    QUANTAP_NATIVE_EXPECT_EQ(state.sourceRateOriginCleared, 1);
    QUANTAP_NATIVE_EXPECT((state.holdCause | quantapTrackRatePhaseHunting) != 0);
}

void testInFlightAndClearTaskFlags() {
    QuantapHuntPackParkState state{};
    quantap_hunt_pack_park_state_init(&state);
    quantap_hunt_pack_park_state_set_in_flight(&state, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_pack_park_state_park_job_in_flight(&state), 1);
    quantap_hunt_pack_park_state_note_clear_task(&state);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_pack_park_state_should_clear_task(&state), 1);
    quantap_hunt_pack_park_state_set_in_flight(&state, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_pack_park_state_park_job_in_flight(&state), 0);
}

} // namespace

int runHuntPackParkStatePolicyTestsBase() {
    const int start = quantap::native_test::failureCount();
    testInitClearsPendingAndSeed();
    testClearPending();
    testResolveForceColdClearsSeed();
    testResolveMusicFileSeed();
    testApplyPhaseWritesParkScalars();
    testInFlightAndClearTaskFlags();
    return quantap::native_test::failureCount() - start;
}

QUANTAP_NATIVE_TEST(HuntPackParkStatePolicyTests) {
    if (runHuntPackParkStatePolicyTestsBase() != 0) return 1;
    if (sub_HuntPackFormatRebuildBridgePolicyTests::runHuntPackFormatRebuildBridgePolicyTests() != 0) return 1;
    return 0;
}
