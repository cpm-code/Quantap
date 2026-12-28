#pragma once

#include "PlaybackSimWorld.hpp"

#include "QuantapTestHooks.h"

#include <chrono>
#include <sched.h>

namespace quantap::playback_sim {

inline World::World(const Config& cfg)
    : mCfg(cfg), mMixHz(cfg.mixHz), mFileHz(cfg.fileHz > 0 ? cfg.fileHz : cfg.mixHz) {
    spt::enableHarness();
    mGatedBefore = quantap_audio_hunt_egress_gated();
    storeAudioHuntUnproven(0);
    mHoldCauseBefore = quantap_session_orch_hold_cause();
    quantap_session_orch_set_hold_cause(0);
    spt::initLockedSlot(mSlot, cfg.startDSP, mFileHz, cfg.multiplier, cfg.dacMaxHz);
    if (!cfg.followsMusic && !cfg.startHunting) {
        mSlot.settings.followsMusic = 0;
    } else {
        mSlot.settings.followsMusic = cfg.followsMusic != 0 ? 1 : 0;
    }
    mSlot.settings.dspOutputCeilingBits = 24;
    mSlot.dspKernelStaged = 1;
    mSlot.dspKernel.filterLength = cfg.filterLength;
    mSlot.dspKernel.blockFrames = 512;
    mControl = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    mSlot.control = mControl;
    mPath = quantap_tap_path_create();
    quantap::sourcesink::storeHALPointer(&mSlot, &quantap::sourcesink::HAL::path, mPath);
    quantap_sourcesink_test_set_interleave(&World::onInterleave, this);
    mLeft.resize(static_cast<size_t>(cfg.tapFrames));
    mRight.resize(static_cast<size_t>(cfg.tapFrames));
    mProbe.setSilenceLimit(cfg.dacFrames);
    if (cfg.followsMusic || cfg.startHunting) {
        armMixHook();
    }
}

inline World::~World() {
    clearHarnessHooks();
    quantap_sourcesink_test_set_interleave(nullptr, nullptr);
    if (mSlot.hal.hunt != nullptr) {
        quantap_tap_path_set_grid_hunt(mPath, nullptr, nullptr, nullptr, nullptr);
        quantap_grid_hunt_destroy(mSlot.hal.hunt);
        mSlot.hal.hunt = nullptr;
    }
    if (mControl != nullptr) {
        quantap_control_dac_bind(mControl, nullptr, 0);
        mSlot.control = nullptr;
        quantap_control_destroy(mControl);
    }
    spt::shutdownSlot(mSlot);
    quantap::sourcesink::storeHALPointer(&mSlot, &quantap::sourcesink::HAL::path, static_cast<QuantapTapPath*>(nullptr));
    quantap_tap_path_destroy(mPath);
    spt::disableHarness();
    storeAudioHuntUnproven(mGatedBefore);
    quantap_session_orch_set_hold_cause(mHoldCauseBefore);
}

inline bool World::start() {
    if (mControl == nullptr || mPath == nullptr || spt::startLocked(mSlot) != 0) return false;
    pinMixDevice();
    quantap::sourcesink::slotLoopState(&mSlot).job = quantap::sourcesink::Job::kArmed;
    quantap::sourcesink::slotLoopState(&mSlot).playing = 1;
    attachMixClock();
    mProbe.noteAction(mNow, "start");
    mMark = counts();
    quantap::sourcesink::halListen(&mSlot);
    barrier();
    pumpControl();
    if (mSlot.hal.unit == nullptr) return false;
    // Match post-lock Playing so huntLocked() doesn't inject a later "lock" action.
    mSlot.facts.gridPhase = quantapTrackRatePhasePlaying;
    mLockNoted = true;
    return true;
}

inline bool World::startHunting() {
    if (mControl == nullptr || mPath == nullptr) return false;
    armMixHook();
    quantap_now_test_enable(1);
    quantap_now_test_set(mNow);
    setMusicRunning(true);
    mSlot.settings.followsMusic = 1;
    mSlot.facts.lockedHz = 0;
    mSlot.facts.gridPhase = quantapTrackRatePhaseHunting;
    quantap::sourcesink::slotLoopState(&mSlot).parkHz = mCfg.mixHz;
    quantap::sourcesink::slotLoopState(&mSlot).job = quantap::sourcesink::Job::kStart;
    quantap::sourcesink::slotLoopState(&mSlot).playing = 1;
    attachMixClock();
    bindHunt();
    quantap::sourcesink::halPublish(&mSlot);
    quantap::sourcesink::halArmHunt(&mSlot, 0);
    barrier();
    pumpControl();
    refreshMixHz();
    return quantap_sourcesink_test_clock_count() == 0;
}

inline void World::runUntil(uint64_t endNs, const std::function<bool()>& stop, bool control, bool dacKick) {
    for (;;) {
        if (stop()) return;
        const uint64_t tap = nextTapNs();
        const uint64_t t = std::min(tap, mNextDACNs);
        if (t > endNs) break;
        mSilence.sampleBefore(mSlot, t);
        chromeTick(t);
        advanceTo(t);
        if (tap <= mNextDACNs) {
            tapEvent();
        } else {
            dacEvent();
        }
        if (control) {
            pumpControl();
            refreshMixHz();
            if (dacKick) {
                maybeKickDACAfterHuntLock();
            }
        }
        if (stop()) return;
    }
    mSilence.sampleBefore(mSlot, endNs + 1);
    advanceTo(endNs);
}

inline void World::maybeKickDACAfterHuntLock() {
    noteLockAction();
    if (mDACKickDone || !mCfg.startHunting) return;
    if (mSlot.facts.gridPhase != quantapTrackRatePhasePlaying || mSlot.hal.unit != nullptr) return;
    if (quantap_hal_rate_matches(mSlot.facts.lockedHz, mFileHz) == 0) return;
    // Virtual control does not step Start; run StartRenderer, WaitTapDSP, ListenStart.
    if (spt::startLocked(mSlot) != 0) return;
    pinMixDevice();
    if (quantap::sourcesink::halDSPNeedsConfigure(&mSlot) != 0) {
        quantap::sourcesink::halConfigureDSP(&mSlot);
    } else if (mSlot.settings.dspOn != 0 && mSlot.hal.dspRun != nullptr) {
        quantap::sourcesink::halPublishDSPMixRate(&mSlot);
    }
    quantap::sourcesink::slotLoopState(&mSlot).job = quantap::sourcesink::Job::kArmed;
    quantap::sourcesink::halListen(&mSlot);
    barrier();
    pumpControl();
    mDACKickDone = true;
}

inline void World::chromeTick(uint64_t t) {
    constexpr uint64_t kChromeTickNs = 16 * kMs;
    while (mSlot.hal.hunt != nullptr && mNextChromeNs < t) {
        // Virtual control refuses the meter-tick post, so run freeze + reopen directly.
        quantap::sourcesink::halQueuePauseHoldReopen(&mSlot);
        (void)quantap::sourcesink::halPauseHoldReopen(&mSlot);
        mNextChromeNs += kChromeTickNs;
    }
}

inline void World::tapEvent() {
    mProbe.setSourceSilent(mSilence.tapStalled || mSilence.sourceZero || !mSilence.musicRunning);
    if (mSilence.tapStalled) {
        mTapIndex += 1;
        return;
    }
    const uint64_t base = static_cast<uint64_t>(mTapIndex) * static_cast<uint64_t>(mCfg.tapFrames);
    for (int i = 0; i < mCfg.tapFrames; ++i) {
        mLeft[i] = mSilence.sourceZero ? 0.f : sourceSample(base + i, mMixHz, mFileHz, mCfg.sourceBits, mToneHz);
        mRight[i] = -mLeft[i];
    }
    struct {
        AudioBufferList list;
        AudioBuffer second;
    } abl{};
    abl.list.mNumberBuffers = 2;
    const auto bytes = static_cast<UInt32>(mCfg.tapFrames * sizeof(float));
    abl.list.mBuffers[0] = {1, bytes, mLeft.data()};
    abl.second = {1, bytes, mRight.data()};
    holdHuntWake();
    quantapTapPathConsume(mPath, &abl.list);
    mTapIndex += 1;
    barrier();
    char line[160];
    std::snprintf(line, sizeof(line), "tap skip=%d hop=%d eB=%zu iB=%zu",
                  mPath->ioWriteSkip.load(std::memory_order_relaxed), loadPlan(mPath).processHop,
                  spt::ringAvail(mSlot.hal.egressRing), spt::ringAvail(mSlot.hal.ingressRing));
    mProbe.log(mNow, line);
}

inline void World::dacEvent() {
    auto* unit = mSlot.hal.unit;
    AudioStreamBasicDescription f{};
    OSStatus status = noErr;
    double rate = quantap::sourcesink::slotLoopState(&mSlot).parkHz;
    if (mDACGone) {
        mNextDACNs += static_cast<uint64_t>(static_cast<double>(mCfg.dacFrames) * 1e9 / rate);
        return;
    }
    const bool haveFormat = unit != nullptr && quantap_dac_auhal_test_get_stream_format_input(unit, &f, &status) != 0 &&
                            status == noErr && f.mSampleRate > 0 && f.mBytesPerFrame > 0;
    if (haveFormat) rate = f.mSampleRate;
    const int frames = mCfg.dacFrames;
    const bool planar = haveFormat && (f.mFormatFlags & kAudioFormatFlagIsNonInterleaved) != 0;
    const size_t bufBytes = haveFormat ? static_cast<size_t>(frames) * f.mBytesPerFrame : 0;
    mOut.assign(bufBytes * 2, 0);
    struct {
        AudioBufferList list;
        AudioBuffer second;
    } abl{};
    abl.list.mNumberBuffers = planar ? 2 : 1;
    abl.list.mBuffers[0] = {planar ? 1U : 2U, static_cast<UInt32>(bufBytes), mOut.data()};
    abl.second = {1, static_cast<UInt32>(bufBytes), mOut.data() + bufBytes};
    const int rc = haveFormat ? quantap_dac_auhal_test_render(unit, static_cast<UInt32>(frames), &abl.list) : -1;
    mDecL.assign(static_cast<size_t>(frames), 0);
    mDecR.assign(static_cast<size_t>(frames), 0);
    if (rc == 0) {
        for (int i = 0; i < frames; ++i) {
            mDecL[i] = decodeSample(f, &abl.list, i, 0);
            mDecR[i] = decodeSample(f, &abl.list, i, 1);
        }
        mProbe.addToDigest(mOut.data(), mOut.size());
        if (mCapturing) {
            mCapL.insert(mCapL.end(), mDecL.begin(), mDecL.end());
            mCapR.insert(mCapR.end(), mDecR.begin(), mDecR.end());
        }
    }
    mProbe.onRender(mNow, rate, mDecL.data(), mDecR.data(), frames);
    const int accepting = spt::accepting(mSlot);
    if (quantap::sourcesink::musicState(&mSlot).liveRateHandoff != 0) mMaxPolls = std::max(mMaxPolls, quantap::sourcesink::musicState(&mSlot).listenEgressPolls);
    if (accepting == 1 && quantap::sourcesink::musicState(&mSlot).liveRateHandoff == 0 && haveFormat) checkOneRate(f.mSampleRate);
    // Count ingest-off only while hunt gate is open (gated renders write zeros).
    if (accepting == 1 && quantap::sourcesink::musicState(&mSlot).liveRateHandoff == 0 && quantap::sourcesink::slotLoopState(&mSlot).playing != 0 && mSlot.settings.dspOn != 0 && !mInjectIngestOff &&
        mSlot.hal.dspRun != nullptr && quantap_audio_hunt_egress_gated() == 0) {
        QuantapDSPRunPipelineDiag d{};
        quantap_dsp_run_pipeline_diag(mSlot.hal.dspRun, &d);
        mAcceptNoIngest += d.ingestOn == 0 ? 1 : 0;
    }
    char line[160];
    std::snprintf(line, sizeof(line), "dac hz=%.0f rc=%d acc=%d handoff=%d polls=%d eB=%zu",
                  rate, rc, accepting, quantap::sourcesink::musicState(&mSlot).liveRateHandoff, quantap::sourcesink::musicState(&mSlot).listenEgressPolls,
                  spt::ringAvail(mSlot.hal.egressRing));
    mProbe.log(mNow, line);
    mNextDACNs += static_cast<uint64_t>(static_cast<double>(frames) * 1e9 / rate);
}

inline void World::checkOneRate(double client) {
    if (mRateSplit.hit) return;
    const double egress = quantap::sourcesink::halEgressRate(&mSlot);
    const double deadline = mSlot.hal.deadline->loadTransport().sampleRate;
    const QuantapTapPathPlan plan = loadPlan(mPath);
    const double rates[] = {client, deadline, lastClock(), plan.outRate};
    for (double r : rates) {
        if (std::fabs(r - egress) > 1.0) {
            char buf[192];
            std::snprintf(buf, sizeof(buf), "I4 rate split: egress=%.0f client=%.0f deadline=%.0f dac=%.0f plan=%.0f",
                          egress, client, deadline, lastClock(), plan.outRate);
            mRateSplit = {true, mNow, buf};
            mProbe.log(mNow, buf);
            return;
        }
    }
}

inline void World::barrier() {
    quantap_tap_path_wait_side(mPath);
    runHeldHuntWakes();
    auto* run = mSlot.hal.dspRun;
    if (run == nullptr) return;
    // Healthy ingress wait doesn't tick ingressStarve, so quiesce is asleep or 1 ingest-off lap.
    const auto t0 = std::chrono::steady_clock::now();
#if defined(QUANTAP_NATIVE_TSAN_BUILD) || defined(QUANTAP_NATIVE_ASAN_BUILD) || defined(QUANTAP_NATIVE_RTSAN_BUILD)
    const auto giveUp = t0 + std::chrono::seconds(20);
#else
    const auto giveUp = t0 + std::chrono::seconds(5);
#endif
    QuantapDSPRunPipelineDiag first{};
    quantap_dsp_run_pipeline_diag(run, &first);
    uint64_t stableBlocks = first.blocks;
    int stableSleeps = 0;
    bool sawAwake = false;
    const int blockFrames = mSlot.dspKernel.blockFrames > 0 ? mSlot.dspKernel.blockFrames : 512;
    const size_t blockInBytes = static_cast<size_t>(blockFrames) * 8u;
    while (std::chrono::steady_clock::now() <= giveUp) {
        QuantapDSPRunPipelineDiag d{};
        quantap_dsp_run_pipeline_diag(run, &d);
        if (d.ingestOn == 0) {
            if (d.ingestOff > first.ingestOff) return;
            sched_yield();
            continue;
        }
        const size_t leadFrames = d.egressLeadFrames > 0 ? static_cast<size_t>(d.egressLeadFrames) : 0u;
        const size_t ingressNeed = blockInBytes + leadFrames * 8u;
        const size_t egressBpf = d.packedBpf > 0 ? static_cast<size_t>(d.packedBpf) : 8u;
        const size_t egressNeed = static_cast<size_t>(blockFrames) * egressBpf;
        const bool runnableIngress =
            mSlot.hal.ingressRing != nullptr &&
            mSlot.hal.egressRing != nullptr &&
            spt::ringAvail(mSlot.hal.ingressRing) >= ingressNeed &&
            quantap_pcm_ring_storage_free_space(static_cast<QuantapPCMRing*>(mSlot.hal.egressRing)) >= egressNeed;
        const bool sleeping = quantap_dsp_run_test_asleep(run) != 0;
        if (!sleeping || d.blocks != first.blocks) sawAwake = true;
        if (sleeping && !runnableIngress && d.blocks == stableBlocks) {
            ++stableSleeps;
            const bool kickQuiet = !sawAwake &&
                                   std::chrono::steady_clock::now() - t0 > std::chrono::milliseconds(5);
            if (stableSleeps >= 2 && (sawAwake || kickQuiet)) return;
        } else {
            stableBlocks = d.blocks;
            stableSleeps = (sleeping && !runnableIngress) ? 1 : 0;
        }
        sched_yield();
    }
    mBarrierTimeouts += 1;
    mProbe.log(mNow, "DSP did not quiesce");
}

inline void World::pumpControl() {
    QuantapControlSnapshot snap{};
    quantap_control_read_snapshot(mControl, &snap);
    uint64_t seq = snap.sequence;
    bool ran = false;
    for (int i = 0; i < 32; ++i) {
        (void)quantap_control_pump(mControl, 64);
        quantap_control_read_snapshot(mControl, &snap);
        if (snap.sequence == seq) break;
        seq = snap.sequence;
        ran = true;
    }
    if (ran) barrier();
}

} // namespace quantap::playback_sim
