#pragma once

#include "RTHandoff.hpp"

#include <memory>
#include <mutex>
#include "AudioDeadlineShared.h"

enum ToneCommandKind : uint32_t {
    kToneCommandLoad = 1,
    kToneCommandSetPending = 2,
    kToneCommandMoveRate = 3,
    kToneCommandReset = 4,
    kToneCommandSetScheduled = 5
};

struct ToneCommand {
    uint32_t kind = 0;
    ToneStage* stage = nullptr;
    double sampleRate = 0;
    uint64_t boundaryByte = 0;
};

/// Overflow for a full command ring: the newest stage command plus the resets
/// around it, so a stalled run thread delays a user change instead of losing it.
struct ToneMailbox {
    bool resetBefore = false;
    ToneCommand cmd{};
    bool resetAfter = false;
};

/// Control builds stages off-thread and posts `ToneCommand`s; while `owners > 0`, the run thread swaps pointers lock-free and pushes dropped stages to `retired`.
struct QuantapToneEQ {
    static constexpr size_t kCommandSlots = 64;
    static constexpr size_t kRetireSlots = 128;

    std::mutex control;
    std::atomic<int> owners{0};
    RTRing<ToneCommand, kCommandSlots> commands;
    RTRing<ToneStage*, kRetireSlots> retired;
    double postedRate = kPCMMinRate;
    int postedGraphicFFT = 0;
    std::atomic<int> postedGroupDelay{0};
    char postedKind[64] = "bypass";
    Seqlock<QuantapToneStatus> status;

    static constexpr size_t kScheduledCap = 8;
    struct ScheduledTone {
        ToneStage* stage = nullptr;
        uint64_t boundaryByte = 0;
    };

    /// Minimum free `retired` slots required before draining a command (covers live + scheduled stages).
    static constexpr size_t kRetireReserve = 4 + kScheduledCap;
    static constexpr uint32_t kMailEmpty = 0;
    static constexpr uint32_t kMailFull = 1;
    static constexpr uint32_t kMailBusy = 2;
    /// Control owns `mail` while it is empty or it holds Busy; the run thread takes it Full -> Busy -> Empty.
    std::atomic<uint32_t> mailState{kMailEmpty};
    ToneMailbox mail;

    double sampleRate = kPCMMinRate;
    bool wantFFT = true;
    int blockHint = 4096;
    ToneStage* current = nullptr;
    ToneStage* incoming = nullptr;
    ToneStage* pending = nullptr;
    ToneStage* warming = nullptr;
    ScheduledTone scheduled[kScheduledCap]{};
    size_t scheduledCount = 0;
    uint64_t warmCursor = 0;
    bool warm = false;
    int fadeTotal = 1;
    int fadePos = 0;
    int crossfadeCount = 0;
    std::unique_ptr<double[]> histSlab;
    std::unique_ptr<double[]> fadeSlab;
    double* historyL = nullptr;
    double* historyR = nullptr;
    double* warmL = nullptr;
    double* warmR = nullptr;
    double* fadeL = nullptr;
    double* fadeR = nullptr;
    int historyLen = 0;
    int historyWrite = 0;
    int historyFill = 0;
    uint64_t historyTotal = 0;

    QuantapToneEQ() = default;
    QuantapToneEQ(const QuantapToneEQ&) = delete;
    QuantapToneEQ& operator=(const QuantapToneEQ&) = delete;

    int historyFrames() const QUANTAP_RT {
        int h = roundedFrames(kHistSeconds, sampleRate);
        h = std::max(kMinHist, h);
        return std::min(h, kHistCap);
    }

    void restartHistory() QUANTAP_RT {
        historyLen = historyFrames();
        historyWrite = 0;
        historyFill = 0;
        historyTotal = 0;
        fadeTotal = roundedFrames(kFadeSeconds, sampleRate);
        fadePos = 0;
    }

    void pushHistory(const double* left, const double* right, int frames) QUANTAP_RT {
        const int h = historyLen;
        if (h <= 0) return;
        historyTotal += (uint64_t)std::max(frames, 0);
        if (frames >= h) {
            memcpy(historyL, left + (frames - h), (size_t)h * sizeof(double));
            memcpy(historyR, right + (frames - h), (size_t)h * sizeof(double));
            historyWrite = 0;
            historyFill = h;
            return;
        }
        int first = std::min(frames, h - historyWrite);
        memcpy(historyL + historyWrite, left, (size_t)first * sizeof(double));
        memcpy(historyR + historyWrite, right, (size_t)first * sizeof(double));
        if (frames > first) {
            memcpy(historyL, left + first, (size_t)(frames - first) * sizeof(double));
            memcpy(historyR, right + first, (size_t)(frames - first) * sizeof(double));
        }
        historyWrite = (historyWrite + frames) % h;
        historyFill = std::min(h, historyFill + frames);
    }

    void retire(ToneStage* stage) QUANTAP_RT {
        if (stage == nullptr) return;
        (void)retired.push(stage);
    }

    void pushScheduled(ToneStage* stage, uint64_t boundaryByte) QUANTAP_RT {
        if (stage == nullptr) return;
        if (scheduledCount >= kScheduledCap) {
            retire(scheduled[0].stage);
            for (size_t i = 1; i < kScheduledCap; ++i) {
                scheduled[i - 1] = scheduled[i];
            }
            scheduledCount = kScheduledCap - 1;
        }
        scheduled[scheduledCount++] = ScheduledTone{stage, boundaryByte};
    }

    ToneStage* popScheduled() QUANTAP_RT {
        if (scheduledCount == 0) return nullptr;
        ToneStage* stage = scheduled[0].stage;
        for (size_t i = 1; i < scheduledCount; ++i) {
            scheduled[i - 1] = scheduled[i];
        }
        scheduled[--scheduledCount] = ScheduledTone{};
        return stage;
    }

    void copyHistory(int back, int n) QUANTAP_RT {
        const int h = historyLen;
        int start = ((historyWrite - back) % h + h) % h;
        int first = std::min(n, h - start);
        memcpy(warmL, historyL + start, (size_t)first * sizeof(double));
        memcpy(warmR, historyR + start, (size_t)first * sizeof(double));
        if (n > first) {
            memcpy(warmL + first, historyL, (size_t)(n - first) * sizeof(double));
            memcpy(warmR + first, historyR, (size_t)(n - first) * sizeof(double));
        }
    }

    void startCrossfade(ToneStage* next) QUANTAP_RT {
        incoming = next;
        fadeTotal = roundedFrames(kFadeSeconds, sampleRate);
        fadePos = 0;
        crossfadeCount += 1;
    }

    /// Prime `pending` on history before crossfading (immediate for copy-only stages, streamed via `stepWarm` otherwise).
    void beginPending() QUANTAP_RT {
        if (incoming != nullptr || warming != nullptr || pending == nullptr) return;
        ToneStage* next = pending;
        pending = nullptr;
        next->wantFFT = wantFFT;
        const int h = historyLen;
        const int fill = std::min(historyFill, h);
        if (fill <= 0 || h <= 0) {
            startCrossfade(next);
            return;
        }
        const int span = next->warmSpan(fill);
        if (span <= 0) {
            copyHistory(fill, fill);
            next->warm(warmL, warmR, fill, blockHint);
            startCrossfade(next);
            return;
        }
        next->warmStart();
        warming = next;
        warmCursor = historyTotal - (uint64_t)span;
    }

    void stepWarm(int budget) QUANTAP_RT {
        if (warming == nullptr) return;
        const int h = historyLen;
        const uint64_t oldest = historyTotal - (uint64_t)std::min(historyFill, h);
        if (warmCursor < oldest) warmCursor = oldest;
        const int behind = (int)(historyTotal - warmCursor);
        const int n = std::min(behind, std::max(budget, 1));
        if (n > 0) {
            copyHistory(behind, n);
            warming->warmFeed(warmL, warmR, n);
            warmCursor += (uint64_t)n;
        }
        if (warmCursor < historyTotal) return;
        ToneStage* next = warming;
        warming = nullptr;
        startCrossfade(next);
    }
};

ToneStage* toneStageBuild(const QuantapToneBlob& blob, bool wantFFT, int blockHint);
/// Size the crossfade scratch to the block the live graph will process.
void toneEQAdoptBlockFrames(QuantapToneEQ* eq, int blockFrames);
void toneEQAttach(QuantapToneEQ* eq);
void toneEQDetach(QuantapToneEQ* eq);
void toneEQServiceRT(QuantapToneEQ* eq) QUANTAP_RT;
void toneEQProcessRT(
    QuantapToneEQ* eq,
    double* left,
    double* right,
    int frames,
    uint64_t blockStartByte = 0,
    bool hasBlockByte = false) QUANTAP_RT;
void toneEQProcessAt(
    QuantapToneEQ* eq,
    double* left,
    double* right,
    int frames,
    uint64_t blockStartByte,
    bool hasBlockByte);
void toneEQResetRT(QuantapToneEQ* eq) QUANTAP_RT;
int toneEQCurrentGroupDelayRT(const QuantapToneEQ* eq) QUANTAP_RT;
/// Returns false when `retired` lacks capacity so the caller retains `stage` for retry.
bool toneEQMoveRateRT(QuantapToneEQ* eq, double sampleRate, ToneStage* stage) QUANTAP_RT;
/// Control, holding `control`: folds `c` into the overflow mailbox.
void toneEQMailPost(QuantapToneEQ* eq, const ToneCommand& c);
void toneEQNoteRateBundle(QuantapToneEQ* eq, double sampleRate, const ToneStage* stage);
