#include "HuntPackHostControl.h"
#include "HuntPackHostControlInternal.hpp"

#include "AudioDeadlinePolicy.h"
#include "DSPTapClockAdoptSession.h"
#include "HuntPackEngineLive.h"
#include "HuntPackFormat.h"
#include "LockedState.hpp"
#include "MixClockControl.h"
#include "MixPlaybackDoor.h"
#include "PCMRingDoor.h"
#include "PackedPipeRebuildSession.h"
#include "QuantapNow.h"
#include "SessionExecutionPlayPath.h"
#include "TapPath.h"

#if defined(__APPLE__)
#include "TapHALDoor.h"
#endif

#include <cmath>

namespace {

void* hostSession() {
    QuantapHuntPackEngineLive live{};
    quantap_hunt_pack_engine_live_copy(&live);
    if (live.hostSession != nullptr) {
        return live.hostSession;
    }
    QuantapSessionExecutionPlayBindings path{};
    if (quantap_play_path_copy(&path) != 0) {
        return path.hostSession;
    }
    return nullptr;
}

QuantapTapPath* liveTapPath() {
    QuantapHuntPackEngineLive live{};
    quantap_hunt_pack_engine_live_copy(&live);
    return (QuantapTapPath*)live.tapPath;
}

void writeFormat(QuantapHuntPackFormat* out, const QuantapHuntPackFormat& src) {
    if (out != nullptr) {
        *out = src;
    }
}

uint64_t nowNs() {
    return quantap_now_ns();
}

void setRing(void* ring, const QuantapHuntPackFormat& fmt) {
    if (ring == nullptr) {
        return;
    }
    QuantapPCMRingFormat next{};
    next.sampleRate = fmt.sampleRate;
    next.bitDepth = fmt.bitDepth;
    next.channels = fmt.channels;
    next.isFloat = fmt.isFloat;
    quantap_pcm_ring_set_format((QuantapPCMRing*)ring, next);
}

template <auto Member>
inline auto engineField = quantap::support::liveField<
    QuantapHuntPackEngineLive,
    quantap_hunt_pack_engine_live_copy,
    Member>;

void syncPlan(void*) {
    QuantapHuntPackEngineLive live{};
    quantap_hunt_pack_engine_live_copy(&live);
    if (live.tapPath != nullptr) {
        quantap_tap_path_update_mix_pack(
            (QuantapTapPath*)live.tapPath,
            live.loopbackHz,
            live.buffer.sampleRate,
            live.buffer.bitDepth,
            live.buffer.channels);
    }
}

void buffer(void*, QuantapHuntPackFormat* out) {
    QuantapHuntPackEngineLive live{};
    quantap_hunt_pack_engine_live_copy(&live);
    writeFormat(out, live.buffer);
}

void requested(void*, QuantapHuntPackFormat* out) {
    QuantapHuntPackEngineLive live{};
    quantap_hunt_pack_engine_live_copy(&live);
    writeFormat(out, live.requested);
}

void native(void*, const QuantapHuntPackFormat* music, QuantapHuntPackFormat* out) {
    QuantapHuntPackFormatFactsLive facts{};
    if (quantap_hunt_pack_format_facts_copy(&facts) == 0 || music == nullptr) {
        return;
    }
    quantap_hunt_pack_native_format(&facts, music, out);
}

void pipe(void*, const QuantapHuntPackFormat* music, QuantapHuntPackFormat* out) {
    QuantapHuntPackFormatFactsLive facts{};
    if (quantap_hunt_pack_format_facts_copy(&facts) == 0 || music == nullptr) {
        return;
    }
    quantap_hunt_pack_pipe_format(&facts, music, 1, out);
}

void adopt(void*, double hz) {
    void* session = hostSession();
    if (session == nullptr) {
        return;
    }
    quantap_dsp_tap_clock_adopt_at(session, hz, hz >= 8000.0 ? 1 : 0);
}

void rebuild(void*, const QuantapHuntPackFormat*, const char*) {
    void* session = hostSession();
    if (session != nullptr) {
        quantap_run_rebuild_downstream(session);
    }
}

void stamp(void*, double hz) {
    QuantapHuntPackStampArgs args{};
    args.hz = hz;
    quantap_hunt_pack_flow_run(quantapHuntPackFlowStamp, nullptr, &args);
}

void setEngineLoopback(void*, double hz) {
    quantap_hunt_pack_engine_live_note_loopback(hz);
    QuantapSessionExecutionPlayBindings path{};
    if (quantap_play_path_copy(&path) != 0 && path.control != nullptr) {
        quantap_control_mix_clock_note_loopback_hz((QuantapControl*)path.control, hz);
    }
}

void setRequested(void*, double hz) {
    QuantapHuntPackEngineLive live{};
    quantap_hunt_pack_engine_live_copy(&live);
    live.requested.sampleRate = hz;
    quantap_hunt_pack_engine_live_note_requested(&live.requested);
}

void stampIngress(void*, double hz) {
    quantap_dsp_tap_clock_force_ingress(hz);
}

void resetBuffer(void*, double hz, int32_t bits, int32_t channels) {
    QuantapHuntPackEngineLive live{};
    quantap_hunt_pack_engine_live_copy(&live);
    live.buffer.sampleRate = hz;
    if (bits > 0) {
        live.buffer.bitDepth = bits;
    }
    if (channels > 0) {
        live.buffer.channels = channels;
    }
    setRing(live.egressRing, live.buffer);
    quantap_hunt_pack_engine_live_note(&live);
}

void ensureNoop(void*, double hz) {
    QuantapHuntPackEngineLive live{};
    quantap_hunt_pack_engine_live_copy(&live);
    QuantapHuntPackFormat fmt = live.buffer;
    fmt.sampleRate = hz > 0 ? hz : fmt.sampleRate;
    if (live.ingressRing != nullptr) {
        setRing(live.ingressRing, fmt);
    }
}

void storeTapNative(void*, double hz) {
    quantap_hunt_pack_engine_live_store_tap_native(hz);
    QuantapTapPath* path = liveTapPath();
    if (path != nullptr) {
        quantap_tap_path_set_hunt_tap_native_hz(path, hz);
    }
    quantap_hunt_pack_publish_engine_sensors(nullptr);
}

uint64_t nowStamp(void*) {
    return nowNs();
}

void setLastTap(void*, uint64_t ns) {
    quantap_hunt_pack_engine_live_note_refresh(1, ns);
}

void setLastMusic(void*, uint64_t ns) {
    quantap_hunt_pack_engine_live_note_refresh(0, ns);
}

void probeTap(void*, double want) {
#if defined(__APPLE__)
    QuantapHuntPackEngineLive live{};
    quantap_hunt_pack_engine_live_copy(&live);
    if (live.tapObject == 0) {
        return;
    }
    QuantapPhysicalASBD asbd{};
    if (quantap_tap_get_format((AudioObjectID)live.tapObject, &asbd) != 0) {
        return;
    }
    double hz = asbd.sampleRate;
    if (want >= quantap_pcm_min_rate() && std::isfinite(hz) &&
        quantap_hal_rate_matches(hz, want) == 0) {
        hz = 0;
    }
    storeTapNative(nullptr, hz);
#else
    (void)want;
#endif
}

void probeMusic(void*) {
#if defined(__APPLE__)
    QuantapHuntPackEngineLive live{};
    quantap_hunt_pack_engine_live_copy(&live);
    if (live.musicProcessObject == 0) {
        return;
    }
    UInt32 running = 0;
    if (quantap_tap_get_process_is_running_output(
            (AudioObjectID)live.musicProcessObject, &running) != 0) {
        return;
    }
    live.musicIO = running != 0 ? 1 : 0;
    quantap_hunt_pack_engine_live_note(&live);
#endif
}

} // namespace

void huntPackHostFillEngine(QuantapHostHuntPack* table) {
    if (table == nullptr) {
        return;
    }
    table->syncTapPackPlan = syncPlan;
    table->upsamplingEnabled = engineField<&QuantapHuntPackEngineLive::upsampling>;
    table->dspIngressPresent = engineField<&QuantapHuntPackEngineLive::hasIngress>;
    table->dspTapRingHz = engineField<&QuantapHuntPackEngineLive::dspRingHz>;
    table->dspLoopLive = engineField<&QuantapHuntPackEngineLive::dspLive>;
    table->bufferFormat = buffer;
    table->requestedFormat = requested;
    table->nativeFormat = native;
    table->pipeFormat = pipe;
    table->adoptDSPTapClock = adopt;
    table->rebuildDownstream = rebuild;
    table->stampHuntMixPack = stamp;
    table->engineLoopbackHz = engineField<&QuantapHuntPackEngineLive::loopbackHz>;
    table->setEngineLoopbackHz = setEngineLoopback;
    table->setRequestedFormat = setRequested;
    table->stampDSPIngress = stampIngress;
    table->resetMixBuffer = resetBuffer;
    table->ensureNoopIngress = ensureNoop;
    table->tapHuntNativeHz = engineField<&QuantapHuntPackEngineLive::tapHuntNativeHz>;
    table->storeTapHuntNativeHz = storeTapNative;
    table->nowNs = nowStamp;
    table->lastTapRefreshNs = engineField<&QuantapHuntPackEngineLive::lastTapRefreshNs>;
    table->setLastTapRefreshNs = setLastTap;
    table->lastMusicRefreshNs = engineField<&QuantapHuntPackEngineLive::lastMusicRefreshNs>;
    table->setLastMusicRefreshNs = setLastMusic;
    table->scheduleTapProbe = probeTap;
    table->scheduleMusicProbe = probeMusic;
}
