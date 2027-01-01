#include "HostCopyHelpers.hpp"
#include "HostPipeSamplePublishInternal.hpp"

#include "SessionExecutionPlayPath.h"

#include <pthread.h>
#include <vector>

namespace quantap::host {

PublishedSampleStore& publishedSampleStore() {
    static PublishedSampleStore store;
    return store;
}

} // namespace quantap::host

namespace {

struct PendingPerform {
    void* ctx = nullptr;
    int32_t action = 0;
    QuantapHostEffect effect{};
    int hasEffect = 0;
};

quantap::support::UnfairLock gPendingMu;
std::vector<PendingPerform> gPending;

using quantap::host::copyCapped;
using quantap::host::kHostSampleCap;
using quantap::host::publishedSampleStore;

int copyInts(int* dst, const int* src, int32_t count) {
    return quantap::host::copyInts(dst, kHostSampleCap, src, count);
}

int copyDoubles(double* dst, const double* src, int32_t count) {
    return quantap::host::copyDoubles(dst, kHostSampleCap, src, count);
}

void applyPendingPerforms(std::vector<PendingPerform>& pending) {
    for (PendingPerform& item : pending) {
        if (item.hasEffect != 0) {
            quantap_host_perform_effect(item.ctx, item.action, &item.effect);
        } else {
            quantap_host_perform(item.ctx, item.action);
        }
    }
}

} // namespace

void quantap_host_pipe_publish_tap_clock(const QuantapDSPTapClockAdoptSampleLiveIn* in) {
    auto& samples = publishedSampleStore();
    quantap::support::UnfairLockGuard lock(samples.mu);
    if (in == nullptr) {
        samples.tapClockLive = 0;
        samples.tapClock = {};
        return;
    }
    samples.tapClock = *in;
    samples.tapClockLive = 1;
}

void quantap_host_pipe_publish_packed_rebuild(const QuantapPackedPipeRebuildSampleBindIn* in) {
    auto& samples = publishedSampleStore();
    quantap::support::UnfairLockGuard lock(samples.mu);
    if (in == nullptr) {
        samples.packedLive = 0;
        samples.packed = {};
        samples.packedReason[0] = '\0';
        samples.packedLabel[0] = '\0';
        return;
    }
    samples.packed = *in;
    copyCapped(samples.packedReason, quantapPackedPipeRebuildReasonCap, in->reason);
    copyCapped(samples.packedLabel, quantapPackedPipeRebuildShortLabelCap, in->targetShortLabel);
    samples.packed.reason = samples.packedReason;
    samples.packed.targetShortLabel = samples.packedLabel;
    samples.packedLive = 1;
}

void quantap_host_pipe_publish_rebuild_reason(const char* reason) {
    auto& samples = publishedSampleStore();
    quantap::support::UnfairLockGuard lock(samples.mu);
    if (samples.packedLive == 0) {
        return;
    }
    copyCapped(samples.packedReason, quantapPackedPipeRebuildReasonCap, reason);
    samples.packed.reason = samples.packedReason;
}

void quantap_host_pipe_publish_packed_mix_live(const QuantapPackedPipeRebuildMixLiveSampleIn* in) {
    auto& samples = publishedSampleStore();
    quantap::support::UnfairLockGuard lock(samples.mu);
    if (in == nullptr) {
        samples.mixLive = 0;
        samples.mix = {};
        return;
    }
    samples.mix = *in;
    samples.mixLive = 1;
}

void quantap_host_pipe_publish_downstream(const QuantapDownstreamPipeFacts* facts) {
    auto& samples = publishedSampleStore();
    quantap::support::UnfairLockGuard lock(samples.mu);
    if (facts == nullptr) {
        samples.downstreamLive = 0;
        samples.downstream = {};
        return;
    }
    samples.downstream = *facts;
    samples.downstreamLive = 1;
}

void quantap_host_pipe_publish_pipeline_http(const QuantapPipelineHTTPFacts* facts) {
    auto& samples = publishedSampleStore();
    quantap::support::UnfairLockGuard lock(samples.mu);
    if (facts == nullptr) {
        samples.httpLive = 0;
        samples.http = {};
        return;
    }
    samples.http = *facts;
    samples.httpLive = 1;
}

void quantap_host_pipe_publish_restore(const QuantapRestoreFacts* facts) {
    auto& samples = publishedSampleStore();
    quantap::support::UnfairLockGuard lock(samples.mu);
    if (facts == nullptr) {
        samples.restoreLive = 0;
        samples.restore = {};
        return;
    }
    samples.restore = *facts;
    samples.restoreLive = 1;
}

void quantap_host_pipe_publish_multiplier(
    int32_t reconfigure,
    double musicHz,
    int32_t musicBits,
    int32_t musicChannels,
    const QuantapDSPMultiplierSampleEnableIn* enableIn,
    const QuantapDSPMultiplierApplySampleIn* applyIn) {
    auto& samples = publishedSampleStore();
    quantap::support::UnfairLockGuard lock(samples.mu);
    samples.multiplier = {};
    if (enableIn == nullptr || applyIn == nullptr) {
        return;
    }
    samples.multiplier.live = 1;
    samples.multiplier.reconfigure = reconfigure;
    samples.multiplier.musicHz = musicHz;
    samples.multiplier.musicBits = musicBits;
    samples.multiplier.musicChannels = musicChannels;
    samples.multiplier.enable = *enableIn;
    samples.multiplier.apply = *applyIn;
    samples.multiplier.apply.rateCount = copyDoubles(samples.multiplier.rates, applyIn->rates, applyIn->rateCount);
    samples.multiplier.apply.rates = samples.multiplier.rates;
    samples.multiplier.apply.modeCount =
        copyDoubles(samples.multiplier.modeRates, applyIn->modeRates, applyIn->modeCount);
    samples.multiplier.apply.modeRates = samples.multiplier.modeRates;
    copyInts(samples.multiplier.modeDepths, applyIn->modeDepths, applyIn->modeCount);
    samples.multiplier.apply.modeDepths = samples.multiplier.modeDepths;
    samples.multiplier.apply.depthCount =
        copyInts(samples.multiplier.bitDepths, applyIn->bitDepths, applyIn->depthCount);
    samples.multiplier.apply.bitDepths = samples.multiplier.bitDepths;
    samples.multiplier.apply.allowedCount =
        copyInts(samples.multiplier.allowed, applyIn->allowed, applyIn->allowedCount);
    samples.multiplier.apply.allowed = samples.multiplier.allowed;
}

int quantap_host_pipe_copy_multiplier_music(
    double* hz,
    int32_t* bits,
    int32_t* channels,
    int32_t* reconfigure) {
    auto& samples = publishedSampleStore();
    quantap::support::UnfairLockGuard lock(samples.mu);
    if (samples.multiplier.live == 0) {
        return 0;
    }
    if (hz != nullptr) {
        *hz = samples.multiplier.musicHz;
    }
    if (bits != nullptr) {
        *bits = samples.multiplier.musicBits;
    }
    if (channels != nullptr) {
        *channels = samples.multiplier.musicChannels;
    }
    if (reconfigure != nullptr) {
        *reconfigure = samples.multiplier.reconfigure;
    }
    return 1;
}

void quantap_host_pipe_publish_egress(const QuantapEgressSession* session) {
    auto& samples = publishedSampleStore();
    quantap::support::UnfairLockGuard lock(samples.mu);
    if (session == nullptr) {
        samples.egressLive = 0;
        samples.egress = {};
        return;
    }
    samples.egress = *session;
    samples.egressLive = 1;
}

void quantap_host_pipe_publish_prepare_may(const QuantapHostPipePrepareMayFacts* facts) {
    auto& samples = publishedSampleStore();
    quantap::support::UnfairLockGuard lock(samples.mu);
    if (facts == nullptr) {
        samples.prepareMayLive = 0;
        samples.prepareMay = {};
        return;
    }
    samples.prepareMay = *facts;
    samples.prepareMayLive = 1;
}

void quantap_host_pipe_publish_prepare_after(const QuantapHostPipePrepareAfterFacts* facts) {
    auto& samples = publishedSampleStore();
    quantap::support::UnfairLockGuard lock(samples.mu);
    if (facts == nullptr) {
        samples.prepareAfterLive = 0;
        samples.prepareAfter = {};
        return;
    }
    samples.prepareAfter = *facts;
    samples.prepareAfterLive = 1;
}

void quantap_host_pipe_publish_mute_switch(const QuantapPipeMuteSwitchSession* facts) {
    auto& samples = publishedSampleStore();
    quantap::support::UnfairLockGuard lock(samples.mu);
    if (facts == nullptr) {
        samples.muteSwitchLive = 0;
        samples.muteSwitch = {};
        return;
    }
    samples.muteSwitch = *facts;
    samples.muteSwitchLive = 1;
}

void quantap_host_pipe_publish_ready_format(const QuantapHostPipeReadyFormatFacts* facts) {
    auto& samples = publishedSampleStore();
    quantap::support::UnfairLockGuard lock(samples.mu);
    if (facts == nullptr) {
        samples.readyFormatLive = 0;
        samples.readyFormat = {};
        return;
    }
    samples.readyFormat = *facts;
    samples.readyFormatLive = 1;
}

void quantap_host_pipe_publish_pipe_commit(const QuantapHostPipePipeCommitFacts* facts) {
    auto& samples = publishedSampleStore();
    quantap::support::UnfairLockGuard lock(samples.mu);
    if (facts == nullptr) {
        samples.pipeCommitLive = 0;
        samples.pipeCommit = {};
        samples.pipeCommitEgressPlayHz = 0;
        samples.pipeCommitStampedHz = 0;
        return;
    }
    samples.pipeCommit = *facts;
    if (facts->egressPlayHz > 0.0) {
        samples.pipeCommitEgressPlayHz = facts->egressPlayHz;
    }
    samples.pipeCommitLive = 1;
}

void quantap_host_pipe_publish_pipe_mode_hop(
    const QuantapPipeModeHopLiveSampleIn* in,
    const char* reason) {
    auto& samples = publishedSampleStore();
    quantap::support::UnfairLockGuard lock(samples.mu);
    if (in == nullptr) {
        samples.hopLive = 0;
        samples.hop = {};
        samples.hopReason[0] = '\0';
        return;
    }
    samples.hop = *in;
    copyCapped(samples.hopReason, static_cast<int>(sizeof samples.hopReason), reason);
    samples.hopLive = 1;
}

int quantap_host_pipe_enqueue_perform_if_off_main(void* ctx, int32_t action);

int quantap_host_pipe_enqueue_perform_if_off_main(void* ctx, int32_t action) {
    if (pthread_main_np() != 0) {
        return 0;
    }
    PendingPerform item{};
    item.ctx = ctx;
    item.action = action;
    if (const QuantapHostEffect* bound = quantap_host_pipe_bound_effect(); bound != nullptr) {
        item.effect = *bound;
        item.hasEffect = 1;
    }
    {
        quantap::support::UnfairLockGuard lock(gPendingMu);
        gPending.push_back(item);
    }
    quantap_play_path_nudge_main();
    return 1;
}

void quantap_host_pipe_drain_pending_performs(void) {
    if (pthread_main_np() == 0) {
        return;
    }
    std::vector<PendingPerform> pending;
    {
        quantap::support::UnfairLockGuard lock(gPendingMu);
        pending.swap(gPending);
    }
    if (pending.empty()) {
        return;
    }
    applyPendingPerforms(pending);
}
