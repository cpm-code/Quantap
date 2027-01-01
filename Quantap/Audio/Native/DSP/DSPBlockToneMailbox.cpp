#include "DSPBlockInternal.hpp"
#include "DSPBlockXInternal.h"
#include "DSPBlockLane.hpp"
#include "QuantapPCMWord.hpp"

#include <memory>

static bool isStageCommand(uint32_t kind) {
    return kind == kToneCommandLoad || kind == kToneCommandSetPending ||
           kind == kToneCommandMoveRate || kind == kToneCommandSetScheduled;
}

// A newer stage command replaces the older one; a rate move or cold load it
// supersedes is kept in the kind so the run thread lands in the same state.
static void mergeMail(ToneMailbox& m, const ToneCommand& c) {
    if (c.kind == kToneCommandReset) {
        if (m.cmd.kind != 0)
            m.resetAfter = true;
        else
            m.resetBefore = true;
        return;
    }
    if (!isStageCommand(c.kind)) {
        auto dropped = std::unique_ptr<ToneStage>(c.stage);
        return;
    }
    m.resetBefore = m.resetBefore || m.resetAfter;
    m.resetAfter = false;
    const bool movesRate = m.cmd.kind == kToneCommandMoveRate || c.kind == kToneCommandMoveRate;
    uint32_t kind = c.kind;
    if (movesRate)
        kind = kToneCommandMoveRate;
    else if (m.cmd.kind == kToneCommandLoad)
        kind = kToneCommandLoad;
    ToneCommand next;
    next.kind = kind;
    next.stage = c.stage;
    next.sampleRate = c.kind == kToneCommandMoveRate ? c.sampleRate : m.cmd.sampleRate;
    next.boundaryByte = kind == kToneCommandSetScheduled ? c.boundaryByte : 0;
    auto replaced = std::unique_ptr<ToneStage>(m.cmd.stage);
    m.cmd = next;
}

void toneEQMailPost(QuantapToneEQ* eq, const ToneCommand& c) {
    uint32_t state = eq->mailState.load(std::memory_order_acquire);
    // The run thread holds Busy only for one small copy.
    for (;;) {
        if (state == QuantapToneEQ::kMailBusy) {
            state = eq->mailState.load(std::memory_order_acquire);
            continue;
        }
        if (eq->mailState.compare_exchange_weak(state, QuantapToneEQ::kMailBusy, std::memory_order_acq_rel)) break;
    }
    if (state == QuantapToneEQ::kMailEmpty) eq->mail = ToneMailbox{};
    mergeMail(eq->mail, c);
    eq->mailState.store(QuantapToneEQ::kMailFull, std::memory_order_release);
}

void dspRunNoteTimingRT(QuantapDSPRun* run, QuantapDSPBlock* b, QuantapDSPNanos* nanos, uint64_t totalNs, int64_t inFrames) QUANTAP_RT {
    if (run == nullptr || b == nullptr || nanos == nullptr) return;
    const uint64_t used = nanos->widen + nanos->peq + nanos->loudness + nanos->xfeed + nanos->render + nanos->limit + nanos->pack;
    nanos->abWrite = totalNs > used ? totalNs - used : 0;
    uint64_t periodNs = 0;
    if (b->sampleRate > 0) {
        periodNs = static_cast<uint64_t>(std::llround(1000000000.0 * (double)b->blockFrames / b->sampleRate));
    }
    const int peqDelay = b->tone ? std::max(0, toneEQCurrentGroupDelayRT(b->tone)) : 0;
    const double peqLatMs = (peqDelay > 0 && b->sampleRate > 0.0) ? (static_cast<double>(peqDelay) * 1000.0 / b->sampleRate) : 0.0;
    uint64_t stageNs[kTStCount] = {};
    stageNs[kTStLift] = nanos->widen;
    stageNs[kTStPEQ] = nanos->peq;
    stageNs[kTStLoudness] = nanos->loudness;
    stageNs[kTStCrossfeed] = nanos->xfeed;
    stageNs[kTStFIR] = nanos->render;
    stageNs[kTStLimiter] = nanos->limit;
    stageNs[kTStPack] = nanos->pack;
    stageNs[kTStABWrite] = nanos->abWrite;
    quantap_timing_dsp_note(
        &run->timing,
        quantap_now_ns(),
        periodNs,
        b->blockFrames,
        stageNs,
        inFrames,
        quantap_crossfeed_is_active(&b->xfeed),
        quantap_loudness_is_active(&b->loudness),
        peqLatMs);
}

static void dspRunPublishChromeRT(QuantapDSPRun* run, const QuantapDSPChrome& src) {
    dspRunNoteDisplay(run, src);
    const uint32_t mask = run->chromeMask.load(std::memory_order_acquire);
    if (mask == 0) return;
    const uint32_t w = run->chromeWrite.load(std::memory_order_relaxed);
    const uint32_t r = run->chromeRead.load(std::memory_order_acquire);
    if (w - r >= (uint32_t)QuantapDSPRun::kChromeSlots) return;
    ChromeSlot& s = run->slots[w % (uint32_t)QuantapDSPRun::kChromeSlots];
    int n = src.outFrames;
    if (n > (int)s.outL.size()) n = (int)s.outL.size();
    if (n > (int)s.outR.size()) n = (int)s.outR.size();
    const bool copyOut = (mask & (uint32_t)quantapDSPChromeMaskOut) != 0 && src.outL && src.outR && n > 0;
    if (copyOut) {
        memcpy(s.outL.data(), src.outL, (size_t)n * sizeof(double));
        memcpy(s.outR.data(), src.outR, (size_t)n * sizeof(double));
    }
    int toneFrames = 0;
    if ((mask & (uint32_t)quantapDSPChromeMaskTone) != 0 && src.tone) {
        toneFrames = src.toneFrames;
        int toneSamples = toneFrames * 2;
        if (toneSamples > (int)s.tone.size()) {
            toneSamples = (int)s.tone.size();
            toneFrames = toneSamples / 2;
        }
        if (toneSamples > 0) memcpy(s.tone.data(), src.tone, (size_t)toneSamples * sizeof(float));
    }
    int holdFrames = 0;
    if ((mask & (uint32_t)quantapDSPChromeMaskHold) != 0 && src.hold) {
        holdFrames = src.holdFrames;
        int holdSamples = holdFrames * 2;
        if (holdSamples > (int)s.hold.size()) {
            holdSamples = (int)s.hold.size();
            holdFrames = holdSamples / 2;
        }
        if (holdSamples > 0) memcpy(s.hold.data(), src.hold, (size_t)holdSamples * sizeof(float));
    }
    int dryFrames = 0;
    if ((mask & (uint32_t)quantapDSPChromeMaskDry) != 0 && src.dry) {
        dryFrames = std::min(src.dryFrames, (int)s.dry.size() / 2);
        if (dryFrames > 0) memcpy(s.dry.data(), src.dry, (size_t)dryFrames * 2 * sizeof(float));
    }
    int bytes = n * (src.outputBits >= 32 ? 8 : 6);
    if (bytes > (int)s.packed.size()) bytes = (int)s.packed.size();
    const bool copyPacked = (mask & (uint32_t)quantapDSPChromeMaskPacked) != 0 && src.packed && bytes > 0;
    if (copyPacked) memcpy(s.packed.data(), src.packed, (size_t)bytes);
    s.view = src;
    s.view.outFrames = n;
    s.view.toneFrames = toneFrames;
    s.view.holdFrames = holdFrames;
    s.view.dryFrames = dryFrames > 0 ? dryFrames : 0;
    s.view.outL = copyOut ? s.outL.data() : nullptr;
    s.view.outR = copyOut ? s.outR.data() : nullptr;
    s.view.tone = toneFrames > 0 ? s.tone.data() : nullptr;
    s.view.hold = holdFrames > 0 ? s.hold.data() : nullptr;
    s.view.dry = dryFrames > 0 ? s.dry.data() : nullptr;
    s.view.packed = copyPacked ? s.packed.data() : nullptr;
    run->chromeWrite.store(w + 1, std::memory_order_release);
}

void dspRunPublishBlockChromeRT(
    QuantapDSPRun* run,
    QuantapDSPBlock* b,
    const double* effAL,
    const double* effAR,
    const QuantapDSPNanos& nanos,
    float pL,
    float pR,
    float* tone,
    float* holdFloat,
    float* dryHold,
    uint8_t* packed,
    int frames,
    int container,
    int toneOn,
    int chromeOn,
    int meterTap,
    int lane,
    QuantapDSPBlock* cmp,
    int compareNeed,
    uint64_t totalNs) QUANTAP_RT {
    if (run == nullptr || b == nullptr) return;
    QuantapDSPChrome chrome{};
    chrome.outL = effAL != nullptr ? effAL : b->outL.data();
    chrome.outR = effAR != nullptr ? effAR : b->outR.data();
    chrome.outFrames = frames;
    chrome.tone = tone;
    chrome.toneFrames = b->blockFrames;
    chrome.hold = holdFloat;
    chrome.holdFrames = b->blockFrames;
    chrome.dry = dryHold;
    chrome.dryFrames = dryHold != nullptr ? b->blockFrames : 0;
    chrome.toneOn = toneOn;
    chrome.packed = packed;
    chrome.outputBits = container;
    chrome.peakL = pL;
    chrome.peakR = pR;
    float tonePeak = 0;
    if (chromeOn != 0 && meterTap && tone != nullptr) {
        vDSP_maxmgv(tone, 1, &tonePeak, (vDSP_Length)(b->blockFrames * 2));
    }
    chrome.tonePeak = tonePeak;
    const QuantapDSPBlock* heardBlock = (lane == quantapDSPLaneCompare && cmp != nullptr) ? cmp : b;
    chrome.deltaPeak = heardBlock->deltaPeak.load(std::memory_order_relaxed);
    chrome.limitGain = quantap_dsp_block_limiter_gain(heardBlock);
    chrome.outGainL = heardBlock != nullptr ? static_cast<float>(heardBlock->outGainL) : 1.0f;
    chrome.outGainR = heardBlock != nullptr ? static_cast<float>(heardBlock->outGainR) : 1.0f;
    chrome.outGainActive = (heardBlock != nullptr &&
                            (heardBlock->outGainRampLeft > 0 || heardBlock->outGainL != 1.0 || heardBlock->outGainR != 1.0))
                               ? 1
                               : 0;
    if (heardBlock->limiter != nullptr) {
        const auto* lim = static_cast<const QuantapDSPTruePeakLimiterState*>(heardBlock->limiter);
        chrome.limitTruePeakIn = quantap_dsp_true_peak_limiter_state_true_peak_in(lim);
        chrome.limitOversampling = quantap_dsp_true_peak_limiter_state_oversampling(lim);
        chrome.limitDetectionRate = quantap_dsp_true_peak_limiter_state_detection_rate(lim);
        chrome.limitDelaySamples = std::max(0, quantap_dsp_true_peak_limiter_state_look_ahead_tap_frames(lim));
    }
    chrome.loudnessActive = quantap_loudness_is_active(&heardBlock->loudness);
    chrome.peqDelaySamples = heardBlock->tone != nullptr ? std::max(0, toneEQCurrentGroupDelayRT(heardBlock->tone)) : 0;
    chrome.tapRate = b->sampleRate;
    chrome.pipeRate = b->sampleRate * b->multiplier;
    chrome.tapFrames = run->tapFrames.load(std::memory_order_relaxed);
    chrome.widenNs = nanos.widen;
    chrome.peqNs = nanos.peq;
    chrome.xfeedNs = nanos.xfeed;
    chrome.renderNs = nanos.render;
    chrome.limitNs = nanos.limit;
    chrome.packNs = nanos.pack;
    chrome.totalNs = totalNs;
    chrome.laneHold = lane == 2;
    chrome.laneCompare = lane == 1;
    chrome.compareFrames = run->compareFrames;
    chrome.compareReady = quantap_dsp_lane_compare_ready(cmp != nullptr ? 1 : 0, 1, run->compareFrames, compareNeed);
    dspRunPublishChromeRT(run, chrome);
}

static int laneStride(int bits) {
    return bits >= 32 ? 8 : 6;
}

static double laneIncomingWeight(int frame, int fadeFrames) {
    if (fadeFrames <= 0 || frame >= fadeFrames - 1) return 1;
    // Parenthesize `(kPi * (frame + 1)) / fadeFrames` to preserve exact raised-cosine rounding.
    constexpr double kPi = 0x1.921fb54442d18p+1;
    double arg = (kPi * (double)(frame + 1)) / (double)fadeFrames;
    double halfC = 0.5 * std::cos(arg);
    return 0.5 - halfC;
}

static int32_t laneReadWord(const uint8_t* p, int frame, int ch, int bits) {
    if (bits >= 32) {
        return quantap::pcm::loadNative(p + frame * 8 + ch * 4, 4);
    }
    return quantap::pcm::loadNative(p + frame * 6 + ch * 3, 3);
}

static void laneWriteWord(int32_t w, uint8_t* p, int frame, int ch, int bits) {
    if (bits >= 32) {
        quantap::pcm::storeBytes(p + frame * 8 + ch * 4, w, 4);
        return;
    }
    quantap::pcm::storeBytes(p + frame * 6 + ch * 3, w, 3);
}

static int32_t laneBlendWord(int32_t a, int32_t b, double w, int bits, LaneDither& dither, int channel) {
    if (a == b) return a;
    if (std::isnan(w) || w >= 1.0) return b;
    if (!(w > 0.0)) return a;
    double y = (double)a + w * ((double)b - (double)a);
    double nint = std::round(y);
    if (y != nint) {
        double lo = bits >= 32 ? quantap::pcm::kInt32MinD : quantap::pcm::kInt24MinD;
        double hi = bits >= 32 ? quantap::pcm::kInt32MaxD : quantap::pcm::kInt24MaxD;
        double r = std::round(y + dither.next(channel));
        if (r < lo) r = lo;
        if (r > hi) r = hi;
        return (int32_t)r;
    }
    return (int32_t)y;
}

static void blendLane(const uint8_t* outgoing, const uint8_t* incoming, int frames, int fadeFrames, int bits, LaneDither& dither, uint8_t* out) {
    int n = std::max(frames, 0);
    if (n <= 0) return;
    int fade = std::min(std::max(fadeFrames, 0), n);
    for (int i = 0; i < fade; i++) {
        double w = laneIncomingWeight(i, fadeFrames);
        for (int ch = 0; ch < 2; ch++) {
            int32_t a = laneReadWord(outgoing, i, ch, bits);
            int32_t b = laneReadWord(incoming, i, ch, bits);
            int32_t word = laneBlendWord(a, b, w, bits, dither, ch);
            laneWriteWord(word, out, i, ch, bits);
        }
    }
    int stride = laneStride(bits);
    if (fade < n && out != incoming) {
        memcpy(out + fade * stride, incoming + fade * stride, (size_t)(n - fade) * (size_t)stride);
    }
}

static LaneDither ditherFrom(const QuantapDSPLaneDither* src) {
    LaneDither d;
    d.state = src->state;
    d.prevL = src->prevL;
    d.prevR = src->prevR;
    return d;
}

static void ditherStore(QuantapDSPLaneDither* dst, const LaneDither& src) {
    dst->state = src.state;
    dst->prevL = src.prevL;
    dst->prevR = src.prevR;
}

int applyDSPLane(
    int* laneSlot, int* primedSlot, LaneDither& dither, int want,
    uint8_t* live, const uint8_t* compare, const uint8_t* hold,
    int frames, int fadeFrames, int bits, int* action) {
    int from = laneSlot ? *laneSlot : 0;
    int primed = primedSlot ? *primedSlot : 0;
    const uint8_t* incoming = nullptr;
    if (want == quantapDSPLaneCompare)
        incoming = compare;
    else if (want == quantapDSPLaneHold)
        incoming = hold;
    else
        incoming = live;
    if (incoming == nullptr) {
        if (laneSlot) *laneSlot = quantapDSPLaneLive;
        if (primedSlot) *primedSlot = 1;
        if (action) *action = (from == quantapDSPLaneLive && primed) ? quantapDSPLaneNone : quantapDSPLaneSnap;
        return quantapDSPLaneLive;
    }
    if (laneSlot) *laneSlot = want;
    if (primedSlot) *primedSlot = 1;
    int bytes = frames * laneStride(bits);
    if (from == want && primed) {
        if (want != quantapDSPLaneLive && bytes > 0) memcpy(live, incoming, (size_t)bytes);
        if (action) *action = quantapDSPLaneNone;
        return want;
    }
    const uint8_t* outgoing = live;
    if (from == quantapDSPLaneCompare)
        outgoing = compare;
    else if (from == quantapDSPLaneHold)
        outgoing = hold;
    if (!primed || outgoing == nullptr || fadeFrames <= 0) {
        if (want != quantapDSPLaneLive && bytes > 0) memcpy(live, incoming, (size_t)bytes);
        if (action) *action = quantapDSPLaneSnap;
        return want;
    }
    blendLane(outgoing, incoming, frames, fadeFrames, bits, dither, live);
    if (action) *action = quantapDSPLaneFade;
    return want;
}

extern "C" uint32_t quantap_dsp_lane_dither_seed(void) {
    return QUANTAP_DSP_LANE_DITHER_SEED;
}

extern "C" void quantap_dsp_lane_dither_init(QuantapDSPLaneDither* dither, uint32_t seed) {
    if (dither == nullptr) return;
    dither->state = seed;
    dither->prevL = 0;
    dither->prevR = 0;
}

extern "C" int quantap_dsp_lane_want(int abHold, int compareReady) {
    if (abHold) return quantapDSPLaneHold;
    if (compareReady) return quantapDSPLaneCompare;
    return quantapDSPLaneLive;
}

extern "C" int quantap_dsp_lane_compare_ready(int hasCompare, int hearCompare, uint64_t compareFrames, int compareNeed) {
    if (!hasCompare || !hearCompare) return 0;
    uint64_t need = (uint64_t)std::max(compareNeed, 0);
    return compareFrames >= need ? 1 : 0;
}

extern "C" int quantap_dsp_lane_fade_frames(double pipeRate, int outFrames) {
    int pipeRateFrames = roundedFrames(kABSeconds, pipeRate);
    return std::min(outFrames, std::max(pipeRateFrames, 1));
}

extern "C" int quantap_dsp_lane_stride(int bits) {
    return laneStride(bits);
}

extern "C" double quantap_dsp_lane_incoming_weight(int frame, int fadeFrames) {
    return laneIncomingWeight(frame, fadeFrames);
}

extern "C" int32_t quantap_dsp_lane_read_word(const uint8_t* words, int frame, int channel, int bits) {
    return laneReadWord(words, frame, channel, bits);
}

extern "C" int32_t quantap_dsp_lane_blend_word(
    int32_t outgoing, int32_t incoming, double weight, int bits,
    QuantapDSPLaneDither* dither, int channel) {
    if (dither == nullptr) return outgoing;
    LaneDither d = ditherFrom(dither);
    int32_t word = laneBlendWord(outgoing, incoming, weight, bits, d, channel);
    ditherStore(dither, d);
    return word;
}

extern "C" void quantap_dsp_lane_blend(
    const uint8_t* outgoing, const uint8_t* incoming, int frames, int fadeFrames, int bits,
    QuantapDSPLaneDither* dither, uint8_t* out) {
    if (dither == nullptr) return;
    int n = std::max(frames, 0);
    int fade = std::min(std::max(fadeFrames, 0), n);
    if (n > 0 && out == nullptr) return;
    if (fade > 0 && (outgoing == nullptr || incoming == nullptr)) return;
    if (fade < n && incoming == nullptr) return;
    LaneDither d = ditherFrom(dither);
    blendLane(outgoing, incoming, frames, fadeFrames, bits, d, out);
    ditherStore(dither, d);
}

extern "C" void quantap_dsp_lane_clear(int* lane, int* primed) {
    if (lane) *lane = quantapDSPLaneLive;
    if (primed) *primed = 0;
}

extern "C" int quantap_dsp_lane_apply(
    int* lane, int* primed, QuantapDSPLaneDither* dither, int want,
    uint8_t* live, const uint8_t* compare, const uint8_t* hold,
    int frames, int fadeFrames, int bits, int* action) {
    if (lane == nullptr || primed == nullptr || dither == nullptr) return quantapDSPLaneLive;
    LaneDither d = ditherFrom(dither);
    int got = applyDSPLane(lane, primed, d, want, live, compare, hold, frames, fadeFrames, bits, action);
    ditherStore(dither, d);
    return got;
}

void quantap_dsp_run_retain(QuantapDSPRun* run) {
    if (run == nullptr) return;
    run->readers.fetch_add(1, std::memory_order_acq_rel);
}

void quantap_dsp_run_release(QuantapDSPRun* run) {
    if (run == nullptr) return;
    if (run->readers.fetch_sub(1, std::memory_order_seq_cst) - 1 == 0 &&
        run->readerWaiters.load(std::memory_order_seq_cst) > 0) {
        std::lock_guard<std::mutex> lock(run->readerMutex);
        run->readerCv.notify_all();
    }
}

void quantap_dsp_run_wait_readers(QuantapDSPRun* run) {
    if (run == nullptr) return;
    run->readerWaiters.fetch_add(1, std::memory_order_seq_cst);
    {
        std::unique_lock<std::mutex> lock(run->readerMutex);
        run->readerCv.wait(lock, [&] { return run->readers.load(std::memory_order_acquire) == 0; });
    }
    run->readerWaiters.fetch_sub(1, std::memory_order_release);
}

template <typename Delay>
static bool takeDelay(RTMailbox<Delay>& box, Delay& live, bool didReset) QUANTAP_RT {
    Delay* staged = box.take();
    if (staged == nullptr) return false;
    live.swapFrom(*staged);
    if (didReset) live.clear();
    box.retire(staged);
    return true;
}

static void serviceCompareTone(QuantapDSPRun* run, const QuantapDSPBlock* b) QUANTAP_RT {
    if (run->compare.load(std::memory_order_acquire) == nullptr) return;
    // Hold `compareBusy` (`seq_cst` Dekker pair) so `set_compare` cannot detach `cmp->tone` mid-service.
    run->compareBusy.store(1, std::memory_order_seq_cst);
    QuantapDSPBlock* cmp = run->compare.load(std::memory_order_seq_cst);
    if (cmp != nullptr && cmp->tone != nullptr && (b == nullptr || cmp->tone != b->tone)) toneEQServiceRT(cmp->tone);
    dspRunCompareDone(run);
}

void dspRunApplyHandoffsRT(QuantapDSPRun* run, QuantapDSPBlock* b, bool didReset) QUANTAP_RT {
    takeDelay(run->tapDelayBox, run->tapDelay, didReset);
    takeDelay(run->dryDelayBox, run->dryDelay, didReset);
    takeDelay(run->dryWordsDelayBox, run->dryWordsDelay, didReset);
    if (takeDelay(run->egressDelayABox, run->egressDelayA, didReset) || didReset) {
        run->egressDelayAFill = 0;
    }
    takeDelay(run->egressDelayBBox, run->egressDelayB, didReset);
    if (b != nullptr && b->tone != nullptr) toneEQServiceRT(b->tone);
    serviceCompareTone(run, b);
    if (b == nullptr) return;
    if (run->heldRate == nullptr) run->heldRate = run->rateBox.take();
    RateBundle* rb = run->heldRate;
    if (rb == nullptr) return;
    QuantapToneEQ* eq = b->tone;
    // Defer the rate bundle until `eq->retired` has capacity for atomic stage retirement.
    if (rb->tone != nullptr && eq != nullptr && eq->retired.freeSlots() < QuantapToneEQ::kRetireReserve) return;
    dspBlockApplyRateRT(b, rb->rate, rb->xo, RateBundle::kCrossoverTaps, rb->explicitCrossover);
    if (rb->tone != nullptr && eq != nullptr && toneEQMoveRateRT(eq, rb->rate, rb->tone.get())) {
        // The tone EQ owns the stage now.
        ToneStage* moved = rb->tone.release();
        (void)moved;
    }
    if (run->compare.load(std::memory_order_acquire) != nullptr) {
        run->compareBusy.store(1, std::memory_order_seq_cst);
        QuantapDSPBlock* cmp = run->compare.load(std::memory_order_seq_cst);
        if (cmp != nullptr && cmp != b) {
            dspBlockApplyRateRT(cmp, rb->rate, rb->xo, RateBundle::kCrossoverTaps, rb->explicitCrossover);
        }
        dspRunCompareDone(run);
    }
    run->heldRate = nullptr;
    run->rateBox.retire(rb);
}

void dspRunAttachTones(QuantapDSPRun* run) {
    QuantapDSPBlock* b = run->block;
    run->attachedTone = b != nullptr ? b->tone : nullptr;
    toneEQAttach(run->attachedTone);
    QuantapDSPBlock* cmp = run->compare.load(std::memory_order_seq_cst);
    if (cmp != nullptr) toneEQAttach(cmp->tone);
}

void dspRunDetachTones(QuantapDSPRun* run) {
    toneEQDetach(run->attachedTone);
    run->attachedTone = nullptr;
    QuantapDSPBlock* cmp = run->compare.load(std::memory_order_seq_cst);
    if (cmp != nullptr) toneEQDetach(cmp->tone);
    auto held = std::unique_ptr<RateBundle>(run->heldRate);
    run->heldRate = nullptr;
    if (held != nullptr && !run->rateBox.hasPending()) run->rateBox.post(held.release());
    run->rateBox.collect();
    run->tapDelayBox.collect();
    run->dryDelayBox.collect();
    run->dryWordsDelayBox.collect();
    run->egressDelayABox.collect();
    run->egressDelayBBox.collect();
}

void quantap_dsp_run_publish_rate(QuantapDSPRun* run, double rate, const double* xoTaps, int xoTapCount, const QuantapToneBlob* tone) {
    if (run == nullptr) return;
    auto rb = std::make_unique<RateBundle>();
    rb->rate = rate;
    double sr = rate > 1 ? rate : 1;
    if (xoTaps != nullptr && xoTapCount == RateBundle::kCrossoverTaps) {
        memcpy(rb->xo, xoTaps, sizeof(rb->xo));
        rb->explicitCrossover = true;
    } else {
        quantap_crossover_design(rb->xo, RateBundle::kCrossoverTaps, sr, 5000.0);
    }
    QuantapDSPBlock* b = run->block;
    if (tone != nullptr) {
        int blockFrames = b != nullptr ? std::max(b->blockFrames, 1) : 4096;
        bool wantFFT = b == nullptr || b->tone == nullptr || b->tone->wantFFT;
        rb->tone.reset(toneStageBuild(*tone, wantFFT, blockFrames));
        if (b != nullptr) toneEQNoteRateBundle(b->tone, sr, rb->tone.get());
    }
    run->rateBox.post(rb.release());
    run->wake.signal();
}

void quantap_dsp_run_set_compare_aligned(
    QuantapDSPRun* run, QuantapDSPBlock* compare, int padAOut, int padBOut, int needTapFrames, int toneBypass) {
    if (run == nullptr) return;
    const int padA = std::max(padAOut, 0);
    const int padB = std::max(padBOut, 0);
    const int outFrames = run->block != nullptr ? std::max(run->block->outFrames, 1) : 65536;
    const bool started = run->started != 0;
    if (!started) {
        if (padA > 0)
            run->egressDelayA.reset(padA, outFrames);
        else
            run->egressDelayA.clear();
        if (padB > 0)
            run->egressDelayB.reset(padB, outFrames);
        else
            run->egressDelayB.clear();
    } else {
        if (padA > 0 && padA != run->comparePadA.load(std::memory_order_relaxed)) {
            auto stagedA = std::make_unique<PlanarDoubleDelay>();
            stagedA->reset(padA, outFrames);
            run->egressDelayABox.post(stagedA.release());
        }
        if (padB > 0) {
            auto stagedB = std::make_unique<PlanarDoubleDelay>();
            stagedB->reset(padB, outFrames);
            run->egressDelayBBox.post(stagedB.release());
        }
    }
    run->comparePadA.store(padA, std::memory_order_release);
    run->comparePadB.store(padB, std::memory_order_release);
    run->compareNeed.store(std::max(needTapFrames, 0), std::memory_order_release);
    run->compareBypass.store(toneBypass ? 1 : 0, std::memory_order_release);
    if (started && compare != nullptr) toneEQAttach(compare->tone);
    QuantapDSPBlock* prev = run->compare.exchange(compare, std::memory_order_seq_cst);
    run->compareEpoch.fetch_add(1, std::memory_order_seq_cst);
    if (started) run->wake.signal();
    if (prev != nullptr && prev != compare && started) {
        run->compareWaiters.fetch_add(1, std::memory_order_seq_cst);
        while (run->compareBusy.load(std::memory_order_seq_cst) != 0) {
            // Bounded wait catches any signal that raced `compareWaiters`.
            (void)run->compareIdle.waitFor(1000000LL);
        }
        run->compareWaiters.fetch_sub(1, std::memory_order_seq_cst);
    }
    if (started && prev != nullptr) toneEQDetach(prev->tone);
}

void quantap_dsp_run_set_compare(QuantapDSPRun* run, QuantapDSPBlock* compare, int padB, int needTapFrames, int toneBypass) {
    if (run == nullptr) return;
    const int mult = run->block != nullptr ? std::max(run->block->multiplier, 1) : 1;
    quantap_dsp_run_set_compare_aligned(run, compare, 0, std::max(padB, 0) * mult, needTapFrames, toneBypass);
}

void quantap_dsp_run_set_compare_gain(QuantapDSPRun* run, double gainB) {
    if (run == nullptr) return;
    const double safe = std::isfinite(gainB) && gainB >= 0.0 ? gainB : 1.0;
    run->compareGainB.store(safe, std::memory_order_release);
}

void quantap_dsp_run_set_compare_crossfeed(QuantapDSPRun* run, int code) {
    if (run == nullptr) return;
    run->compareCrossfeed.store(code < 0 ? -1 : quantap_crossfeed_code_clamp(code), std::memory_order_release);
}

void quantap_dsp_run_set_hold_delay(QuantapDSPRun* run, int delayFrames) {
    if (run == nullptr) return;
    int delay = std::max(delayFrames, 0);
    run->holdDelay.store(delay, std::memory_order_release);
    int block = run->block != nullptr ? run->block->blockFrames : 4096;
    if (!run->started) {
        run->tapDelay.reset(delay, block);
        run->dryDelay.reset(delay, block);
        run->dryWordsDelay.reset(delay, block);
        return;
    }
    auto staged = std::make_unique<FloatDelay>();
    staged->reset(delay, block);
    auto stagedDry = std::make_unique<FloatDelay>();
    stagedDry->reset(delay, block);
    auto stagedDryWords = std::make_unique<WordDelay>();
    stagedDryWords->reset(delay, block);
    run->tapDelayBox.post(staged.release());
    run->dryDelayBox.post(stagedDry.release());
    run->dryWordsDelayBox.post(stagedDryWords.release());
    run->wake.signal();
}

void dspRunPublishCompareChromeRT(
    QuantapDSPRun* run,
    const QuantapDSPBlock* cmp,
    const double* outL,
    const double* outR,
    double gainB) QUANTAP_RT {
    const uint32_t w = run->compareWrite.load(std::memory_order_relaxed);
    const uint32_t r = run->compareRead.load(std::memory_order_acquire);
    if (w - r >= (uint32_t)QuantapDSPRun::kChromeSlots) return;
    ChromeSlot& s = run->compareSlots[w % (uint32_t)QuantapDSPRun::kChromeSlots];
    const int n = std::min({cmp->outFrames, (int)s.outL.size(), (int)s.outR.size()});
    const double* srcL = outL != nullptr ? outL : cmp->outL.data();
    const double* srcR = outR != nullptr ? outR : cmp->outR.data();
    if (n > 0) {
        std::memcpy(s.outL.data(), srcL, (size_t)n * sizeof(double));
        std::memcpy(s.outR.data(), srcR, (size_t)n * sizeof(double));
        if (gainB != 1.0) {
            vDSP_vsmulD(s.outL.data(), 1, &gainB, s.outL.data(), 1, (vDSP_Length)n);
            vDSP_vsmulD(s.outR.data(), 1, &gainB, s.outR.data(), 1, (vDSP_Length)n);
        }
    }
    s.view.outFrames = std::max(n, 0);
    s.view.outL = n > 0 ? s.outL.data() : nullptr;
    s.view.outR = n > 0 ? s.outR.data() : nullptr;
    s.view.pipeRate = cmp->sampleRate * cmp->multiplier;
    // Same moment as lane A's chrome (counted after this block).
    s.view.tapFrames = run->tapFrames.load(std::memory_order_relaxed) + (uint64_t)cmp->blockFrames;
    run->compareWrite.store(w + 1, std::memory_order_release);
}

int quantap_dsp_run_peek_compare_chrome(QuantapDSPRun* run, QuantapDSPChrome* chrome) {
    if (run == nullptr || chrome == nullptr) return 0;
    return dspChromeSlotPeek(run->compareRead, run->compareWrite, run->compareSlots, chrome);
}

void quantap_dsp_run_pop_compare_chrome(QuantapDSPRun* run) {
    if (run != nullptr) dspChromeSlotPop(run->compareRead, run->compareWrite);
}

void quantap_dsp_run_set_compare_chrome(QuantapDSPRun* run, int on) {
    if (run == nullptr) return;
    // Pre-allocated in quantap_dsp_run_start; never reallocate while Quantap.DSP is live.
    if (!run->started && on && run->block != nullptr && run->block->outFrames > 0) {
        const size_t frames = (size_t)run->block->outFrames;
        for (ChromeSlot& s : run->compareSlots) {
            if (s.outL.size() != frames) {
                s.outL.assign(frames, 0.0);
                s.outR.assign(frames, 0.0);
            }
        }
    }
    run->compareChromeOn.store(on && !run->compareSlots[0].outL.empty() ? 1 : 0, std::memory_order_release);
}

int quantap_dsp_run_take_compare_chrome(
    QuantapDSPRun* run, QuantapDSPChrome* chrome, double* outL, double* outR, int outCap) {
    if (run == nullptr || chrome == nullptr || outL == nullptr || outR == nullptr) return 0;
    const uint32_t r = run->compareRead.load(std::memory_order_relaxed);
    const uint32_t w = run->compareWrite.load(std::memory_order_acquire);
    if (r == w) return 0;
    ChromeSlot& s = run->compareSlots[r % (uint32_t)QuantapDSPRun::kChromeSlots];
    const int n = s.view.outFrames;
    if (n > outCap) {
        return 0;
    }
    if (n > 0) {
        std::memcpy(outL, s.outL.data(), (size_t)n * sizeof(double));
        std::memcpy(outR, s.outR.data(), (size_t)n * sizeof(double));
    }
    *chrome = s.view;
    chrome->outL = outL;
    chrome->outR = outR;
    run->compareRead.store(r + 1, std::memory_order_release);
    return 1;
}
