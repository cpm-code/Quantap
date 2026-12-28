#pragma once

// Read-only silence bridge hooks for the playback simulator.

#include "SourceToSinkChrome.hpp"
#include "SourceToSinkInternal.hpp"
#include "PCMRingBridge.h"
#include "SilenceKindBridge.h"
#include "TapPath.h"
#include "TapPathInternal.hpp"

#include <vector>

namespace quantap::playback_sim {

struct SilenceHooks {
    struct Sample {
        uint64_t t = 0;
        QuantapSilenceVerdict v{};
    };
    /// TAP IOProcs keep their clock but stop reaching the path (B).
    bool tapStalled = false;
    /// Music plays exact digital silence (A2).
    bool sourceZero = false;
    /// Music's running-output flag as the bridge sees it (A1).
    bool musicRunning = true;
    std::vector<Sample> samples;

    SilenceHooks() = default;
    SilenceHooks(const SilenceHooks&) = delete;
    SilenceHooks& operator=(const SilenceHooks&) = delete;
    ~SilenceHooks() { quantap_pcm_ring_storage_destroy(mDivert); }

    void trace(uint64_t nowNs, uint64_t everyNs) {
        mEveryNs = everyNs;
        mNextNs = nowNs;
    }

    /// Injects Music/IO facts for the bridge check and restores them immediately.
    void sampleBefore(quantap::sourcesink::Slot& slot, uint64_t t) {
        while (mEveryNs != 0 && mNextNs < t) {
            const int ioArmed = slot.hal.ioArmed;
            const int running = slot.facts.musicRunningOutput;
            slot.hal.ioArmed = 1;
            slot.facts.musicRunningOutput = musicRunning ? 1 : 0;
            samples.push_back({mNextNs, quantap::sourcesink::fillSilence(&slot, mNextNs)});
            slot.hal.ioArmed = ioArmed;
            slot.facts.musicRunningOutput = running;
            mNextNs += mEveryNs;
        }
    }

    /// TAP ingest off: IOProcs arrive, nothing is written (C at Source).
    static void breakIngest(QuantapTapPath* path) {
        QuantapTapPathPlan plan = loadPlan(path);
        plan.ingestOn = 0;
        quantap_tap_path_set_plan(path, &plan);
    }

    /// TAP writes DSP input into a spare ring: Source flows, DSP starves (C at DSP).
    void divertIngress(QuantapTapPath* path) {
        if (mDivert == nullptr) mDivert = quantap_pcm_ring_storage_create(64 << 20);
        QuantapTapPathPlan plan = loadPlan(path);
        plan.ingressRing = quantap_pcm_ring_storage_raw(mDivert);
        quantap_tap_path_set_plan(path, &plan);
    }

  private:
    uint64_t mEveryNs = 0;
    uint64_t mNextNs = 0;
    QuantapPCMRing* mDivert = nullptr;
};

} // namespace quantap::playback_sim
