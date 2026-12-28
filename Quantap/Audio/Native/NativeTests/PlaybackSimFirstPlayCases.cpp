#include "PlaybackSimFirstPlaySupport.hpp"
#include "DSPBlockXInternal.h"
#include "NativeTestAssert.hpp"

#include <cstdio>

using namespace quantap::playback_sim;
using quantap::sourcesink::Slot;

namespace {

int autoMultiplier(double hz) {
    int l = 2;
    for (int c : {2, 4, 8, 16}) {
        if (hz * c <= kDACMaxHz + 1.0) l = c;
    }
    return l;
}

double viaHz(double src) { return quantap_hal_rate_matches(src, k48) != 0 ? k441 : k48; }

uint64_t staleRefused(World& w) {
    return quantap_pcm_ring_stale_refused(static_cast<QuantapPCMRing*>(w.slot().hal.egressRing)) +
           quantap_pcm_ring_stale_refused(static_cast<QuantapPCMRing*>(w.slot().hal.ingressRing));
}

bool relock(World& w, double hz) {
    w.setFileHz(hz);
    w.runUntil(w.now() + 30000 * kMs, [&w] { return w.huntLocked(); });
    return w.huntLocked();
}

void leaveLock(World& w, double hz) {
    w.act("leave", [hz](Slot& s) { quantap::sourcesink::halHuntStepTo(&s, hz, 0); });
}

/// Runs the scenario's step; returns the probe action index first audio is timed from.
size_t runStep(World& w, const Case& c) {
    const double src = c.srcHz;
    switch (c.sc->step) {
    case Step::kNone:
        return w.probe().actionCount() > 0 ? w.probe().actionCount() - 1 : 0;
    case Step::kPause: {
        w.act("pause", [&w](Slot&) {
            w.setMusicRunning(false);
            w.silence().sourceZero = true;
        });
        w.runUntil(w.now() + kPauseNs);
        const size_t idx = w.probe().actionCount();
        w.act("resume", [&w](Slot& s) {
            w.silence().sourceZero = false;
            w.setMusicRunning(true);
            quantap::sourcesink::halQueuePauseHoldReopen(&s);
        });
        return idx;
    }
    case Step::kRehunt: {
        leaveLock(w, viaHz(src));
        QUANTAP_NATIVE_EXPECT(relock(w, src));
        if (c.sc->drain == 0) break;
        size_t idx = w.probe().actionCount();
        w.act("relock", [](Slot&) {});
        auto* run = static_cast<QuantapDSPRun*>(w.slot().hal.dspRun);
        QUANTAP_NATIVE_EXPECT(run != nullptr);
        if (run == nullptr) return idx;
        const QuantapDSPRunPipelineDiag before = dspDiag(w);
        if ((c.sc->drain & kDrainIngestOff) != 0) {
            w.injectingIngestOff(true);
            quantap_dsp_run_set_ingest(run, 0);
            // 10 ms can land between 44.1 kHz taps (512 frames is 11.6 ms)
            // and return before the DSP thread observes ingest-off.
            w.runUntil(w.now() + 30 * kMs, [&w, before] {
                return dspDiag(w).ingestOff > before.ingestOff;
            });
            quantap_dsp_run_set_ingest(run, 1);
            w.injectingIngestOff(false);
            QUANTAP_NATIVE_EXPECT(dspDiag(w).ingestOff > before.ingestOff);
        }
        if ((c.sc->drain & kDrainResets) != 0) {
            for (int i = 0; i < kDrainResetCount; ++i) {
                quantap_dsp_run_request_reset(run);
                w.runUntil(w.now() + kDrainStepNs);
            }
            QUANTAP_NATIVE_EXPECT(dspDiag(w).resetRequests >= before.resetRequests + kDrainResetCount);
        }
        if ((c.sc->drain & kDrainConfigure) != 0) {
            w.act("configure-1", [](Slot& s) { quantap::sourcesink::halConfigureDSP(&s); });
            w.runUntil(w.now() + 19 * kMs);
            idx = w.probe().actionCount();
            w.act("configure-2", [&c](Slot& s) {
                quantap::sourcesink::halConfigureDSP(&s);
                // The rebuilt run starts from empty rings: nothing from the old run stays readable.
                if (c.dspOn != 0) QUANTAP_NATIVE_EXPECT_EQ(spt::ringAvail(s.hal.egressRing), size_t{0});
            });
        }
        return idx;
    }
    case Step::kRehuntVia: {
        const double via = viaHz(src);
        leaveLock(w, via);
        QUANTAP_NATIVE_EXPECT(relock(w, via));
        w.runUntil(w.now() + 1000 * kMs, [&w, via, &c] {
            return quantap_hal_rate_matches(quantap::sourcesink::halEgressRate(&w.slot()), dacHz(via, c.dspOn)) != 0;
        });
        QUANTAP_NATIVE_EXPECT_NEAR(quantap::sourcesink::halEgressRate(&w.slot()), dacHz(via, c.dspOn));
        w.act("back", [src](Slot& s) { quantap::sourcesink::halHuntStepTo(&s, src, 0); });
        QUANTAP_NATIVE_EXPECT(relock(w, src));
        break;
    }
    case Step::kDoubleConfigure: {
        w.act("configure-1", [](Slot& s) { quantap::sourcesink::halConfigureDSP(&s); });
        w.runUntil(w.now() + 19 * kMs);
        const size_t idx = w.probe().actionCount();
        w.act("configure-2", [](Slot& s) { quantap::sourcesink::halConfigureDSP(&s); });
        return idx;
    }
    case Step::kRestartGhost: {
        // Audio carries on through the restart, so first audio stays timed from the lock.
        const size_t idx = w.probe().actionCount() - 1;
        const QuantapTapPathPlan oldPlan = w.path()->plan.writerView();
        w.act("restart", [](Slot& s) { (void)quantap::sourcesink::halEgressNewGeneration(&s, "scrub"); });
        const uint64_t refusedBefore = staleRefused(w);
        const size_t inBefore = spt::ringAvail(w.slot().hal.ingressRing);
        const size_t outBefore = spt::ringAvail(w.slot().hal.egressRing);
        ghostPack(w, oldPlan, src);
        QUANTAP_NATIVE_EXPECT_EQ(w.path()->ioWriteSkip.load(std::memory_order_relaxed), quantapTapWriteSkipStaleGen);
        QUANTAP_NATIVE_EXPECT(staleRefused(w) > refusedBefore);
        QUANTAP_NATIVE_EXPECT_EQ(spt::ringAvail(w.slot().hal.ingressRing), inBefore);
        QUANTAP_NATIVE_EXPECT_EQ(spt::ringAvail(w.slot().hal.egressRing), outBefore);
        return idx;
    }
    }
    const size_t idx = w.probe().actionCount();
    w.act("relock", [](Slot&) {});
    return idx;
}

} // namespace

double dacHz(double hz, int dspOn) { return dspOn != 0 ? hz * autoMultiplier(hz) : hz; }

void runFirstPlayCase(const Case& c) {
    const Scenario& sc = *c.sc;
    const double dac = dacHz(c.srcHz, c.dspOn);
    Config cfg;
    cfg.mixHz = c.srcHz;
    cfg.fileHz = c.srcHz;
    cfg.followsMusic = 1;
    cfg.startHunting = 1;
    cfg.startDSP = c.dspOn;
    cfg.multiplier = kAutoL;
    cfg.tapFrames = 512;
    cfg.sourceBits = c.bits;
    // Pause/resume needs the 1M fill; a flushed filter's 743 ms group delay misses 0.50 s.
    if (sc.step == Step::kPause && c.dspOn != 0) {
        cfg.filterLength = quantap_dsp_sinc_tap_length_default();
    }
    World w(cfg);
    const int zeroBefore = quantap_sourcesink_test_play_from_zero_count();
    if (sc.playFromZero != 0) quantap_sourcesink_test_music_restart_enable(1, 0, 1, 4.2, 1);
    QUANTAP_NATIVE_EXPECT(w.startHunting());
    if (sc.playFromZero != 0) quantap::sourcesink::musicState(&w.slot()).playFromZeroCause = quantapPlayFromZeroCauseHuntFoundRate;
    w.runUntil(w.now() + 3000 * kMs, [&w] { return w.huntLocked(); }, true, false);
    QUANTAP_NATIVE_EXPECT(w.huntLocked());
    QUANTAP_NATIVE_EXPECT_EQ(w.slot().facts.confirmBits, c.bits);
    w.noteLockAction();
    const size_t lockIdx = w.probe().actionCount() > 0 ? w.probe().actionCount() - 1 : 0;
    if (sc.leadNs == kAfterFirstAudio) {
        w.runUntil(w.now() + kSettleCapNs, [&w, lockIdx] { return w.probe().ttfaSeconds(lockIdx) > 0; });
    } else {
        w.runUntil(w.now() + sc.leadNs);
    }
    const uint64_t stepNs = w.now();
    const size_t idx = runStep(w, c);
    if (sc.step == Step::kRestartGhost && c.dspOn == 0) {
        long long frames = -1;
        uint64_t cleanFromNs = 0;
        while (frames <= 0 && w.now() - stepNs < kSettleCapNs) {
            cleanFromNs = w.now();
            w.capture(true);
            w.runUntil(w.now() + kRecoveryProbeNs);
            w.capture(false);
            frames = w.bitPerfectFrames();
        }
        const double recoveryMs = static_cast<double>(cleanFromNs - stepNs) * 1e-6;
        std::fprintf(stderr, "playback-sim first play [%s]: bit-perfect %.0f ms after restart (limit %.0f ms)\n",
                     c.tuple, frames > 0 ? recoveryMs : -1.0,
                     static_cast<double>(bitPerfectRecoveryLimitNs(c.srcHz)) * 1e-6);
        QUANTAP_NATIVE_EXPECT(frames > 0);
        QUANTAP_NATIVE_EXPECT(cleanFromNs - stepNs <= bitPerfectRecoveryLimitNs(c.srcHz));
    }
    const uint64_t capNs = w.now() + kSettleCapNs;
    uint64_t okSinceNs = 0;
    uint64_t lastBlocks = dspDiag(w).blocks;
    while (w.now() < capNs) {
        w.runUntil(w.now() + kPollNs);
        const uint64_t blocks = dspDiag(w).blocks;
        const bool ok = w.probe().ttfaSeconds(idx) > 0 && quantap::sourcesink::musicState(&w.slot()).liveRateHandoff == 0 &&
                        spt::accepting(w.slot()) == 1 &&
                        quantap_hal_rate_matches(quantap::sourcesink::halEgressRate(&w.slot()), dac) != 0 &&
                        (c.dspOn == 0 || blocks > lastBlocks);
        lastBlocks = blocks;
        okSinceNs = ok ? (okSinceNs == 0 ? w.now() : okSinceNs) : 0;
        if (okSinceNs != 0 && w.now() - okSinceNs >= kStableNs) break;
    }
    if (c.dspOn != 0) {
        const QuantapDSPRunPipelineDiag a = dspDiag(w);
        w.runUntil(w.now() + kRateWindowNs);
        const QuantapDSPRunPipelineDiag b = dspDiag(w);
        const double fed = static_cast<double>(b.tapFrames - a.tapFrames);
        QUANTAP_NATIVE_EXPECT(b.blocks > a.blocks);
        QUANTAP_NATIVE_EXPECT(fed >= 0.9 * c.srcHz * static_cast<double>(kRateWindowNs) * 1e-9);
        if (b.blocks == a.blocks) {
            std::fprintf(stderr, "playback-sim first play [%s]: DSP ran no blocks (starve+%llu)\n", c.tuple,
                         (unsigned long long)(b.ingressStarve - a.ingressStarve));
        }
        if (sc.drain != 0) {
            std::fprintf(stderr, "playback-sim first play [%s]: rstReq=%llu ioff=%llu blk+%llu inB=%zu\n", c.tuple,
                         (unsigned long long)b.resetRequests, (unsigned long long)b.ingestOffWipes,
                         (unsigned long long)(b.blocks - a.blocks), spt::ringAvail(w.slot().hal.ingressRing));
        }
    } else {
        const uint64_t fromNs = w.now();
        long long frames = -1;
        while (frames <= 0 && w.now() - fromNs < kSettleCapNs) {
            w.capture(true);
            w.runUntil(w.now() + kCaptureNs);
            w.capture(false);
            frames = w.bitPerfectFrames();
        }
        QUANTAP_NATIVE_EXPECT(frames > 0);
        if (w.now() - fromNs > kCaptureNs) {
            std::fprintf(stderr, "playback-sim first play [%s]: bit-perfect after %.0f ms\n", c.tuple,
                         static_cast<double>(w.now() - fromNs) * 1e-6);
        }
    }
    if (sc.playFromZero != 0) {
        QUANTAP_NATIVE_EXPECT(quantap_sourcesink_test_play_from_zero_count() > zeroBefore);
        quantap_sourcesink_test_music_restart_enable(0, 0, 0, 0, 0);
    }
    expectLiveAt(w, dac);
    const double ttfaBound = sc.step == Step::kPause ? 0.50 : kTTFABoundSec;
    expectTTFA(w, idx, ttfaBound, c.tuple);
    if (w.acceptedWithoutIngest() != 0) {
        std::fprintf(stderr, "playback-sim first play [%s]: %d DAC renders accepting with DSP ingest off\n", c.tuple,
                     w.acceptedWithoutIngest());
    }
    QUANTAP_NATIVE_EXPECT_EQ(w.acceptedWithoutIngest(), 0);
}
