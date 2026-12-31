#include "SourceToSinkInternal.hpp"
#include "UnfairLock.hpp"

#include <atomic>
#include <climits>
#include <functional>
#include <mutex>

namespace quantap {
namespace sourcesink {

constexpr int kSlotCount = 4;
constexpr uint64_t kWaitToken = UINT64_MAX;
constexpr uint64_t kListenEgressWaitToken = UINT64_MAX - 2;

std::mutex gTapPathMu;

uint64_t nextHALObjectID() {
    static std::atomic<uint64_t> next{1};
    return next.fetch_add(1, std::memory_order_relaxed);
}

int32_t musicPlayKickEntry(void* raw) {
    auto* slot = static_cast<Slot*>(raw);
    if (slot == nullptr) {
        return 0;
    }
    halMusicPlayKick(slot);
    return 0;
}

int32_t queueOnControlLoop(Slot* slot, QuantapControlRunFn fn) {
    if (slot == nullptr || slot->control == nullptr || fn == nullptr) {
        return 0;
    }
    if (slot->control->isVirtual()) {
        return 0;
    }
    return quantap_control_post_run_detached(slot->control, fn, slot) != 0 ? 1 : 0;
}

namespace {

quantap::support::UnfairLock gSlotTableMu;
Slot gSlots[kSlotCount];

Slot* findUnlocked(const QuantapControl* control) {
    if (control == nullptr) {
        return nullptr;
    }
    for (Slot& slot : gSlots) {
        if (slot.control == control) {
            return &slot;
        }
    }
    return nullptr;
}

int32_t pollCancel(void* raw) {
    auto* slot = static_cast<Slot*>(raw);
    return slot->cancel.load(std::memory_order_acquire) != 0 ? 1 : 0;
}

void releaseResume(void* raw) {
    auto* slot = static_cast<Slot*>(raw);
    slot->waitToken = 0;
    QuantapControl* control = nullptr;
    {
        quantap::support::UnfairLockGuard lock(gSlotTableMu);
        control = slot->control;
    }
    if (control == nullptr) {
        return;
    }
    (void)postStepEntryOrRunInline(slot, control);
}

} // namespace

Slot* live() {
    quantap::support::UnfairLockGuard lock(gSlotTableMu);
    for (Slot& slot : gSlots) {
        if (slot.control != nullptr) {
            return &slot;
        }
    }
    return nullptr;
}

Slot* withLiveSlotForDSPStaging(const std::function<void(Slot*)>& fn) {
    quantap::support::UnfairLockGuard lock(gSlotTableMu);
    Slot* found = nullptr;
    for (Slot& slot : gSlots) {
        if (slot.control != nullptr) {
            found = &slot;
            break;
        }
    }
    fn(found);
    return found;
}

Slot* find(const QuantapControl* control) {
    quantap::support::UnfairLockGuard lock(gSlotTableMu);
    return findUnlocked(control);
}

Slot* findLoop(const quantap::control::ControlLoop* loop) {
    if (loop == nullptr) {
        return nullptr;
    }
    quantap::support::UnfairLockGuard lock(gSlotTableMu);
    for (Slot& slot : gSlots) {
        if (slot.loop == loop) {
            return &slot;
        }
    }
    return nullptr;
}

Slot* claim(QuantapControl* control) {
    if (control == nullptr) {
        return nullptr;
    }
    quantap::support::UnfairLockGuard lock(gSlotTableMu);
    Slot* existing = findUnlocked(control);
    if (existing != nullptr) {
        return existing;
    }
    for (Slot& slot : gSlots) {
        if (!slot.occupied && slot.control == nullptr) {
            slot.occupied = true;
            slot.control = control;
            slot.loop = &control->loop;
            slot.loop->setDrainEnd([](quantap::control::ControlLoop* loop) {
                if (Slot* drained = findLoop(loop)) {
                    std::lock_guard<std::mutex> drainGuard(drained->drainEndMu);
                    bool stillBound = false;
                    {
                        quantap::support::UnfairLockGuard lock(gSlotTableMu);
                        stillBound = drained->occupied && drained->loop == loop;
                    }
                    if (stillBound) {
                        publishPlayingSnapshots(drained);
                    }
                }
            });
            const UpstreamSource preferred = halPreferredUpstreamSource();
            slot.upstreamSource.store(static_cast<int32_t>(preferred), std::memory_order_release);
            resetSourceState(&slot, preferred);
            movePreClaimDSPIntoSlot(&slot);
            // Slot is newly claimed and not yet exposed to other threads; initialize published state without loop-thread assert.
            const SlotJobState& ls = slot.loopState.getUnchecked();
            const int32_t upstream = static_cast<int32_t>(preferred);
            slot.pendingKick.store(0, std::memory_order_release);
            updatePublishedState(&slot, [&](PublishedSlotState& s) {
                s.occupied = 1;
                s.slotPlaying = ls.playing;
                s.executionPlaying = ls.playing;
                s.kickAllowed = 1;
                s.pendingKick = 0;
                s.gridPhase = slot.facts.gridPhase;
                s.lockedHz = slot.facts.lockedHz;
                s.outputDevice = slot.hal.output;
                s.upstreamSource = upstream;
            });
            {
                std::lock_guard<std::mutex> chromeLock(slot.chromeMu);
                slot.chromeSnap = {};
                slot.chromeSnap.facts = slot.facts;
                slot.chromeSnap.sourceDepthHeld24 = ls.sourceDepthHeld24;
                slot.chromeSnap.parkHz = ls.parkHz;
                slot.chromeSnap.outputDevice = slot.settings.outputDevice;
                slot.chromeSnap.endpointBits = slot.settings.endpointBits;
                slot.chromeSnap.dspOutputCeilingBits = slot.settings.dspOutputCeilingBits;
                slot.chromeSnapValid = true;
            }
            return &slot;
        }
    }
    return nullptr;
}

int armTimer(Slot* slot, uint64_t ns) {
    if (quantap_control_post_wait(slot->control, pollCancel, releaseResume, slot, 0, ns, kWaitToken) == 0) {
        slot->waitToken = 0;
        return 0;
    }
    slot->waitToken = kWaitToken;
    return 1;
}

static void listenEgressResume(void* raw) {
    auto* slot = static_cast<Slot*>(raw);
    if (slot == nullptr) return;
    MusicTapSourceState* music = musicStateIf(slot);
    if (music != nullptr) music->listenEgressWaitArmed = 0;
    if (slot->control == nullptr) return;
    if (music != nullptr && music->liveRateHandoff != 0) {
        halStepLiveRateHandoff(slot);
        return;
    }
    if (slot->retargetClockWait != 0) {
        if (halRetargetAU(slot) != 0) {
            (void)armListenEgressWait(slot);
        }
        return;
    }
    if (gHALListenDepth != 0) return;
    halListen(slot, 1);
}

int armListenEgressWait(Slot* slot) {
    MusicTapSourceState* music = musicStateIf(slot);
    if (slot == nullptr || slot->control == nullptr || music == nullptr || music->listenEgressWaitArmed != 0) {
        return slot != nullptr && slot->control != nullptr ? 1 : 0;
    }
    if (quantap_control_post_wait(
            slot->control, pollCancel, listenEgressResume, slot, 0, 25000000ULL, kListenEgressWaitToken) == 0) {
        return 0;
    }
    music->listenEgressWaitArmed = 1;
    return 1;
}

void finish(Slot* slot) {
    slot->waitToken = 0;
    SlotJobState& ls = slotLoopState(slot);
    if (slotPendingKick(slot) != 0) {
        ls.job = Job::kStart;
        ls.sub = JobSub::kInit;
        ls.opIndex = 0;
        ls.opSub = OpSub::kEntry;
        ls.playing = 1;
        publishPlayingSnapshots(slot);
        setPendingKick(slot, 0);
        slot->cancel.store(0, std::memory_order_release);
        (void)postStepEntryOrRunInline(slot, slot->control);
        return;
    }
    // Start must not leave job=kStart (blocks later Start arm).
    if (ls.job == Job::kStart) {
        ls.job = slot->hal.tap != 0 ? Job::kArmed : Job::kIdle;
    }
    slot->busy.store(0, std::memory_order_release);
    if (ls.playing == 0 && slot->loop != nullptr) {
        slot->loop->setSessionStreaming(0);
    }
}

int32_t stepEntry(void* raw) {
    auto* slot = static_cast<Slot*>(raw);
    if (slot == nullptr) {
        return 0;
    }
    switch (slotLoopState(slot).job) {
    case Job::kMonitor:
        monitorStep(slot);
        break;
    case Job::kStop:
        stopStep(slot);
        break;
    case Job::kStart:
        startStep(slot);
        break;
    case Job::kIdle:
    case Job::kArmed:
        break;
    }
    return 0;
}

void resetSlotLocked(Slot* slot) {
    slot->loopState.getUnchecked() = SlotJobState{};
    slot->cancel.store(0, std::memory_order_release);
    slot->busy.store(0, std::memory_order_release);
    slot->settings = {};
    slot->facts = {};
    slot->plan = {};
    slot->hal = {};
    slot->parkSkip = 0;
    slot->rateWaits = 0;
    slot->retargetClockWait = 0;
    slot->tapAttempts = 0;
    slot->tapMax = 0;
    slot->waitToken = 0;
    slot->pendingTrackHz.store(0.0, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lock(slot->vuMu);
        slot->vuPeakL = 0.f;
        slot->vuEmptyL = 0;
        slot->vuPeakR = 0.f;
        slot->vuEmptyR = 0;
    }
    {
        std::lock_guard<std::mutex> lock(slot->stagedDSP.mu);
        slot->stagedDSP.kernel = {};
        slot->stagedDSP.liveRun = defaultLiveRun();
        slot->stagedDSP.pending = 0;
        slot->dspKernel = {};
        slot->dspLive = defaultLiveRun();
        slot->dspKernelStaged = 0;
    }
    slot->silentNudgeQueued.store(0, std::memory_order_release);
    slot->silentNudgePeak.store(0.f, std::memory_order_release);
    slot->pauseHoldPhase.store(static_cast<int32_t>(PauseHoldPhase::kIdle), std::memory_order_release);
    slot->pauseHoldFIRFrozen = 0;
    slot->pauseHoldFreezeQueued.store(0, std::memory_order_release);
    slot->pauseHoldFreezeWant.store(0, std::memory_order_release);
    slot->huntWaitAudio.store(0, std::memory_order_release);
    slot->spectrumArmedPathID = 0;
    slot->spectrumArmedWord = nullptr;
    slot->spectrumLogged = 0;
    slot->dspSpectrumLoggedRunID = 0;
    slot->dspSpectrumLoggedRunBID = 0;
    slot->dspSpectrumSyncRunID = 0;
    resetSourceState(slot, UpstreamSource::kMusicTap);
    slot->power.systemAsleep.store(0, std::memory_order_release);
    slot->power.sleepStop.store(0, std::memory_order_release);
    slot->power.sleepStopPosted.store(0, std::memory_order_release);
    slot->power.sleepStopRan.store(0, std::memory_order_release);
    slot->resumeAfterDeviceChange.store(0, std::memory_order_release);
    slot->restartAfterUnplug.store(0, std::memory_order_release);
    slot->depthPromoteQueued.store(0, std::memory_order_release);
    slot->preparedMusicBits.store(0, std::memory_order_release);
    slot->unplugRecoveryDevice.store(0, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lock(slot->chromeMu);
        slot->chromeSnap = {};
        slot->chromeSnapValid = false;
        slot->silence = {};
        slot->chromePathID = 0;
        slot->chromeLastCallbacks = 0;
        slot->chromeLastCallbackNs = 0;
    }
    slot->upstreamSource.store(static_cast<int32_t>(UpstreamSource::kMusicTap), std::memory_order_release);
    slot->preSyntheticUpstreamSource.store(static_cast<int32_t>(UpstreamSource::kMusicTap), std::memory_order_release);
    slot->pendingKick.store(0, std::memory_order_release);
    slot->occupied = false;
    {
        std::lock_guard<std::mutex> lock(slot->publishedMu);
        slot->published.write(PublishedSlotState{});
    }
}

void nudgeSlotForMusicVolumeForce(Slot* slot) {
    if (slot == nullptr) {
        return;
    }
    quantap::support::UnfairLockGuard lock(gSlotTableMu);
    if (slot->occupied && slot->control != nullptr) {
        slot->musicControlsSeq.fetch_add(1, std::memory_order_relaxed);
        quantap_control_nudge_main(slot->control);
    }
}

void nudgeSlotMain(Slot* slot) {
    if (slot == nullptr) {
        return;
    }
    quantap::support::UnfairLockGuard lock(gSlotTableMu);
    if (slot->occupied && slot->control != nullptr) {
        quantap_control_nudge_main(slot->control);
    }
}

void unbindSlot(QuantapControl* control) {
    Slot* slot = nullptr;
    {
        quantap::support::UnfairLockGuard lock(gSlotTableMu);
        slot = findUnlocked(control);
        if (slot == nullptr) {
            return;
        }
        if (control != nullptr) {
            control->loop.setDrainEnd(nullptr);
        }
        slot->control = nullptr;
        slot->loop = nullptr;
    }
    // Wait for any in-flight drainEnd snapshot publication before tearing down HAL or resetting fields.
    {
        std::lock_guard<std::mutex> drainGuard(slot->drainEndMu);
    }
    halRelease(slot);
    if (slot->hal.proc != nullptr) {
        quantap::support::UnfairLockGuard lock(gSlotTableMu);
        {
            std::lock_guard<std::mutex> dspLock(slot->stagedDSP.mu);
            slot->stagedDSP.kernel = {};
            slot->stagedDSP.liveRun = defaultLiveRun();
            slot->stagedDSP.pending = 0;
            slot->dspKernel = {};
            slot->dspLive = defaultLiveRun();
            slot->dspKernelStaged = 0;
        }
        slot->occupied = false;
        return;
    }
    {
        quantap::support::UnfairLockGuard lock(gSlotTableMu);
        resetSlotLocked(slot);
    }
}

void testClearSlots() {
    for (Slot& slot : gSlots) {
        {
            quantap::support::UnfairLockGuard lock(gSlotTableMu);
            if (slot.control != nullptr) {
                slot.control->loop.setDrainEnd(nullptr);
            }
            slot.occupied = true;
            slot.control = nullptr;
            slot.loop = nullptr;
        }
        {
            std::lock_guard<std::mutex> drainGuard(slot.drainEndMu);
        }
        halRelease(&slot);
        if (slot.hal.proc != nullptr) {
            continue;
        }
        quantap::support::UnfairLockGuard lock(gSlotTableMu);
        resetSlotLocked(&slot);
    }
    resetPreClaimDSPStaging();
    halResetTrackPreGain();
    halSetUpstreamSource(nullptr, UpstreamSource::kMusicTap);
}

} // namespace sourcesink
} // namespace quantap
