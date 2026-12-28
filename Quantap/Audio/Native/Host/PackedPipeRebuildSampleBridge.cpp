#include "PackedPipeRebuildSession.h"
#include "FixedText.hpp"
#include "HostPipeCommitCallbacks.h"
#include "HostPipeCommitPerformRoute.h"
#include "HostPipeDSPChromeBridge.h"
#include "HostPipeSamplePolicyBridge.h"
#include "HostPostLockInternal.hpp"
#include <atomic>
#include "ReadyOutputSession.h"
#include "AudioDeadlinePolicy.h"
#include "HTTPWireBridge.h"
#include "TapPath.h"
#include "PCMFanoutRT.h"
#include "PCMRingBridge.h"
#include "PolicyTables.h"
#include "ReclockState.h"
#include "SessionExecutionPlayPath.h"
#include <algorithm>
#include <cmath>
#include <mutex>
#include <pthread.h>
#include <sched.h>

extern "C" void quantap_packed_pipe_rebuild_sample_bind(
    const QuantapPackedPipeRebuildSampleBindIn* in,
    QuantapPackedPipeRebuildSession* session,
    QuantapPackedPipeRebuildSampleBindOut* bindOut) {
    if (bindOut != nullptr) {
        *bindOut = {};
    }
    if (in == nullptr || session == nullptr || bindOut == nullptr) {
        return;
    }
    QuantapPackedPipeRebuildSamplePolicyIn policyIn{};
    policyIn.life = in->life;
    policyIn.usesLocalDAC = in->usesLocalDAC;
    policyIn.isExclusive = in->isExclusive;
    policyIn.isLive = in->isLive;
    policyIn.huntPhase = in->huntPhase;
    policyIn.streaming = in->streaming;
    policyIn.digitallySilent = in->digitallySilent;
    QuantapPackedPipeRebuildSamplePolicyOut policyOut{};
    quantap_packed_pipe_rebuild_sample_policy_fill(&policyIn, &policyOut);
    session->lifecycleBlocks = policyOut.lifecycleBlocks;
    session->idleShouldClaim = policyOut.idleShouldClaim;
    session->mayWriteClock = policyOut.mayWriteClock;
    session->fadeThenWipe = policyOut.fadeThenWipe;
    session->targetRateOK = quantap_host_pipe_target_rate_ok(in->targetRate, in->minRate);
    session->isStreaming = in->streaming;
    session->pipeMatches = in->pipeMatches;
    session->sessionOn = in->sessionOn;
    session->dacEngaged = quantap_host_pipe_dac_engaged_from_flags(
        in->isLive, in->isExclusive, in->monitorLive);
    session->usesLocalDAC = in->usesLocalDAC;
    session->targetRate = in->targetRate;
    session->targetBits = in->targetBits;
    session->targetChannels = in->targetChannels;
    session->tapRate = in->tapRate;
    session->tapBits = in->tapBits;
    session->tapChannels = in->tapChannels;
    copyCStr(session->reason, in->reason);
    copyCStr(session->targetShortLabel, in->targetShortLabel);
}

extern "C" void quantap_packed_pipe_rebuild_mix_live_sample_bind(
    const QuantapPackedPipeRebuildMixLiveSampleIn* in,
    QuantapPackedPipeRebuildSession* session) {
    if (in == nullptr || session == nullptr) {
        return;
    }
    const int32_t mixLive = in->sourceToSinkLive != 0 && in->clockMatches != 0 &&
                                    in->clientMatches != 0 && in->ringMatches != 0
                                ? 1
                                : 0;
    session->usbSets = quantap_packed_pipe_rebuild_mix_live_usb_sets(
        mixLive, in->afterOffProgram);
}

namespace {

void stageFormatLog(
    void* ctx,
    const QuantapPackedPipeRebuildSession* session,
    int32_t mixLive) {
    if (ctx == nullptr || session == nullptr) {
        return;
    }
    char buf[220] = {};
    const char* reason = session->reason[0] != '\0' ? session->reason : "";
    const char* label =
        session->targetShortLabel[0] != '\0' ? session->targetShortLabel : "—";
    const int32_t wrote = mixLive != 0
                              ? quantap_packed_pipe_rebuild_mix_live_log_format(
                                    reason,
                                    label,
                                    buf,
                                    static_cast<int32_t>(sizeof(buf)))
                              : quantap_packed_pipe_rebuild_log_format(
                                    reason,
                                    label,
                                    buf,
                                    static_cast<int32_t>(sizeof(buf)));
    if (wrote == 0) {
        return;
    }
    if (quantap_host_session_bound(ctx) != 0) {
        hostPostLockLog(ctx, buf);
    } else {
        quantap_host_set_text(ctx, quantapHostTextFormatLog, buf);
    }
}

} // namespace

extern "C" int32_t quantap_packed_pipe_rebuild_perform_is_duty(int32_t op) {
    if (quantap_host_pipe_perform_family(op) != kHostPipePerformFamilyPackedPipeRebuild) {
        return 0;
    }
    switch (op) {
    case quantapPackedPipeRebuildHostDone:
    case quantapPackedPipeRebuildHostSample:
    case quantapPackedPipeRebuildHostSampleMixLive:
        return 0;
    default:
        return 1;
    }
}

extern "C" void quantap_packed_pipe_rebuild_apply_effect(
    void* ctx,
    uint32_t duties) {
    if (ctx == nullptr || duties == quantapPackedPipeRebuildDutyNone) {
        return;
    }
    QuantapHostEffect effect{};
    effect.duties = duties;
    quantap_host_perform_effect(ctx, quantapPackedPipeRebuildHostApplyEffect, &effect);
}

extern "C" void quantap_packed_pipe_rebuild_perform(
    void* ctx, int32_t op, const QuantapPackedPipeRebuildSession* session) {
    if (ctx == nullptr) {
        return;
    }
    if (quantap_packed_pipe_rebuild_perform_is_duty(op) == 0) {
        return;
    }
    if (op == quantapPackedPipeRebuildHostLog) {
        if (session != nullptr) {
            stageFormatLog(ctx, session, 0);
        }
        if (quantap_host_session_bound(ctx) == 0) {
            quantap_host_perform(ctx, op);
        }
        return;
    }
    if (op == quantapPackedPipeRebuildHostAdoptNoRestamp &&
        quantap_host_session_bound(ctx) != 0) {
        quantap_packed_pipe_rebuild_apply_effect(
            ctx, quantapPackedPipeRebuildDutyAdoptNoRestamp);
        if (session != nullptr) {
            stageFormatLog(ctx, session, 1);
        }
        return;
    }
    if (session != nullptr && op == quantapPackedPipeRebuildHostAdoptNoRestamp) {
        stageFormatLog(ctx, session, 1);
    }
    if (op == quantapPackedPipeRebuildHostReconfigure) {
        quantap_host_reconfigure_or_perform(ctx, op);
        return;
    }
    if (op == quantapPackedPipeRebuildHostRebuildDownstream &&
        quantap_host_session_bound(ctx) != 0) {
        quantap_packed_pipe_rebuild_apply_effect(
            ctx, quantapPackedPipeRebuildDutyRebuildDownstream);
        return;
    }
    quantap_host_perform(ctx, op);
}

namespace {

struct DownstreamRebuildHostState {
    int chromeOnly = 0;
    int faded = 0;
    int open = 0;
    int audioDone = 0;
    int packNoted = 0;
    int httpNoted = 0;
    uint64_t generation = 0;
};

std::mutex gRebuildMu;
DownstreamRebuildHostState gRebuild;

int ringBytes(const QuantapDownstreamPipeFacts* facts) {
    if (facts->bytesPerFrame > 0) return facts->bytesPerFrame;
    const int channels = facts->targetChannels > 0 ? facts->targetChannels : 1;
    const int width = facts->targetBits > 8 ? facts->targetBits / 8 : 1;
    return channels * width;
}

void publishCeiling(QuantapPCMRing* ring, const QuantapDownstreamPipeFacts* facts, int hold, double ceilingSeconds) {
    const int bpf = ringBytes(facts);
    if (hold != 0) {
        quantap_pcm_ring_storage_set_producer_ceiling(
            ring, static_cast<int>(quantap_pcm_ring_storage_capacity(ring)));
        return;
    }
    double seconds = ceilingSeconds;
    if (!(seconds > 0.0)) {
        seconds = quantap_pcm_ring_min_live_seconds() + quantap_pcm_ring_live_slack_seconds();
    }
    const double rate = facts->targetRate > 0.0 ? facts->targetRate : quantap_pcm_min_rate();
    int frames = static_cast<int>(std::ceil(seconds * rate));
    if (frames < 1) frames = 1;
    quantap_pcm_ring_storage_set_producer_ceiling(ring, bpf * frames);
}

int resetRing(QuantapPCMRing* ring, const QuantapDownstreamPipeFacts* facts, int hold, double ceilingSeconds) {
    if (ring == nullptr || facts == nullptr) return 1;
    const int bpf = std::max(ringBytes(facts), 1);
    const int minFrames = std::max(quantap_pcm_ring_bytes_min_frames(), 1);
    int frames = minFrames;
    if (facts->targetRate > 0.0 && std::isfinite(facts->targetRate) != 0) {
        frames = static_cast<int>(std::ceil(quantap_pcm_ring_hold_seconds() * facts->targetRate));
        if (frames < minFrames) frames = minFrames;
    }
    const int wanted = bpf * frames;
    const int physical = static_cast<int>(quantap_pcm_ring_storage_physical_capacity(ring));
    const int bound = physical > 0 ? (physical / bpf) * bpf : 0;
    int aligned = (std::max(wanted, bpf) / bpf) * bpf;
    const int target = bound > 0 ? std::min(aligned, bound) : aligned;
    size_t applied = quantap_pcm_ring_storage_set_capacity(ring, target);
    int tries = 0;
    while (static_cast<int>(applied) != target && tries < 8) {
        quantap_pcm_ring_storage_wipe(ring);
        // Wait out a mid-flight write/read (one IOProc); RT cannot signal, so yield a bounded number of times.
        int spins = 0;
        while (quantap_pcm_ring_io_busy(ring) != 0 && spins < 64) {
            sched_yield();
            spins += 1;
        }
        applied = quantap_pcm_ring_storage_set_capacity(ring, target);
        tries += 1;
    }
    if (static_cast<int>(applied) != target) {
        return 0;
    }
    QuantapPCMRingFormat format{};
    format.sampleRate = facts->targetRate;
    format.bitDepth = facts->targetBits;
    format.channels = facts->targetChannels > 0 ? facts->targetChannels : 2;
    format.isFloat = facts->isFloat;
    quantap_pcm_ring_set_format(ring, format);
    publishCeiling(ring, facts, hold, ceilingSeconds);
    return 1;
}

int resetPackedRings(const QuantapSessionExecutionPlayBindings* path, const QuantapDownstreamPipeFacts* facts) {
    if (path == nullptr || facts == nullptr || !(facts->targetRate > 0.0)) return 0;
    const int fanout = facts->needsFanout != 0 && path->fanout != nullptr;
    if (fanout != 0) quantap_fanout_begin_wipe_barrier(path->fanout);
    const int packOk = resetRing(path->packRing, facts, facts->packHold, facts->packCeilingSeconds);
    const int httpOk = resetRing(path->httpRing, facts, facts->httpHold, facts->httpCeilingSeconds);
    const int rendererOk =
        resetRing(static_cast<QuantapPCMRing*>(path->rendererRing), facts, 0, facts->rendererCeilingSeconds);
    if (fanout != 0) {
        quantap_fanout_set_format(
            path->fanout,
            ringBytes(facts),
            quantap_fanout_max_chunk_frames(),
            quantap_fanout_empty_poll_seconds(facts->targetRate));
        quantap_fanout_end_wipe_barrier(path->fanout);
    }
    return packOk != 0 && httpOk != 0 && rendererOk != 0 ? 1 : 0;
}

} // namespace

namespace {

void afterAdopt(void* ctx, const QuantapPackedPipeRebuildSession& facts) {
    if (quantap_host_session_bound(ctx) != 0) {
        uint32_t duties =
            quantapPackedPipeRebuildDutyAssignFormat | quantapPackedPipeRebuildDutySyncUI;
        if (facts.isStreaming == 0 && facts.idleShouldClaim != 0) {
            if (facts.usesLocalDAC != 0) {
                duties |= quantapPackedPipeRebuildDutyClaimLocal;
            } else if (facts.mayWriteClock != 0) {
                duties |= quantapPackedPipeRebuildDutyHogClock;
            } else {
                duties |= quantapPackedPipeRebuildDutyOpenNominalOrHold;
            }
        }
        quantap_packed_pipe_rebuild_apply_effect(ctx, duties);
        quantap_packed_pipe_rebuild_perform(ctx, quantapPackedPipeRebuildHostLog, &facts);
        return;
    }
    if (facts.isStreaming == 0 && facts.idleShouldClaim != 0) {
        if (facts.usesLocalDAC != 0) {
            quantap_packed_pipe_rebuild_perform(ctx, quantapPackedPipeRebuildHostClaimLocal, &facts);
        } else if (facts.mayWriteClock != 0) {
            quantap_packed_pipe_rebuild_perform(ctx, quantapPackedPipeRebuildHostHogClock, &facts);
        } else {
            quantap_packed_pipe_rebuild_perform(
                ctx, quantapPackedPipeRebuildHostOpenNominalOrHold, &facts);
        }
    }
    quantap_packed_pipe_rebuild_perform(ctx, quantapPackedPipeRebuildHostSyncUI, &facts);
    quantap_packed_pipe_rebuild_perform(ctx, quantapPackedPipeRebuildHostLog, &facts);
}

void afterStreamingOffCheck(void* ctx, QuantapPackedPipeRebuildSession* facts) {
    if (facts->isStreaming != 0 && facts->sessionOn == 0) {
        quantap_packed_pipe_rebuild_perform(ctx, quantapPackedPipeRebuildHostDiscontinuity, facts);
    }
    if (quantap_host_session_bound(ctx) == 0) {
        quantap_packed_pipe_rebuild_perform(ctx, quantapPackedPipeRebuildHostAssignFormat, facts);
    }
    afterAdopt(ctx, *facts);
}

void afterReconfigure(void* ctx, QuantapPackedPipeRebuildSession* facts) {
    if (facts->targetRateOK == 0) {
        if (quantap_host_session_bound(ctx) != 0) {
            quantap_packed_pipe_rebuild_apply_effect(
                ctx, quantapPackedPipeRebuildDutySyncUI);
        } else {
            quantap_packed_pipe_rebuild_perform(ctx, quantapPackedPipeRebuildHostSyncUI, facts);
        }
        return;
    }
    if (facts->isStreaming != 0 && facts->pipeMatches == 0) {
        quantap_run_rebuild_downstream(ctx);
        return;
    }
    if (facts->isStreaming != 0 && facts->sessionOn == 0 &&
        facts->dacEngaged != 0) {
        quantap_host_sample(ctx, quantapHostSamplePackedRebuildMixLive, facts);
        if (facts->usbSets == 0) {
            quantap_packed_pipe_rebuild_perform(ctx, quantapPackedPipeRebuildHostAdoptNoRestamp, facts);
            return;
        }
        quantap_run_rebuild_downstream(ctx);
        return;
    }
    afterStreamingOffCheck(ctx, facts);
}

} // namespace

void quantap_packed_pipe_rebuild_flow(
    void* ctx,
    const char* reason,
    int32_t rebuildKernel,
    int32_t afterOffProgram) {
    if (ctx == nullptr) {
        return;
    }
    const HostFlowScope hostFlow(ctx);
    if (reason != nullptr) {
        quantap_host_set_text(ctx, quantapHostTextRebuildReason, reason);
    }
    QuantapPackedPipeRebuildSession facts = {};
    facts.rebuildKernel = rebuildKernel;
    facts.afterOffProgram = afterOffProgram;
    quantap_host_sample(ctx, quantapHostSamplePackedRebuild, &facts);
    if (facts.lifecycleBlocks != 0) {
        if (quantap_host_session_bound(ctx) != 0) {
            uint32_t duties = quantapPackedPipeRebuildDutySyncUI;
            if (facts.targetRateOK != 0) {
                duties |= quantapPackedPipeRebuildDutyAssignFormat;
            }
            quantap_packed_pipe_rebuild_apply_effect(ctx, duties);
        } else {
            if (facts.targetRateOK != 0) {
                quantap_packed_pipe_rebuild_perform(ctx, quantapPackedPipeRebuildHostAssignFormat, &facts);
            }
            quantap_packed_pipe_rebuild_perform(ctx, quantapPackedPipeRebuildHostSyncUI, &facts);
        }
        return;
    }
    if (facts.rebuildKernel != 0) {
        quantap_packed_pipe_rebuild_perform(ctx, quantapPackedPipeRebuildHostReconfigure, &facts);
    }
    afterReconfigure(ctx, &facts);
}

int quantap_packed_pipe_apply(
    double rate, int bits, int channels, int bytesPerFrame, int contentBits) {
    if (!(rate > 0.0)) return 0;
    QuantapSessionExecutionPlayBindings path{};
    if (quantap_play_path_copy(&path) == 0) return 0;
    QuantapDownstreamPipeFacts facts{};
    facts.targetRate = rate;
    facts.targetBits = bits;
    facts.targetChannels = channels > 0 ? channels : 2;
    facts.bytesPerFrame = bytesPerFrame;
    facts.contentBits = contentBits;
    if (resetPackedRings(&path, &facts) == 0) return 0;
    const int httpBits = contentBits > 0 ? contentBits : bits;
    quantap_http_packed_pipe_note(rate, httpBits, facts.targetChannels, bytesPerFrame);
    return 1;
}

void quantap_downstream_host(
    int32_t* chromeOnly,
    int32_t* faded,
    int32_t* open,
    int32_t* audioDone,
    uint64_t* generation,
    int32_t* packNoted,
    int32_t* httpNoted) {
    std::lock_guard<std::mutex> lock(gRebuildMu);
    if (chromeOnly != nullptr) {
        *chromeOnly = gRebuild.chromeOnly;
        gRebuild.chromeOnly = 0;
    }
    if (faded != nullptr) {
        *faded = gRebuild.faded;
        gRebuild.faded = 0;
    }
    if (open != nullptr) {
        gRebuild.open = *open;
    }
    if (audioDone != nullptr) {
        *audioDone = gRebuild.audioDone;
        gRebuild.audioDone = 0;
    }
    if (generation != nullptr) {
        *generation = gRebuild.generation;
    }
    if (packNoted != nullptr) {
        *packNoted = gRebuild.packNoted;
        gRebuild.packNoted = 0;
    }
    if (httpNoted != nullptr) {
        *httpNoted = gRebuild.httpNoted;
        gRebuild.httpNoted = 0;
    }
}

void quantap_run_rebuild_downstream_with_facts(
    void* ctx,
    const QuantapDownstreamPipeFacts* factsIn,
    int32_t skipHostChrome) {
    if (ctx == nullptr || factsIn == nullptr) {
        return;
    }
    if (quantap_host_session_bound(ctx) == 0) {
        quantap_packed_pipe_rebuild_perform(ctx, quantapPackedPipeRebuildHostRebuildDownstream, nullptr);
        return;
    }
    QuantapDownstreamPipeFacts facts = *factsIn;
    QuantapSessionExecutionPlayBindings path{};
    const int havePath = quantap_play_path_copy(&path);
    uint64_t gen = 0;
    if (havePath != 0 && path.reclockBox != nullptr) {
        gen = quantap_reclock_box_begin_pipe(
            static_cast<QuantapReclockBox*>(path.reclockBox), facts.tapRate, quantap_pcm_min_rate());
    }
    int didReset = 0;
    if (havePath != 0 && facts.targetRate > 0.0 && resetPackedRings(&path, &facts) != 0) {
        const int contentBits = facts.contentBits > 0 ? facts.contentBits : facts.targetBits;
        quantap_http_packed_pipe_note(
            facts.targetRate, contentBits, facts.targetChannels, facts.bytesPerFrame);
        didReset = 1;
    }
    {
        std::lock_guard<std::mutex> lock(gRebuildMu);
        gRebuild.faded = 0;
        gRebuild.generation = gen;
        gRebuild.audioDone = didReset;
        gRebuild.packNoted = 0;
        gRebuild.httpNoted = didReset;
        gRebuild.open = 0;
        if (skipHostChrome == 0) {
            gRebuild.chromeOnly = 1;
        }
    }
    if (skipHostChrome == 0) {
        const int queuedOffMain =
            quantap_host_session_bound(ctx) != 0 && pthread_main_np() == 0 ? 1 : 0;
        quantap_packed_pipe_rebuild_perform(ctx, quantapPackedPipeRebuildHostRebuildDownstream, nullptr);
        int shouldOpen = 0;
        {
            std::lock_guard<std::mutex> lock(gRebuildMu);
            // Off Main, RebuildDownstream is queued, so Swift cannot set open before this check.
            if (queuedOffMain != 0 && gRebuild.audioDone != 0) {
                gRebuild.open = 1;
            }
            shouldOpen = gRebuild.open;
            if (queuedOffMain == 0) {
                gRebuild.chromeOnly = 0;
                gRebuild.faded = 0;
                gRebuild.audioDone = 0;
                gRebuild.packNoted = 0;
                gRebuild.httpNoted = 0;
            }
        }
        if (shouldOpen != 0) {
            quantap_ready_output_flow(ctx);
        }
    }
}

void quantap_run_rebuild_downstream(void* ctx) {
    if (ctx == nullptr) {
        return;
    }
    QuantapDownstreamPipeFacts facts{};
    quantap_host_sample(ctx, quantapHostSampleDownstreamPipe, &facts);
    quantap_run_rebuild_downstream_with_facts(ctx, &facts, 0);
}
