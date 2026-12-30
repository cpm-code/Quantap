#include "AudioDeadlinePolicy.h"
#include "AudioDeadlineShared.h"
#include "MixPlaybackBridge.h"
#include "MusicPostLockBridge.h"
#include "PolicyTables.h"
#include "PolicyTablesSourceToSink.h"
#include "QuantapPCMWord.hpp"

#include <cmath>

extern "C" {

int quantap_sourcesink_listen_min_egress_bytes(int multiplier, int bytesPerFrame) {
    const int mult = multiplier > 1 ? multiplier : 1;
    const int bpf = bytesPerFrame > 0 ? bytesPerFrame : 8;
    const int blockFrames = 512;
    const int blocks = 3;
    const long long out =
        (long long)blockFrames * (long long)mult * (long long)bpf * (long long)blocks;
    if (out > quantap::pcm::kInt32Max) {
        return quantap::pcm::kInt32Max;
    }
    return (int)out;
}

static int mayUnmuteMix(int tapCadenceMatches, int cadenceLost, double measuredHz) {
    return (tapCadenceMatches != 0 && cadenceLost == 0 && pcmMeasuredCadenceLive(measuredHz) &&
            std::isfinite(measuredHz) && measuredHz > 0.0)
               ? 1
               : 0;
}

int quantap_listen_start_may_unmute(int tapCadenceMatches, int cadenceLost, double measuredHz) {
    return mayUnmuteMix(tapCadenceMatches, cadenceLost, measuredHz);
}

int quantap_listen_start_action(
    int tapCadenceMatches,
    int cadenceLost,
    double measuredHz,
    int dacRendering,
    int reclockReady) {
    if (mayUnmuteMix(tapCadenceMatches, cadenceLost, measuredHz) == 0) {
        return quantapListenHoldMuted;
    }
    if (dacRendering && reclockReady) {
        return quantapListenGoLive;
    }
    return quantapListenRestampOutput;
}

int quantap_listen_action(
    int tapCadenceMatches,
    int cadenceLost,
    double measuredHz,
    int dacRendering,
    int reclockReady,
    int playing) {
    const int base = quantap_listen_start_action(
        tapCadenceMatches, cadenceLost, measuredHz, dacRendering, reclockReady);
    if (base != quantapListenHoldMuted || playing == 0 || dacRendering == 0) {
        return base;
    }
    const int unmeasured = cadenceLost == 0 && !(measuredHz > 0.0) ? 1 : 0;
    return unmeasured != 0 ? quantapListenGoLiveAfterStart : quantapListenHoldMutedRetry;
}

int quantap_listen_hold_retry_may_run(int startJob, int egressAccepting) {
    return startJob == 0 && egressAccepting == 0 ? 1 : 0;
}

int quantap_sourcesink_live_rate_handoff_defer(int playing, int egressRateChanges, int startJob) {
    return playing != 0 && egressRateChanges != 0 && startJob == 0 ? 1 : 0;
}

int quantap_sourcesink_live_rate_handoff_may_program(double lockedHz, int primed) {
    return quantap_sourcesink_may_program_dac(lockedHz) != 0 && primed != 0 ? 1 : 0;
}

double quantap_sourcesink_open_client_hz(double capturedHz, double afterConfigureHz) {
    if (afterConfigureHz >= quantap_pcm_min_rate()) {
        return afterConfigureHz;
    }
    if (capturedHz >= quantap_pcm_min_rate()) {
        return capturedHz;
    }
    return quantap_pcm_min_rate();
}

int quantap_sourcesink_live_rate_handoff_should_set_nominal(double currentHz, double targetHz) {
    if (!(targetHz >= quantap_pcm_min_rate())) {
        return 0;
    }
    if (currentHz >= quantap_pcm_min_rate() && quantap_hal_rate_matches(currentHz, targetHz) != 0) {
        return 0;
    }
    return 1;
}

int quantap_sourcesink_live_rate_handoff_restarts_client(
    int unitRunning,
    double deviceHz,
    double clientHz,
    double targetHz,
    int clientIsFloat,
    int wantInteger) {
    if (unitRunning == 0) {
        return 1;
    }
    if (quantap_sourcesink_live_rate_handoff_should_set_nominal(deviceHz, targetHz) != 0) {
        return 1;
    }
    if (!(clientHz >= quantap_pcm_min_rate()) || quantap_hal_rate_matches(clientHz, targetHz) == 0) {
        return 1;
    }
    if (wantInteger != 0 && clientIsFloat != 0) {
        return 1;
    }
    return 0;
}

int quantap_sourcesink_live_rate_handoff_egress_primed(int outBytes, int multiplier, int bytesPerFrame) {
    if (outBytes < 0) {
        return 0;
    }
    return outBytes >= quantap_sourcesink_listen_min_egress_bytes(multiplier, bytesPerFrame) ? 1 : 0;
}

int quantap_sourcesink_park_endpoint_bits(int endpointBits, int dspOutputCeilingBits) {
    if (dspOutputCeilingBits >= 24) {
        return 24;
    }
    if (endpointBits >= 16 && endpointBits < 32) {
        return endpointBits;
    }
    return 24;
}

int quantap_sourcesink_endpoint_bits_ready(int endpointBits) {
    return endpointBits == 16 || endpointBits == 24 ? 1 : 0;
}

int quantap_sourcesink_live_rate_handoff_may_go_live(int primed, double lockedHz) {
    if (quantap_sourcesink_may_program_dac(lockedHz) == 0) {
        return 0;
    }
    return primed != 0 ? 1 : 0;
}

int quantap_sourcesink_listen_open_ring_holds(
    int alreadyOpen, int outBytes, int needBytes, int periodBytes) {
    if (alreadyOpen == 0 || outBytes <= 0 || needBytes <= 0) return 0;
    const long long have = static_cast<long long>(outBytes) + (periodBytes > 0 ? periodBytes : 0);
    return have >= needBytes ? 1 : 0;
}

int quantap_sourcesink_listen_holds_for_post_lock_restart(
    int playFromZeroCause, int postLockSpliceStep, int keepsOpeningFill, int leftoverWipe) {
    if (postLockSpliceStep > 0 && leftoverWipe != 0) return 1;
    if (playFromZeroCause != 0 && keepsOpeningFill == 0) return 1;
    return 0;
}

int quantap_sourcesink_physical_rate_lags(
    int waitsSoFar, int maxWaits, int hasPhysical, double physicalHz, double egressHz) {
    if (waitsSoFar >= maxWaits) return 0;
    if (!(egressHz >= quantap_pcm_min_rate())) return 0;
    if (hasPhysical == 0) return 0;
    if (quantap_hal_rate_matches(physicalHz, egressHz) != 0) return 0;
    return 1;
}

int quantap_sourcesink_go_live_cadence(
    int cancelled, int huntHolds, int cadenceMatches, int polls, int maxPolls) {
    const int trusted = maxPolls > 0 && polls >= maxPolls ? 1 : 0;
    return quantap_mix_cadence_wait_poll(cancelled, 1, huntHolds, cadenceMatches, trusted);
}

int quantap_play_from_zero_permits(int cause) {
    return cause == quantapPlayFromZeroCauseHuntFoundRate ? 1 : 0;
}

int quantap_sourcesink_keep_opening_fill_at(
    int armed, double fillHz, double lockedHz, double parkHz) {
    if (armed == 0 || fillHz < quantap_pcm_min_rate()) {
        return 0;
    }
    if (lockedHz >= quantap_pcm_min_rate()) {
        return quantap_hal_rate_matches(fillHz, lockedHz);
    }
    if (parkHz < quantap_pcm_min_rate()) {
        return 0;
    }
    return quantap_hal_rate_matches(fillHz, parkHz);
}

int quantap_sourcesink_keep_opening_fill(int armed, double fillHz, double lockedHz) {
    return quantap_sourcesink_keep_opening_fill_at(armed, fillHz, lockedHz, 0);
}

int quantap_sourcesink_sleep_blocks_egress(int systemAsleep, int sleepStop) {
    return (systemAsleep != 0 || sleepStop != 0) ? 1 : 0;
}

int quantap_sourcesink_device_change_may_resume(
    int resumePending, uint32_t device, int outputIsUnsafe, int sleepBlocks) {
    if (resumePending == 0 || device == 0 || outputIsUnsafe != 0 || sleepBlocks != 0) {
        return 0;
    }
    return 1;
}

int quantap_sourcesink_play_log_may_emit(int poll) {
    if (poll <= 1) {
        return 1;
    }
    return (poll & 7) == 0 ? 1 : 0;
}

} // extern "C"
