#pragma once

#include "PolicyTables.h"
#include "AudioDeadline.h"
#include "AudioDeadlineShared.h"
#include "GridHuntListen.h"
#include "DSPQuantizer.h"
#include "TapGridBins.h"
#include "MixPlaybackDoor.h"
#include "TapHALDoor.h"

#include <atomic>
#include <algorithm>
#include <cmath>
#include <cstdint>

inline double pcmMin() { return quantap_pcm_min_rate(); }

inline int on(int v) { return v ? 1 : 0; }

static inline int liveRate(double rate) { return pcmRateLive(rate) ? 1 : 0; }

inline int presentID(uint32_t id) { return id != 0 ? 1 : 0; }

inline QuantapTapLifeSnap flags(int tapMinted, int ioStartArmed) {
    QuantapTapLifeSnap snap = {};
    snap.tapInstalled = on(tapMinted || ioStartArmed);
    snap.ioRunning = on(ioStartArmed);
    snap.micGranted = 1;
    snap.musicPIDLive = 1;
    snap.ioStartArmed = on(ioStartArmed);
    snap.tccMinted = on(tapMinted);
    return snap;
}

inline int installAction(const QuantapTapLifeSnap& s) {
    if (s.tapHALBusy) return quantapTapActionWaitSheet;
    if (s.tapInstalled) {
        if (s.ioRunning) return quantapTapActionNone;
        if (s.ioStartArmed) return quantapTapActionNone;
        return quantapTapActionRecoverIO;
    }
    if (s.tccMinted) return quantapTapActionNone;
    if (s.micGranted && s.musicPIDLive) return quantapTapActionCreate;
    if (s.musicPIDLive) return quantapTapActionWaitSheet;
    return quantapTapActionNone;
}

inline double clockRate(double sampleRate) {
    if (std::isfinite(sampleRate) && sampleRate > 0) return std::max(sampleRate, pcmMin());
    return pcmMin();
}

inline int fadeFrames(double seconds, double sampleRate) {
    double sec = (std::isfinite(seconds) && seconds > 0) ? seconds : 0;
    return std::max(1, (int)std::llround(sec * clockRate(sampleRate)));
}

inline int mayAbsorb(int cadenceAllowsPack, double measuredHz) {
    // `cadenceAllowsPack` already bounds `measuredHz` around a ≥44.1 kHz candidate; avoid re-flooring at exact 44100.0 for slightly slow clocks.
    if (!cadenceAllowsPack) return 0;
    return on(std::isfinite(measuredHz) && measuredHz > 0.0);
}

inline int mayUnmute(int tapCadenceMatches, int cadenceLost, double measuredHz) {
    if (!tapCadenceMatches) return 0;
    if (cadenceLost) return 0;
    if (!liveRate(measuredHz)) return 0;
    return mayAbsorb(tapCadenceMatches, measuredHz);
}
