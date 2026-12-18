#include "QuantapTestHooks.h"
#include "DSPBlockInternal.hpp"
#include "QuantapDbLin.hpp"
#include "DSPBlockLane.hpp"
#include "MeterSyntheticDoor.h"
#include "QuantapStereoMix.hpp"
#include <cstdio>
#include <thread>
#include "QuantapPCMWord.hpp"
#include "QuiescedGlobal.hpp"

namespace {

std::atomic<void*> gKickRing{nullptr};
quantap::support::QuiescedGlobal<QuantapDSPRun> gKickRun;

} // namespace

void dspRunQuiesceKick(QuantapDSPRun* run) {
    if (run == nullptr) return;
    if (gKickRun.unpublishAndWait(run)) {
        gKickRing.store(nullptr, std::memory_order_seq_cst);
    }
}

int quantap_dsp_run_meter_tap_wanted(int chromeWanted, int hearingHold, int leavingHold) {
    return (hearingHold != 0 || leavingHold != 0 || chromeWanted != 0) ? 1 : 0;
}

int quantap_dsp_run_compare_chrome_due(int compareOn, int chromeWanted) {
    return compareOn != 0 && chromeWanted != 0 ? 1 : 0;
}

int quantap_dsp_run_dry_lift_due(int hearingHold, int leavingHold, int chromeOn) {
    return (hearingHold != 0 || leavingHold != 0 || chromeOn != 0) ? 1 : 0;
}

int quantap_dsp_run_egress_silent_until_hold(uint64_t tapFrames, int holdDelay) {
    return (holdDelay > 0 && tapFrames < static_cast<uint64_t>(holdDelay)) ? 1 : 0;
}

extern "C" int quantap_audio_hunt_egress_gated(void);

int dspRunRingWrite(
    QuantapDSPRun* run,
    LockFreePCMRingBuffer* ring,
    const void* bytes,
    int length,
    int bpf,
    int ceiling,
    uint32_t gen) {
    if (quantap_audio_hunt_egress_gated()) {
        if (run != nullptr) {
            run->diagEgressGated.fetch_add(1, std::memory_order_relaxed);
        }
        return 0;
    }
    if (ring == nullptr || length <= 0) return 0;
    // gen 0 = a run nobody stamped: untagged, like before generations.
    bool refused = false;
    const int wrote = (int)ring->writeDropOldestGen(bytes, (size_t)length, bpf, ceiling, gen, gen != 0, nullptr, &refused);
    if (run != nullptr && wrote <= 0 && !refused) {
        run->diagEgressMiss.fetch_add(1, std::memory_order_relaxed);
    }
    return wrote;
}

int quantap_may_pack_diagnostic_hold(
    int hearingHold, int leavingHold, int compareActive, int tapInOverflowing, uint64_t block) {
    if (leavingHold) return 1;
    if (compareActive) return 0;
    if (hearingHold) return 1;
    if (tapInOverflowing) return 0;
    return (block % 8) == 0 ? 1 : 0;
}

void quantap_dsp_run_kick_ingress(void* ring) {
    if (ring == nullptr || gKickRing.load(std::memory_order_acquire) != ring) return;
    gKickRun.withBorrowed([ring](QuantapDSPRun* run) {
        if (gKickRing.load(std::memory_order_seq_cst) == ring &&
            run->asleep.load(std::memory_order_seq_cst) != 0) {
            run->wake.signal();
        }
    });
}

void quantap_dsp_run_start(QuantapDSPRun* run, QuantapDSPBlock* block, void* ingressRing, void* egressRing) {
    if (run == nullptr || run->started) return;
    run->block = block;
    run->ingressRing.store((LockFreePCMRingBuffer*)ingressRing, std::memory_order_release);
    run->egressRing.store((LockFreePCMRingBuffer*)egressRing, std::memory_order_release);
    int blockFrames = block ? block->blockFrames : 4096;
    int outFrames = block ? std::max(block->outFrames, 1) : 65536;
    run->tapDelay.reset(run->holdDelay.load(std::memory_order_relaxed), blockFrames);
    run->dryDelay.reset(run->holdDelay.load(std::memory_order_relaxed), blockFrames);
    run->dryWordsDelay.reset(run->holdDelay.load(std::memory_order_relaxed), blockFrames);
    run->egressDelayA.reset(run->comparePadA.load(std::memory_order_relaxed), outFrames);
    run->egressDelayB.reset(run->comparePadB.load(std::memory_order_relaxed), outFrames);
    int toneFrames = block ? std::max(block->blockFrames, 1) : 4096;
    for (int i = 0; i < QuantapDSPRun::kChromeSlots; i++) {
        ChromeSlot& s = run->slots[i];
        s.outL.assign((size_t)outFrames, 0);
        s.outR.assign((size_t)outFrames, 0);
        s.tone.assign((size_t)toneFrames * 2, 0);
        s.hold.assign((size_t)toneFrames * 2, 0);
        s.dry.assign((size_t)toneFrames * 2, 0);
        s.packed.assign((size_t)outFrames * 8, 0);
        prefault(s.outL.data(), s.outL.size() * sizeof(double));
        prefault(s.outR.data(), s.outR.size() * sizeof(double));
        prefault(s.tone.data(), s.tone.size() * sizeof(float));
        prefault(s.hold.data(), s.hold.size() * sizeof(float));
        prefault(s.dry.data(), s.dry.size() * sizeof(float));
        prefault(s.packed.data(), s.packed.size());
    }
    run->timing.reset();
    quantap_timing_bind(kTThDSP, &run->timing);
    run->running.store(1, std::memory_order_release);
    run->cancel.store(0, std::memory_order_release);
    run->started = 1;
    gKickRun.publish(run);
    gKickRing.store(ingressRing, std::memory_order_release);
    dspRunAttachTones(run);
    if (pthread_create(&run->thread, nullptr, runMain, run) != 0) {
        dspRunQuiesceKick(run);
        quantap_timing_unbind(kTThDSP, &run->timing);
        dspRunDetachTones(run);
        run->started = 0;
        run->running.store(0, std::memory_order_release);
    }
}

void quantap_dsp_run_request_stop(QuantapDSPRun* run) {
    if (run == nullptr) return;
    if (gKickRun.unpublish(run)) {
        gKickRing.store(nullptr, std::memory_order_seq_cst);
    }
    run->asleep.store(0, std::memory_order_release);
    run->cancel.store(1, std::memory_order_release);
    run->wake.signal();
}

void quantap_dsp_run_join(QuantapDSPRun* run) {
    if (run == nullptr || !run->started) return;
    pthread_join(run->thread, nullptr);
    run->started = 0;
    quantap_timing_unbind(kTThDSP, &run->timing);
    dspRunDetachTones(run);
}

void quantap_dsp_run_set_ingest(QuantapDSPRun* run, int on) {
    if (run == nullptr) return;
    run->ingest.store(on ? 1 : 0, std::memory_order_release);
    run->wake.signal();
}
void quantap_dsp_run_set_solo(QuantapDSPRun* run, int solo) {
    if (run != nullptr) run->solo.store(solo ? 1 : 0, std::memory_order_release);
}
void quantap_dsp_run_set_crossfeed(QuantapDSPRun* run, int code) {
    if (run != nullptr) run->crossfeed.store(quantap_crossfeed_code_clamp(code), std::memory_order_release);
}
void quantap_dsp_run_set_loudness(QuantapDSPRun* run, uint64_t code) {
    if (run != nullptr) run->loudness.store(quantap_loudness_code_clamp(code), std::memory_order_release);
}
void quantap_dsp_run_set_dither(QuantapDSPRun* run, int mode) {
    if (run != nullptr) run->dither.store(mode, std::memory_order_release);
}
void quantap_dsp_run_set_bits(QuantapDSPRun* run, int outputBits) {
    if (run != nullptr) run->outputBits.store(outputBits, std::memory_order_release);
}
void quantap_dsp_run_set_ceiling(QuantapDSPRun* run, double db) {
    if (run == nullptr) return;
    uint64_t bits = 0;
    memcpy(&bits, &db, sizeof(bits));
    run->ceilingBits.store(bits, std::memory_order_release);
    run->ceilingEpoch.fetch_add(1, std::memory_order_acq_rel);
}
void quantap_dsp_run_set_transport(QuantapDSPRun* run, int packedBytesPerFrame, int ceilingBytes) {
    if (run == nullptr) return;
    run->packedBpf.store(std::max(packedBytesPerFrame, 1), std::memory_order_release);
    run->packedCeiling.store(std::max(ceilingBytes, 0), std::memory_order_release);
}
void quantap_dsp_run_set_egress_lead(QuantapDSPRun* run, int frames) {
    if (run == nullptr) return;
    run->egressLeadFrames.store(std::max(frames, 0), std::memory_order_release);
    run->wake.signal();
}
void quantap_dsp_run_set_egress_gen(QuantapDSPRun* run, uint32_t gen) {
    if (run == nullptr) return;
    run->egressGen.store(gen, std::memory_order_release);
    run->wake.signal();
}
void quantap_dsp_run_set_chrome_wanted(QuantapDSPRun* run, int wanted) {
    if (run != nullptr) {
        run->chromeMask.store(wanted != 0 ? (uint32_t)quantapDSPChromeMaskAll : 0u, std::memory_order_release);
    }
}
void quantap_dsp_run_set_chrome_mask(QuantapDSPRun* run, uint32_t mask) {
    if (run != nullptr) run->chromeMask.store(mask, std::memory_order_release);
}

void quantap_dsp_run_request_reset(QuantapDSPRun* run) {
    if (run == nullptr) return;
    run->diagResetRequests.fetch_add(1, std::memory_order_relaxed);
    run->peakL.store(0, std::memory_order_relaxed);
    run->peakR.store(0, std::memory_order_relaxed);
    run->peakHeldL.store(0, std::memory_order_relaxed);
    run->peakHeldR.store(0, std::memory_order_relaxed);
    run->peakNoted.store(0, std::memory_order_relaxed);
    dspRunClearMeterWindows(run);
    run->reset.store(1, std::memory_order_release);
    run->wake.signal();
}
void quantap_dsp_run_set_ab(QuantapDSPRun* run, int hold, int hearCompare) {
    if (run == nullptr) return;
    run->abHold.store(hold ? 1 : 0, std::memory_order_release);
    run->hearCompare.store(hearCompare ? 1 : 0, std::memory_order_release);
    run->wake.signal();
}
void quantap_dsp_run_set_hold_dry(QuantapDSPRun* run, int dry) {
    if (run != nullptr) run->holdDry.store(dry ? 1 : 0, std::memory_order_release);
}
#if QUANTAP_TEST_HOOKS
void quantap_dsp_run_test_bind_ingress_kick(void* run, void* ring) {
    gKickRun.publish(static_cast<QuantapDSPRun*>(run));
    gKickRing.store(ring, std::memory_order_release);
}
void quantap_dsp_run_test_set_asleep(void* run, int asleep) {
    if (run != nullptr) static_cast<QuantapDSPRun*>(run)->asleep.store(asleep != 0 ? 1 : 0, std::memory_order_release);
}
int quantap_dsp_run_test_asleep(const void* run) {
    if (run == nullptr) return 0;
    return static_cast<const QuantapDSPRun*>(run)->asleep.load(std::memory_order_acquire) != 0 ? 1 : 0;
}
int quantap_dsp_run_test_wait_kick(void* run, long long ns) {
    if (run == nullptr) return 0;
    return static_cast<QuantapDSPRun*>(run)->wake.waitFor(ns) ? 1 : 0;
}
void quantap_word_delay_probe(const int32_t* in, int32_t* out, int blocks, int blockFrames, int delayFrames) {
    if (in == nullptr || out == nullptr || blocks <= 0 || blockFrames <= 0) return;
    WordDelay d;
    d.reset(delayFrames, blockFrames);
    for (int i = 0; i < blocks; i++) {
        size_t at = (size_t)i * (size_t)blockFrames * 2;
        d.push(in + at, blockFrames);
        d.read(out + at, blockFrames, delayFrames);
    }
}
void quantap_float_delay_probe(const float* in, float* out, int blocks, int blockFrames, int delayFrames) {
    if (in == nullptr || out == nullptr || blocks <= 0 || blockFrames <= 0) return;
    FloatDelay d;
    d.reset(delayFrames, blockFrames);
    for (int i = 0; i < blocks; i++) {
        size_t at = (size_t)i * (size_t)blockFrames * 2;
        d.push(in + at, blockFrames);
        d.read(out + at, blockFrames, delayFrames);
    }
}
void quantap_planar_double_delay_probe(
    const double* inL, const double* inR, double* outL, double* outR, int blocks, int blockFrames, int delayFrames) {
    if (inL == nullptr || inR == nullptr || outL == nullptr || outR == nullptr || blocks <= 0 || blockFrames <= 0) return;
    PlanarDoubleDelay d;
    d.reset(delayFrames, blockFrames);
    for (int i = 0; i < blocks; i++) {
        size_t at = (size_t)i * (size_t)blockFrames;
        d.push(inL + at, inR + at, blockFrames);
        d.read(outL + at, outR + at, blockFrames, delayFrames);
    }
}
#endif // QUANTAP_TEST_HOOKS
void quantap_dsp_run_take_peaks(QuantapDSPRun* run, float* peakL, float* peakR) {
    float l = 0, r = 0;
    if (run != nullptr) {
        float windowL = 0.0f;
        float windowR = 0.0f;
        if (dspRunMeterPop(run, &windowL, &windowR) != 0) {
            run->meterHoldL.store(windowL, std::memory_order_relaxed);
            run->meterHoldR.store(windowR, std::memory_order_relaxed);
            l = windowL;
            r = windowR;
        } else if (run->meterWindowsLive.load(std::memory_order_acquire) != 0) {
            l = run->meterHoldL.load(std::memory_order_relaxed);
            r = run->meterHoldR.load(std::memory_order_relaxed);
        } else {
            const int noted = run->peakNoted.exchange(0, std::memory_order_acq_rel);
            l = run->peakL.exchange(0, std::memory_order_acq_rel);
            r = run->peakR.exchange(0, std::memory_order_acq_rel);
            if (noted) {
                run->peakHeldL.store(l, std::memory_order_relaxed);
                run->peakHeldR.store(r, std::memory_order_relaxed);
            } else {
                l = run->peakHeldL.load(std::memory_order_relaxed);
                r = run->peakHeldR.load(std::memory_order_relaxed);
            }
        }
    }
    if (peakL != nullptr) *peakL = l;
    if (peakR != nullptr) *peakR = r;
}

void quantap_dsp_run_pipeline_diag(const QuantapDSPRun* run, QuantapDSPRunPipelineDiag* out) {
    QuantapDSPRunPipelineDiag z{};
    if (out == nullptr) {
        return;
    }
    *out = z;
    if (run == nullptr) {
        return;
    }
    out->blocks = run->diagBlocks.load(std::memory_order_relaxed);
    out->egressBytes = run->diagEgressBytes.load(std::memory_order_relaxed);
    out->egressGated = run->diagEgressGated.load(std::memory_order_relaxed);
    out->egressMiss = run->diagEgressMiss.load(std::memory_order_relaxed);
    out->ingressStarve = run->diagIngressStarve.load(std::memory_order_relaxed);
    out->resetDiscard = run->diagResetDiscard.load(std::memory_order_relaxed);
    out->ingestOff = run->diagIngestOff.load(std::memory_order_relaxed);
    out->resetRequests = run->diagResetRequests.load(std::memory_order_relaxed);
    out->ingestOffWipes = run->diagIngestOffWipes.load(std::memory_order_relaxed);
    out->tapFrames = run->tapFrames.load(std::memory_order_relaxed);
    out->ingestOn = run->ingest.load(std::memory_order_relaxed);
    out->packedBpf = run->packedBpf.load(std::memory_order_relaxed);
    out->egressLeadFrames = run->egressLeadFrames.load(std::memory_order_relaxed);
}

void dspRunNoteDisplay(QuantapDSPRun* run, const QuantapDSPChrome& src) QUANTAP_RT {
    if (run == nullptr) {
        return;
    }
    run->lastTonePeak.store(src.tonePeak, std::memory_order_relaxed);
    run->lastDeltaPeak.store(src.deltaPeak, std::memory_order_relaxed);
    run->lastLimitGain.store(src.limitGain, std::memory_order_relaxed);
    run->lastTapRate.store(src.tapRate, std::memory_order_relaxed);
    run->lastPipeRate.store(src.pipeRate, std::memory_order_relaxed);
    run->lastWidenNs.store(src.widenNs, std::memory_order_relaxed);
    run->lastPEQNs.store(src.peqNs, std::memory_order_relaxed);
    run->lastXfeedNs.store(src.xfeedNs, std::memory_order_relaxed);
    run->lastRenderNs.store(src.renderNs, std::memory_order_relaxed);
    run->lastLimitNs.store(src.limitNs, std::memory_order_relaxed);
    run->lastPackNs.store(src.packNs, std::memory_order_relaxed);
    run->lastTotalNs.store(src.totalNs, std::memory_order_relaxed);
    run->lastCompareFrames.store(src.compareFrames, std::memory_order_relaxed);
    run->lastLaneHold.store(src.laneHold, std::memory_order_relaxed);
    run->lastLaneCompare.store(src.laneCompare, std::memory_order_relaxed);
    run->lastCompareReady.store(src.compareReady, std::memory_order_relaxed);
    run->lastOutputBits.store(src.outputBits, std::memory_order_relaxed);
    int blockFrames = 0;
    if (run->block != nullptr) {
        blockFrames = run->block->blockFrames;
    }
    run->lastBlockFrames.store(blockFrames, std::memory_order_relaxed);
}

void quantap_dsp_run_copy_display(const QuantapDSPRun* run, QuantapDSPChrome* chrome) {
    if (chrome == nullptr) {
        return;
    }
    *chrome = {};
    if (run == nullptr) {
        return;
    }
    chrome->tonePeak = run->lastTonePeak.load(std::memory_order_relaxed);
    chrome->deltaPeak = run->lastDeltaPeak.load(std::memory_order_relaxed);
    chrome->limitGain = run->lastLimitGain.load(std::memory_order_relaxed);
    chrome->tapRate = run->lastTapRate.load(std::memory_order_relaxed);
    chrome->pipeRate = run->lastPipeRate.load(std::memory_order_relaxed);
    chrome->widenNs = run->lastWidenNs.load(std::memory_order_relaxed);
    chrome->peqNs = run->lastPEQNs.load(std::memory_order_relaxed);
    chrome->xfeedNs = run->lastXfeedNs.load(std::memory_order_relaxed);
    chrome->renderNs = run->lastRenderNs.load(std::memory_order_relaxed);
    chrome->limitNs = run->lastLimitNs.load(std::memory_order_relaxed);
    chrome->packNs = run->lastPackNs.load(std::memory_order_relaxed);
    chrome->totalNs = run->lastTotalNs.load(std::memory_order_relaxed);
    chrome->compareFrames = run->lastCompareFrames.load(std::memory_order_relaxed);
    chrome->laneHold = run->lastLaneHold.load(std::memory_order_relaxed);
    chrome->laneCompare = run->lastLaneCompare.load(std::memory_order_relaxed);
    chrome->compareReady = run->lastCompareReady.load(std::memory_order_relaxed);
    chrome->outputBits = run->lastOutputBits.load(std::memory_order_relaxed);
    chrome->outFrames = run->lastBlockFrames.load(std::memory_order_relaxed);
    chrome->tapFrames = run->tapFrames.load(std::memory_order_relaxed);
    chrome->peakL = run->peakL.load(std::memory_order_relaxed);
    chrome->peakR = run->peakR.load(std::memory_order_relaxed);
}

void quantap_dsp_widen(
    const float* src, double* left, double* right,
    int frames, int grid, float* scratch, int16_t* i16, int32_t* i32) {
    if (src == nullptr || left == nullptr || right == nullptr || frames <= 0) return;
    vDSP_Length n = (vDSP_Length)frames;
    if (grid == 1 && scratch != nullptr && i16 != nullptr) {
        float scale = quantap::pcm::kInt16FullScaleF, lo = -quantap::pcm::kInt16FullScaleF, hi = static_cast<float>(quantap::pcm::kInt16Max);
        double inv = quantap::pcm::kInt16Unit;
        vDSP_vsmul(src, 2, &scale, scratch, 1, n);
        vDSP_vclip(scratch, 1, &lo, &hi, scratch, 1, n);
        vDSP_vfixr16(scratch, 1, i16, 1, n);
        vDSP_vflt16D(i16, 1, left, 1, n);
        vDSP_vsmulD(left, 1, &inv, left, 1, n);
        vDSP_vsmul(src + 1, 2, &scale, scratch, 1, n);
        vDSP_vclip(scratch, 1, &lo, &hi, scratch, 1, n);
        vDSP_vfixr16(scratch, 1, i16, 1, n);
        vDSP_vflt16D(i16, 1, right, 1, n);
        vDSP_vsmulD(right, 1, &inv, right, 1, n);
        return;
    }
    if (grid == 2 && scratch != nullptr && i32 != nullptr) {
        float scale = quantap::pcm::kInt24FullScaleF, lo = -quantap::pcm::kInt24FullScaleF, hi = static_cast<float>(quantap::pcm::kInt24Max);
        double inv = quantap::pcm::kInt24Unit;
        vDSP_vsmul(src, 2, &scale, scratch, 1, n);
        vDSP_vclip(scratch, 1, &lo, &hi, scratch, 1, n);
        vDSP_vfixr32(scratch, 1, i32, 1, n);
        vDSP_vflt32D(i32, 1, left, 1, n);
        vDSP_vsmulD(left, 1, &inv, left, 1, n);
        vDSP_vsmul(src + 1, 2, &scale, scratch, 1, n);
        vDSP_vclip(scratch, 1, &lo, &hi, scratch, 1, n);
        vDSP_vfixr32(scratch, 1, i32, 1, n);
        vDSP_vflt32D(i32, 1, right, 1, n);
        vDSP_vsmulD(right, 1, &inv, right, 1, n);
        return;
    }
    vDSP_vspdp(src, 2, left, 1, n);
    vDSP_vspdp(src + 1, 2, right, 1, n);
}

static int crossfadeRounded(double seconds, double sampleRate) {
    double sr = sampleRate;
    if (1.0 > sr) sr = 1.0;
    double n = std::round(seconds * sr);
    if (!(n >= 1.0) || !std::isfinite(n)) return 1;
    if (n > static_cast<double>(INT32_MAX)) return INT32_MAX;
    return (int)n;
}

double quantap_tone_crossfade_seconds(void) { return kFadeSeconds; }
double quantap_tone_crossfade_ab_seconds(void) { return kABSeconds; }
double quantap_tone_crossfade_history_seconds(void) { return kHistSeconds; }
int quantap_tone_crossfade_min_history_frames(void) { return kMinHist; }

int quantap_tone_crossfade_frames(double sampleRate) {
    return crossfadeRounded(kFadeSeconds, sampleRate);
}

int quantap_tone_crossfade_history_frames(double sampleRate) {
    int n = crossfadeRounded(kHistSeconds, sampleRate);
    return n > kMinHist ? n : kMinHist;
}

int quantap_tone_crossfade_ab_frames(double sampleRate) {
    if (!std::isfinite(sampleRate) || !(sampleRate > 0.0)) return 1;
    double n = std::round(kABSeconds * sampleRate);
    if (!(n >= 1.0) || !std::isfinite(n)) return 1;
    if (n > static_cast<double>(INT32_MAX)) return INT32_MAX;
    return (int)n;
}

double quantap_tone_crossfade_weight(double t) {
    double x = t;
    if (!(x > 0.0)) x = 0.0;
    if (x > 1.0) x = 1.0;
    return 0.5 - 0.5 * std::cos(M_PI * x);
}

double quantap_dsp_mix_ab(
    double* wetL, double* wetR,
    const double* dryL, const double* dryR,
    int frames, double phase, double target, int rampFrames) {
    if (frames <= 0) return phase;
    double p = std::isfinite(phase) ? phase : target;
    if (p < 0) p = 0;
    if (p > 1) p = 1;
    double goal = target >= 0.5 ? 1.0 : 0.0;
    if (p == goal) {
        if (goal == 1) {
            memcpy(wetL, dryL, (size_t)frames * sizeof(double));
            memcpy(wetR, dryR, (size_t)frames * sizeof(double));
        }
        return p;
    }
    double step = 1.0 / (double)std::max(rampFrames, 1);
    int i = 0;
    double w[64];
    while (i < frames && p != goal) {
        const int n = std::min(64, frames - i);
        int k = 0;
        for (; k < n && p != goal; ++k) {
            p = goal > p ? std::min(goal, p + step) : std::max(goal, p - step);
            w[k] = quantap_tone_crossfade_weight(p);
        }
        quantap::mix::lerp(wetL + i, wetL + i, dryL + i, w, k);
        quantap::mix::lerp(wetR + i, wetR + i, dryR + i, w, k);
        i += k;
    }
    if (i < frames && goal == 1) {
        memcpy(wetL + i, dryL + i, (size_t)(frames - i) * sizeof(double));
        memcpy(wetR + i, dryR + i, (size_t)(frames - i) * sizeof(double));
    }
    return p;
}

int quantap_tone_sos_make_first_order(
    int kind, int enabled, double frequency, double sampleRate, QuantapToneSOSCoeff* out) {
    if (out == nullptr || enabled == 0) return 0;
    double fs = std::max(sampleRate, 1.0);
    double f0 = std::min(std::max(frequency, 10.0), fs * 0.45);
    double k = std::tan(M_PI * f0 / fs);
    if (!std::isfinite(k) || !(k > 0.0)) return 0;
    double a0 = 1.0 + k;
    if (kind == 4) {
        *out = {k / a0, k / a0, 0.0, (k - 1.0) / a0, 0.0};
        return 1;
    }
    if (kind == 3) {
        *out = {1.0 / a0, -1.0 / a0, 0.0, (k - 1.0) / a0, 0.0};
        return 1;
    }
    return 0;
}

double quantap_tone_fir_magnitude_db(
    const double* ir, int taps, double frequency, double sampleRate, double trimGain) {
    if (!(trimGain > 0.0)) return -120.0;
    if (ir == nullptr || taps <= 0 || !(sampleRate > 0.0) || !std::isfinite(frequency)) {
        return quantap::linToDb(std::max(trimGain, 1e-12));
    }
    // Reinsch's modified Goertzel recurrence avoids s1^2+s2^2-2*cos(w)*s1*s2
    // cancellation near DC (e.g. 20 Hz at 768 kHz) and near Nyquist.
    const double w = 2.0 * M_PI * frequency / sampleRate;
    const double cw = std::cos(w);
    const double sw = std::sin(w);
    double re = 0.0;
    double im = 0.0;
    if (cw > 0.0) {
        const double halfSin = std::sin(0.5 * w);
        const double lambda = 4.0 * halfSin * halfSin;
        double s = 0.0;
        double d = 0.0;
        for (int n = 0; n < taps; ++n) {
            d = ir[n] + d - lambda * s;
            s = s + d;
        }
        re = 0.5 * lambda * s + cw * d;
        im = sw * (s - d);
    } else {
        const double halfCos = std::cos(0.5 * w);
        const double lambda = 4.0 * halfCos * halfCos;
        double s = 0.0;
        double d = 0.0;
        for (int n = 0; n < taps; ++n) {
            d = ir[n] - d + lambda * s;
            s = d - s;
        }
        re = 0.5 * lambda * s - cw * d;
        im = sw * (d - s);
    }
    const double mag = std::hypot(re, im) * trimGain;
    return mag < 1e-12 ? -120.0 : quantap::linToDb(mag);
}

double quantap_tone_q_from_bandwidth_octaves(double bandwidthOctaves) {
    const double w = std::max(bandwidthOctaves, 1e-6);
    return 1.0 / (2.0 * std::sinh(std::log(2.0) / 2.0 * w));
}

double quantap_dsp_tone_q_min(void) { return 0.05; }

double quantap_dsp_tone_q_max(void) { return 40.0; }

double quantap_dsp_tone_band_min_hz(void) { return 10.0; }

double quantap_dsp_tone_band_gain_min_db(void) { return -24.0; }

double quantap_dsp_tone_band_gain_max_db(void) { return 24.0; }

double quantap_tone_audible_min_hz(void) { return 20.0; }

double quantap_tone_audible_max_hz(double sampleRate) {
    const double floorHz = quantap_tone_audible_min_hz();
    if (!(sampleRate > 0.0) || sampleRate != sampleRate) return floorHz;
    const double nyquist = sampleRate * 0.5;
    return nyquist < 20000.0 ? nyquist : 20000.0;
}

double quantap_dsp_tone_q_from_option_drag(double base, double dy) {
    const double minQ = quantap_dsp_tone_q_min();
    const double maxQ = quantap_dsp_tone_q_max();
    const double raised = base - dy / 120.0;
    const double aboveFloor = (minQ >= raised) ? minQ : raised;
    return (maxQ < aboveFloor) ? maxQ : aboveFloor;
}

void quantap_tone_design_classify(
    int32_t shaping,
    int32_t usesConvolution,
    int32_t irCount,
    int32_t sectionCount,
    double trimGain,
    QuantapToneDesignClass* out) {
    if (out == nullptr) return;
    out->bypass = 0;
    out->kind[0] = '\0';
    const int bypass = (shaping == 0 || (usesConvolution != 0 && irCount <= 0)) ? 1 : 0;
    out->bypass = bypass;
    if (bypass != 0) {
        std::snprintf(out->kind, sizeof(out->kind), "bypass");
        return;
    }
    if (usesConvolution != 0 && irCount > 0) {
        std::snprintf(out->kind, sizeof(out->kind), "convolution %d", int(irCount));
        return;
    }
    if (irCount > 0) {
        std::snprintf(out->kind, sizeof(out->kind), "graphic %d", int(irCount));
        return;
    }
    if (sectionCount <= 0) {
        const char* label = std::fabs(trimGain - 1.0) >= 1e-12 ? "trim" : "bypass";
        std::snprintf(out->kind, sizeof(out->kind), "%s", label);
        return;
    }
    std::snprintf(out->kind, sizeof(out->kind), "sos %d", int(sectionCount));
}

double quantap_tone_design_magnitude_db(
    int bypass,
    int usesConvolution,
    int usesGraphic,
    double frequency,
    double sampleRate,
    double trimGain,
    const double* ir,
    int nTaps,
    const double* graphicHz,
    const double* graphicDb,
    int graphicNodes,
    const QuantapToneSOSCoeff* sections,
    int nSections) {
    if (bypass != 0) return 0.0;
    if (usesConvolution != 0) {
        return quantap_tone_fir_magnitude_db(ir, nTaps, frequency, sampleRate, trimGain);
    }
    if (usesGraphic != 0) {
        const double db = quantap_tone_interp_db(graphicHz, graphicDb, graphicNodes, frequency);
        if (trimGain <= 0.0) return -120.0;
        return db + quantap::linToDb(trimGain);
    }
    double mag = trimGain;
    for (int i = 0; i < nSections; i++) {
        if (sections == nullptr) break;
        mag *= quantap_tone_sos_coeff_magnitude(&sections[i], frequency, sampleRate);
    }
    if (mag < 1e-12) return -120.0;
    return quantap::linToDb(mag);
}

int quantap_tone_magnitude_trace(
    int bypass,
    int usesConvolution,
    int usesGraphic,
    double sampleRate,
    double trimGain,
    const double* ir,
    int nTaps,
    const double* graphicHz,
    const double* graphicDb,
    int graphicNodes,
    const QuantapToneSOSCoeff* sections,
    int nSections,
    double minHz,
    double maxHz,
    int count,
    double* outHz,
    double* outDb,
    int outCap) {
    if (outHz == nullptr || outDb == nullptr || outCap <= 0) return 0;
    const int steps = std::max(count, 2);
    const int points = steps + 1;
    const int write = points < outCap ? points : outCap;
    const double loHz = std::max(minHz, 1.0);
    const double hiHz = std::max(maxHz, minHz + 1.0);
    const double lo = std::log10(loHz);
    const double hi = std::log10(hiHz);
    for (int i = 0; i < write; ++i) {
        const double t = static_cast<double>(i) / static_cast<double>(steps);
        const double frequency = std::pow(10.0, lo + t * (hi - lo));
        outHz[i] = frequency;
        outDb[i] = quantap_tone_design_magnitude_db(
            bypass, usesConvolution, usesGraphic, frequency, sampleRate, trimGain,
            ir, nTaps, graphicHz, graphicDb, graphicNodes, sections, nSections);
    }
    return write;
}

void quantap_tone_magnitude_peak(
    int bypass,
    int usesConvolution,
    int usesGraphic,
    double sampleRate,
    double trimGain,
    const double* ir,
    int nTaps,
    const double* graphicHz,
    const double* graphicDb,
    int graphicNodes,
    const QuantapToneSOSCoeff* sections,
    int nSections,
    double minHz,
    double maxHz,
    int count,
    double* outHz,
    double* outDb) {
    const int steps = std::max(count, 2);
    const double lo = std::max(minHz, 1.0);
    const double hi = std::max(maxHz, lo * 1.01);
    const double ratio = hi / lo;
    double bestHz = lo;
    double bestDb = -INFINITY;
    for (int i = 0; i <= steps; ++i) {
        const double u = static_cast<double>(i) / static_cast<double>(steps);
        const double frequency = lo * std::pow(ratio, u);
        const double db = quantap_tone_design_magnitude_db(
            bypass, usesConvolution, usesGraphic, frequency, sampleRate, trimGain,
            ir, nTaps, graphicHz, graphicDb, graphicNodes, sections, nSections);
        if (i == 0 || db > bestDb) {
            bestDb = db;
            bestHz = frequency;
        }
    }
    if (outHz != nullptr) *outHz = bestHz;
    if (outDb != nullptr) *outDb = bestDb;
}

int quantap_dsp_run_take_chrome(
    QuantapDSPRun* run, QuantapDSPChrome* chrome,
    double* outL, double* outR, int outCap,
    float* tone, int toneCap, float* hold, int holdCap,
    float* dry, int dryCap,
    uint8_t* packed, int packedCap) {
    if (run == nullptr || chrome == nullptr) return 0;
    const uint32_t r = run->chromeRead.load(std::memory_order_relaxed);
    const uint32_t w = run->chromeWrite.load(std::memory_order_acquire);
    if (r == w) return 0;
    ChromeSlot& s = run->slots[r % (uint32_t)QuantapDSPRun::kChromeSlots];
    int n = s.view.outFrames;
    int toneN = s.view.toneFrames * 2;
    int holdN = s.view.holdFrames * 2;
    int dryN = s.view.dryFrames * 2;
    int bytes = n * (s.view.outputBits >= 32 ? 8 : 6);
    if ((outL == nullptr && n > 0) || n > outCap || toneN > toneCap || holdN > holdCap || (dry != nullptr && dryN > dryCap) || bytes > packedCap) {
        run->chromeRead.store(r + 1, std::memory_order_release);
        return 0;
    }
    if (n > 0 && outL && outR) {
        std::memcpy(outL, s.outL.data(), (size_t)n * sizeof(double));
        std::memcpy(outR, s.outR.data(), (size_t)n * sizeof(double));
    }
    if (toneN > 0 && tone) std::memcpy(tone, s.tone.data(), (size_t)toneN * sizeof(float));
    if (holdN > 0 && hold) std::memcpy(hold, s.hold.data(), (size_t)holdN * sizeof(float));
    if (dryN > 0 && dry) std::memcpy(dry, s.dry.data(), (size_t)dryN * sizeof(float));
    if (bytes > 0 && packed) std::memcpy(packed, s.packed.data(), (size_t)bytes);
    *chrome = s.view;
    chrome->outL = outL;
    chrome->outR = outR;
    chrome->tone = tone;
    chrome->hold = hold;
    chrome->dry = dry;
    if (dry == nullptr) chrome->dryFrames = 0;
    chrome->packed = packed;
    run->chromeRead.store(r + 1, std::memory_order_release);
    return 1;
}

int quantap_dsp_run_peek_chrome(QuantapDSPRun* run, QuantapDSPChrome* chrome) {
    if (run == nullptr || chrome == nullptr) return 0;
    return dspChromeSlotPeek(run->chromeRead, run->chromeWrite, run->slots, chrome);
}

void quantap_dsp_run_pop_chrome(QuantapDSPRun* run) {
    if (run != nullptr) dspChromeSlotPop(run->chromeRead, run->chromeWrite);
}
