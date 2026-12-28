#include "ReadyOutputSession.h"

#include "GridSessionBridge.h"
#include "FilePlaybackBridge.h"
#include "HTTPWireBridge.h"
#include "HostPipeCommitCallbacks.h"
#include "UPnPBridge.h"
#include "HostPipeCommitTestSupport.hpp"
#include "NativeTestAssert.hpp"
#include "PipeModeBridge.h"
#include "SessionExecutionPlayPath.h"
#include "SessionOrchestrationState.h"
#include "TrackRateNotify.h"

#include <vector>

namespace {

struct ReadyOutputFlowProbe {
    int reconfigureCount = 0;
    std::vector<int32_t> performOps;
};

void readyOutputFlowPerform(void* ctx, int32_t action) {
    static_cast<ReadyOutputFlowProbe*>(ctx)->performOps.push_back(action);
}

void readyOutputFlowReconfigure(void* ctx) {
    static_cast<ReadyOutputFlowProbe*>(ctx)->reconfigureCount += 1;
}

void installProbe(ReadyOutputFlowProbe*) {
    QuantapHostPipeCommitCallbacks cb = {};
    cb.perform = readyOutputFlowPerform;
    cb.runReconfigure = readyOutputFlowReconfigure;
    cb.sessionHostBound = 1;
    hostPipeCommitInstall(cb);
}

void uninstallProbe() {
    quantap_host_pipe_commit_callbacks_register(nullptr);
}

void clearReadyOutputStores() {
    quantap_ready_output_facts_publish(nullptr);
    quantap_pipe_source_snapshot_bind(nullptr);
    quantap_play_path_clear();
}

void publishGatePlayPath(int32_t phase, int32_t streaming, int* owner) {
    QuantapSessionExecutionPlayBindings path{};
    path.hostSession = owner;
    path.sessionHuntPhase = phase;
    path.isStreaming = streaming;
    quantap_play_path_publish(&path);
}

void publishReadyOutputFacts(
    int32_t huntPhase,
    int32_t streaming,
    int32_t upsampling,
    int32_t pipeReady,
    int32_t playbackLive) {
    QuantapReadyOutputFacts facts = {};
    facts.readyHz = kPCMRate48000;
    facts.readyBits = 24;
    facts.readyChannels = 2;
    facts.tapHz = kPCMRate48000;
    facts.tapBits = 24;
    facts.tapChannels = 2;
    facts.upsampling = upsampling;
    facts.pipeReady = pipeReady;
    facts.playbackLive = playbackLive;
    facts.huntPhase = huntPhase;
    facts.streaming = streaming;
    quantap_ready_output_facts_publish(&facts);
}

int containsOp(const std::vector<int32_t>& ops, int32_t op) {
    for (const int32_t seen : ops) {
        if (seen == op) {
            return 1;
        }
    }
    return 0;
}

} // namespace

void testReadyOutputBindDecideNilSafe() {
    quantap_ready_output_bind_decide(nullptr, quantapTrackRatePhaseHunting, 0);
}

void testReadyOutputBindDecideHuntHoldsWithoutStreaming() {
    QuantapReadyOutputSession session = {};
    quantap_ready_output_bind_decide(&session, quantapTrackRatePhaseHunting, 0);
    QUANTAP_NATIVE_EXPECT_EQ(session.huntPhase, quantapTrackRatePhaseHunting);
    QUANTAP_NATIVE_EXPECT_EQ(session.streaming, 0);
    QUANTAP_NATIVE_EXPECT_EQ(session.huntHolds, 1);
    QUANTAP_NATIVE_EXPECT_EQ(session.holdsUntilLock, 1);
    QUANTAP_NATIVE_EXPECT_EQ(session.gateOpen, 0);
    QUANTAP_NATIVE_EXPECT_EQ(session.openGate, 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        session.huntHolds, quantap_grid_session_holds_pipe_ready_usb(quantapTrackRatePhaseHunting, 0));
}

void testReadyOutputBindDecidePlayingStreamingOpensGate() {
    QuantapReadyOutputSession session = {};
    quantap_ready_output_bind_decide(&session, quantapTrackRatePhasePlaying, 1);
    QUANTAP_NATIVE_EXPECT_EQ(session.huntHolds, 0);
    QUANTAP_NATIVE_EXPECT_EQ(session.holdsUntilLock, 0);
    QUANTAP_NATIVE_EXPECT_EQ(session.gateOpen, 1);
    QUANTAP_NATIVE_EXPECT_EQ(session.openGate, 1);
}

void testReadyOutputBindPrefersBoundPipeSourcePhase() {
    clearReadyOutputStores();
    publishReadyOutputFacts(quantapTrackRatePhasePlaying, 1, 0, 1, 0);
    QuantapPipeSourceSnapshot snap = {};
    quantap_pipe_source_snapshot_bind(&snap);
    quantap_pipe_source_snapshot_publish(&snap, quantapTrackRatePhaseHunting, 0.0);
    QuantapReadyOutputSession session = {};
    quantap_ready_output_bind(&session);
    QUANTAP_NATIVE_EXPECT_EQ(session.huntPhase, quantapTrackRatePhaseHunting);
    QUANTAP_NATIVE_EXPECT_EQ(session.streaming, 1);
    QUANTAP_NATIVE_EXPECT_EQ(session.huntHolds, 1);
    QUANTAP_NATIVE_EXPECT_EQ(session.gateOpen, 0);
    clearReadyOutputStores();
}

void testReadyOutputFlowBindsHuntHoldWithoutManualPoke() {
    ReadyOutputFlowProbe probe = {};
    clearReadyOutputStores();
    publishReadyOutputFacts(quantapTrackRatePhaseHunting, 0, 0, 0, 0);
    installProbe(&probe);
    quantap_ready_output_flow(&probe);
    uninstallProbe();
    clearReadyOutputStores();
    QUANTAP_NATIVE_EXPECT_EQ(containsOp(probe.performOps, quantapReadyOutputHostSetHoldCause), 1);
    QUANTAP_NATIVE_EXPECT_EQ(containsOp(probe.performOps, quantapReadyOutputHostLogHunt), 1);
    QUANTAP_NATIVE_EXPECT_EQ(containsOp(probe.performOps, quantapReadyOutputHostPhaseReady), 0);
}

void testReadyOutputFlowTriesMarkWhenGateOpensWithoutManualPoke() {
    ReadyOutputFlowProbe probe = {};
    clearReadyOutputStores();
    publishReadyOutputFacts(quantapTrackRatePhasePlaying, 1, 0, 1, 0);
    installProbe(&probe);
    quantap_ready_output_flow(&probe);
    uninstallProbe();
    clearReadyOutputStores();
    QUANTAP_NATIVE_EXPECT_EQ(containsOp(probe.performOps, quantapReadyOutputHostSetHoldCause), 0);
    QUANTAP_NATIVE_EXPECT_EQ(containsOp(probe.performOps, quantapReadyOutputHostLogHunt), 0);
    QUANTAP_NATIVE_EXPECT_EQ(containsOp(probe.performOps, quantapReadyOutputHostSyncUI), 1);
}

void testReadyOutputFlowReconfiguresDSPWhenUpsamplingWithoutManualPoke() {
    ReadyOutputFlowProbe probe = {};
    clearReadyOutputStores();
    publishReadyOutputFacts(quantapTrackRatePhasePlaying, 1, 1, 0, 0);
    installProbe(&probe);
    quantap_ready_output_flow(&probe);
    uninstallProbe();
    clearReadyOutputStores();
    QUANTAP_NATIVE_EXPECT(probe.reconfigureCount > 0);
}

void testReadyOutputFlowBoundHuntPhaseWinsOverPublishedPlayingFacts() {
    ReadyOutputFlowProbe probe = {};
    clearReadyOutputStores();
    publishReadyOutputFacts(quantapTrackRatePhasePlaying, 1, 0, 1, 0);
    QuantapPipeSourceSnapshot snap = {};
    quantap_pipe_source_snapshot_bind(&snap);
    quantap_pipe_source_snapshot_publish(&snap, quantapTrackRatePhaseHunting, 0.0);
    installProbe(&probe);
    quantap_ready_output_flow(&probe);
    uninstallProbe();
    clearReadyOutputStores();
    QUANTAP_NATIVE_EXPECT_EQ(containsOp(probe.performOps, quantapReadyOutputHostLogHunt), 1);
    QUANTAP_NATIVE_EXPECT_EQ(containsOp(probe.performOps, quantapReadyOutputHostSetHoldCause), 1);
}

void testPipeReadyUSBGateNowFailsClosedWithoutStores() {
    clearReadyOutputStores();
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_session_may_program_pipe_ready_usb_now(), 0);
    clearReadyOutputStores();
}

void testPipeReadyUSBGateNowOpensForNonMusicUpstreamWithoutGridPhaseSpoofing() {
    clearReadyOutputStores();
    quantap_source_to_sink_set_upstream_source(quantapUpstreamSourceFile);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_session_may_program_pipe_ready_usb_now(), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pipe_mode_source_confirmed_now(), 1);
    quantap_source_to_sink_set_upstream_source(quantapUpstreamSourceMusicTap);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_session_may_program_pipe_ready_usb_now(), 0);
    clearReadyOutputStores();
}

void testPipeReadyUSBGateNowBoundHuntingClosesDespiteStreamingPath() {
    clearReadyOutputStores();
    int owner = 0;
    publishGatePlayPath(quantapTrackRatePhasePlaying, 1, &owner);
    QuantapPipeSourceSnapshot snap{};
    quantap_pipe_source_snapshot_bind(&snap);
    quantap_pipe_source_snapshot_publish(&snap, quantapTrackRatePhaseHunting, 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_session_may_program_pipe_ready_usb(quantapTrackRatePhasePlaying, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_session_may_program_pipe_ready_usb_now(), 0);
    clearReadyOutputStores();
}

void testPipeReadyUSBGateNowBoundPlayingAndStreamingPathOpens() {
    clearReadyOutputStores();
    int owner = 0;
    publishGatePlayPath(quantapTrackRatePhasePlaying, 1, &owner);
    QuantapPipeSourceSnapshot snap{};
    quantap_pipe_source_snapshot_bind(&snap);
    quantap_pipe_source_snapshot_publish(&snap, quantapTrackRatePhasePlaying, kPCMRate48000);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_session_may_program_pipe_ready_usb_now(), 1);
    clearReadyOutputStores();
}

void testPipeReadyUSBGateNowPathPlayingStreamingOpensWithoutBind() {
    clearReadyOutputStores();
    int owner = 0;
    publishGatePlayPath(quantapTrackRatePhasePlaying, 1, &owner);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_session_may_program_pipe_ready_usb_now(), 1);
    clearReadyOutputStores();
}

void testPipeReadyUSBGateNowBoundPlayingWithoutPathFailsClosed() {
    clearReadyOutputStores();
    QuantapPipeSourceSnapshot snap{};
    quantap_pipe_source_snapshot_bind(&snap);
    quantap_pipe_source_snapshot_publish(&snap, quantapTrackRatePhasePlaying, kPCMRate48000);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_session_may_program_pipe_ready_usb_now(), 0);
    clearReadyOutputStores();
}

void testPipelineHTTPRearmActionSkipsEachClosedGateAndPostsWhenOpen() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipeline_http_rearm_action(0, 1, 0, 1, 0, 0), quantapPipelineHTTPRearmSkip);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipeline_http_rearm_action(1, 0, 0, 1, 0, 0), quantapPipelineHTTPRearmSkip);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipeline_http_rearm_action(1, 1, 1, 1, 0, 0), quantapPipelineHTTPRearmSkip);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipeline_http_rearm_action(1, 1, 0, 0, 0, 0), quantapPipelineHTTPRearmSkip);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipeline_http_rearm_action(1, 1, 0, 1, 1, 0), quantapPipelineHTTPRearmHuntHold);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipeline_http_rearm_action(1, 1, 0, 1, 0, 1), quantapPipelineHTTPRearmWaitDAC);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pipeline_http_rearm_action(1, 1, 0, 1, 0, 0), quantapPipelineHTTPRearmPost);
}

struct EnsureMediaProbe {
    QuantapAVTransport* av = nullptr;
};

void ensureMediaSample(void* ctx, int32_t kind, void* out) {
    if (kind != quantapHostSamplePipelineHTTP || ctx == nullptr || out == nullptr) return;
    auto* facts = static_cast<QuantapPipelineHTTPFacts*>(out);
    *facts = {};
    facts->av = static_cast<EnsureMediaProbe*>(ctx)->av;
    facts->matches = 1;
}

void testPipelineEnsureMediaPreservesLiveHTTPPipeNote() {
    QuantapHostPipeCommitCallbacks cb = {};
    cb.sample = ensureMediaSample;
    cb.sessionHostBound = 1;
    hostPipeCommitInstall(cb);

    QuantapAVTransport* av = quantap_av_transport_create();
    QUANTAP_NATIVE_EXPECT(av != nullptr);
    quantap_av_transport_note(av, "http://127.0.0.1/avt", "http://127.0.0.1/stream.wav", kPCMRate44100, 32, 2, 1);
    EnsureMediaProbe probe{av};

    // Live 16-bit pipe note (4 bpf) must not be clobbered into (32-bit, 4 bpf).
    quantap_http_packed_pipe_note(kPCMRate44100, 16, 2, 4);
    quantap_pipeline_ensure_media(&probe);
    double rate = 0;
    int bits = 0, ch = 0, bpf = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_packed_pipe_load(&rate, &bits, &ch, &bpf), 1);
    QUANTAP_NATIVE_EXPECT_NEAR(rate, kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_EQ(bits, 16);
    QUANTAP_NATIVE_EXPECT_EQ(ch, 2);
    QUANTAP_NATIVE_EXPECT_EQ(bpf, 4);

    // When no pipe is noted yet, ensure_media seeds from AVTransport shape.
    quantap_http_packed_pipe_note(0.0, 0, 0, 0);
    quantap_pipeline_ensure_media(&probe);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_http_packed_pipe_load(&rate, &bits, &ch, &bpf), 1);
    QUANTAP_NATIVE_EXPECT_NEAR(rate, kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_EQ(bits, 32);
    QUANTAP_NATIVE_EXPECT_EQ(ch, 2);
    QUANTAP_NATIVE_EXPECT_EQ(bpf, 8);

    quantap_http_packed_pipe_note(0.0, 0, 0, 0);
    quantap_av_transport_destroy(av);
    uninstallProbe();
}

QUANTAP_NATIVE_TEST_VOID(ReadyOutputFlowPolicyTests) {
    testPipeReadyUSBGateNowFailsClosedWithoutStores();
    testPipeReadyUSBGateNowOpensForNonMusicUpstreamWithoutGridPhaseSpoofing();
    testPipeReadyUSBGateNowBoundHuntingClosesDespiteStreamingPath();
    testPipeReadyUSBGateNowBoundPlayingAndStreamingPathOpens();
    testPipeReadyUSBGateNowPathPlayingStreamingOpensWithoutBind();
    testPipeReadyUSBGateNowBoundPlayingWithoutPathFailsClosed();
    testReadyOutputBindDecideNilSafe();
    testReadyOutputBindDecideHuntHoldsWithoutStreaming();
    testReadyOutputBindDecidePlayingStreamingOpensGate();
    testReadyOutputBindPrefersBoundPipeSourcePhase();
    testReadyOutputFlowBindsHuntHoldWithoutManualPoke();
    testReadyOutputFlowTriesMarkWhenGateOpensWithoutManualPoke();
    testReadyOutputFlowReconfiguresDSPWhenUpsamplingWithoutManualPoke();
    testReadyOutputFlowBoundHuntPhaseWinsOverPublishedPlayingFacts();
    testPipelineHTTPRearmActionSkipsEachClosedGateAndPostsWhenOpen();
    testPipelineEnsureMediaPreservesLiveHTTPPipeNote();
}
