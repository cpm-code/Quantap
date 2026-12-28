#include "DACClockIntent.h"
#include "DACControl.h"
#include "DACControl.hpp"
#include "DACDeadline.h"
#include "DACDeadlineInternal.hpp"
#include "GridHuntInternal.hpp"
#include "GridHuntListen.h"
#include "HALScopedPropertyListener.hpp"
#include "MixClockPlan.hpp"
#include "NativeTestAssert.hpp"
#include "PipeModePlanApply.h"
#include "SourceToSinkInternal.hpp"
#include "TapSlidingGrid.h"
#include "TapSlidingGridInternal.hpp"
#include "TrackRateNotify.h"

#include <atomic>
#include <chrono>
#include <dispatch/dispatch.h>
#include <memory>
#include <thread>

namespace {

void testHALScopedPropertyListenerResetDrainsInFlightCallback() {
    struct ListenerState {
        std::atomic<bool> entered{false};
        std::atomic<bool> finished{false};
        std::atomic<bool> release{false};
    };
    struct HookCtx {
        AudioObjectPropertyListenerBlock block = nullptr;
    } hookCtx;

    auto state = std::make_shared<ListenerState>();
    dispatch_queue_t q = dispatch_queue_create("com.quantap.test.hallistener.drain", DISPATCH_QUEUE_SERIAL);
    quantap::hal::HALScopedPropertyListener listener;
    quantap::hal::HALScopedPropertyListenerHooks hooks{};
    hooks.ctx = &hookCtx;
    hooks.add = [](void* raw, AudioObjectID, const AudioObjectPropertyAddress*, dispatch_queue_t, AudioObjectPropertyListenerBlock block) -> OSStatus {
        static_cast<HookCtx*>(raw)->block = block;
        return noErr;
    };
    hooks.remove = [](void* raw, AudioObjectID, const AudioObjectPropertyAddress*, dispatch_queue_t, AudioObjectPropertyListenerBlock) -> OSStatus {
        static_cast<HookCtx*>(raw)->block = nullptr;
        return noErr;
    };

    AudioObjectPropertyAddress addr{kAudioObjectPropertyName, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
    const OSStatus st = listener.installWithHooks(
        1,
        addr,
        q,
        state,
        +[](const std::shared_ptr<ListenerState>& s) {
            s->entered.store(true, std::memory_order_release);
            while (!s->release.load(std::memory_order_acquire)) {
                std::this_thread::yield();
            }
            s->finished.store(true, std::memory_order_release);
        },
        +[](ListenerState&) {},
        &hooks);
    QUANTAP_NATIVE_EXPECT_EQ(st, noErr);
    QUANTAP_NATIVE_EXPECT(hookCtx.block != nullptr);

    struct FireCtx {
        AudioObjectPropertyListenerBlock block = nullptr;
        const AudioObjectPropertyAddress* addr = nullptr;
    } fireCtx{hookCtx.block, &addr};
    dispatch_async_f(q, &fireCtx, [](void* raw) {
        auto* ctx = static_cast<FireCtx*>(raw);
        ctx->block(1, ctx->addr);
    });
    while (!state->entered.load(std::memory_order_acquire)) {
        std::this_thread::yield();
    }

    std::atomic<bool> resetReturned{false};
    std::thread teardown([&] {
        listener.reset();
        resetReturned.store(true, std::memory_order_release);
    });

    std::this_thread::sleep_for(std::chrono::milliseconds(15));
    QUANTAP_NATIVE_EXPECT(!resetReturned.load(std::memory_order_acquire));

    state->release.store(true, std::memory_order_release);
    teardown.join();
    QUANTAP_NATIVE_EXPECT(state->finished.load(std::memory_order_acquire));
    dispatch_release(q);
}

void testSlidingGridAndDACVolumeSeqlocksUnderConcurrency() {
    QuantapSlidingGrid* grid = quantap_sliding_grid_create();
    QUANTAP_NATIVE_EXPECT(grid != nullptr);
    std::atomic<bool> stop{false};

    std::thread writer([&] {
        for (int i = 0; i < 4000; ++i) {
            quantap_sliding_grid_begin_ioproc(grid);
            quantap_sliding_grid_set_ioproc_budget(grid, 10 + (i & 7));
            quantap_sliding_grid_set_budget_ioproc_used(grid, i & 7);
            if ((i & 31) == 0) {
                quantap_sliding_grid_reset(grid);
            }
        }
        stop.store(true, std::memory_order_release);
    });

    while (!stop.load(std::memory_order_acquire)) {
        SlidingGridPublishedSnap snap{};
        if (grid->published.tryRead(snap)) {
            QUANTAP_NATIVE_EXPECT(snap.state >= quantapSlidingStateBuilding && snap.state <= quantapSlidingStateOff);
        }
    }
    writer.join();
    quantap_sliding_grid_destroy(grid);

    QuantapControl* ctrl = quantap_control_create(quantapControlModeManual, quantapControlClockSteady);
    QUANTAP_NATIVE_EXPECT(ctrl != nullptr);
    QuantapDACVolumeRequest copied{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_dac_copy_last_volume(ctrl, &copied), 0);
    quantap_control_destroy(ctrl);
}

void testGridHuntMailboxRejectsStaleTicketReplay() {
    QuantapGridHunt* hunt = quantap_grid_hunt_create();
    QUANTAP_NATIVE_EXPECT(hunt != nullptr);
    hunt->leased.store(1, std::memory_order_release);

    QuantapGridHunt::HuntCmd firstArm{};
    firstArm.kind = kHuntCmdArm;
    firstArm.state = quantapGridHuntStateHunting;
    firstArm.candidateHz = kPCMRate44100;
    firstArm.triedMask = 0x04u;
    postHuntCmd(hunt, firstArm);

    QuantapGridHunt::HuntCmd newerArm{};
    newerArm.kind = kHuntCmdArm;
    newerArm.state = quantapGridHuntStateHunting;
    newerArm.candidateHz = kPCMRate48000;
    newerArm.triedMask = 0x10u;
    postHuntCmd(hunt, newerArm);
    drainHuntCmds(hunt);
    const uint64_t applied = hunt->appliedArmTicket.load(std::memory_order_acquire);
    QUANTAP_NATIVE_EXPECT(applied >= 2);

    // Inject a stale command whose ticket precedes appliedArmTicket.
    QuantapGridHunt::HuntCmd stale{};
    stale.kind = kHuntCmdDisarm;
    stale.state = quantapGridHuntStateIdle;
    stale.armTicket = applied - 1;
    QUANTAP_NATIVE_EXPECT(hunt->cmds.tryPush(stale));
    drainHuntCmds(hunt);
    QUANTAP_NATIVE_EXPECT_EQ(hunt->appliedArmTicket.load(std::memory_order_acquire), applied);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_is_armed(hunt), 1);
    quantap_grid_hunt_destroy(hunt);
}

void testIOPhaseTrackRateNotifyMixClockAndHopBinding() {
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    QUANTAP_NATIVE_EXPECT(deadline != nullptr);
    quantap_dac_deadline_io_phase_apply_clock_program_began(deadline, 192000.0);
    quantap_dac_deadline_io_phase_apply_mute_stop(deadline);
    int phase = -1;
    double target = -1.0;
    quantap_dac_deadline_io_phase_read(deadline, &phase, &target);
    QUANTAP_NATIVE_EXPECT_EQ(phase, quantapDACIOPhaseReopening);
    QUANTAP_NATIVE_EXPECT_NEAR(target, 192000.0);
    quantap_dac_deadline_release(deadline);

    std::atomic<bool> stop{false};
    std::thread notifier([&] {
        for (int i = 0; i < 2000; ++i) {
            quantap_hunt_identity_note_notify_action(quantapTrackRateNotifySwitchTrackKeepLock, i & 1);
        }
        stop.store(true, std::memory_order_release);
    });
    while (!stop.load(std::memory_order_acquire)) {
        int32_t action = -1;
        if (quantap_hunt_identity_take_notify_action(&action) != 0) {
            QUANTAP_NATIVE_EXPECT_EQ(action, quantapTrackRateNotifySwitchTrackKeepLock);
        }
    }
    notifier.join();
    (void)quantap_hunt_identity_take_notify_action(nullptr);

    QuantapPipeModeHostWork work{};
    QuantapPipeModePlanResult result{};
    quantap_pipe_mode_plan_bind_hop(&work, &result);
    quantap_pipe_mode_plan_bind_hop(nullptr, nullptr);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(HALListenerAndMailboxSyncTests) {
    testHALScopedPropertyListenerResetDrainsInFlightCallback();
    testSlidingGridAndDACVolumeSeqlocksUnderConcurrency();
    testGridHuntMailboxRejectsStaleTicketReplay();
    testIOPhaseTrackRateNotifyMixClockAndHopBinding();
}
