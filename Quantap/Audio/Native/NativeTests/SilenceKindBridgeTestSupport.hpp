#pragma once

// Shared fixture for the silence bridge belts.

#include "NativeTestAssert.hpp"

#include "DACDeadline.h"
#include "SilenceKindBridge.h"
#include "TapPath.h"

#include <cstdint>
#include <cstdio>
#include <source_location>

namespace quantap::silence_bridge_test {

inline constexpr uint64_t kMs = 1'000'000ULL;
inline constexpr uint64_t kT0 = 100'000 * kMs;
inline constexpr uint64_t kTick = 10 * kMs;
inline constexpr double kHz = 96000.0;

inline QuantapSilenceFacts steady() {
    QuantapSilenceFacts f{};
    f.playing = 1;
    f.musicRunningOutput = 1;
    f.ioArmed = 1;
    f.parkHz = kHz;
    f.egressHz = kHz;
    f.pathID = 1;
    f.handoffID = 2;
    f.tapCallbacks = 10;
    f.tapHz = kHz;
    f.haveDAC = 1;
    f.dacReason = quantapDACStatusPlayed;
    f.egressAccepting = 1;
    f.gain = 1.f;
    f.fadeTo = 1.f;
    f.volumeGain = 1.f;
    return f;
}

struct Bridge {
    QuantapSilenceBridgeState s{};
    QuantapSilenceFacts f = steady();
    uint64_t now = kT0;
    bool tapFlows = true;
    bool dspFlows = false;

    Bridge() { (void)quantap_silence_decide(&f, &s, now); }

    QuantapSilenceVerdict at(uint64_t t) {
        if (tapFlows) f.tapCallbacks += 1;
        if (dspFlows) {
            f.dspTapFrames += 512;
            f.dspEgressBytes += 4096;
        }
        now = t;
        return quantap_silence_decide(&f, &s, now);
    }
    QuantapSilenceVerdict after(uint64_t dt) { return at(now + dt); }
    QuantapSilenceVerdict run(uint64_t dt) {
        const uint64_t end = now + dt;
        QuantapSilenceVerdict v{};
        while (now + kTick <= end) v = after(kTick);
        if (now < end) v = at(end);
        return v;
    }
    void useDSP() {
        f.processHop = 2;
        f.dspOn = 1;
        f.dspID = 3;
        f.ingressBytes = 4096;
        dspFlows = true;
    }
};

inline void expectKind(const QuantapSilenceVerdict& v, int32_t kind, int32_t card, int32_t sub = quantapSilenceSubNone,
                       int32_t skip = 0, std::source_location where = std::source_location::current()) {
    if (v.kind == kind && v.card == card && v.sub == sub && v.skip == skip) return;
    char msg[160];
    std::snprintf(msg, sizeof(msg), "verdict kind=%d card=%d sub=%d skip=%d, want %d/%d/%d/%d", v.kind, v.card, v.sub,
                  v.skip, kind, card, sub, skip);
    quantap::native_test::expectFailed(where, msg);
}

} // namespace quantap::silence_bridge_test
