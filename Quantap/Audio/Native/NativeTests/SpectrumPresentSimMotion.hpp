#pragma once

#include "SpectrumPresentSim.hpp"

namespace quantapSpectrumPresentSim {

inline Screen runLegacy(const Scenario& s) {
    const std::vector<Frame> frames = produce(s, false);
    Rng rng{s.seed};
    Screen out;
    Pane panes[2];
    uint64_t lastHop = UINT64_MAX;
    auto newestAt = [&](double t) {
        const auto it = std::upper_bound(
            frames.begin(), frames.end(), t, [](double v, const Frame& f) { return v < f.arrival; });
        return static_cast<size_t>(it - frames.begin());
    };
    double clockNow = 0;
    auto read = [&](const Pane&, double* value, double* shown) {
        const size_t n = newestAt(clockNow);
        *value = n > 0 ? frames[n - 1].value : 0.0;
        *shown = n > 0 ? frames[n - 1].content : 0.0;
    };
    const double period = 1.0 / s.displayHz;
    for (int i = 1; i * period < s.seconds; ++i) {
        const double target = i * period;
        const double callback = target - period + rng.between(0.0, s.callbackJitter);
        for (Pane& p : panes) {
            paneAdvance(p, callback, false, read, rng, s);
            clockNow = callback;
            if (p.staged) {
                p.staged = false;
                p.value = p.stagedValue;
                p.shown = p.stagedShown;
                p.busy = p.pending;
                if (p.pending) {
                    p.pending = false;
                    p.preparing = true;
                    read(p, &p.prepValue, &p.prepShown);
                    p.doneAt = callback + rng.between(s.prepareLo, s.prepareHi);
                }
            }
        }
        const uint64_t hop = newestAt(callback);
        if (hop != lastHop) {
            lastHop = hop;
            for (Pane& p : panes) {
                paneOffer(p, callback, 0.0, read, rng, s);
            }
        }
        out.vsync.push_back(target);
        out.value.push_back(panes[0].value);
        out.shown.push_back(panes[0].shown);
        out.paneMismatch.push_back(panes[0].shown != panes[1].shown ? 1 : 0);
    }
    return out;
}

inline Screen runPresented(const Scenario& s) {
    std::vector<Frame> frames = produce(s, true);
    quantapSpectrumPresent::FrameClock clock;
    for (Frame& f : frames) {
        f.stamp = clock.stamp(f.content, f.arrival);
    }
    Rng rng{s.seed};
    Screen out;
    Pane panes[2];
    quantapSpectrumPresent::Sampler sampler;
    size_t noted = 0;
    std::vector<double> marks;
    auto read = [&](const Pane& pane, double* value, double* shown) {
        const double p = pane.mark;
        std::vector<double> stamps;
        size_t first = noted > 12 ? noted - 12 : 0;
        for (size_t k = first; k < noted; ++k) {
            stamps.push_back(frames[k].stamp);
        }
        const auto b = quantapSpectrumPresent::bracketAt(stamps.data(), static_cast<int>(stamps.size()), p);
        if (b.older < 0) {
            *value = 0;
            *shown = p;
            return;
        }
        const Frame& a = frames[first + static_cast<size_t>(b.older)];
        const Frame& c = frames[first + static_cast<size_t>(b.newer)];
        float v = 0;
        const float fa = static_cast<float>(a.value);
        const float fc = static_cast<float>(c.value);
        const float w = (a.layout == c.layout) ? b.weight : (b.weight > 0.0f ? 1.0f : 0.0f);
        quantapSpectrumPresent::lerpBins(&fa, &fc, 1, w, &v);
        *value = v;
        *shown = p;
    };
    const double period = 1.0 / s.displayHz;
    for (int i = 1; i * period < s.seconds; ++i) {
        const double target = i * period;
        const double callback = target - period + rng.between(0.0, s.callbackJitter);
        while (noted < frames.size() && frames[noted].arrival <= callback) {
            sampler.noteFrame(frames[noted].stamp, frames[noted].arrival);
            ++noted;
        }
        for (Pane& p : panes) {
            paneAdvance(p, callback, true, read, rng, s);
            if (p.staged) {
                p.staged = false;
                p.value = p.stagedValue;
                p.shown = p.stagedShown;
            }
        }
        const double before = marks.empty() ? -1.0 : marks.back();
        const double present = sampler.tick(target);
        if (sampler.running && present != before) {
            marks.push_back(present);
            for (Pane& p : panes) {
                paneOffer(p, callback, present, read, rng, s);
            }
        }
        out.vsync.push_back(target);
        out.value.push_back(panes[0].value);
        out.shown.push_back(panes[0].shown - clock.offset);
        out.paneMismatch.push_back(panes[0].shown != panes[1].shown ? 1 : 0);
    }
    return out;
}

struct Motion {
    double maxStep = 0;
    double maxJerk = 0;
    double stallPct = 0;
    double skipPct = 0;
    double timeJitter = 0;
    double panePct = 0;
    int backwards = 0;
};

/// Steps/jerk relative to ideal per-refresh sine change; stall ds==0, skip ds>1.5.
inline Motion measure(const Scenario& s, const Screen& screen, double from, double skipFrom = 1e9, double skipTo = -1) {
    Motion m;
    const double period = 1.0 / s.displayHz;
    const double ideal = s.sineDb * 2.0 * 3.14159265358979323846 * s.sineHz * period;
    int n = 0;
    double sum = 0;
    double sumSq = 0;
    for (size_t i = 2; i < screen.vsync.size(); ++i) {
        const double t = screen.vsync[i];
        if (t < from || (t >= skipFrom && t < skipTo)) {
            continue;
        }
        const double dv = screen.value[i] - screen.value[i - 1];
        const double d2 = screen.value[i] - 2.0 * screen.value[i - 1] + screen.value[i - 2];
        const double ds = (screen.shown[i] - screen.shown[i - 1]) / period;
        m.maxStep = std::max(m.maxStep, std::fabs(dv) / ideal);
        m.maxJerk = std::max(m.maxJerk, std::fabs(d2) / ideal);
        m.stallPct += ds == 0.0 ? 1.0 : 0.0;
        m.skipPct += ds > 1.5 ? 1.0 : 0.0;
        m.backwards += ds < 0.0 ? 1 : 0;
        m.panePct += screen.paneMismatch[i];
        sum += ds;
        sumSq += ds * ds;
        ++n;
    }
    if (n > 0) {
        m.stallPct *= 100.0 / n;
        m.skipPct *= 100.0 / n;
        m.panePct *= 100.0 / n;
        const double mean = sum / n;
        m.timeJitter = std::sqrt(std::max(0.0, sumSq / n - mean * mean));
    }
    return m;
}

inline double riseTime(const Scenario& s, const Screen& screen) {
    for (size_t i = 0; i < screen.vsync.size(); ++i) {
        if (screen.value[i] >= 20.0 * 0.632) {
            return screen.shown[i] - s.stepAt;
        }
    }
    return -1.0;
}

} // namespace quantapSpectrumPresentSim
