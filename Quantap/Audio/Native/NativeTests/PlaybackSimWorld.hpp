#pragma once

#include "SourceToSinkSessionPathTestSupport.hpp"
#include "PlaybackSimMusic.hpp"
#include "PlaybackSimProbe.hpp"
#include "PlaybackSimSilence.hpp"

#include "ControlPrivate.hpp"
#include "GridHuntInternal.hpp"
#include "GridHuntListenState.h"
#include "MixHALDoor.h"
#include "SourceToSinkClockTest.h"
#include "QuantapNow.h"
#include "SessionOrchestrationState.h"
#include "DACDeadline.h"
#include "TapPath.h"
#include "TapPathInternal.hpp"
#include "TrackRateNotify.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <functional>

namespace quantap::playback_sim {

using quantap::sourcesink::Slot;
namespace spt = quantap::sourcesink::session_path_test;

constexpr uint64_t kMs = 1000ULL * 1000ULL;

struct Config {
    double mixHz = 96000.0;
    double fileHz = 0;
    int followsMusic = 0;
    int startHunting = 0;
    int multiplier = 8;
    int startDSP = 0;
    int tapFrames = 512;
    int dacFrames = 512;
    int filterLength = 16384;
    int sourceBits = 24; // source file depth: 16 or 24
    uint32_t dacMaxHz = 768000;
};

struct Counts {
    int clocks = 0;
    int programs = 0;
    int starts = 0;
};

class World {
  public:
    explicit World(const Config& cfg);
    ~World();
    World(const World&) = delete;
    World& operator=(const World&) = delete;

    bool start();

    bool startHunting();

    void bindHunt() { quantap::sourcesink::halBindHunt(&mSlot); }

    void act(const std::string& label, const std::function<void(Slot&)>& fn, int hookPoint = 0, uint64_t hookNs = 0) {
        mProbe.noteAction(mNow, label);
        mMark = counts();
        mHookPoint = hookPoint;
        mHookNs = hookNs;
        fn(mSlot);
        mHookPoint = 0;
        barrier();
        pumpControl();
        refreshMixHz();
        maybeKickDACAfterHuntLock();
    }

    void runUntil(uint64_t endNs, bool control = true) {
        runUntil(endNs, [] { return false; }, control, true);
    }

    /// Like runUntil, but returns at the event where `stop()` turns true.
    void runUntil(uint64_t endNs, const std::function<bool()>& stop, bool control = true, bool dacKick = true);

    void capture(bool on) {
        mCapturing = on;
        if (on) {
            mCapL.clear();
            mCapR.clear();
        }
    }

    /// Loudest captured sample: a burst shows as a peak above the tone's level times the volume.
    double capturedPeak() const {
        double peak = 0;
        for (size_t i = 0; i < mCapL.size(); ++i) peak = std::max({peak, std::fabs(mCapL[i]), std::fabs(mCapR[i])});
        return peak;
    }

    /// The DAC is unplugged: its IOProc stops, so nothing renders until it returns.
    void setDACGone(bool gone) { mDACGone = gone; }

    long long bitPerfectFrames() const {
        const size_t n = mCapL.size();
        const uint64_t made = static_cast<uint64_t>(mTapIndex) * static_cast<uint64_t>(mCfg.tapFrames);
        if (n < 64 || made < n) return -1;
        for (uint64_t off = 0; off + n <= made; ++off) {
            size_t i = 0;
            while (i < n && mCapL[i] == sourceSample(off + i, mMixHz, mFileHz, mCfg.sourceBits, mToneHz) &&
                   mCapR[i] == -sourceSample(off + i, mMixHz, mFileHz, mCfg.sourceBits, mToneHz))
                ++i;
            if (i == n) return static_cast<long long>(n);
        }
        return -1;
    }

    Counts counts() const {
        Counts c;
        c.clocks = quantap_sourcesink_test_clock_count();
        char ops[64] = {};
        quantap_local_dac_program_test_copy_ops(ops, 64);
        for (const char* op = ops; *op != '\0'; ++op) c.programs += (*op == 'N' || *op == 'P') ? 1 : 0;
        c.starts = mSlot.hal.unit != nullptr ? quantap_dac_auhal_test_start_count(static_cast<AudioUnit>(mSlot.hal.unit)) : 0;
        return c;
    }
    Counts sinceAction() const {
        const Counts now = counts();
        return {now.clocks - mMark.clocks, now.programs - mMark.programs, now.starts - mMark.starts};
    }
    double lastClock() const {
        double rates[16] = {};
        const int n = quantap_sourcesink_test_clock_copy_rates(rates, 16);
        return n > 0 ? rates[std::min(n, 16) - 1] : 0;
    }

    double mixHz() const { return mMixHz; }
    void setFileHz(double hz) {
        mFileHz = hz;
        mProbe.noteAction(mNow, "file-hz");
    }
    void setToneHz(double hz) { mToneHz = hz > 0 ? hz : kToneHz; }
    double toneHz() const { return mToneHz; }
    uint64_t sourceFrames() const {
        return static_cast<uint64_t>(mTapIndex) * static_cast<uint64_t>(mCfg.tapFrames);
    }
    const std::vector<double>& capturedLeft() const { return mCapL; }
    void setMusicRunning(bool on) {
        quantap_sourcesink_test_set_music_running(on ? 1 : 0);
        quantap_tap_path_set_hunt_sensors(mPath, 0, on ? 0 : 1, 0.f, 0.f, on ? 1 : 0, 0, 0);
        mSilence.musicRunning = on;
    }

    bool huntLocked() const {
        return mSlot.facts.gridPhase == quantapTrackRatePhasePlaying &&
               quantap_hal_rate_matches(mSlot.facts.lockedHz, mFileHz) != 0;
    }
    double lockedHz() const { return mSlot.facts.lockedHz; }
    int mixSetCount() const { return quantap_mix_hal_test_copy_sets(nullptr, nullptr, 0); }
    bool mixSetContains(double hz) const {
        const int n = mixSetCount();
        double rates[16] = {};
        quantap_mix_hal_test_copy_sets(nullptr, rates, 16);
        for (int i = 0; i < n && i < 16; ++i) {
            if (quantap_hal_rate_matches(rates[i], hz) != 0) return true;
        }
        return false;
    }

    void noteLockAction() {
        if (!mLockNoted && huntLocked()) {
            mLockNoted = true;
            mProbe.noteAction(mNow, "lock");
            mMark = counts();
        }
    }

    Slot& slot() { return mSlot; }
    QuantapTapPath* path() { return mPath; }
    SilenceHooks& silence() { return mSilence; }
    Probe& probe() { return mProbe; }
    uint64_t now() const { return mNow; }
    bool hookFired() const { return mHookFired; }
    size_t hookEgressBytes() const { return mHookEgress; }
    size_t hookIngressBytes() const { return mHookIngress; }
    int barrierTimeouts() const { return mBarrierTimeouts; }
    int maxHandoffPolls() const { return mMaxPolls; }
    /// DAC renders while accepting (not in handoff) with DSP on and the run's ingest off (field `ingest=0`).
    int acceptedWithoutIngest() const { return mAcceptNoIngest; }
    void injectingIngestOff(bool on) { mInjectIngestOff = on; } // a row turns ingest off on purpose
    const Violation& rateSplit() const { return mRateSplit; }
    const Config& config() const { return mCfg; }

  private:
    void armMixHook() {
        quantap_mix_hal_test_enable(1);
        mMixHookOn = true;
        quantap_mix_hal_test_set(spt::kMix, mCfg.mixHz);
    }

    void clearHarnessHooks() {
        quantap_mix_hal_test_enable(0);
        quantap_now_test_enable(0);
        quantap_sourcesink_test_set_music_running(-1);
        quantap_grid_hunt_reset_order();
        quantap_grid_ioproc_reset_dials();
    }

    /// Keep scripted Mix so host Loopback device doesn't break hermeticity.
    void pinMixDevice() {
        if (mMixHookOn) mSlot.hal.mixDevice = spt::kMix;
    }

    void attachMixClock() { mSlot.loop = &mControl->loop; }

    static void onInterleave(void* ctx, int point) {
        auto* self = static_cast<World*>(ctx);
        if (self == nullptr || self->mHookPoint == 0 || point != self->mHookPoint) return;
        self->mHookFired = true;
        self->mProbe.log(self->mNow, "hook point=" + std::to_string(point));
        self->runUntil(self->mNow + self->mHookNs, false);
        self->mHookEgress = spt::ringAvail(self->mSlot.hal.egressRing);
        self->mHookIngress = spt::ringAvail(self->mSlot.hal.ingressRing);
        self->mProbe.log(self->mNow, "hook end eB=" + std::to_string(self->mHookEgress) + " iB=" + std::to_string(self->mHookIngress));
    }

    /// Exact index * frames / mix per segment; rate change starts at next TAP.
    uint64_t nextTapNs() const {
        return mTapBaseNs + static_cast<uint64_t>(mTapIndex - mTapBaseIndex) * static_cast<uint64_t>(mCfg.tapFrames) *
                                1000000000ULL / static_cast<uint64_t>(mMixHz);
    }

    void advanceTo(uint64_t t) {
        if (t > mNow) {
            quantap_control_advance(mControl, t - mNow);
            mNow = t;
        }
        quantap_now_test_enable(1);
        quantap_now_test_set(mNow);
    }

    void refreshMixHz() {
        if (!mMixHookOn) return;
        double hz = 0;
        if (quantap_mix_hal_get_nominal_sample_rate(spt::kMix, &hz) == noErr && hz >= quantap_pcm_min_rate()) {
            if (hz == mMixHz) return;
            mTapBaseNs = nextTapNs();
            mTapBaseIndex = mTapIndex;
            mMixHz = hz;
        }
    }

    void maybeKickDACAfterHuntLock();
    void chromeTick(uint64_t t);

    /// Record TAP-thread hunt wakes and run on world's thread for determinism.
    static std::atomic<int>& heldHuntWakes() {
        static std::atomic<int> bits{0};
        return bits;
    }
    static void holdWake(void*, int kind) { heldHuntWakes().fetch_or(kind == 0 ? 1 : 2); }
    void holdHuntWake() {
        if (!mCfg.startHunting) return;
        const QuantapGridHuntWakeFn fn = mPath->huntWake.load();
        if (fn == nullptr || fn == &World::holdWake) return;
        mHuntWake = fn;
        mHuntWakeCtx = mPath->huntWakeCtx.load();
        mPath->huntWake.store(&World::holdWake);
    }
    void runHeldHuntWakes() {
        const int bits = heldHuntWakes().exchange(0);
        if (mHuntWake == nullptr) return;
        if (bits & 1) mHuntWake(mHuntWakeCtx, 0);
        if (bits & 2) mHuntWake(mHuntWakeCtx, 1);
    }

    void tapEvent();
    void dacEvent();
    void checkOneRate(double client);
    void barrier();
    void pumpControl();

    Config mCfg;
    Slot mSlot{};
    QuantapControl* mControl = nullptr;
    QuantapTapPath* mPath = nullptr;
    Probe mProbe;
    Counts mMark;
    Violation mRateSplit;
    uint64_t mNow = 0;
    uint64_t mNextDACNs = 0;
    uint64_t mTapBaseNs = 0;
    uint64_t mNextChromeNs = 0;
    long long mTapIndex = 0;
    long long mTapBaseIndex = 0;
    double mMixHz = 0;
    double mFileHz = 0;
    double mToneHz = kToneHz;
    uint64_t mHookNs = 0;
    size_t mHookEgress = 0;
    size_t mHookIngress = 0;
    int mHookPoint = 0;
    bool mHookFired = false;
    bool mCapturing = false;
    bool mMixHookOn = false;
    bool mDACKickDone = false;
    bool mLockNoted = false;
    int mGatedBefore = 1;
    int32_t mHoldCauseBefore = 0;
    SilenceHooks mSilence;
    int mBarrierTimeouts = 0;
    QuantapGridHuntWakeFn mHuntWake = nullptr;
    void* mHuntWakeCtx = nullptr;
    int mMaxPolls = 0;
    int mAcceptNoIngest = 0;
    bool mInjectIngestOff = false;
    bool mDACGone = false;
    std::vector<float> mLeft;
    std::vector<float> mRight;
    std::vector<uint8_t> mOut;
    std::vector<double> mDecL;
    std::vector<double> mDecR;
    std::vector<double> mCapL;
    std::vector<double> mCapR;
};

} // namespace quantap::playback_sim

#include "PlaybackSimWorldInl.hpp"
