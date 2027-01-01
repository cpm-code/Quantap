#pragma once

#include "DSPMultiplierSession.h"
#include "DSPPrepareCommitSession.h"
#include "DSPTapClockAdoptSession.h"
#include "EgressRateBridge.h"
#include "HostPipeCommitCallbacks.h"
#include "PackedPipeRebuildSession.h"
#include "PipeModeHopSession.h"
#include "PipeMuteSwitchSession.h"
#include "PipeReadyHandoffSession.h"
#include "ReadyOutputSession.h"
#include "SessionOrchestrationBridge.h"
#include "UnfairLock.hpp"

#include <cstdint>

namespace quantap::host {

inline constexpr int kHostSampleCap = 32;

struct PublishedMultiplier {
    int live = 0;
    int32_t reconfigure = 0;
    double musicHz = 0;
    int32_t musicBits = 0;
    int32_t musicChannels = 0;
    QuantapDSPMultiplierSampleEnableIn enable{};
    QuantapDSPMultiplierApplySampleIn apply{};
    double rates[kHostSampleCap]{};
    double modeRates[kHostSampleCap]{};
    int modeDepths[kHostSampleCap]{};
    int bitDepths[kHostSampleCap]{};
    int allowed[kHostSampleCap]{};
};

struct PublishedSampleStore {
    quantap::support::UnfairLock mu;
    int tapClockLive = 0;
    QuantapDSPTapClockAdoptSampleLiveIn tapClock{};
    int packedLive = 0;
    QuantapPackedPipeRebuildSampleBindIn packed{};
    char packedReason[quantapPackedPipeRebuildReasonCap]{};
    char packedLabel[quantapPackedPipeRebuildShortLabelCap]{};
    int mixLive = 0;
    QuantapPackedPipeRebuildMixLiveSampleIn mix{};
    int downstreamLive = 0;
    QuantapDownstreamPipeFacts downstream{};
    int httpLive = 0;
    QuantapPipelineHTTPFacts http{};
    int restoreLive = 0;
    QuantapRestoreFacts restore{};
    PublishedMultiplier multiplier{};
    int egressLive = 0;
    QuantapEgressSession egress{};
    int prepareMayLive = 0;
    QuantapHostPipePrepareMayFacts prepareMay{};
    int prepareAfterLive = 0;
    QuantapHostPipePrepareAfterFacts prepareAfter{};
    int muteSwitchLive = 0;
    QuantapPipeMuteSwitchSession muteSwitch{};
    int readyFormatLive = 0;
    QuantapHostPipeReadyFormatFacts readyFormat{};
    int pipeCommitLive = 0;
    QuantapHostPipePipeCommitFacts pipeCommit{};
    double pipeCommitEgressPlayHz = 0;
    double pipeCommitStampedHz = 0;
    int hopLive = 0;
    QuantapPipeModeHopLiveSampleIn hop{};
    char hopReason[96]{};
};

PublishedSampleStore& publishedSampleStore();

} // namespace quantap::host
