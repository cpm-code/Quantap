#include "DSPBlockInternal.hpp"
#include "DSPBlockXInternal.h"
#include "QuantapStereoMix.hpp"
#include "UpsamplerDSP.h"

#include <memory>

static QuantapToneBlob emptyBlob() {
    QuantapToneBlob b{};
    b.trimGain = 1;
    b.bypass = 1;
    b.kind = "bypass";
    return b;
}

void toneEQAdoptBlockFrames(QuantapToneEQ* eq, int blockFrames) {
    if (eq == nullptr) {
        return;
    }
    const int frames = std::max(blockFrames, 1);
    if (eq->blockHint == frames && eq->fadeL != nullptr && eq->fadeR != nullptr) {
        return;
    }
    eq->fadeSlab = std::make_unique<double[]>(static_cast<size_t>(frames) * 2);
    eq->fadeL = eq->fadeSlab.get();
    eq->fadeR = eq->fadeSlab.get() + frames;
    eq->blockHint = frames;
}

static int computeToneStageGroupDelay(const ToneStage* stage) {
    if (stage == nullptr || stage->bypass || stage->ir.empty()) return 0;
    return static_cast<int>(quantap_dsp_peak_index(stage->ir.data(), static_cast<long>(stage->ir.size())));
}

ToneStage* toneStageBuild(const QuantapToneBlob& blob, bool wantFFT, int blockHint) {
    quantap_dsp_tone_eq_sos_prepare();
    quantap_dsp_tone_eq_graphic_prepare();
    auto stage = std::make_unique<ToneStage>();
    stage->wantFFT = wantFFT;
    stage->reservePlayCaps(blockHint);
    stage->load(blob, blockHint);
    stage->groupDelayFrames = computeToneStageGroupDelay(stage.get());
    return stage.release();
}

static const ToneStage* statusTarget(const QuantapToneEQ* eq) QUANTAP_RT {
    if (eq->pending != nullptr) return eq->pending;
    if (eq->warming != nullptr) return eq->warming;
    if (eq->incoming != nullptr) return eq->incoming;
    return eq->current;
}

static void fillStatus(const QuantapToneEQ* eq, QuantapToneStatus* out) QUANTAP_RT {
    memset(out, 0, sizeof(*out));
    out->hasPending = (eq->pending != nullptr || eq->warming != nullptr || eq->scheduledCount > 0) ? 1 : 0;
    out->crossfading = eq->incoming != nullptr ? 1 : 0;
    out->warm = eq->warm ? 1 : 0;
    out->crossfadeCount = eq->crossfadeCount;
    out->sampleRate = eq->sampleRate;
    const ToneStage* target = (eq->incoming != nullptr && eq->current != nullptr) ? eq->current : statusTarget(eq);
    if (target == nullptr) return;
    out->graphicFFT = target->graphicIsFFT();
    memcpy(out->kind, target->kind, sizeof(out->kind) - 1);
    out->kind[sizeof(out->kind) - 1] = 0;
}

static void publishStatus(QuantapToneEQ* eq) QUANTAP_RT {
    QuantapToneStatus st;
    fillStatus(eq, &st);
    eq->status.write(st);
}

static void retireScheduled(QuantapToneEQ* eq) QUANTAP_RT {
    while (eq->scheduledCount > 0) {
        eq->retire(eq->popScheduled());
    }
}

static void retireLive(QuantapToneEQ* eq) QUANTAP_RT {
    eq->retire(eq->current);
    eq->retire(eq->incoming);
    eq->retire(eq->pending);
    eq->retire(eq->warming);
    eq->current = nullptr;
    eq->incoming = nullptr;
    eq->pending = nullptr;
    eq->warming = nullptr;
}

static void applyReset(QuantapToneEQ* eq) QUANTAP_RT {
    if (eq->incoming != nullptr) {
        eq->retire(eq->current);
        eq->current = eq->incoming;
        eq->incoming = nullptr;
    }
    if (eq->warming != nullptr) {
        eq->retire(eq->current);
        eq->current = eq->warming;
        eq->warming = nullptr;
    }
    if (eq->pending != nullptr) {
        eq->retire(eq->current);
        eq->current = eq->pending;
        eq->current->wantFFT = eq->wantFFT;
        eq->pending = nullptr;
    }
    while (eq->scheduledCount > 0) {
        ToneStage* next = eq->popScheduled();
        eq->retire(eq->current);
        eq->current = next;
        if (eq->current != nullptr) eq->current->wantFFT = eq->wantFFT;
    }
    if (eq->current != nullptr) eq->current->zeroState(eq->blockHint);
    eq->historyWrite = 0;
    eq->historyFill = 0;
    eq->historyTotal = 0;
    eq->warm = false;
}

static void applyCommand(QuantapToneEQ* eq, const ToneCommand& c) QUANTAP_RT {
    switch (c.kind) {
    case kToneCommandLoad:
        retireScheduled(eq);
        retireLive(eq);
        eq->current = c.stage;
        eq->warm = false;
        break;
    case kToneCommandSetPending:
        retireScheduled(eq);
        if (!eq->warm) {
            retireLive(eq);
            eq->current = c.stage;
        } else {
            eq->retire(eq->pending);
            eq->pending = c.stage;
        }
        break;
    case kToneCommandSetScheduled:
        eq->pushScheduled(c.stage, c.boundaryByte);
        break;
    case kToneCommandMoveRate:
        retireScheduled(eq);
        eq->sampleRate = c.sampleRate;
        retireLive(eq);
        eq->current = c.stage;
        eq->warm = false;
        eq->restartHistory();
        break;
    case kToneCommandReset:
        applyReset(eq);
        break;
    default:
        eq->retire(c.stage);
        break;
    }
}

static void takeMail(QuantapToneEQ* eq) QUANTAP_RT {
    if (eq->retired.freeSlots() < 2 * QuantapToneEQ::kRetireReserve) return;
    uint32_t full = QuantapToneEQ::kMailFull;
    if (!eq->mailState.compare_exchange_strong(full, QuantapToneEQ::kMailBusy, std::memory_order_acq_rel)) return;
    const ToneMailbox m = eq->mail;
    eq->mailState.store(QuantapToneEQ::kMailEmpty, std::memory_order_release);
    if (m.resetBefore) applyReset(eq);
    if (m.cmd.kind != 0) applyCommand(eq, m.cmd);
    if (m.resetAfter) applyReset(eq);
}

static bool drainCommands(QuantapToneEQ* eq) QUANTAP_RT {
    // RT-BOUND: at most kCommandSlots commands are queued.
    bool drained = false;
    for (size_t i = 0; i < QuantapToneEQ::kCommandSlots; ++i) {
        if (eq->retired.freeSlots() < QuantapToneEQ::kRetireReserve) return drained;
        ToneCommand c;
        if (!eq->commands.pop(c)) {
            if (eq->mailState.load(std::memory_order_acquire) != QuantapToneEQ::kMailEmpty) {
                takeMail(eq);
                drained = true;
            }
            return drained;
        }
        applyCommand(eq, c);
        drained = true;
    }
    return drained;
}

void toneEQServiceRT(QuantapToneEQ* eq) QUANTAP_RT {
    if (eq == nullptr) return;
    if (eq->commands.size() == 0 && eq->mailState.load(std::memory_order_acquire) == QuantapToneEQ::kMailEmpty) return;
    drainCommands(eq);
    publishStatus(eq);
}

void toneEQResetRT(QuantapToneEQ* eq) QUANTAP_RT {
    if (eq == nullptr) return;
    drainCommands(eq);
    applyReset(eq);
    publishStatus(eq);
}

bool toneEQMoveRateRT(QuantapToneEQ* eq, double sampleRate, ToneStage* stage) QUANTAP_RT {
    if (eq == nullptr || stage == nullptr) return true;
    if (eq->retired.freeSlots() < QuantapToneEQ::kRetireReserve) return false;
    ToneCommand c;
    c.kind = kToneCommandMoveRate;
    c.stage = stage;
    c.sampleRate = sampleRate > 1 ? sampleRate : 1;
    applyCommand(eq, c);
    publishStatus(eq);
    return true;
}

static bool sameFilterTopologyRT(const ToneStage* a, const ToneStage* b) QUANTAP_RT {
    if (a == nullptr || b == nullptr) return false;
    if (a->nSections != b->nSections) return false;
    if (a->bypass != b->bypass && (a->nSections > 0 || !a->ir.empty())) return false;
    if (a->coeffs.size() != b->coeffs.size()) return false;
    if (a->ir.size() != b->ir.size()) return false;
    if (a->irR.size() != b->irR.size()) return false;
    if (!a->coeffs.empty() && memcmp(a->coeffs.data(), b->coeffs.data(), a->coeffs.size() * sizeof(double)) != 0) {
        return false;
    }
    if (!a->ir.empty() && memcmp(a->ir.data(), b->ir.data(), a->ir.size() * sizeof(double)) != 0) {
        return false;
    }
    if (!a->irR.empty() && memcmp(a->irR.data(), b->irR.data(), a->irR.size() * sizeof(double)) != 0) {
        return false;
    }
    return true;
}

static void promoteScheduledRT(QuantapToneEQ* eq, ToneStage* next) QUANTAP_RT {
    if (next == nullptr) return;
    if (eq->current != nullptr && eq->incoming == nullptr && eq->warming == nullptr && eq->pending == nullptr &&
        sameFilterTopologyRT(eq->current, next)) {
        eq->current->trim = next->trim;
        eq->current->bypass = next->bypass;
        memcpy(eq->current->kind, next->kind, sizeof(eq->current->kind));
        eq->retire(next);
        return;
    }
    if (eq->current == nullptr || !eq->warm) {
        retireLive(eq);
        eq->current = next;
    } else {
        eq->retire(eq->pending);
        eq->pending = next;
    }
}

static void toneEQProcessSliceRT(QuantapToneEQ* eq, double* left, double* right, int frames) QUANTAP_RT {
    if (eq->current == nullptr || frames <= 0) return;
    eq->beginPending();
    // Bound history warm-up to 3 blocks per call to avoid high-rate spikes.
    eq->stepWarm(3 * std::max(frames, eq->blockHint));
    eq->pushHistory(left, right, frames);
    eq->warm = true;
    const int scratch = eq->blockHint;
    if (eq->incoming == nullptr || scratch <= 0) {
        eq->current->process(left, right, frames);
        return;
    }
    int offset = 0;
    int remaining = frames;
    const double total = (double)std::max(eq->fadeTotal, 1);
    // RT-BOUND: frames / blockHint chunks.
    while (remaining > 0 && eq->incoming != nullptr) {
        int n = remaining > scratch ? scratch : remaining;
        double* L = left + offset;
        double* R = right + offset;
        memcpy(eq->fadeL, L, (size_t)n * sizeof(double));
        memcpy(eq->fadeR, R, (size_t)n * sizeof(double));
        eq->current->process(L, R, n);
        eq->incoming->process(eq->fadeL, eq->fadeR, n);
        int i = 0;
        while (i < n) {
            const int k = std::min(64, n - i);
            double w[64];
            for (int j = 0; j < k; ++j) {
                w[j] = quantap_tone_crossfade_weight((double)(eq->fadePos + i + j + 1) / total);
            }
            quantap::mix::lerp(L + i, L + i, eq->fadeL + i, w, k);
            quantap::mix::lerp(R + i, R + i, eq->fadeR + i, w, k);
            i += k;
        }
        eq->fadePos += n;
        if (eq->fadePos >= eq->fadeTotal) {
            eq->retire(eq->current);
            eq->current = eq->incoming;
            eq->incoming = nullptr;
        }
        offset += n;
        remaining -= n;
    }
    if (remaining > 0) eq->current->process(left + offset, right + offset, remaining);
}

void toneEQProcessRT(
    QuantapToneEQ* eq,
    double* left,
    double* right,
    int frames,
    uint64_t blockStartByte,
    bool hasBlockByte) QUANTAP_RT {
    const bool hadCommands = drainCommands(eq);
    if ((eq->current == nullptr && eq->scheduledCount == 0) || frames <= 0) return;
    const bool wasWarm = eq->warm;
    const bool wasCrossfading = eq->incoming != nullptr;
    bool promotedAny = false;
    if (eq->scheduledCount == 0) {
        toneEQProcessSliceRT(eq, left, right, frames);
    } else if (!hasBlockByte) {
        while (eq->scheduledCount > 0) {
            promoteScheduledRT(eq, eq->popScheduled());
            promotedAny = true;
        }
        toneEQProcessSliceRT(eq, left, right, frames);
    } else {
        int pos = 0;
        // RT-BOUND: at most kScheduledCap + 1 slices per block.
        while (pos < frames) {
            const uint64_t curByte = blockStartByte + static_cast<uint64_t>(pos) * 8u;
            while (eq->scheduledCount > 0 && eq->scheduled[0].boundaryByte <= curByte) {
                promoteScheduledRT(eq, eq->popScheduled());
                promotedAny = true;
            }
            int sliceEnd = frames;
            if (eq->scheduledCount > 0) {
                const uint64_t endByte = blockStartByte + static_cast<uint64_t>(frames) * 8u;
                if (eq->scheduled[0].boundaryByte < endByte) {
                    const uint64_t deltaFrames = (eq->scheduled[0].boundaryByte - curByte) / 8u;
                    const int nextSplit = pos + static_cast<int>(deltaFrames);
                    if (nextSplit > pos && nextSplit < sliceEnd) {
                        sliceEnd = nextSplit;
                    }
                }
            }
            toneEQProcessSliceRT(eq, left + pos, right + pos, sliceEnd - pos);
            pos = sliceEnd;
        }
    }
    if (hadCommands || promotedAny || !wasWarm || wasCrossfading || eq->incoming != nullptr) {
        publishStatus(eq);
    }
}

static void collectRetired(QuantapToneEQ* eq) {
    ToneStage* stage = nullptr;
    while (eq->retired.pop(stage)) {
        auto owned = std::unique_ptr<ToneStage>(stage);
    }
}

static int toneStageGroupDelay(const ToneStage* stage) {
    return stage != nullptr ? stage->groupDelayFrames : 0;
}

static void notePosted(QuantapToneEQ* eq, const ToneCommand& c) {
    if (c.kind == kToneCommandMoveRate) eq->postedRate = c.sampleRate;
    if (c.stage == nullptr) return;
    eq->postedGraphicFFT = c.stage->graphicIsFFT();
    eq->postedGroupDelay.store(toneStageGroupDelay(c.stage), std::memory_order_release);
    memcpy(eq->postedKind, c.stage->kind, sizeof(eq->postedKind));
}

static void submit(QuantapToneEQ* eq, const ToneCommand& c) {
    collectRetired(eq);
    notePosted(eq, c);
    if (eq->owners.load(std::memory_order_acquire) == 0) {
        applyCommand(eq, c);
        collectRetired(eq);
        return;
    }
    // A held overflow keeps later commands behind it so order is kept.
    if (eq->mailState.load(std::memory_order_acquire) == QuantapToneEQ::kMailEmpty && eq->commands.push(c)) return;
    toneEQMailPost(eq, c);
}

static void post(
    QuantapToneEQ* eq, uint32_t kind, double sampleRate, const QuantapToneBlob* blob, uint64_t boundaryByte = 0) {
    ToneCommand c;
    c.kind = kind;
    c.sampleRate = sampleRate;
    c.boundaryByte = boundaryByte;
    // Build stage before taking `eq->control`.
    if (blob != nullptr) c.stage = toneStageBuild(*blob, eq->wantFFT, eq->blockHint);
    std::lock_guard<std::mutex> hold(eq->control);
    submit(eq, c);
}

void toneEQAttach(QuantapToneEQ* eq) {
    if (eq == nullptr) return;
    std::lock_guard<std::mutex> hold(eq->control);
    publishStatus(eq);
    eq->owners.fetch_add(1, std::memory_order_acq_rel);
}

void toneEQDetach(QuantapToneEQ* eq) {
    if (eq == nullptr) return;
    std::lock_guard<std::mutex> hold(eq->control);
    if (eq->owners.fetch_sub(1, std::memory_order_acq_rel) != 1) return;
    ToneCommand c;
    while (eq->commands.pop(c)) {
        collectRetired(eq);
        applyCommand(eq, c);
    }
    collectRetired(eq);
    takeMail(eq);
    collectRetired(eq);
}

QuantapToneEQ* quantap_tone_eq_create(double sampleRate, int useFFT) {
    auto eq = std::make_unique<QuantapToneEQ>();
    eq->sampleRate = sampleRate > 1 ? sampleRate : 1;
    eq->wantFFT = useFFT != 0;
    eq->histSlab = std::make_unique<double[]>(static_cast<size_t>(kHistCap) * 4);
    eq->historyL = eq->histSlab.get();
    eq->historyR = eq->historyL + kHistCap;
    eq->warmL = eq->historyR + kHistCap;
    eq->warmR = eq->warmL + kHistCap;
    toneEQAdoptBlockFrames(eq.get(), eq->blockHint);
    eq->restartHistory();
    QuantapToneBlob b = emptyBlob();
    eq->current = toneStageBuild(b, eq->wantFFT, eq->blockHint);
    eq->postedRate = eq->sampleRate;
    eq->postedGraphicFFT = eq->current->graphicIsFFT();
    eq->postedGroupDelay.store(toneStageGroupDelay(eq->current), std::memory_order_release);
    memcpy(eq->postedKind, eq->current->kind, sizeof(eq->postedKind));
    publishStatus(eq.get());
    return eq.release();
}

void quantap_tone_eq_destroy(QuantapToneEQ* eq) {
    if (eq == nullptr) return;
    auto owned = std::unique_ptr<QuantapToneEQ>(eq);
    ToneCommand c;
    while (owned->commands.pop(c)) {
        auto stage = std::unique_ptr<ToneStage>(c.stage);
    }
    if (owned->mailState.load(std::memory_order_acquire) == QuantapToneEQ::kMailFull) {
        auto stage = std::unique_ptr<ToneStage>(owned->mail.cmd.stage);
    }
    collectRetired(owned.get());
    for (size_t i = 0; i < owned->scheduledCount; ++i) {
        auto stage = std::unique_ptr<ToneStage>(owned->scheduled[i].stage);
    }
    owned->scheduledCount = 0;
    auto current = std::unique_ptr<ToneStage>(owned->current);
    auto incoming = std::unique_ptr<ToneStage>(owned->incoming);
    auto pending = std::unique_ptr<ToneStage>(owned->pending);
    auto warming = std::unique_ptr<ToneStage>(owned->warming);
}

void quantap_tone_eq_load(QuantapToneEQ* eq, const QuantapToneBlob* blob) {
    if (eq == nullptr || blob == nullptr) return;
    post(eq, kToneCommandLoad, 0, blob);
}

void quantap_tone_eq_set_pending(QuantapToneEQ* eq, const QuantapToneBlob* blob) {
    if (eq == nullptr || blob == nullptr) return;
    post(eq, kToneCommandSetPending, 0, blob);
}

void quantap_tone_eq_push(QuantapToneEQ* eq, const QuantapToneBlob* blob, int cold) {
    if (cold != 0)
        quantap_tone_eq_load(eq, blob);
    else
        quantap_tone_eq_set_pending(eq, blob);
}

void quantap_tone_eq_push_scheduled(QuantapToneEQ* eq, const QuantapToneBlob* blob, uint64_t boundaryByte) {
    if (eq == nullptr || blob == nullptr) return;
    post(eq, kToneCommandSetScheduled, 0, blob, boundaryByte);
}

void quantap_tone_eq_move_rate(QuantapToneEQ* eq, double sampleRate, const QuantapToneBlob* blob) {
    if (eq == nullptr || blob == nullptr) return;
    post(eq, kToneCommandMoveRate, sampleRate > 1 ? sampleRate : 1, blob);
}

void quantap_tone_eq_reset(QuantapToneEQ* eq) {
    if (eq == nullptr) return;
    post(eq, kToneCommandReset, 0, nullptr);
}

void toneEQProcessAt(
    QuantapToneEQ* eq,
    double* left,
    double* right,
    int frames,
    uint64_t blockStartByte,
    bool hasBlockByte) {
    if (eq == nullptr || left == nullptr || right == nullptr || frames <= 0) return;
    if (eq->owners.load(std::memory_order_acquire) > 0) {
        toneEQProcessRT(eq, left, right, frames, blockStartByte, hasBlockByte);
        return;
    }
    std::lock_guard<std::mutex> hold(eq->control);
    toneEQProcessRT(eq, left, right, frames, blockStartByte, hasBlockByte);
    collectRetired(eq);
}

void quantap_tone_eq_process(QuantapToneEQ* eq, double* left, double* right, int frames) {
    toneEQProcessAt(eq, left, right, frames, 0, false);
}

void quantap_tone_eq_status(const QuantapToneEQ* eq, QuantapToneStatus* out) {
    if (out == nullptr) return;
    memset(out, 0, sizeof(*out));
    if (eq == nullptr) return;
    auto* mut = const_cast<QuantapToneEQ*>(eq);
    std::lock_guard<std::mutex> hold(mut->control);
    if (eq->owners.load(std::memory_order_acquire) == 0) {
        fillStatus(eq, out);
        return;
    }
    *out = eq->status.read();
    if (out->crossfading == 0 && out->hasPending == 0) {
        out->sampleRate = eq->postedRate;
        out->graphicFFT = eq->postedGraphicFFT;
        memcpy(out->kind, eq->postedKind, sizeof(out->kind));
        out->kind[sizeof(out->kind) - 1] = 0;
    }
}

int toneEQCurrentGroupDelayRT(const QuantapToneEQ* eq) QUANTAP_RT {
    if (eq == nullptr || eq->current == nullptr) return 0;
    return eq->current->groupDelayFrames;
}

int quantap_tone_eq_group_delay_tap_frames(const QuantapToneEQ* eq) {
    return eq != nullptr ? eq->postedGroupDelay.load(std::memory_order_acquire) : 0;
}

void toneEQNoteRateBundle(QuantapToneEQ* eq, double sampleRate, const ToneStage* stage) {
    if (eq == nullptr || stage == nullptr) return;
    std::lock_guard<std::mutex> hold(eq->control);
    eq->postedRate = sampleRate > 1 ? sampleRate : 1;
    eq->postedGraphicFFT = stage->graphicIsFFT();
    eq->postedGroupDelay.store(toneStageGroupDelay(stage), std::memory_order_release);
    memcpy(eq->postedKind, stage->kind, sizeof(eq->postedKind));
}
