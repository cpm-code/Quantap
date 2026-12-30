#include "NativeTestAssert.hpp"
#include "SourceToSinkClockTest.h"
#include "SourceToSinkSessionPathTestSupport.hpp"

#include "DACDeadline.h"
#include "MusicPostLockBridge.h"
#include "PCMRingBridge.h"
#include "QuantapNow.h"
#include "SessionExecutionPlayPath.h"
#include "SourceToSinkPostLockPlayFromZeroTestSupport.hpp"
#include "SourceToSinkPostLockSeek.hpp"
#include "GridHuntListen.h"
#include "TapPath.h"
#include "TapPathTestSupport.hpp"

#include <vector>

namespace {

using namespace quantap::sourcesink;
using namespace quantap::sourcesink::session_path_test;
using namespace quantap::sourcesink::post_lock_play_from_zero_test;

void testScriptOkStillAtTenIsNotSuccess() {
    quantap_now_test_enable(1);
    quantap_now_test_set(1'000'000'000ull);
    quantap_sourcesink_test_music_restart_enable(1, 0, 1, 10.0, 1);
    quantap_sourcesink_test_music_restart_set_stick_after(0);
    Slot slot{};
    prepareSeekSlot(slot, 1);
    halRestartTrackFromZeroAfterHunt(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_play_from_zero_count(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_play_from_zero_succeeded(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).playFromZeroCause, quantapPlayFromZeroCauseHuntFoundRate);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_play_after_restart_count(), 0);
    quantap_now_test_set(1'000'000'000ull + 2'000'000'000ull);
    halRestartTrackFromZeroAfterHunt(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_play_from_zero_succeeded(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).playFromZeroCause, quantapPlayFromZeroCauseNone);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_test_play_from_zero_outcome(), quantapMusicPostLockOutcomePlayFailed);
    QUANTAP_NATIVE_EXPECT(quantap_sourcesink_test_play_from_zero_position() > 0.25);
    QUANTAP_NATIVE_EXPECT(quantap_sourcesink_test_play_after_restart_count() >= 1);
    finishSlot(slot);
}

void testRetryThenZeroSucceeds() {
    quantap_now_test_enable(1);
    quantap_now_test_set(1'000'000'000ull);
    quantap_sourcesink_test_music_restart_enable(1, 0, 1, 10.0, 1);
    quantap_sourcesink_test_music_restart_set_stick_after(2);
    Slot slot{};
    prepareSeekSlot(slot, 1);
    halRestartTrackFromZeroAfterHunt(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_play_from_zero_count(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_play_from_zero_succeeded(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).playFromZeroCause, quantapPlayFromZeroCauseHuntFoundRate);
    halRestartTrackFromZeroAfterHunt(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_play_from_zero_count(), 2);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_play_from_zero_succeeded(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).playFromZeroCause, quantapPlayFromZeroCauseHuntFoundRate);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_play_after_restart_count(), 0);
    quantap_now_test_set(1'000'000'000ull + 300'000'000ull);
    halRestartTrackFromZeroAfterHunt(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_play_from_zero_succeeded(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).playFromZeroCause, quantapPlayFromZeroCauseNone);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_test_play_from_zero_outcome(), quantapMusicPostLockOutcomeRestarted);
    QUANTAP_NATIVE_EXPECT(quantap_music_post_lock_is_player_at_zero(
                              1, quantap_sourcesink_test_play_from_zero_position(), 0.25) != 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_play_from_zero_retries(), 2);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_play_after_restart_count(), 1);
    finishSlot(slot);
}

void testCadenceNotReadyDoesNotSeek() {
    quantap_now_test_enable(1);
    quantap_now_test_set(1'000'000'000ull);
    quantap_sourcesink_test_music_restart_enable(1, 0, 1, 10.0, 1);
    Slot slot{};
    prepareSeekSlot(slot, 0);
    halRestartTrackFromZeroAfterHunt(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_play_from_zero_count(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).playFromZeroCause, quantapPlayFromZeroCauseHuntFoundRate);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_play_from_zero_succeeded(), 0);
    finishSlot(slot);
}

// Missing playhead scrubs once; a second tell on 50 ms polls would leave track silent.
void testMissingPlayheadScrubsOnceUntilTimeout() {
    quantap_now_test_enable(1);
    quantap_now_test_set(1'000'000'000ull);
    quantap_sourcesink_test_music_restart_enable(1, 0, 0, 0.0, 1);
    quantap_sourcesink_test_music_restart_set_stick_after(0);
    Slot slot{};
    prepareSeekSlot(slot, 1);
    halRestartTrackFromZeroAfterHunt(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_play_from_zero_count(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_play_from_zero_outcome(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).playFromZeroCause, quantapPlayFromZeroCauseHuntFoundRate);
    quantap_now_test_set(1'000'000'000ull + 200'000'000ull);
    halRestartTrackFromZeroAfterHunt(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_play_from_zero_count(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).playFromZeroCause, quantapPlayFromZeroCauseHuntFoundRate);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_play_after_restart_count(), 0);
    quantap_now_test_set(1'000'000'000ull + 300'000'000ull);
    halRestartTrackFromZeroAfterHunt(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_play_from_zero_count(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).playFromZeroCause, quantapPlayFromZeroCauseNone);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_test_play_from_zero_outcome(), quantapMusicPostLockOutcomeRestarted);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_play_after_restart_count(), 1);
    finishSlot(slot);
}

void testAlreadyAtZeroSkipsSeek() {
    quantap_now_test_enable(1);
    quantap_now_test_set(1'000'000'000ull);
    quantap_sourcesink_test_music_restart_enable(1, 0, 1, 0.1, 1);
    Slot slot{};
    prepareSeekSlot(slot, 1);
    halRestartTrackFromZeroAfterHunt(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_play_from_zero_count(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).playFromZeroCause, quantapPlayFromZeroCauseNone);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_play_from_zero_succeeded(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_test_play_from_zero_outcome(),
        quantapMusicPostLockOutcomeSkippedAlreadyAtZero);
    finishSlot(slot);
}

void testPlayFromZeroPermitsOnlyHuntFoundRate() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_play_from_zero_permits(quantapPlayFromZeroCauseHuntFoundRate), 1);
    for (int cause : {int(quantapPlayFromZeroCauseNone), 2, 3, -1, 99}) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap_play_from_zero_permits(cause), 0);
    }
}

void testNonHuntCauseIsDroppedWithoutSeek() {
    quantap_now_test_enable(1);
    quantap_now_test_set(1'000'000'000ull);
    quantap_sourcesink_test_music_restart_enable(1, 0, 1, 30.0, 1);
    Slot slot{};
    prepareSeekSlot(slot, 1);
    quantap::sourcesink::musicState(&slot).playFromZeroCause = quantapPlayFromZeroCauseHuntFoundRate + 1;
    halRestartTrackFromZeroAfterHunt(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_play_from_zero_count(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).playFromZeroCause, quantapPlayFromZeroCauseNone);
    finishSlot(slot);
}

// Debug app without armed restart hook passes test-only guard and waits for DAC.
void testDebugAppPassesTestRunnerGuard() {
    quantap_now_test_enable(1);
    quantap_now_test_set(1'000'000'000ull);
    quantap_sourcesink_test_music_restart_enable(0, 0, 0, 0, 0);
    quantap_sourcesink_test_set_native_runner(0);
    Slot slot{};
    prepareSeekSlot(slot, 0);
    // Debug Quantap uses a real clock; the harness control is virtual and would skip.
    QuantapControl* const harness = slot.control;
    slot.control = nullptr;
    halRestartTrackFromZeroAfterHunt(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).playFromZeroCause, quantapPlayFromZeroCauseHuntFoundRate);
    QUANTAP_NATIVE_EXPECT(quantap::sourcesink::musicState(&slot).postLockRestartNs != 0);
    slot.control = harness;
    quantap_sourcesink_test_set_native_runner(1);
    halRestartTrackFromZeroAfterHunt(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).playFromZeroCause, quantapPlayFromZeroCauseNone);
    finishSlot(slot);
}

void testVerifiedSeekWipesHuntPlayPathRings() {
    quantap_now_test_enable(1);
    quantap_now_test_set(1'000'000'000ull);
    quantap_sourcesink_test_music_restart_enable(1, 0, 1, 10.0, 1);
    quantap_sourcesink_test_music_restart_set_stick_after(1);
    Slot slot{};
    prepareSeekSlot(slot, 1);
    QuantapPCMRing* pack = static_cast<QuantapPCMRing*>(halEnsureRing(nullptr));
    QuantapPCMRing* http = static_cast<QuantapPCMRing*>(halEnsureRing(nullptr));
    QuantapPCMRing* renderer = static_cast<QuantapPCMRing*>(halEnsureRing(nullptr));
    QUANTAP_NATIVE_EXPECT(pack != nullptr);
    QUANTAP_NATIVE_EXPECT(http != nullptr);
    QUANTAP_NATIVE_EXPECT(renderer != nullptr);
    if (pack == nullptr || http == nullptr || renderer == nullptr) {
        finishSlot(slot);
        return;
    }
    fillMarker(pack, 'P', 256);
    fillMarker(http, 'H', 256);
    fillMarker(renderer, 'R', 256);
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    QUANTAP_NATIVE_EXPECT(deadline != nullptr);
    QuantapSessionExecutionPlayBindings bindings{};
    bindings.deadline = deadline;
    bindings.packRing = pack;
    bindings.httpRing = http;
    bindings.rendererRing = renderer;
    quantap_play_path_publish(&bindings);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_play_path_is_published(), 1);
    halRestartTrackFromZeroAfterHunt(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_play_from_zero_succeeded(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).playFromZeroCause, quantapPlayFromZeroCauseHuntFoundRate);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(ringAvail(pack)), 0);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(ringAvail(http)), 0);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(ringAvail(renderer)), 0);
    fillMarker(pack, 'A', 256);
    fillMarker(http, 'A', 256);
    fillMarker(renderer, 'A', 256);
    quantap_now_test_set(1'000'000'000ull + 200'000'000ull);
    halRestartTrackFromZeroAfterHunt(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_play_from_zero_succeeded(), 0);
    QUANTAP_NATIVE_EXPECT(ringAvail(pack) > 0);
    quantap_now_test_set(1'000'000'000ull + 300'000'000ull);
    halRestartTrackFromZeroAfterHunt(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_play_from_zero_succeeded(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_play_after_restart_count(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(ringAvail(pack)), 0);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(ringAvail(http)), 0);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(ringAvail(renderer)), 0);
    fillMarker(pack, 'Z', 256);
    fillMarker(http, 'Z', 256);
    fillMarker(renderer, 'Z', 256);
    quantap_now_test_set(1'000'000'000ull + 2'000'000'000ull);
    halRestartTrackFromZeroAfterHunt(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(ringAvail(pack)), 256);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(ringAvail(http)), 256);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(ringAvail(renderer)), 256);
    quantap_play_path_clear();
    quantap_pcm_ring_storage_destroy(pack);
    quantap_pcm_ring_storage_destroy(http);
    quantap_pcm_ring_storage_destroy(renderer);
    quantap_dac_deadline_destroy(deadline);
    finishSlot(slot);
}

} // namespace

namespace sub_SourceToSinkPostLockPlayFromZeroTestsMore {
int runSourceToSinkPostLockPlayFromZeroTestsMore();
}

QUANTAP_NATIVE_TEST(SourceToSinkPostLockPlayFromZeroTests) {
    const int start = quantap::native_test::failureCount();
    testScriptOkStillAtTenIsNotSuccess();
    testRetryThenZeroSucceeds();
    testCadenceNotReadyDoesNotSeek();
    testMissingPlayheadScrubsOnceUntilTimeout();
    testAlreadyAtZeroSkipsSeek();
    testPlayFromZeroPermitsOnlyHuntFoundRate();
    testNonHuntCauseIsDroppedWithoutSeek();
    testDebugAppPassesTestRunnerGuard();
    testVerifiedSeekWipesHuntPlayPathRings();
    if (sub_SourceToSinkPostLockPlayFromZeroTestsMore::runSourceToSinkPostLockPlayFromZeroTestsMore() != 0) return 1;
    return quantap::native_test::failureCount() - start;
}

namespace sub_SourceToSinkPostLockPlayFromZeroTestsMore {
namespace {

using namespace quantap::sourcesink;
using namespace quantap::sourcesink::session_path_test;
using namespace quantap::sourcesink::post_lock_play_from_zero_test;

void testSameRateDSPKeepFillStillRestartsFromZero() {
    quantap_now_test_enable(1);
    quantap_now_test_set(1'000'000'000ull);
    quantap_sourcesink_test_music_restart_enable(1, 0, 1, 10.0, 1);
    quantap_sourcesink_test_music_restart_set_stick_after(1);
    Slot slot{};
    prepareSeekSlot(slot, 1);
    slot.settings.dspOn = 1;
    slotArmOpeningFillAt(&slot, slot.facts.lockedHz);
    const double locked = slot.facts.lockedHz;
    slot.facts.lockedHz = 0;
    QUANTAP_NATIVE_EXPECT_EQ(slotKeepsOpeningFill(&slot), 1);
    halRestartTrackFromZeroAfterHunt(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_play_from_zero_count(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).openingFillArmed, 1);
    slot.facts.lockedHz = locked;
    QUANTAP_NATIVE_EXPECT_EQ(slotKeepsOpeningFill(&slot), 1);
    const int afterHunt = quantap_sourcesink_test_play_from_zero_count();
    halRestartTrackFromZeroAfterHunt(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_play_from_zero_count(), afterHunt);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).playFromZeroCause, quantapPlayFromZeroCauseNone);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).openingFillArmed, 1);
    QUANTAP_NATIVE_EXPECT_EQ(slotKeepsOpeningFill(&slot), 1);
    finishSlot(slot);
}

void testSpliceDoesNotPlayWhenAUHALStartFails() {
    quantap_now_test_enable(1);
    quantap_now_test_set(1'000'000'000ull);
    quantap_sourcesink_test_music_restart_enable(1, 0, 0, 0.0, 1);
    quantap_sourcesink_test_music_restart_set_stick_after(0);
    Slot slot{};
    prepareSeekSlot(slot, 1);
    quantap::sourcesink::musicState(&slot).postLockSeekTries = 1;
    slotArmOpeningFillAt(&slot, slot.facts.lockedHz);
    halRestartTrackFromZeroAfterHunt(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).postLockSpliceStep, 1);
    slot.facts.cadenceMatches = 0;
    slot.facts.cadenceLost = 1;
    quantap::sourcesink::slotLoopState(&slot).job = Job::kArmed;
    quantap::sourcesink::musicState(&slot).liveRateHandoff = 1;
    primeEgress(slot);
    QUANTAP_NATIVE_EXPECT_EQ(handoffStopUninitAU(&slot), 1);
    QUANTAP_NATIVE_EXPECT_EQ(slot.hal.unitRunning, 0);
    quantap_dac_auhal_test_set_start_fails(1);
    quantap_now_test_set(1'000'000'000ull + 300'000'000ull);
    halStepLiveRateHandoff(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_play_after_restart_count(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).postLockSpliceStep, 1);
    QUANTAP_NATIVE_EXPECT_EQ(slot.hal.unitRunning, 0);
    quantap_dac_auhal_test_set_start_fails(0);
    halStepLiveRateHandoff(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_play_after_restart_count(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(slot.hal.unitRunning, 1);
    finishSlot(slot);
}

void testSplicePressesPlayBeforeGoLive() {
    quantap_now_test_enable(1);
    quantap_now_test_set(1'000'000'000ull);
    quantap_sourcesink_test_music_restart_enable(1, 0, 0, 0.0, 1);
    quantap_sourcesink_test_music_restart_set_stick_after(0);
    Slot slot{};
    prepareSeekSlot(slot, 1);
    quantap::sourcesink::musicState(&slot).postLockSeekTries = 1;
    slotArmOpeningFillAt(&slot, slot.facts.lockedHz);
    halRestartTrackFromZeroAfterHunt(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_play_from_zero_count(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).postLockSpliceStep, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).playFromZeroCause, quantapPlayFromZeroCauseHuntFoundRate);
    slot.facts.cadenceMatches = 0;
    slot.facts.cadenceLost = 1;
    quantap::sourcesink::slotLoopState(&slot).job = Job::kArmed;
    quantap::sourcesink::musicState(&slot).liveRateHandoff = 1;
    primeEgress(slot);
    halStepLiveRateHandoff(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).liveRateHandoff, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).postLockSpliceStep, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_play_after_restart_count(), 0);
    quantap_now_test_set(1'000'000'000ull + 300'000'000ull);
    halStepLiveRateHandoff(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_play_after_restart_count(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).playFromZeroCause, quantapPlayFromZeroCauseNone);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).postLockSpliceStep, 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_test_play_from_zero_outcome(), quantapMusicPostLockOutcomeRestarted);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).liveRateHandoff, 0);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 1);
    finishSlot(slot);
}

void testSameRateKeptFillSeekStillMovesPlayhead() {
    quantap_now_test_enable(1);
    quantap_now_test_set(1'000'000'000ull);
    quantap_sourcesink_test_music_restart_enable(1, 0, 1, 10.0, 1);
    quantap_sourcesink_test_music_restart_set_stick_after(1);
    Slot slot{};
    prepareSeekSlot(slot, 1);
    slotArmOpeningFillAt(&slot, slot.facts.lockedHz);
    quantap::sourcesink::musicState(&slot).postLockSeekTries = 1;
    QUANTAP_NATIVE_EXPECT_EQ(slotKeepsOpeningFill(&slot), 1);
    const int before = quantap_sourcesink_test_play_from_zero_count();
    halRestartTrackFromZeroAfterHunt(&slot);
    QUANTAP_NATIVE_EXPECT(quantap_sourcesink_test_play_from_zero_count() > before);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).openingFillArmed, 1);
    QUANTAP_NATIVE_EXPECT_EQ(slotKeepsOpeningFill(&slot), 1);
    finishSlot(slot);
}

void testPausedKeepFillStaysClosedUntilPlay() {
    quantap_now_test_enable(1);
    quantap_now_test_set(1'000'000'000ull);
    quantap_sourcesink_test_music_restart_enable(1, 0, 1, 10.0, 1);
    quantap_sourcesink_test_music_restart_set_stick_after(0);
    Slot slot{};
    prepareSeekSlot(slot, 1);
    quantap::sourcesink::musicState(&slot).postLockSeekTries = 1;
    slotArmOpeningFillAt(&slot, slot.facts.lockedHz);
    halRestartTrackFromZeroAfterHunt(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_post_lock_restart_paused(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).postLockSpliceStep, 0);
    quantap::sourcesink::slotLoopState(&slot).job = Job::kArmed;
    quantap::sourcesink::musicState(&slot).liveRateHandoff = 1;
    primeEgress(slot);
    halStepLiveRateHandoff(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).liveRateHandoff, 1);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_play_after_restart_count(), 0);
    quantap_now_test_set(1'000'000'000ull + 2'000'000'000ull);
    halStepLiveRateHandoff(&slot);
    QUANTAP_NATIVE_EXPECT(quantap_sourcesink_test_play_after_restart_count() >= 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_post_lock_restart_paused(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).playFromZeroCause, quantapPlayFromZeroCauseNone);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).liveRateHandoff, 0);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 1);
    quantap_music_post_lock_set_restart_paused(0);
    finishSlot(slot);
}

void testArmHuntWhileUnlockedRequestsPlayFromZero() {
    Slot slot{};
    prepareSeekSlot(slot, 1);
    quantap::sourcesink::slotLoopState(&slot).playing = 0;
    slot.facts.lockedHz = 0;
    quantap::sourcesink::musicState(&slot).playFromZeroCause = quantapPlayFromZeroCauseNone;
    slot.hal.hunt = quantap_grid_hunt_create();
    QUANTAP_NATIVE_EXPECT(slot.hal.hunt != nullptr);
    halArmHunt(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).playFromZeroCause, quantapPlayFromZeroCauseHuntFoundRate);
    if (slot.hal.hunt != nullptr) {
        quantap_grid_hunt_destroy(slot.hal.hunt);
        slot.hal.hunt = nullptr;
    }
    finishSlot(slot);
}

void testArmHuntWhileLockedDoesNotRequestPlayFromZero() {
    Slot slot{};
    prepareSeekSlot(slot, 1);
    quantap::sourcesink::musicState(&slot).playFromZeroCause = quantapPlayFromZeroCauseNone;
    QUANTAP_NATIVE_EXPECT(slot.facts.lockedHz >= quantap_pcm_min_rate());
    slot.hal.hunt = quantap_grid_hunt_create();
    QUANTAP_NATIVE_EXPECT(slot.hal.hunt != nullptr);
    halArmHunt(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).playFromZeroCause, quantapPlayFromZeroCauseNone);
    if (slot.hal.hunt != nullptr) {
        quantap_grid_hunt_destroy(slot.hal.hunt);
        slot.hal.hunt = nullptr;
    }
    finishSlot(slot);
}

void testPauseHoldFreezeDoesNotArmFillWhilePlayFromZeroPending() {
    Slot slot{};
    enableHarness();
    initLockedSlot(slot, 1);
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
    quantap::sourcesink::slotLoopState(&slot).playing = 1;
    quantap::sourcesink::musicState(&slot).playFromZeroCause = quantapPlayFromZeroCauseHuntFoundRate;
    slotClearOpeningFill(&slot);
    QUANTAP_NATIVE_EXPECT(slot.hal.dspRun != nullptr);
    halPauseHoldFreezeFIR(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).openingFillArmed, 0);
    quantap::sourcesink::musicState(&slot).playFromZeroCause = quantapPlayFromZeroCauseNone;
    halPauseHoldFreezeFIR(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).openingFillArmed, 1);
    finishSlot(slot);
}

void testLiveSeekCompletesWithoutPauseOrPlayAfterRestart() {
    quantap_now_test_enable(1);
    quantap_now_test_set(1'000'000'000ull);
    quantap_sourcesink_test_music_restart_enable(1, 0, 1, 10.0, 1);
    quantap_sourcesink_test_music_restart_set_stick_after(1);
    Slot slot{};
    prepareSeekSlot(slot, 1);
    quantap_sourcesink_test_music_restart_set_script_result(3);
    quantap::sourcesink::slotLoopState(&slot).job = Job::kArmed;
    quantap::sourcesink::musicState(&slot).liveRateHandoff = 1;
    halRestartTrackFromZeroAfterHunt(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_play_from_zero_count(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_play_after_restart_count(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_post_lock_restart_paused(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).postLockSpliceStep, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).playFromZeroCause, quantapPlayFromZeroCauseNone);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_test_play_from_zero_outcome(), quantapMusicPostLockOutcomeRestarted);
    auto* path = slot.hal.path;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_egress_hold_state(path), 0);
    primeEgress(slot);
    halStepLiveRateHandoff(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).liveRateHandoff, 0);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 1);
    finishSlot(slot);
}

void testLiveSeekWithMissingPlayheadCompletesImmediatelyWithoutPause() {
    quantap_now_test_enable(1);
    quantap_now_test_set(1'000'000'000ull);
    quantap_sourcesink_test_music_restart_enable(1, 0, 0, 0.0, 1);
    quantap_sourcesink_test_music_restart_set_stick_after(0);
    Slot slot{};
    prepareSeekSlot(slot, 1);
    quantap_sourcesink_test_music_restart_set_script_result(3);
    halRestartTrackFromZeroAfterHunt(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_play_from_zero_count(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_play_after_restart_count(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_post_lock_restart_paused(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).postLockSpliceStep, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).playFromZeroCause, quantapPlayFromZeroCauseNone);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_test_play_from_zero_outcome(), quantapMusicPostLockOutcomeRestarted);
    finishSlot(slot);
}

void testLiveSeekRetriesWhenPositionStillPastZero() {
    quantap_now_test_enable(1);
    quantap_now_test_set(1'000'000'000ull);
    quantap_sourcesink_test_music_restart_enable(1, 0, 1, 10.0, 1);
    quantap_sourcesink_test_music_restart_set_stick_after(2);
    Slot slot{};
    prepareSeekSlot(slot, 1);
    quantap_sourcesink_test_music_restart_set_script_result(3);
    halRestartTrackFromZeroAfterHunt(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_play_from_zero_count(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).playFromZeroCause, quantapPlayFromZeroCauseHuntFoundRate);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_play_after_restart_count(), 0);
    quantap_now_test_set(1'000'000'000ull + 100'000'000ull);
    halRestartTrackFromZeroAfterHunt(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_play_from_zero_count(), 2);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).playFromZeroCause, quantapPlayFromZeroCauseNone);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_test_play_from_zero_outcome(), quantapMusicPostLockOutcomeRestarted);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_play_after_restart_count(), 0);
    finishSlot(slot);
}

void testStopIngestResetsPostLockSpliceAndDisarmsSeekHold() {
    Slot slot{};
    prepareSeekSlot(slot, 1);
    auto* path = slot.hal.path;
    QuantapTapPath* ownedPath = nullptr;
    if (path == nullptr) {
        ownedPath = quantap_tap_path_create();
        path = ownedPath;
        slot.hal.path = path;
    }
    QUANTAP_NATIVE_EXPECT(path != nullptr);
    if (path == nullptr) {
        finishSlot(slot);
        return;
    }
    quantap::sourcesink::musicState(&slot).playFromZeroCause = quantapPlayFromZeroCauseHuntFoundRate;
    quantap::sourcesink::musicState(&slot).postLockSpliceStep = 1;
    quantap::sourcesink::musicState(&slot).huntSeekLeftoverWipe = 1;
    quantap::sourcesink::musicState(&slot).postLockSeekTries = 2;
    quantap_music_post_lock_set_restart_paused(1);
    quantap_tap_path_arm_egress_for_seek(path);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_listen_holds_for_post_lock_restart(
            quantap::sourcesink::musicState(&slot).playFromZeroCause, quantap::sourcesink::musicState(&slot).postLockSpliceStep, 1, quantap::sourcesink::musicState(&slot).huntSeekLeftoverWipe),
        1);
    QUANTAP_NATIVE_EXPECT(quantap_tap_path_egress_hold_state(path) != 0);

    halResetPostLockRestartState(&slot, false);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).playFromZeroCause, quantapPlayFromZeroCauseNone);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).postLockSpliceStep, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).huntSeekLeftoverWipe, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).postLockSeekTries, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_music_post_lock_restart_paused(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_egress_hold_state(path), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_listen_holds_for_post_lock_restart(
            quantap::sourcesink::musicState(&slot).playFromZeroCause, quantap::sourcesink::musicState(&slot).postLockSpliceStep, 1, quantap::sourcesink::musicState(&slot).huntSeekLeftoverWipe),
        0);
    if (ownedPath != nullptr) {
        slot.hal.path = nullptr;
        quantap_tap_path_destroy(ownedPath);
    }
    finishSlot(slot);
}

void pushTapBuffer(QuantapTapPath* path, int frames, float sample) {
    std::vector<float> pcm(static_cast<size_t>(frames) * 2, sample);
    auto abl = quantap::native_test::makeStereoABL(
        pcm.data(), static_cast<UInt32>(pcm.size() * sizeof(float)));
    quantap_tap_path_on_buffer(path, &abl, 0);
}

QuantapTapPath* attachTapPathForSeekTest(Slot& slot, QuantapPCMRing* ring, int frames, int bpf) {
    QuantapTapPath* path = quantap_tap_path_create();
    if (path == nullptr) return nullptr;
    const int ceiling = frames * bpf * 32;
    quantap_pcm_ring_storage_set_producer_ceiling(ring, ceiling);
    auto plan = quantap::native_test::makeDefaultTapPathPlan(
        nullptr, quantap_pcm_ring_storage_raw(ring), 1, 1, 4, 2, 32, slot.facts.lockedHz);
    plan.outBytesPerSample = 3;
    plan.outChannels = 2;
    plan.packedBytesPerFrame = bpf;
    plan.packedCeiling = ceiling;
    plan.ioStartArmed = 1;
    quantap_tap_path_set_plan(path, &plan);
    slot.hal.path = path;
    return path;
}

void testLiveSeekKeepsEgressHoldUntilPreSeekDrainsToSilence() {
    quantap_now_test_enable(1);
    quantap_now_test_set(1'000'000'000ull);
    quantap_sourcesink_test_music_restart_enable(1, 0, 1, 10.0, 1);
    quantap_sourcesink_test_music_restart_set_stick_after(1);
    Slot slot{};
    prepareSeekSlot(slot, 1);
    constexpr int frames = 512;
    constexpr int bpf = 6;
    QuantapPCMRing* ring = static_cast<QuantapPCMRing*>(halEnsureRing(nullptr));
    QUANTAP_NATIVE_EXPECT(ring != nullptr);
    QuantapTapPath* path = ring != nullptr ? attachTapPathForSeekTest(slot, ring, frames, bpf) : nullptr;
    QUANTAP_NATIVE_EXPECT(path != nullptr);
    if (ring == nullptr || path == nullptr) {
        if (ring != nullptr) quantap_pcm_ring_storage_destroy(ring);
        finishSlot(slot);
        return;
    }
    quantap_sourcesink_test_music_restart_set_script_result(3);
    quantap::sourcesink::slotLoopState(&slot).job = Job::kArmed;
    quantap::sourcesink::musicState(&slot).liveRateHandoff = 1;
    quantap::sourcesink::musicState(&slot).listenEgressPolls = 15;

    halRestartTrackFromZeroAfterHunt(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).playFromZeroCause, quantapPlayFromZeroCauseNone);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_egress_hold_state(path), 3);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).listenEgressPolls, 0);

    // Pre-seek audio draining after closeAfterVerifiedSeek must be dropped, not queued.
    pushTapBuffer(path, frames, 0.9f);
    pushTapBuffer(path, frames, 0.85f);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(ringAvail(ring)), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_egress_hold_state(path), 3);

    // Next handoff poll must not trip the 12-poll failsafe prematurely.
    halStepLiveRateHandoff(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_egress_hold_state(path), 3);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).listenEgressPolls, 1);

    // Flush to silence transitions 3 -> 2, then first 0:00 sounding buffer opens 2 -> 0 immediately.
    pushTapBuffer(path, frames, 0.0f);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_egress_hold_state(path), 2);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(ringAvail(ring)), 0);

    pushTapBuffer(path, frames, 0.25f);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_egress_hold_state(path), 0);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(ringAvail(ring)), frames * bpf);

    slot.hal.path = nullptr;
    quantap_tap_path_destroy(path);
    quantap_pcm_ring_storage_destroy(ring);
    finishSlot(slot);
}

void testScriptAtZeroDisarmsEgressHoldImmediately() {
    quantap_now_test_enable(1);
    quantap_now_test_set(1'000'000'000ull);
    quantap_sourcesink_test_music_restart_enable(1, 0, 1, 10.0, 1);
    quantap_sourcesink_test_music_restart_set_stick_after(1);
    Slot slot{};
    prepareSeekSlot(slot, 1);
    QuantapTapPath* path = quantap_tap_path_create();
    QUANTAP_NATIVE_EXPECT(path != nullptr);
    if (path == nullptr) {
        finishSlot(slot);
        return;
    }
    slot.hal.path = path;
    quantap_sourcesink_test_music_restart_set_script_result(1);
    halRestartTrackFromZeroAfterHunt(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).playFromZeroCause, quantapPlayFromZeroCauseNone);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_egress_hold_state(path), 0);
    slot.hal.path = nullptr;
    quantap_tap_path_destroy(path);
    finishSlot(slot);
}

void testRetryThenAlreadyAtZeroKeepsEgressHoldArmed() {
    quantap_now_test_enable(1);
    quantap_now_test_set(1'000'000'000ull);
    quantap_sourcesink_test_music_restart_enable(1, 0, 1, 10.0, 1);
    quantap_sourcesink_test_music_restart_set_stick_after(2);
    Slot slot{};
    prepareSeekSlot(slot, 1);
    QuantapTapPath* path = quantap_tap_path_create();
    QUANTAP_NATIVE_EXPECT(path != nullptr);
    if (path == nullptr) {
        finishSlot(slot);
        return;
    }
    slot.hal.path = path;
    quantap_sourcesink_test_music_restart_set_script_result(3);
    halRestartTrackFromZeroAfterHunt(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_egress_hold_state(path), 3);
    // Simulate playhead reaching 0.0 before the next poll (SkipAlreadyAtZero with postLockSeekTries != 0).
    quantap_sourcesink_test_music_restart_enable(1, 0, 1, 0.05, 1);
    halRestartTrackFromZeroAfterHunt(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).playFromZeroCause, quantapPlayFromZeroCauseNone);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_egress_hold_state(path), 3);
    slot.hal.path = nullptr;
    quantap_tap_path_destroy(path);
    finishSlot(slot);
}

void testHALListenNonHandoffResetsPollsToKeepEgressHoldAfterSeek() {
    quantap_now_test_enable(1);
    quantap_now_test_set(1'000'000'000ull);
    quantap_sourcesink_test_music_restart_enable(1, 0, 1, 10.0, 1);
    quantap_sourcesink_test_music_restart_set_stick_after(1);
    Slot slot{};
    prepareSeekSlot(slot, 1);
    constexpr int frames = 512;
    constexpr int bpf = 6;
    QuantapPCMRing* ring = static_cast<QuantapPCMRing*>(halEnsureRing(nullptr));
    QUANTAP_NATIVE_EXPECT(ring != nullptr);
    QuantapTapPath* path = ring != nullptr ? attachTapPathForSeekTest(slot, ring, frames, bpf) : nullptr;
    QUANTAP_NATIVE_EXPECT(path != nullptr);
    if (ring == nullptr || path == nullptr) {
        if (ring != nullptr) quantap_pcm_ring_storage_destroy(ring);
        finishSlot(slot);
        return;
    }
    quantap_sourcesink_test_music_restart_set_script_result(3);
    quantap::sourcesink::musicState(&slot).liveRateHandoff = 0;
    quantap::sourcesink::musicState(&slot).listenEgressPolls = 15;

    halRestartTrackFromZeroAfterHunt(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).playFromZeroCause, quantapPlayFromZeroCauseNone);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_egress_hold_state(path), 3);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).listenEgressPolls, 1);

    halListen(&slot, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_egress_hold_state(path), 3);
    pushTapBuffer(path, frames, 0.9f);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(ringAvail(ring)), 0);

    slot.hal.path = nullptr;
    quantap_tap_path_destroy(path);
    quantap_pcm_ring_storage_destroy(ring);
    finishSlot(slot);
}

void testRetryLandingOnScriptAtZeroKeepsEgressHoldArmed() {
    quantap_now_test_enable(1);
    quantap_now_test_set(1'000'000'000ull);
    quantap_sourcesink_test_music_restart_enable(1, 0, 1, 10.0, 1);
    quantap_sourcesink_test_music_restart_set_stick_after(2);
    Slot slot{};
    prepareSeekSlot(slot, 1);
    QuantapTapPath* path = quantap_tap_path_create();
    QUANTAP_NATIVE_EXPECT(path != nullptr);
    if (path == nullptr) {
        finishSlot(slot);
        return;
    }
    slot.hal.path = path;
    quantap_sourcesink_test_music_restart_set_script_result(3);
    halRestartTrackFromZeroAfterHunt(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).postLockSeekTries, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_egress_hold_state(path), 3);

    quantap_sourcesink_test_music_restart_set_script_result(1);
    halRestartTrackFromZeroAfterHunt(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).playFromZeroCause, quantapPlayFromZeroCauseNone);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_path_egress_hold_state(path), 3);

    slot.hal.path = nullptr;
    quantap_tap_path_destroy(path);
    finishSlot(slot);
}

} // namespace

int runSourceToSinkPostLockPlayFromZeroTestsMore() {
    const int start = quantap::native_test::failureCount();
    testSameRateDSPKeepFillStillRestartsFromZero();
    testSpliceDoesNotPlayWhenAUHALStartFails();
    testSplicePressesPlayBeforeGoLive();
    testSameRateKeptFillSeekStillMovesPlayhead();
    testPausedKeepFillStaysClosedUntilPlay();
    testArmHuntWhileUnlockedRequestsPlayFromZero();
    testArmHuntWhileLockedDoesNotRequestPlayFromZero();
    testPauseHoldFreezeDoesNotArmFillWhilePlayFromZeroPending();
    testLiveSeekCompletesWithoutPauseOrPlayAfterRestart();
    testLiveSeekWithMissingPlayheadCompletesImmediatelyWithoutPause();
    testLiveSeekRetriesWhenPositionStillPastZero();
    testStopIngestResetsPostLockSpliceAndDisarmsSeekHold();
    testLiveSeekKeepsEgressHoldUntilPreSeekDrainsToSilence();
    testScriptAtZeroDisarmsEgressHoldImmediately();
    testRetryThenAlreadyAtZeroKeepsEgressHoldArmed();
    testHALListenNonHandoffResetsPollsToKeepEgressHoldAfterSeek();
    testRetryLandingOnScriptAtZeroKeepsEgressHoldArmed();
    return quantap::native_test::failureCount() - start;
}
} // namespace sub_SourceToSinkPostLockPlayFromZeroTestsMore
