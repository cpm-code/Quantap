#include "HuntPackFlowInternal.hpp"
#include "AudioDeadlinePolicy.h"
#include "GridSessionBridge.h"
#include "HuntPackRebuildBridge.h"
#include "MixPlaybackBridge.h"
#include <cstring>
#include "FixedText.hpp"
#include "CaptureChromePresentationBridge.h"
#include "GridHuntListen.h"
#include "GridHuntMixExecutionBridge.h"
#include "KeepLeaveBridge.h"
#include "PolicyTables.h"
#include "DACDeadline.h"
#include "SessionExecutionPlayPath.h"
#include "UnfairLock.hpp"

namespace {

enum { kLogQuiet = 0,
       kLogGeneral = 1 };

int huntPackFormatMatches(const QuantapHuntPackFormat* a, const QuantapHuntPackFormat* b) {
    if (a == nullptr || b == nullptr) {
        return 0;
    }
    const int sameFloat = ((a->isFloat != 0) == (b->isFloat != 0)) ? 1 : 0;
    return a->bitDepth == b->bitDepth && a->channels == b->channels && sameFloat != 0 &&
                   quantap_hal_rate_matches(a->sampleRate, b->sampleRate) != 0
               ? 1
               : 0;
}

double huntPackReadSensor(void* ctx) {
    QuantapHostHuntPack hostTable{};
    const QuantapHostHuntPack* host = copyHuntPackHostTable(&hostTable) ? &hostTable : nullptr;
    if (host == nullptr) {
        return 0;
    }
    const int up = host->upsamplingEnabled != nullptr ? host->upsamplingEnabled(ctx) : 0;
    const int has = host->dspIngressPresent != nullptr ? host->dspIngressPresent(ctx) : 0;
    const double minR = quantap_pcm_min_rate();
    double ring = 0;
    if (up != 0 && has != 0 && host->dspTapRingHz != nullptr) {
        ring = host->dspTapRingHz(ctx);
    }
    const bool ringOK = up != 0 && has != 0 && ring >= minR;
    double bufferHz = 0;
    if (!ringOK && host->bufferFormat != nullptr) {
        QuantapHuntPackFormat buffer{};
        host->bufferFormat(ctx, &buffer);
        bufferHz = buffer.sampleRate;
    }
    double requestedHz = 0;
    const bool bufferOK = bufferHz >= minR;
    if (!ringOK && !bufferOK && host->requestedFormat != nullptr) {
        QuantapHuntPackFormat requested{};
        host->requestedFormat(ctx, &requested);
        requestedHz = requested.sampleRate;
    }
    return quantap_hunt_pack_sensor_hz(up, has, ring, bufferHz, requestedHz);
}

void huntPackApplyBridge(
    void* ctx,
    int up,
    int plan,
    int mixPackOK,
    int dspLive,
    int bufferMatches,
    double nativeHz,
    const QuantapHuntPackFormat* target,
    const char* reason,
    const char* dspReason) {
    QuantapHostHuntPack hostTable{};
    const QuantapHostHuntPack* host = copyHuntPackHostTable(&hostTable) ? &hostTable : nullptr;
    if (host == nullptr || target == nullptr) {
        return;
    }
    if (up != 0) {
        if (plan == quantapHuntPackPlanRebuild) {
            if (quantap_hunt_pack_should_adopt_dsp(mixPackOK, dspLive) != 0 && host->adoptDSPTapClock != nullptr) {
                host->adoptDSPTapClock(ctx, nativeHz);
            }
            if (host->rebuildDownstream != nullptr) {
                host->rebuildDownstream(ctx, target, dspReason);
            }
            if (host->stampHuntMixPack != nullptr) {
                host->stampHuntMixPack(ctx, nativeHz);
            }
            const double afterStamp = huntPackReadSensor(ctx);
            const int ok = quantap_hal_rate_matches(afterStamp, nativeHz) != 0 ? 1 : 0;
            const int liveNow = host->dspLoopLive != nullptr ? host->dspLoopLive(ctx) : 0;
            if (quantap_hunt_pack_should_adopt_dsp(ok, liveNow) != 0 && host->adoptDSPTapClock != nullptr) {
                host->adoptDSPTapClock(ctx, nativeHz);
            }
            return;
        }
        if (quantap_hunt_pack_should_adopt_dsp(mixPackOK, dspLive) != 0 && host->adoptDSPTapClock != nullptr) {
            host->adoptDSPTapClock(ctx, nativeHz);
        } else if (bufferMatches == 0 && host->stampHuntMixPack != nullptr) {
            host->stampHuntMixPack(ctx, nativeHz);
        }
        return;
    }
    if (plan == quantapHuntPackPlanRebuild) {
        if (host->rebuildDownstream != nullptr) {
            host->rebuildDownstream(ctx, target, reason);
        }
        if (host->stampHuntMixPack != nullptr) {
            host->stampHuntMixPack(ctx, nativeHz);
        }
        return;
    }
    if (host->stampHuntMixPack != nullptr) {
        host->stampHuntMixPack(ctx, nativeHz);
    }
}

} // namespace

void huntPackRunRebuild(void* ctx, QuantapHuntPackRebuildArgs* args) {
    QuantapHostHuntPack hostTable{};
    const QuantapHostHuntPack* host = copyHuntPackHostTable(&hostTable) ? &hostTable : nullptr;
    if (host == nullptr || args == nullptr) {
        return;
    }
    if (host->syncTapPackPlan != nullptr) {
        host->syncTapPackPlan(ctx);
    }
    const double minR = quantap_pcm_min_rate();
    const double want = quantap_sanitized_rate(args->candidateHz, minR);
    if (!(want >= minR)) {
        return;
    }

    QuantapHuntPackFormat requested{};
    if (host->requestedFormat != nullptr) {
        host->requestedFormat(ctx, &requested);
    }
    const int32_t depth = args->hasBitDepth != 0 ? args->bitDepth : requested.bitDepth;
    const int32_t bits = (depth == 16 || depth == 24) ? depth : 24;
    QuantapHuntPackFormat music{};
    music.sampleRate = want;
    music.bitDepth = bits;
    music.channels = 2;
    QuantapHuntPackFormat native = music;
    if (host->nativeFormat != nullptr) {
        host->nativeFormat(ctx, &music, &native);
    }

    const double was = huntPackReadSensor(ctx);
    if (host->stampHuntMixPack != nullptr) {
        host->stampHuntMixPack(ctx, native.sampleRate);
    }
    if (host->syncTapPackPlan != nullptr) {
        host->syncTapPackPlan(ctx);
    }
    const int mixPackOK = quantap_hal_rate_matches(huntPackReadSensor(ctx), native.sampleRate) != 0 ? 1 : 0;
    const int up = host->upsamplingEnabled != nullptr ? host->upsamplingEnabled(ctx) : 0;
    const int dspLive = host->dspLoopLive != nullptr ? host->dspLoopLive(ctx) : 0;
    const int phase = host->gridHuntPhase != nullptr ? host->gridHuntPhase(ctx) : 0;
    const int lockOwns = quantap_grid_session_owns_lock_rate(phase);

    QuantapHuntPackFormat target = music;
    if (host->pipeFormat != nullptr) {
        host->pipeFormat(ctx, &music, &target);
    }
    QuantapHuntPackFormat buffer{};
    if (host->bufferFormat != nullptr) {
        host->bufferFormat(ctx, &buffer);
    }
    const int bufferMatches = huntPackFormatMatches(&buffer, &target);
    const int plan = quantap_hunt_pack_rebuild_plan(up, mixPackOK, bufferMatches, dspLive, lockOwns);
    if (plan == quantapHuntPackPlanSkipDone) {
        return;
    }

    char reason[192];
    copyCStr(reason, sizeof reason, args->reason != nullptr ? args->reason : "");
    char dspReason[224];
    (void)formatInto(dspReason, "{} dsp egress", reason);
    huntPackApplyBridge(ctx, up, plan, mixPackOK, dspLive, bufferMatches, native.sampleRate, &target, reason, dspReason);

    if (host->syncTapPackPlan != nullptr) {
        host->syncTapPackPlan(ctx);
    }
    double after = huntPackReadSensor(ctx);
    if (quantap_hal_rate_matches(after, native.sampleRate) == 0) {
        if (host->stampHuntMixPack != nullptr) {
            host->stampHuntMixPack(ctx, native.sampleRate);
        }
        if (host->syncTapPackPlan != nullptr) {
            host->syncTapPackPlan(ctx);
        }
        after = huntPackReadSensor(ctx);
    }
    char line[192];
    (void)formatInto(line, "grid-hunt pack {} want={:.0f} was={:.0f} now={:.0f}", quantap_hal_rate_matches(after, native.sampleRate) != 0 ? "rebuilt" : "still-lagging", native.sampleRate, was, after);
    huntPackLog(ctx, kLogGeneral, line);
}

namespace {

quantap::support::UnfairLock gHostMu;
QuantapHostHuntPack gHost{};
int gRegistered = 0;

struct ParkInFlight {
    void* ctx;
    explicit ParkInFlight(void* inCtx) : ctx(inCtx) {
        QuantapHostHuntPack hostTable{};
        const QuantapHostHuntPack* host = copyHuntPackHostTable(&hostTable) ? &hostTable : nullptr;
        if (host != nullptr && host->setParkJobInFlight != nullptr) {
            host->setParkJobInFlight(ctx, 1);
        }
    }
    ~ParkInFlight() {
        QuantapHostHuntPack hostTable{};
        const QuantapHostHuntPack* host = copyHuntPackHostTable(&hostTable) ? &hostTable : nullptr;
        if (host != nullptr && host->setParkJobInFlight != nullptr) {
            host->setParkJobInFlight(ctx, 0);
        }
    }
    ParkInFlight(const ParkInFlight&) = delete;
    ParkInFlight& operator=(const ParkInFlight&) = delete;
};

} // namespace

bool copyHuntPackHostTable(QuantapHostHuntPack* out) {
    quantap::support::UnfairLockGuard lock(gHostMu);
    if (gRegistered == 0) {
        return false;
    }
    if (out != nullptr) {
        *out = gHost;
    }
    return true;
}

extern "C" void quantap_host_hunt_pack_register(const QuantapHostHuntPack* table) {
    quantap::support::UnfairLockGuard lock(gHostMu);
    if (table == nullptr) {
        gRegistered = 0;
        std::memset(&gHost, 0, sizeof gHost);
        return;
    }
    gHost = *table;
    gRegistered = 1;
}

extern "C" void quantap_hunt_pack_flow_run(int32_t kind, void* ctx, void* args) {
    if (!copyHuntPackHostTable(nullptr)) {
        return;
    }
    switch (kind) {
    case quantapHuntPackFlowPark:
        if (args != nullptr) {
            huntPackRunPark(ctx, static_cast<QuantapHuntPackParkArgs*>(args));
        }
        break;
    case quantapHuntPackFlowArmMute:
        huntPackRunArm(ctx);
        break;
    case quantapHuntPackFlowRebuild:
        if (args != nullptr) {
            huntPackRunRebuild(ctx, static_cast<QuantapHuntPackRebuildArgs*>(args));
        }
        break;
    case quantapHuntPackFlowStamp:
        if (args != nullptr) {
            huntPackRunStamp(ctx, static_cast<const QuantapHuntPackStampArgs*>(args));
        }
        break;
    case quantapHuntPackFlowApplyNative:
        if (args != nullptr) {
            huntPackRunApplyNative(ctx, static_cast<const QuantapHuntPackNativeArgs*>(args));
        }
        break;
    case quantapHuntPackFlowRefreshTap:
        if (args != nullptr) {
            huntPackRunRefreshTap(ctx, static_cast<const QuantapHuntPackRefreshTapArgs*>(args));
        }
        break;
    case quantapHuntPackFlowRefreshMusic:
        if (args != nullptr) {
            huntPackRunRefreshMusic(ctx, static_cast<const QuantapHuntPackRefreshMusicArgs*>(args));
        }
        break;
    default:
        break;
    }
}

void huntPackRunPark(void* ctx, QuantapHuntPackParkArgs* args) {
    QuantapHostHuntPack hostTable{};
    const QuantapHostHuntPack* host = copyHuntPackHostTable(&hostTable) ? &hostTable : nullptr;
    if (host == nullptr || args == nullptr) {
        return;
    }
    const ParkInFlight inFlight(ctx);
    const int follows = host->followsMusic != nullptr ? host->followsMusic(ctx) : 0;
    if (quantap_grid_hunt_may_drive_hunt(follows) == 0) {
        huntPackLog(ctx, kLogQuiet, "grid-hunt park skipped — mix picker override");
        return;
    }
    if (host->cancelCadenceWait != nullptr) {
        host->cancelCadenceWait(ctx);
    }
    if (host->mintMixEpoch != nullptr) {
        host->mintMixEpoch(ctx);
    }
    const uint64_t parkEpoch = host->parkEpoch != nullptr ? host->parkEpoch(ctx) : 0;
    if (host->clearPendingLock != nullptr) {
        host->clearPendingLock(ctx);
    }

    double hz = 0;
    int seeded = 0;
    const double minR = quantap_pcm_min_rate();
    if (args->hasPreselected != 0 && args->preselectedHz >= minR) {
        hz = quantap_grid_hunt_park_candidate_hz(args->preselectedHz, 1, 0, 0, 0);
        seeded = host->hasParkSeedChrome != nullptr ? host->hasParkSeedChrome(ctx) : 0;
    } else if (host->resolveParkSeed != nullptr) {
        int32_t seededOut = 0;
        host->resolveParkSeed(ctx, args->forceColdStart, &hz, &seededOut);
        seeded = seededOut;
    }

    const int previousPhase = host->gridHuntPhase != nullptr ? host->gridHuntPhase(ctx) : 0;
    const double previousCandidate = host->gridHuntCandidateHz != nullptr ? host->gridHuntCandidateHz(ctx) : 0;
    if (host->applyParkPhase != nullptr) {
        host->applyParkPhase(ctx, hz);
    }
    const double mixHz = host->sessionLoopbackHz != nullptr ? host->sessionLoopbackHz(ctx) : 0;
    const int skips = quantap_grid_hunt_generation_skips_fade(mixHz, hz, previousPhase, previousCandidate);

    char line[160];
    if (skips != 0) {
        (void)formatInto(line, "grid-hunt park {:.0f} Hz deduped (mix already at candidate)", hz);
        huntPackLog(ctx, kLogQuiet, line);
    } else {
        const char* tag = "";
        if (seeded == quantapCaptureRateOriginFile)
            tag = " (file seed)";
        else if (seeded != 0)
            tag = " (db seed)";
        (void)formatInto(line, "grid-hunt park {:.0f} Hz{}", hz, tag);
        huntPackLog(ctx, kLogGeneral, line);
    }

    const uint64_t nowEpoch = host->parkEpoch != nullptr ? host->parkEpoch(ctx) : parkEpoch;
    if (nowEpoch == parkEpoch && host->clearHuntTask != nullptr) {
        host->clearHuntTask(ctx);
    }
}

static int huntPackDigitallySilent(void* ctx, const QuantapHostHuntPack* host) {
    if (host != nullptr && host->digitallySilent != nullptr) {
        return host->digitallySilent(ctx);
    }
    return 0;
}

void huntPackRunArm(void* ctx) {
    QuantapHostHuntPack hostTable{};
    const QuantapHostHuntPack* host = copyHuntPackHostTable(&hostTable) ? &hostTable : nullptr;
    if (host == nullptr) {
        return;
    }
    if (host->noteMixHuntHold != nullptr) {
        host->noteMixHuntHold(ctx);
    }
    const int silent = huntPackDigitallySilent(ctx, host);
    if (quantap_mix_hunt_hold_should_drain(silent) != 0) {
        if (quantap_mix_follow_play_path_mute_fade_wipe(ctx) == 0 && host->muteFadeThenWipe != nullptr) {
            host->muteFadeThenWipe(ctx);
        }
    } else {
        if (host->holdSilentOnEngine != nullptr) {
            host->holdSilentOnEngine(ctx);
        }
    }
    if (quantap_play_path_hold_downstream() == 0 && host->holdDownstream != nullptr) {
        host->holdDownstream(ctx);
    }
}

extern "C" int quantap_hunt_pack_should_adopt_dsp(int mixPackOK, int dspLoopIsLive) {
    if (mixPackOK == 0) {
        return 1;
    }
    if (dspLoopIsLive == 0) {
        return 1;
    }
    return 0;
}

extern "C" double quantap_hunt_pack_sensor_hz(
    int upsampling,
    int hasIngress,
    double dspTapRingHz,
    double bufferHz,
    double requestedHz) {
    const double minR = quantap_pcm_min_rate();
    if (upsampling != 0 && hasIngress != 0 && dspTapRingHz >= minR) {
        return dspTapRingHz;
    }
    if (bufferHz >= minR) {
        return bufferHz;
    }
    return requestedHz;
}

extern "C" int quantap_hunt_pack_accept_native_hz(
    double hz,
    int hasCandidate,
    double candidateHz,
    double cachedHz,
    double* outHz) {
    const double minR = quantap_pcm_min_rate();
    double next = hz >= minR ? quantap_sanitized_rate(hz, minR) : 0.0;
    if (hasCandidate != 0 && candidateHz >= minR && next >= minR) {
        const double want = quantap_sanitized_rate(candidateHz, minR);
        if (quantap_hal_rate_matches(next, want) != 0) {
            next = want;
        } else {
            return 0;
        }
    }
    if (quantap_hal_rate_matches(cachedHz, next) != 0) {
        return 0;
    }
    if (outHz != nullptr) {
        *outHz = next;
    }
    return 1;
}

extern "C" int quantap_hunt_pack_refresh_due(
    double candidateHz,
    double loopbackHz,
    double cachedNativeHz,
    uint64_t nowNs,
    uint64_t lastNs,
    uint64_t minIntervalNs,
    double* outWant) {
    const double minR = quantap_pcm_min_rate();
    double want = 0;
    if (candidateHz >= minR) {
        want = quantap_sanitized_rate(candidateHz, minR);
    } else if (loopbackHz >= minR) {
        want = quantap_sanitized_rate(loopbackHz, minR);
    }
    if (!(want >= minR)) {
        return 0;
    }
    if (cachedNativeHz >= minR && quantap_hal_rate_matches(cachedNativeHz, want) != 0) {
        return 0;
    }
    if (minIntervalNs > 0 && lastNs != 0 && (nowNs - lastNs) < minIntervalNs) {
        return 0;
    }
    if (outWant != nullptr) {
        *outWant = want;
    }
    return 1;
}

extern "C" int quantap_hunt_pack_music_refresh_due(uint64_t nowNs, uint64_t lastNs, uint64_t minIntervalNs) {
    if (lastNs != 0 && (nowNs - lastNs) < minIntervalNs) {
        return 0;
    }
    return 1;
}

extern "C" void quantap_hunt_pack_stamp_plan(
    double hz,
    double loopbackHz,
    double requestedHz,
    int requestedBits,
    double bufferHz,
    int bufferBits,
    int bufferChannels,
    int upsampling,
    QuantapHuntPackStampPlan* out) {
    if (out == nullptr) {
        return;
    }
    std::memset(out, 0, sizeof *out);
    const double minR = quantap_pcm_min_rate();
    if (!(hz >= minR)) {
        return;
    }
    out->proceed = 1;
    out->want = quantap_sanitized_rate(hz, minR);
    out->setLoopback = quantap_hal_rate_matches(loopbackHz, out->want) == 0 ? 1 : 0;
    out->setRequested = quantap_hal_rate_matches(requestedHz, out->want) == 0 ? 1 : 0;
    if (upsampling != 0) {
        out->dspIngress = 1;
        return;
    }
    out->ensureNoop = 1;
    if (quantap_hal_rate_matches(bufferHz, out->want) == 0) {
        out->resetBuffer = 1;
        int bits = 24;
        if (requestedBits == 16 || requestedBits == 24) {
            bits = requestedBits;
        } else if (bufferBits == 16 || bufferBits == 24) {
            bits = bufferBits;
        }
        out->bufferBits = bits;
        int channels = bufferChannels;
        if (channels < 2) {
            channels = 2;
        }
        out->bufferChannels = channels;
    }
}

void huntPackRunStamp(void* ctx, const QuantapHuntPackStampArgs* args) {
    QuantapHostHuntPack hostTable{};
    const QuantapHostHuntPack* host = copyHuntPackHostTable(&hostTable) ? &hostTable : nullptr;
    if (host == nullptr || args == nullptr) {
        return;
    }
    const double loopback = host->engineLoopbackHz != nullptr ? host->engineLoopbackHz(ctx) : 0;
    QuantapHuntPackFormat requested{};
    if (host->requestedFormat != nullptr) {
        host->requestedFormat(ctx, &requested);
    }
    QuantapHuntPackFormat buffer{};
    if (host->bufferFormat != nullptr) {
        host->bufferFormat(ctx, &buffer);
    }
    const int up = host->upsamplingEnabled != nullptr ? host->upsamplingEnabled(ctx) : 0;
    QuantapHuntPackStampPlan plan{};
    quantap_hunt_pack_stamp_plan(
        args->hz,
        loopback,
        requested.sampleRate,
        requested.bitDepth,
        buffer.sampleRate,
        buffer.bitDepth,
        buffer.channels,
        up,
        &plan);
    if (plan.proceed == 0) {
        return;
    }
    if (plan.setLoopback != 0 && host->setEngineLoopbackHz != nullptr) {
        host->setEngineLoopbackHz(ctx, plan.want);
    }
    if (plan.setRequested != 0 && host->setRequestedFormat != nullptr) {
        host->setRequestedFormat(ctx, plan.want);
    }
    if (plan.dspIngress != 0) {
        if (host->stampDSPIngress != nullptr) {
            host->stampDSPIngress(ctx, plan.want);
        }
    } else {
        if (plan.resetBuffer != 0 && host->resetMixBuffer != nullptr) {
            host->resetMixBuffer(ctx, plan.want, plan.bufferBits, plan.bufferChannels);
        }
        if (plan.ensureNoop != 0 && host->ensureNoopIngress != nullptr) {
            host->ensureNoopIngress(ctx, plan.want);
        }
    }
    if (host->syncTapPackPlan != nullptr) {
        host->syncTapPackPlan(ctx);
    }
}

void huntPackRunApplyNative(void* ctx, const QuantapHuntPackNativeArgs* args) {
    QuantapHostHuntPack hostTable{};
    const QuantapHostHuntPack* host = copyHuntPackHostTable(&hostTable) ? &hostTable : nullptr;
    if (host == nullptr || args == nullptr || host->storeTapHuntNativeHz == nullptr) {
        return;
    }
    const double cached = host->tapHuntNativeHz != nullptr ? host->tapHuntNativeHz(ctx) : 0;
    double next = 0;
    if (quantap_hunt_pack_accept_native_hz(args->hz, args->hasCandidate, args->candidateHz, cached, &next) == 0) {
        return;
    }
    host->storeTapHuntNativeHz(ctx, next);
}

void huntPackRunRefreshTap(void* ctx, const QuantapHuntPackRefreshTapArgs* args) {
    QuantapHostHuntPack hostTable{};
    const QuantapHostHuntPack* host = copyHuntPackHostTable(&hostTable) ? &hostTable : nullptr;
    if (host == nullptr || args == nullptr) {
        return;
    }
    const double loopback = host->engineLoopbackHz != nullptr ? host->engineLoopbackHz(ctx) : 0;
    const double cached = host->tapHuntNativeHz != nullptr ? host->tapHuntNativeHz(ctx) : 0;
    const uint64_t now = host->nowNs != nullptr ? host->nowNs(ctx) : 0;
    const uint64_t last = host->lastTapRefreshNs != nullptr ? host->lastTapRefreshNs(ctx) : 0;
    double want = 0;
    if (quantap_hunt_pack_refresh_due(
            args->candidateHz, loopback, cached, now, last, args->minIntervalNs, &want) == 0) {
        return;
    }
    if (host->setLastTapRefreshNs != nullptr) {
        host->setLastTapRefreshNs(ctx, now);
    }
    if (host->scheduleTapProbe != nullptr) {
        host->scheduleTapProbe(ctx, want);
    }
}

void huntPackRunRefreshMusic(void* ctx, const QuantapHuntPackRefreshMusicArgs* args) {
    QuantapHostHuntPack hostTable{};
    const QuantapHostHuntPack* host = copyHuntPackHostTable(&hostTable) ? &hostTable : nullptr;
    if (host == nullptr || args == nullptr) {
        return;
    }
    const uint64_t now = host->nowNs != nullptr ? host->nowNs(ctx) : 0;
    const uint64_t last = host->lastMusicRefreshNs != nullptr ? host->lastMusicRefreshNs(ctx) : 0;
    if (quantap_hunt_pack_music_refresh_due(now, last, args->minIntervalNs) == 0) {
        return;
    }
    if (host->setLastMusicRefreshNs != nullptr) {
        host->setLastMusicRefreshNs(ctx, now);
    }
    if (host->scheduleMusicProbe != nullptr) {
        host->scheduleMusicProbe(ctx);
    }
}
