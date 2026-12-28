#include "GridHuntListen.h"
#include "MixClockPlan.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

#include <CoreAudio/CoreAudio.h>

#include "AudioDeadlinePolicy.h"
#include "MixHALBridge.h"
#include "GridHuntOrderPresetBridge.h"
#include "MixPlaybackBridge.h"
#include "PolicyTables.h"
#include "QuantapRTLog.h"
#include "RendererCapabilitiesBridge.h"
#include "TapHALBridge.h"
#include "TapPathInternal.hpp"
#include "FixedText.hpp"

namespace quantap {
namespace control {

namespace {

constexpr uint64_t kDisplayTimerThrottleNs = 1500000000ull;
constexpr uint32_t kDefaultOutputSelector = kAudioHardwarePropertyDefaultOutputDevice;

int on(int v) { return v != 0 ? 1 : 0; }

const char* authorityLogName(int authority) {
    if (authority == quantapMixAuthorityGridHunt) return "gridHunt";
    return "none";
}

int policyAuthorityCode(int32_t authority) {
    if (authority == quantapMixAuthorityGridHunt) return quantapMixAuthorityGridHunt;
    return quantapMixAuthorityNone;
}

} // namespace

MixClockPlan::MixClockPlan(HALPort& hal, Clock& clock) : mHAL(hal), mClock(clock) {
    mRoute.write(QuantapMixClockRoute{});
    publishSnapshot();
}

bool MixClockPlan::deviceSupportsRate(const QuantapMixClockDeviceFacts& dev, double want) const {
    if (dev.rateCount <= 0) return false;
    for (int32_t i = 0; i < dev.rateCount && i < quantapMixClockMaxRates; ++i) {
        if (quantap_hal_rate_matches(dev.rates[i], want) != 0) return true;
    }
    return false;
}

uint32_t MixClockPlan::pickMixDeviceWhenNoLoopback(const QuantapMixClockRoute& route, double want) const {
    uint32_t loop = 0;
    uint32_t builtin = 0;
    uint32_t hardware = 0;
    uint32_t first = 0;
    for (int32_t i = 0; i < route.deviceCount && i < quantapMixClockMaxDevices; ++i) {
        const auto& dev = route.devices[i];
        if (dev.id == 0 || dev.isWireless != 0 || dev.outputChannels <= 0) continue;
        if (dev.id == route.localDAC) continue;
        if (!deviceSupportsRate(dev, want)) continue;
        if (dev.isLoopback != 0)
            loop = dev.id;
        else if (dev.isBuiltin != 0)
            builtin = dev.id;
        else if (hardware == 0)
            hardware = dev.id;
        if (first == 0) first = dev.id;
    }
    return quantap_hal_music_mix_id(loop, builtin, hardware, first);
}

void MixClockPlan::clearHopStamps() {
    std::memset(mHopStamps, 0, sizeof(mHopStamps));
}

void MixClockPlan::recordVisit(double targetHz) {
    int32_t key = 0;
    if (quantap_mix_hop_rate_key(targetHz, &key) == 0) return;
    mLedger.hopsSinceStart += 1;
    int first = 1;
    for (int32_t i = 0; i < mLedger.visitedCount; ++i) {
        if (mLedger.visitedHz[i] == key) {
            first = 0;
            break;
        }
    }
    if (first != 0 && mLedger.visitedCount < quantapMixClockLedgerSlots) {
        mLedger.visitedHz[mLedger.visitedCount++] = key;
    }
    mLedger.mHasLastVisit = 1;
    mLedger.mLastVisit.index = static_cast<int32_t>(mLedger.hopsSinceStart);
    mLedger.mLastVisit.firstVisit = first;
}

void MixClockPlan::emitMixClockLog(
    int maySetAuthority,
    int didSet,
    double want,
    double mix,
    int authorityCode,
    int already) {
    if (quantap_mix_clock_log_due(&mLog, maySetAuthority, didSet, want, mix, authorityCode) == 0) {
        return;
    }
    const int wantHz = static_cast<int>(std::llround(want));
    const int mixHz = static_cast<int>(std::llround(mix));
    const char* auth = authorityLogName(authorityCode);
    char line[256];
    if (maySetAuthority != 0) {
        if (didSet != 0) {
            (void)formatInto(line, "mix-clock Set {} Hz ({}) was {}", wantHz, auth, mixHz);
        } else if (already != 0) {
            (void)formatInto(line, "mix-clock already {} Hz ({})", wantHz, auth);
        } else {
            (void)formatInto(line, "mix-clock Set missed {} Hz ({}) mix={}", wantHz, auth, mixHz);
        }
    } else {
        (void)formatInto(line, "mix-clock stamp {} Hz mix={} ({})", wantHz, mixHz, auth);
    }
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMixClock, "%s", line);
}

QuantapMixClockSnapshot MixClockPlan::readSnapshot() const {
    return mPublished.read();
}

void MixClockPlan::publishSnapshot() {
    QuantapMixClockSnapshot snap{};
    mPublished.tryRead(snap);
    snap.runs += 1;
    snap.lastWant = mLog.lastWant;
    snap.lastMix = mLog.lastMix;
    snap.lastDidSet = mLog.lastDidSet;
    snap.lastAuthority = mLog.lastAuthority;
    snap.mixSetHostNs = mMixSetHostNs;
    snap.hopsSinceStart = mLedger.hopsSinceStart;
    snap.visitedCount = mLedger.visitedCount;
    for (int32_t i = 0; i < mLedger.visitedCount && i < quantapMixClockLedgerSlots; ++i) {
        snap.visitedHz[i] = mLedger.visitedHz[i];
    }
    snap.hasLastVisit = mLedger.mHasLastVisit;
    snap.lastVisit = mLedger.mLastVisit;
    snap.sourceAtMixSet = mSourceAtMixSet;
    std::memcpy(snap.hopStamps, mHopStamps, sizeof(snap.hopStamps));
    snap.ioBufferFrames = mIOBufferFrames;
    snap.ioBufferStatus = mIOBufferStatus;
    mPublished.write(snap);
}

int32_t MixClockPlan::configureTapBufferForHop(double mix, double want) {
    const double hopRate = quantap_mix_hal_hop_buffer_rate(mix, want);
    if (mLastRoute.tapDevice == 0 || quantap_tap_io_buffer_may_set(mLastRoute.tapIOStartArmed) == 0) {
        return 0;
    }
    const uint32_t frames = quantap_tap_hal_buffer_frames(hopRate);
    uint32_t cur = 0;
    mIOBufferStatus = mHAL.bufferFrameSize(mLastRoute.tapDevice, &cur);
    if (mIOBufferStatus != 0) {
        return mIOBufferStatus;
    }
    if (quantap_tap_io_keep_buffer(cur, frames) == 0) {
        mIOBufferStatus = mHAL.setBufferFrameSize(mLastRoute.tapDevice, frames);
        if (mIOBufferStatus != 0) {
            return mIOBufferStatus;
        }
    }
    mIOBufferFrames = frames;
    return 0;
}

bool MixClockPlan::collectAndApplyMixTargets(
    const QuantapControlMixClockRequestPayload& req,
    double want,
    double minRate,
    double mix,
    int maySet,
    int already,
    Result& out,
    int& didSet) {
    double loopProbe = 0;
    if (mLastRoute.loopback != 0 && mHAL.nominalRate(mLastRoute.loopback, &loopProbe) != 0) {
        out.mStatus = 1;
        emitMixClockLog(maySet, 0, want, mix, policyAuthorityCode(req.authority), already);
        publishSnapshot();
        return false;
    }
    if (loopProbe >= minRate && quantap_hal_rate_matches(loopProbe, want) != 0) {
        return true;
    }
    if (mLastRoute.loopback == 0) {
        const uint32_t pick = pickMixDeviceWhenNoLoopback(mLastRoute, want);
        uint32_t currentDefault = 0;
        if (mHAL.defaultDevice(kDefaultOutputSelector, &currentDefault) != 0) {
            out.mStatus = quantapMixClockStatusNeedsRoute;
            out.mix = static_cast<double>(pick);
            publishSnapshot();
            return false;
        }
        if (pick != 0 && pick != currentDefault) {
            out.mix = static_cast<double>(pick);
            if (mSystemOutput != nullptr && mRouteRetry == 0) {
                mRouteRetry = 1;
                mSystemOutput->setRouteFacts(mLastRoute);
                const int32_t routeStatus = mSystemOutput->route(pick);
                uint32_t routed = 0;
                // Bind only if the route succeeded and System Default moved.
                if (routeStatus == 0 && mHAL.defaultDevice(kDefaultOutputSelector, &routed) == 0 &&
                    routed == pick) {
                    mLastRoute.loopback = pick;
                    setRoute(mLastRoute);
                }
                out = run(req);
                mRouteRetry = 0;
                return false;
            }
            out.mStatus = quantapMixClockStatusNeedsRoute;
            emitMixClockLog(maySet, 0, want, mix, policyAuthorityCode(req.authority), already);
            publishSnapshot();
            return false;
        }
    }
    uint32_t targets[3]{};
    int targetCount = 0;
    auto pushTarget = [&](uint32_t id) {
        if (id == 0 || targetCount >= 3) return;
        for (int i = 0; i < targetCount; ++i) {
            if (targets[i] == id) return;
        }
        QuantapMixClockDeviceFacts facts{};
        for (int32_t i = 0; i < mLastRoute.deviceCount && i < quantapMixClockMaxDevices; ++i) {
            if (mLastRoute.devices[i].id == id) {
                facts = mLastRoute.devices[i];
                break;
            }
        }
        if (facts.id != 0 && !deviceSupportsRate(facts, want)) return;
        targets[targetCount++] = id;
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMixClock, "mix-clock push-target dev=%u hz=%.0f", static_cast<unsigned>(id), want);
    };
    pushTarget(mLastRoute.loopback);
    pushTarget(mLastRoute.outputDevice);
    if (quantap_packed_mix_hal_writes_local_dac(
            mLastRoute.loopback != 0 ? 1 : 0, mLastRoute.musicSharesLocalDAC) != 0) {
        pushTarget(mLastRoute.localDAC);
    }
    int anySet = 0;
    int loopbackSet = mLastRoute.loopback == 0 ? 1 : 0;
    int loopbackTargeted = 0;
    int32_t lastFail = 0;
    for (int i = 0; i < targetCount; ++i) {
        if (req.huntEpoch != 0 && !huntEpochMatches(req.huntEpoch)) {
            out.mStatus = quantapMixClockStatusAborted;
            return false;
        }
        if (targets[i] == mLastRoute.loopback) {
            loopbackTargeted = 1;
        }
        const int32_t st = mHAL.setNominalRate(targets[i], want);
        if (st != 0) {
            char name[64];
            (void)formatInto(name, "device {}", targets[i]);
            quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMixClock,
                                    "Could not set %s to %d Hz (OSStatus %d)",
                                    name,
                                    static_cast<int>(std::llround(want)),
                                    st);
            lastFail = st;
            if (targets[i] == mLastRoute.loopback) {
                break;
            }
            continue;
        }
        anySet = 1;
        if (targets[i] == mLastRoute.loopback) {
            loopbackSet = 1;
        }
    }
    if (targetCount > 0 && anySet == 0) {
        out.mStatus = lastFail != 0 ? lastFail : -1;
        out.mix = mix;
        emitMixClockLog(maySet, 0, want, mix, policyAuthorityCode(req.authority), already);
        publishSnapshot();
        return false;
    }
    if (loopbackTargeted != 0 && loopbackSet == 0) {
        out.mStatus = lastFail != 0 ? lastFail : -1;
        out.mix = mix;
        emitMixClockLog(maySet, 0, want, mix, policyAuthorityCode(req.authority), already);
        publishSnapshot();
        return false;
    }
    if (loopbackSet != 0 && anySet != 0) {
        noteLoopbackHz(quantap_sanitized_rate(want, minRate));
    }
    didSet = anySet;
    return true;
}

void MixClockPlan::logMixClockDidSet(double want) {
    mMixSetHostNs = mClock.nowNs();
    clearHopStamps();
    mHopStamps[0] = quantap_mix_hop_target_word(want);
    recordVisit(want);
    const char* musicIO = mSourceAtMixSet.hasMusicIO == 0
                              ? "?"
                              : (mSourceAtMixSet.musicRunningOutput != 0 ? "1" : "0");
    const int physHz = mSourceAtMixSet.physHz > 0 ? static_cast<int>(std::llround(mSourceAtMixSet.physHz)) : 0;
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMixClock,
                            "tap-src mix-set musicIO=%s stream0=%u phys=%d/%d",
                            musicIO,
                            mSourceAtMixSet.stream0,
                            physHz,
                            mSourceAtMixSet.physBits);
    if (mLedger.mHasLastVisit != 0) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMixClock,
                                "mix-hop n=%d first=%d home=?",
                                mLedger.mLastVisit.index,
                                mLedger.mLastVisit.firstVisit);
    }
}

MixClockPlan::Result MixClockPlan::run(const QuantapControlMixClockRequestPayload& req) {
    Result out{};
    const double minRate = quantap_pcm_min_rate();
    const double want = quantap_mix_clock_broadcast_hz(req.rate);
    if (want < minRate) {
        return out;
    }
    if (req.huntEpoch != 0 && !huntEpochMatches(req.huntEpoch)) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMixClock, "%s", "mix-clock Set abort — newer hunt");
        out.mStatus = quantapMixClockStatusAborted;
        return out;
    }
    const uint64_t nowNs = mClock.nowNs();
    if (req.path == quantapMixPathDisplayTimer && mRouteRetry == 0) {
        if (mLastDisplayTimerNs != 0 && nowNs - mLastDisplayTimerNs < kDisplayTimerThrottleNs) {
            out.mStatus = quantapMixClockStatusThrottled;
            return out;
        }
        mLastDisplayTimerNs = nowNs;
    }
    const int maySet = on(req.authority == quantapMixAuthorityGridHunt);
    mLastRoute = mRoute.read();
    const int mayRefresh = quantap_write_mix_clock_may_refresh_nominal(
        req.path, req.path >= 0 ? 1 : 0, mLastRoute.tapIOStartArmed, maySet);
    double mix = mLoopbackHz.load(std::memory_order_relaxed);
    if (mayRefresh != 0 && mLastRoute.loopback != 0) {
        double probed = 0;
        const int32_t st = mHAL.nominalRate(mLastRoute.loopback, &probed);
        if (st == 0 && probed >= minRate) {
            mix = probed;
            noteLoopbackHz(mix);
        } else {
            mix = 0;
        }
    }
    const int already = on(mix >= minRate && quantap_hal_rate_matches(mix, want) != 0);
    int didSet = 0;
    if (maySet != 0 && !already) {
        QuantapTapSourceSnapshot source{};
        if (mLastRoute.loopback != 0) {
            mHAL.tapSourceSnapshot(mLastRoute.loopback, mLastRoute, &source);
        }
        mSourceAtMixSet = source;
        const int32_t bufferStatus = configureTapBufferForHop(mix, want);
        if (bufferStatus != 0) {
            out.mStatus = bufferStatus;
            out.mix = mix;
            publishSnapshot();
            return out;
        }
        if (req.huntEpoch != 0 && !huntEpochMatches(req.huntEpoch)) {
            out.mStatus = quantapMixClockStatusAborted;
            return out;
        }
        if (!collectAndApplyMixTargets(req, want, minRate, mix, maySet, already, out, didSet)) {
            return out;
        }
        // A hunt-driven request may clear leftover native; a non-hunt hop must not.
        if (req.huntEpoch != 0) {
            setTapNativeHz(0, 0);
        }
    }
    emitMixClockLog(maySet, didSet, want, mix, policyAuthorityCode(req.authority), already);
    if (didSet != 0) {
        logMixClockDidSet(want);
    }
    out.mix = mix;
    out.mDidSet = didSet;
    publishSnapshot();
    return out;
}

void MixClockPlan::bindTap(QuantapTapPath* path) { mTap = path; }

void MixClockPlan::setTapNativeHz(double hz, double guardHz) {
    if (mTap == nullptr) return;
    double next = hz >= quantap_pcm_min_rate() ? quantap_sanitized_rate(hz, 0) : 0;
    if (guardHz >= quantap_pcm_min_rate() && next >= quantap_pcm_min_rate()) {
        const double want = quantap_sanitized_rate(guardHz, 0);
        if (quantap_hal_rate_matches(next, want) != 0) {
            next = want;
        } else {
            // A stamp that disagrees with the guard is unset, not the previous native.
            next = 0;
        }
    }
    const double cur = quantap_tap_path_hunt_tap_native_hz(mTap);
    if (quantap_hal_rate_matches(cur, next) != 0) return;
    quantap_tap_path_set_hunt_tap_native_hz(mTap, next);
}

void MixClockPlan::resetLedger() {
    mLedger = Ledger{};
    clearHopStamps();
    mMixSetHostNs = 0;
    publishSnapshot();
}

} // namespace control
} // namespace quantap

extern "C" {

double quantap_tap_path_hunt_tap_native_hz(const QuantapTapPath* path) {
    if (path == nullptr) return 0;
    return path->huntTapNativeHz.load(std::memory_order_relaxed);
}

} // extern "C"
