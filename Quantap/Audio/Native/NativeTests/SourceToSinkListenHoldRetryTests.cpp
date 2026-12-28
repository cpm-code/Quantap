#include "TapPathTestSupport.hpp"

#include "GridHuntTestHelpers.hpp"
#include "NativeTestAssert.hpp"
#include "SourceToSinkSessionPathTestSupport.hpp"

#include "ControlPrivate.hpp"
#include "DACDeadline.h"
#include "GridHuntListen.h"
#include "MusicPostLockBridge.h"
#include "PolicyTablesSourceToSink.h"
#include "TapPath.h"
#include "TapPathInternal.hpp"
#include "TrackRateNotify.h"

#include <AudioToolbox/AudioToolbox.h>
#include <cmath>
#include <cstdint>

namespace {

using namespace quantap::sourcesink;
using namespace quantap::sourcesink::session_path_test;
using namespace quantap::grid_hunt_test;

constexpr uint64_t kRetryNs = 25ull * 1000ull * 1000ull;

/// Manual control loop so 25 ms Listen retry arms and fires.
struct RetryRig {
    Slot slot{};
    QuantapControl* control = nullptr;

    explicit RetryRig(uint64_t word, bool primed = true) {
        quantap_music_post_lock_set_restart_paused(0);
        enableHarness();
        control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
        QUANTAP_NATIVE_EXPECT(control != nullptr);
        initLockedSlot(slot, 0, kLock44, kL);
        slot.control = control;
        slot.loop = &control->loop;
        QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
        if (primed) {
            primeEgress(slot);
        }
        slot.hal.cadenceWord = word;
    }
    ~RetryRig() {
        if (control != nullptr) {
            quantap_control_dac_bind(control, nullptr, 0);
            slot.control = nullptr;
            quantap_control_destroy(control);
        }
        shutdownSlot(slot);
        disableHarness();
    }
    RetryRig(const RetryRig&) = delete;
    RetryRig& operator=(const RetryRig&) = delete;

    void listenStart() {
        halListen(&slot);
        quantap::sourcesink::slotLoopState(&slot).job = Job::kArmed;
    }
    void tick() {
        (void)quantap_control_pump(control, 64);
        (void)quantap_control_advance(control, kRetryNs);
        (void)quantap_control_pump(control, 64);
    }
    uint64_t waitsPending() const {
        QuantapControlSnapshot snap{};
        quantap_control_read_snapshot(control, &snap);
        return snap.waitsPending;
    }
    void expectHolding(int polls) {
        QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 0);
        QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).listenEgressWaitArmed, 1);
        QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).listenHoldPolls, polls);
        // Hold passes never count as egress polls: go-live still prepares.
        QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).listenEgressPolls, 0);
    }
    void expectRetryEnded() {
        QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).listenEgressWaitArmed, 0);
        QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&slot).listenHoldPolls, 0);
        (void)quantap_control_pump(control, 64);
        QUANTAP_NATIVE_EXPECT_EQ(waitsPending(), 0u);
    }
};

void testRetryPolicyRows() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_listen_hold_retry_may_run(0, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_listen_hold_retry_may_run(1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_listen_hold_retry_may_run(0, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_listen_hold_retry_may_run(1, 1), 0);
}

void holdThenMatchGoesLive(uint64_t badWord) {
    RetryRig rig(badWord);
    rig.listenStart();
    rig.expectHolding(1);
    rig.tick();
    rig.expectHolding(2);
    rig.tick();
    rig.expectHolding(3);
    rig.slot.hal.cadenceWord = cadenceWordFor(kLock44, 0);
    rig.tick();
    QUANTAP_NATIVE_EXPECT_EQ(accepting(rig.slot), 1);
    QUANTAP_NATIVE_EXPECT_EQ(rig.slot.facts.cadenceMatches, 1);
    rig.expectRetryEnded();
}

void testLostHoldsThenGoesLive() { holdThenMatchGoesLive(cadenceWordFor(0, 1)); }
void testMismatchedHoldsThenGoesLive() { holdThenMatchGoesLive(cadenceWordFor(kLock48, 0)); }

void testUnmeasuredGoesLive() {
    RetryRig rig(cadenceWordFor(0, 0));
    rig.listenStart();
    QUANTAP_NATIVE_EXPECT_EQ(accepting(rig.slot), 1);
    rig.expectRetryEnded();
}

void testStopEndsHoldRetry() {
    RetryRig rig(cadenceWordFor(0, 1));
    rig.listenStart();
    rig.expectHolding(1);
    quantap::sourcesink::slotLoopState(&rig.slot).job = Job::kStop;
    quantap::sourcesink::slotLoopState(&rig.slot).playing = 0;
    rig.slot.cancel.store(1);
    rig.tick();
    QUANTAP_NATIVE_EXPECT_EQ(accepting(rig.slot), 0);
    rig.expectRetryEnded();
    rig.slot.cancel.store(0);
}

void testLockClearEndsHoldRetry() {
    RetryRig rig(cadenceWordFor(kLock48, 0));
    rig.listenStart();
    rig.expectHolding(1);
    rig.slot.facts.lockedHz = 0;
    rig.tick();
    QUANTAP_NATIVE_EXPECT_EQ(accepting(rig.slot), 0);
    rig.expectRetryEnded();
}

void testNewStartEndsHoldRetry() {
    RetryRig rig(cadenceWordFor(0, 1));
    rig.listenStart();
    rig.expectHolding(1);
    quantap::sourcesink::slotLoopState(&rig.slot).job = Job::kStart;
    rig.slot.hal.cadenceWord = cadenceWordFor(kLock44, 0);
    rig.tick();
    QUANTAP_NATIVE_EXPECT_EQ(accepting(rig.slot), 0);
    rig.expectRetryEnded();
}

void testReopenedEgressEndsHoldRetry() {
    RetryRig rig(cadenceWordFor(0, 1));
    rig.listenStart();
    rig.expectHolding(1);
    halReopenEgress(&rig.slot);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(rig.slot), 1);
    rig.tick();
    QUANTAP_NATIVE_EXPECT_EQ(accepting(rig.slot), 1);
    rig.expectRetryEnded();
}

void testHandoffTakesSharedRetry() {
    RetryRig rig(cadenceWordFor(0, 1));
    rig.listenStart();
    rig.expectHolding(1);
    halBeginLiveRateHandoff(&rig.slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&rig.slot).liveRateHandoff, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&rig.slot).listenHoldPolls, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&rig.slot).listenEgressWaitArmed, 1);
    rig.tick();
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&rig.slot).liveRateHandoff, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&rig.slot).listenEgressPolls, 1);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(rig.slot), 0);
    primeEgress(rig.slot);
    rig.tick();
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&rig.slot).liveRateHandoff, 0);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(rig.slot), 1);
    rig.expectRetryEnded();
}

void testStartWhilePausedThenResumeGoesLive() {
    RetryRig rig(0);
    QuantapTapPath* path = quantap_tap_path_create();
    QUANTAP_NATIVE_EXPECT(path != nullptr);
    if (path == nullptr) {
        return;
    }
    QuantapTapPathPlan plan{};
    plan.cadenceWord = &rig.slot.hal.cadenceWord;
    plan.tapRate = kLock44;
    plan.mixRate = kLock44;
    const int pin = 2048;
    const uint64_t step = static_cast<uint64_t>(std::llround((double)pin / kLock44 * 1e9));
    uint64_t now = 1'000'000'000ULL;
    for (int i = 0; i < 9; ++i, now += step) {
        noteCadence(path, plan, pin, now);
    }
    QUANTAP_NATIVE_EXPECT(std::fabs(static_cast<double>(rig.slot.hal.cadenceWord & quantap::sourcesink::kCadenceMilliMask) / 1000.0 - kLock44) < 50.0);
    now += 2'000'000'000ULL;
    noteCadence(path, plan, pin, now);
    QUANTAP_NATIVE_EXPECT((rig.slot.hal.cadenceWord & quantap::sourcesink::kCadenceLostBit) != 0);
    rig.listenStart();
    rig.expectHolding(1);
    for (int i = 0; i < 8; ++i) {
        rig.tick();
    }
    rig.expectHolding(9);
    now += 1'000'000'000ULL;
    int ticks = 0;
    while (accepting(rig.slot) == 0 && ticks < 40) {
        noteCadence(path, plan, pin, now);
        now += step;
        const int matched = (rig.slot.hal.cadenceWord & quantap::sourcesink::kCadenceLostBit) == 0 &&
                            (rig.slot.hal.cadenceWord & quantap::sourcesink::kCadenceMilliMask) != 0;
        rig.tick();
        QUANTAP_NATIVE_EXPECT_EQ(accepting(rig.slot), matched);
        ++ticks;
    }
    QUANTAP_NATIVE_EXPECT(ticks > 1);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(rig.slot), 1);
    rig.expectRetryEnded();
    quantap_tap_path_destroy(path);
}

void testHuntPlayReopensEgress() {
    RetryRig rig(cadenceWordFor(0, 1));
    GridHuntScope hunt;
    if (!hunt) {
        return;
    }
    rig.listenStart();
    rig.expectHolding(1);
    rig.slot.facts.gridPhase = quantapTrackRatePhasePlaying;
    rig.slot.hal.hunt = hunt;
    resetHarness();
    armHunting(hunt, kLock44, 40'000'000'000ull);
    uint64_t seq = 0;
    uint64_t now = 40'000'000'000ull;
    const auto d = feedWindow(hunt, kLock44, seq, now, false, (cleanNeed(kLock44) + 1) * kPin, 24);
    QUANTAP_NATIVE_EXPECT_EQ(d.action, quantapGridHuntActionPlay);
    QUANTAP_NATIVE_EXPECT_EQ(d.apply, 1);
    const int clocks = quantap_sourcesink_test_clock_count();
    QUANTAP_NATIVE_EXPECT_EQ(quantap_listen_start_may_unmute(rig.slot.facts.cadenceMatches, rig.slot.facts.cadenceLost, rig.slot.facts.measuredHz), 0);
    halDrainHunt(&rig.slot);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(rig.slot), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_clock_count(), clocks);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&rig.slot).liveRateHandoff, 0);
    QUANTAP_NATIVE_EXPECT_NEAR(rig.slot.facts.lockedHz, kLock44);
    rig.tick();
    QUANTAP_NATIVE_EXPECT_EQ(accepting(rig.slot), 1);
    rig.expectRetryEnded();
    rig.slot.hal.hunt = nullptr;
}

float renderedGainTarget(Slot& slot) {
    auto* deadline = slot.hal.deadline;
    float samples[2] = {0.f, 0.f};
    auto abl = quantap::native_test::makeStereoABL(samples, (UInt32)sizeof(samples));
    (void)quantapLocalDACAURender(deadline, nullptr, nullptr, 0, 1, &abl);
    float fadeTo = -1.f;
    quantap_dac_deadline_gain_snapshot(deadline, nullptr, &fadeTo, nullptr, nullptr, nullptr);
    return fadeTo;
}

void testRestoreGainHoldsWhilePhysicalLags() {
    for (int i = 0; i < kPCMHuntRateCount; ++i) {
        const double locked = kPCMRates[i];
        for (double held : kPCMRates) {
            if (quantap_hal_rate_matches(held, locked) != 0) {
                continue;
            }
            enableHarness();
            LiveSessionSlot liveSlot;
            if (!liveSlot.claimLive()) {
                disableHarness();
                continue;
            }
            Slot& slot = *liveSlot.slot;
            initLockedSlot(slot, 0, locked, mixMultiplier(locked));
            QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
            primeEgress(slot);
            publishCadence(slot, locked);
            halListen(&slot);
            QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 1);
            quantap_local_dac_program_test_set_physical_follows_nominal(0);
            quantap_local_dac_program_test_set_physical(1, held, 24);
            slot.hal.physicalHz = held;
            quantap_dac_deadline_set_egress_accepting(
                slot.hal.deadline, 1);
            halRestorePlaybackGain(&slot, "test-lag");
            QUANTAP_NATIVE_EXPECT_EQ(halMayAcceptEgress(&slot), 0);
            QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 0);
            quantap_local_dac_program_test_set_physical(1, locked, 24);
            slot.hal.physicalHz = locked;
            halRestorePlaybackGain(&slot, "test-catch-up");
            quantap_control_pump(slot.control, UINT32_MAX);
            QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 1);
            shutdownSlot(slot);
            liveSlot.release();
            disableHarness();
        }
    }
}

void testListenHoldsWhilePhysicalLags() {
    for (int i = 0; i < kPCMHuntRateCount; ++i) {
        const double locked = kPCMRates[i];
        for (double held : kPCMRates) {
            if (quantap_hal_rate_matches(held, locked) != 0) {
                continue;
            }
            enableHarness();
            Slot slot{};
            initLockedSlot(slot, 0, locked, mixMultiplier(locked));
            QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
            primeEgress(slot);
            slot.hal.cadenceWord = cadenceWordFor(locked, 0);
            quantap_local_dac_program_test_set_physical_follows_nominal(0);
            quantap_local_dac_program_test_set_physical(1, held, 24);
            halListen(&slot);
            quantap::sourcesink::slotLoopState(&slot).job = Job::kArmed;
            QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 0);
            quantap_local_dac_program_test_set_physical(1, locked, 24);
            halListen(&slot);
            QUANTAP_NATIVE_EXPECT_EQ(accepting(slot), 1);
            shutdownSlot(slot);
            disableHarness();
        }
    }
}

void testHoldDuringEgressWaitRestoresGain() {
    RetryRig rig(cadenceWordFor(kLock44, 0), false);
    rig.listenStart();
    QUANTAP_NATIVE_EXPECT_EQ(accepting(rig.slot), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&rig.slot).listenEgressPolls, 1);
    rig.slot.hal.cadenceWord = cadenceWordFor(0, 1);
    rig.tick();
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&rig.slot).listenHoldPolls, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&rig.slot).listenHoldFaded, 1);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(renderedGainTarget(rig.slot), 0.f);
    rig.slot.hal.cadenceWord = cadenceWordFor(kLock44, 0);
    primeEgress(rig.slot);
    rig.tick();
    QUANTAP_NATIVE_EXPECT_EQ(accepting(rig.slot), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::musicState(&rig.slot).listenHoldFaded, 0);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(renderedGainTarget(rig.slot), halVolumeGain(&rig.slot));
    rig.expectRetryEnded();
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(SourceToSinkListenHoldRetryTests) {
    testRetryPolicyRows();
    testLostHoldsThenGoesLive();
    testMismatchedHoldsThenGoesLive();
    testUnmeasuredGoesLive();
    testStopEndsHoldRetry();
    testLockClearEndsHoldRetry();
    testNewStartEndsHoldRetry();
    testReopenedEgressEndsHoldRetry();
    testHandoffTakesSharedRetry();
    testStartWhilePausedThenResumeGoesLive();
    testHuntPlayReopensEgress();
    testHoldDuringEgressWaitRestoresGain();
    testListenHoldsWhilePhysicalLags();
    testRestoreGainHoldsWhilePhysicalLags();
}
