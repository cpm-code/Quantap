#pragma once

#include "AudioDeadlineShared.h"
#include "SpectrumPresentClock.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

/// Simulated-time Analyser: `runLegacy` (pre-clock) vs `runPresented` (`SpectrumPresentClock`).
namespace quantapSpectrumPresentSim {

struct Rng {
    uint64_t state = 0x9E3779B97F4A7C15ull;
    double uniform() {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        return static_cast<double>(state >> 11) * (1.0 / 9007199254740992.0);
    }
    double between(double lo, double hi) { return lo + (hi - lo) * uniform(); }
};

struct Scenario {
    double seconds = 4.0;
    double displayHz = 120.0;
    double callbackJitter = 0.002;
    double sampleRate = kPCMRate48000;
    int ioFrames = 512;
    int hopFrames = 256;
    double pumpHz = 120.0;
    double pumpLeeway = 0.001;
    double fftCostLo = 0.0003;
    double fftCostHi = 0.0015;
    double prepareLo = 0.001;
    double prepareHi = 0.004;
    double dropChance = 0.0;
    double stallEvery = 0.0;
    double stallFor = 0.0;
    double rateChangeAt = -1.0;
    double rateAfter = 96000.0;
    double alpha = 1.0;
    double stepAt = -1.0;
    double sineHz = 1.5;
    double sineDb = 20.0;
    uint64_t seed = 1;
};

inline double signalAt(const Scenario& s, double t) {
    if (s.stepAt >= 0.0) {
        return t >= s.stepAt ? 20.0 : 0.0;
    }
    return -40.0 + s.sineDb * std::sin(2.0 * 3.14159265358979323846 * s.sineHz * t);
}

struct Frame {
    double content = 0;
    double arrival = 0;
    double value = 0;
    double stamp = 0;
    int layout = 0;
};

inline std::vector<Frame> produce(const Scenario& s, bool realDt) {
    Rng rng{s.seed * 0x2545F4914F6CDD1Dull + 7};
    std::vector<Frame> out;
    double rate = s.sampleRate;
    double rateStart = 0.0;
    uint64_t lastSeq = 0;
    double avg = 0;
    double lastNow = 0;
    bool hasAvg = false;
    int layout = 0;
    for (int j = 1; j / s.pumpHz < s.seconds; ++j) {
        const double tick = j / s.pumpHz + rng.between(0.0, s.pumpLeeway);
        if (s.stallEvery > 0.0 && std::fmod(tick, s.stallEvery) < s.stallFor && tick > s.stallEvery) {
            continue;
        }
        if (s.dropChance > 0.0 && rng.uniform() < s.dropChance) {
            continue;
        }
        if (s.rateChangeAt >= 0.0 && tick >= s.rateChangeAt && layout == 0) {
            rate = s.rateAfter;
            rateStart = s.rateChangeAt;
            lastSeq = 0;
            layout = 1;
        }
        const double chunk = s.ioFrames / rate;
        const auto chunks = static_cast<uint64_t>(std::floor((tick - rateStart) / chunk));
        const uint64_t seq = chunks * static_cast<uint64_t>(s.ioFrames);
        if (seq == 0 || seq - lastSeq < static_cast<uint64_t>(s.hopFrames)) {
            continue;
        }
        lastSeq = seq;
        const double content = static_cast<double>(seq) / rate;
        const double raw = signalAt(s, rateStart + content);
        double a = s.alpha;
        if (realDt) {
            const double dt = lastNow > 0.0 ? tick - lastNow : 0.0;
            a = quantapSpectrumPresent::ballisticBlend(s.alpha, dt, quantapSpectrumPresent::kNominalHopHz);
        }
        lastNow = tick;
        avg = hasAvg ? avg + (raw - avg) * a : raw;
        hasAvg = true;
        out.push_back({content, tick + rng.between(s.fftCostLo, s.fftCostHi), avg, 0.0, layout});
        out.back().content += rateStart;
    }
    return out;
}

struct Screen {
    std::vector<double> vsync;
    std::vector<double> value;
    std::vector<double> shown;
    std::vector<int> paneMismatch;
};

struct Pane {
    bool busy = false;
    bool pending = false;
    bool staged = false;
    bool preparing = false;
    double doneAt = 0;
    double readAt = 0;
    double stagedValue = 0;
    double stagedShown = 0;
    double prepValue = 0;
    double prepShown = 0;
    double mark = 0;
    double pendingMark = 0;
    double value = 0;
    double shown = 0;
};

template <typename Read>
void paneAdvance(Pane& p, double now, bool freeAtStage, const Read& read, Rng& rng, const Scenario& s) {
    while (p.preparing && p.doneAt <= now) {
        p.preparing = false;
        p.staged = true;
        p.stagedValue = p.prepValue;
        p.stagedShown = p.prepShown;
        if (freeAtStage) {
            p.busy = p.pending;
            if (p.pending) {
                p.pending = false;
                p.preparing = true;
                p.mark = p.pendingMark;
                read(p, &p.prepValue, &p.prepShown);
                p.doneAt += rng.between(s.prepareLo, s.prepareHi);
            }
        }
    }
}

template <typename Read>
void paneOffer(Pane& p, double now, double mark, const Read& read, Rng& rng, const Scenario& s) {
    if (p.busy) {
        p.pending = true;
        p.pendingMark = mark;
        return;
    }
    p.busy = true;
    p.preparing = true;
    p.mark = mark;
    read(p, &p.prepValue, &p.prepShown);
    p.doneAt = now + rng.between(s.prepareLo, s.prepareHi);
}

} // namespace quantapSpectrumPresentSim

#include "SpectrumPresentSimMotion.hpp"
