#include "NativeTestAssert.hpp"
#include "AudioDeadlineShared.h"
#include "SourceToSinkSessionPathTestSupport.hpp"

#include "EgressRateDoor.h"
#include "HostPipeCommitPerformRoute.h"
#include "HostPipeCommitTestSupport.hpp"
#include "SourceToSink.h"
#include "PipeCommitSession.h"
#include "ReadyOutputSession.h"

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

#include "AudioDeadlineShared.h"
#include "SourceToSinkSessionPathTestSupport.hpp"

#include "EgressRateDoor.h"
#include "HostPipeCommitPerformRoute.h"
#include "HostPipeCommitTestSupport.hpp"
#include "SourceToSink.h"
#include "PipeCommitSession.h"
#include "ReadyOutputSession.h"

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

namespace EgressHostOpsPolicyTestsSupport {
using namespace quantap::sourcesink;
using namespace quantap::sourcesink::session_path_test;

struct Recorder {
    std::vector<int32_t> actions;
    std::vector<int32_t> samples;
    std::vector<uint64_t> egressEpochs;
    int32_t commitGate = 0;
};

inline void recordPerform(void* ctx, int32_t action) {
    static_cast<Recorder*>(ctx)->actions.push_back(action);
}

inline void recordSample(void* ctx, int32_t kind, void* facts) {
    auto* rec = static_cast<Recorder*>(ctx);
    rec->samples.push_back(kind);
    if (kind == quantapHostSampleEgress) {
        rec->egressEpochs.push_back(static_cast<QuantapEgressSession*>(facts)->offEpoch);
    }
    if (kind == quantapHostSamplePipeCommit) {
        auto* s = static_cast<QuantapPipeCommitSession*>(facts);
        s->mixHz = kPCMRate48000;
        s->pipeBits = 24;
        s->pipeChannels = 2;
        s->gateOpen = rec->commitGate;
    }
}

inline void install() {
    QuantapHostPipeCommitCallbacks cb{};
    cb.perform = recordPerform;
    cb.sample = recordSample;
    hostPipeCommitInstall(cb);
}

inline void uninstall() {
    quantap_host_pipe_commit_callbacks_register(nullptr);
}

inline bool contains(const std::vector<int32_t>& v, int32_t x) { return std::find(v.begin(), v.end(), x) != v.end(); }

inline void arm(QuantapEgressSession* s, int reason) {
    *s = QuantapEgressSession{};
    s->reason = reason;
    s->staySilent = 1;
    s->wantHz = kPCMRate44100;
    s->wantBits = 24;
    s->wantChannels = 2;
    s->readyR = kPCMRate44100;
    s->mixHz = kPCMRate44100;
    s->multiplier = 1;
    s->pipeReady = 1;
    s->device = 7;
    s->intendedFinalHz = 88200.0;
}

} // namespace EgressHostOpsPolicyTestsSupport

int quantap_ready_gate_op(QuantapReadyOutputSession* session, int32_t op);

namespace {
using namespace EgressHostOpsPolicyTestsSupport;

using namespace quantap::sourcesink;
using namespace quantap::sourcesink::session_path_test;

/// Retired local-DAC op codes (Stamp, Play, Retry, Restamp); step machine no longer yields them.
constexpr int32_t kRetiredLocalDACOps[] = {963, 967, 968, 969};

void fillSensors(QuantapEgressSession* s) {
    s->sensorLive = 1;
    s->sensorExclusive = 1;
    s->sensorOutputDevice = 7;
    s->ioPhase = 2;
    s->ioPhaseTargetHz = kPCMRate44100;
    s->finalHz = kPCMRate44100;
    s->sensorRingAtWant = 1;
    s->sensorClientOK = 1;
    s->clockMatched = 1;
    s->sensorRenderingOK = 1;
    s->sensorPhysicalOK = 1;
}

void expectSensorsZero(const QuantapEgressSession& s) {
    QUANTAP_NATIVE_EXPECT_EQ(s.sensorLive, 0);
    QUANTAP_NATIVE_EXPECT_EQ(s.sensorExclusive, 0);
    QUANTAP_NATIVE_EXPECT_EQ(s.sensorOutputDevice, 0u);
    QUANTAP_NATIVE_EXPECT_EQ(s.ioPhase, 0);
    QUANTAP_NATIVE_EXPECT_NEAR(s.ioPhaseTargetHz, 0.0);
    QUANTAP_NATIVE_EXPECT_NEAR(s.finalHz, 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(s.sensorRingAtWant, 0);
    QUANTAP_NATIVE_EXPECT_EQ(s.sensorClientOK, 0);
    QUANTAP_NATIVE_EXPECT_EQ(s.clockMatched, 0);
    QUANTAP_NATIVE_EXPECT_EQ(s.sensorRenderingOK, 0);
    QUANTAP_NATIVE_EXPECT_EQ(s.sensorPhysicalOK, 0);
}

void testHostOpsWithoutSourceToSinkSlot() {
    QUANTAP_NATIVE_EXPECT(quantap_source_to_sink_deadline() == nullptr);
    QuantapDACDeadline* pathDeadline = quantap_dac_deadline_create();
    QuantapSessionExecutionPlayBindings bindings{};
    bindings.deadline = pathDeadline;
    bindings.lockedHz = kPCMRate44100;
    quantap_play_path_publish(&bindings);
    quantap_play_path_hold_count_reset();

    QuantapEgressSession session{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_egress_host_op(nullptr, &session, quantapEgressHostHold), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_play_path_hold_count(), 1);

    fillSensors(&session);
    session.noteHz = 88200.0;
    const QuantapEgressSession before = session;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_egress_host_op(nullptr, &session, quantapEgressHostNoteFinal), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_egress_host_op(nullptr, &session, quantapEgressHostHog), 1);
    QUANTAP_NATIVE_EXPECT(std::memcmp(&before, &session, sizeof session) == 0);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_egress_host_op(nullptr, &session, quantapEgressHostRefresh), 1);
    expectSensorsZero(session);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_egress_host_op(nullptr, &session, quantapEgressHostLog), 0);
    for (int32_t op : kRetiredLocalDACOps) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap_egress_host_op(nullptr, &session, op), 0);
    }
    quantap_play_path_clear();
    quantap_dac_deadline_destroy(pathDeadline);

    fillSensors(&session);
    quantap_play_path_hold_count_reset();
    QUANTAP_NATIVE_EXPECT_EQ(quantap_egress_host_op(nullptr, &session, quantapEgressHostRefresh), 1);
    QUANTAP_NATIVE_EXPECT_EQ(session.sensorLive, 1);
    QUANTAP_NATIVE_EXPECT_EQ(session.sensorPhysicalOK, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_egress_host_op(nullptr, &session, quantapEgressHostHold), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_play_path_hold_count(), 0);
}

void testHoldAndAcceptFlipSourceToSinkDeadline() {
    enableHarness();
    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    Slot* slot = claim(control);
    QUANTAP_NATIVE_EXPECT(slot != nullptr);
    if (slot == nullptr) {
        quantap_control_destroy(control);
        disableHarness();
        return;
    }
    initLockedSlot(*slot, 0);
    QUANTAP_NATIVE_EXPECT_EQ(startLocked(*slot), 0);
    auto* deadline = quantap_source_to_sink_deadline();
    QUANTAP_NATIVE_EXPECT(deadline != nullptr);
    QUANTAP_NATIVE_EXPECT(deadline == slot->hal.deadline);

    QuantapEgressSession egress{};
    QuantapReadyOutputSession ready{};

    quantap_play_path_clear();
    quantap_dac_deadline_set_egress_accepting(deadline, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_egress_host_op(nullptr, &egress, quantapEgressHostHold), 1);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(*slot), 1);
    quantap_dac_deadline_set_egress_accepting(deadline, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ready_gate_op(&ready, quantapReadyOutputHostAcceptEgress), 1);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(*slot), 0);

    QuantapDACDeadline* pathDeadline = quantap_dac_deadline_create();
    QuantapSessionExecutionPlayBindings bindings{};
    bindings.deadline = pathDeadline;
    bindings.lockedHz = kLock44;
    quantap_play_path_publish(&bindings);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ready_gate_op(&ready, quantapReadyOutputHostAcceptEgress), 1);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(*slot), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_egress_host_op(nullptr, &egress, quantapEgressHostHold), 1);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(*slot), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ready_gate_op(&ready, quantapReadyOutputHostAcceptEgress), 1);
    QUANTAP_NATIVE_EXPECT_EQ(accepting(*slot), 1);
    quantap_play_path_clear();
    quantap_dac_deadline_destroy(pathDeadline);

    shutdownSlot(*slot);
    slot->control = nullptr;
    slot->loop = nullptr;
    quantap_control_destroy(control);
    disableHarness();
    QUANTAP_NATIVE_EXPECT(quantap_source_to_sink_deadline() == nullptr);
}

std::vector<int32_t> opsOf(QuantapEgressSession copy) {
    std::vector<int32_t> ops;
    for (int i = 0; i < 64; ++i) {
        const int32_t op = quantap_egress_session_step(&copy);
        ops.push_back(op);
        if (op == quantapEgressHostDone) break;
    }
    return ops;
}

void expectDriveSequence(const QuantapEgressSession& armed, const std::vector<int32_t>& wantOps) {
    quantap_play_path_clear();
    const std::vector<int32_t> ops = opsOf(armed);
    QUANTAP_NATIVE_EXPECT(ops == wantOps);
    for (int32_t op : kRetiredLocalDACOps) {
        QUANTAP_NATIVE_EXPECT(!contains(ops, op));
    }
    std::vector<int32_t> want;
    for (int32_t op : ops) {
        if (op == quantapEgressHostDone || op == quantapEgressHostNoteFinal || op == quantapEgressHostHold ||
            op == quantapEgressHostRefresh || op == quantapEgressHostHog) {
            continue;
        }
        if (quantap_host_pipe_session_perform_routed(op) == 0) continue;
        want.push_back(op);
    }
    Recorder rec;
    install();
    QuantapEgressSession session = armed;
    quantap_egress_drive(&rec, &session);
    uninstall();
    QUANTAP_NATIVE_EXPECT(rec.actions == want);
    for (int32_t op : kRetiredLocalDACOps) {
        QUANTAP_NATIVE_EXPECT(!contains(rec.actions, op));
    }
    QUANTAP_NATIVE_EXPECT_EQ(rec.samples.size(), 1u);
    QUANTAP_NATIVE_EXPECT(!rec.samples.empty());
    if (!rec.samples.empty()) {
        QUANTAP_NATIVE_EXPECT_EQ(rec.samples[0], quantapHostSampleEgress);
    }
}

void testDriveSequenceWithoutLocalDACOps() {
    QuantapEgressSession s{};
    arm(&s, quantapEgressReasonVolumeWire);
    s.clockOnly = 1;
    s.staySilent = 0;
    expectDriveSequence(s, {quantapEgressHostNoteFinal, quantapEgressHostLog, quantapEgressHostDone});

    arm(&s, quantapEgressReasonPipeReadyOff);
    expectDriveSequence(
        s,
        {quantapEgressHostNoteFinal, quantapEgressHostLog, quantapEgressHostGate, quantapEgressHostNoteFinal,
         quantapEgressHostHold, quantapEgressHostDone});

    arm(&s, quantapEgressReasonColdStart);
    expectDriveSequence(
        s,
        {quantapEgressHostNoteFinal, quantapEgressHostLog, quantapEgressHostHog, quantapEgressHostGate,
         quantapEgressHostRefresh, quantapEgressHostHold, quantapEgressHostDone});

    arm(&s, quantapEgressReasonPipeReadyOn);
    fillSensors(&s);
    s.sensorRingAtWant = 0;
    s.gateOpen = 1;
    expectDriveSequence(
        s,
        {quantapEgressHostNoteFinal, quantapEgressHostLog, quantapEgressHostRefresh, quantapEgressHostGate,
         quantapEgressHostRefresh, quantapEgressHostDone});
}

} // namespace

int runEgressHostOpsPolicyTestsMore();

QUANTAP_NATIVE_BELT(EgressHostOpsPolicyTests) {
    const int start = quantap::native_test::failureCount();
    testHostOpsWithoutSourceToSinkSlot();
    testHoldAndAcceptFlipSourceToSinkDeadline();
    testDriveSequenceWithoutLocalDACOps();
    if (runEgressHostOpsPolicyTestsMore() != 0) return 1;
    return quantap::native_test::failureCount() - start;
}

namespace more_section {

namespace {
using namespace EgressHostOpsPolicyTestsSupport;
using namespace quantap::sourcesink;
using namespace quantap::sourcesink::session_path_test;

std::vector<std::string>* gBoundMixLogs = nullptr;

void recordBoundMixLog(void*, const char* line) {
    if (gBoundMixLogs != nullptr && line != nullptr) {
        gBoundMixLogs->emplace_back(line);
    }
}

void testPipeCommitOffEpochZeroAndNoteFinalZeroLocal() {
    quantap_play_path_clear();
    {
        Recorder rec;
        rec.commitGate = 1;
        install();
        quantap_pipe_commit_flow(&rec);
        uninstall();
        QUANTAP_NATIVE_EXPECT(contains(rec.samples, quantapHostSampleEgress));
        QUANTAP_NATIVE_EXPECT(!rec.egressEpochs.empty());
        for (uint64_t epoch : rec.egressEpochs) QUANTAP_NATIVE_EXPECT_EQ(epoch, 0u);
        QUANTAP_NATIVE_EXPECT(!contains(rec.actions, quantapPipeCommitHostNoteFinalZero));
    }
    {
        Recorder rec;
        rec.commitGate = 0;
        install();
        quantap_pipe_commit_flow(&rec);
        uninstall();
        QUANTAP_NATIVE_EXPECT(!contains(rec.samples, quantapHostSampleEgress));
        QUANTAP_NATIVE_EXPECT(contains(rec.samples, quantapHostSamplePipeCommit));
        QUANTAP_NATIVE_EXPECT_EQ(quantap_host_pipe_session_perform_routed(quantapPipeCommitHostNoteFinalZero), 1);
        QUANTAP_NATIVE_EXPECT(!contains(rec.actions, quantapPipeCommitHostNoteFinalZero));
    }
}

void testSessionLogFormatAndBoundHostOp() {
    char buf[256];
    QUANTAP_NATIVE_EXPECT_EQ(quantap_egress_format_session_log(nullptr, buf, sizeof(buf)), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_egress_format_session_log(nullptr, nullptr, 0), 0);

    QuantapEgressSession s{};
    arm(&s, quantapEgressReasonHuntPlay);
    s.playHz = 705600.0;
    s.playBits = 24;
    s.playChannels = 2;
    s.logKind = quantapEgressLogSnap;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_egress_format_session_log(&s, buf, sizeof(buf)), 1);
    QUANTAP_NATIVE_EXPECT(std::strstr(buf, "coalesce Mix 44100/24/ch2") != nullptr);

    s.logKind = quantapEgressLogCommit;
    s.logSilent = 1;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_egress_format_session_log(&s, buf, sizeof(buf)), 1);
    QUANTAP_NATIVE_EXPECT(
        std::strcmp(buf, "EgressClock request R=705600 reason=huntPlay silent=1") == 0);

    const std::pair<int32_t, const char*> holds[] = {
        {quantapEgressLogPipeReadyOffHold, "pipeReadyOff hunt hold — no USB program candidate=705600"},
        {quantapEgressLogPipeReadyOnHold, "pipeReadyOn hunt hold — no USB program candidate=705600"},
        {quantapEgressLogVolumeWireHold, "volumeWire hunt hold — no USB program"},
        {quantapEgressLogReadyOutputHold, "readyOutput hunt hold — no USB program candidate=705600"},
        {quantapEgressLogReasonHold, "huntPlay hold — no USB program"},
    };
    for (const auto& [kind, expected] : holds) {
        s.logKind = kind;
        QUANTAP_NATIVE_EXPECT_EQ(quantap_egress_format_session_log(&s, buf, sizeof(buf)), 1);
        QUANTAP_NATIVE_EXPECT(std::strcmp(buf, expected) == 0);
    }

    s.logKind = quantapEgressLogForce;
    for (int32_t force : {quantapEgressForceReasonClient, quantapEgressForceReasonRendering,
                          quantapEgressForceReasonPhysical, quantapEgressForceReasonNone}) {
        s.forceReason = force;
        QUANTAP_NATIVE_EXPECT_EQ(quantap_egress_format_session_log(&s, buf, sizeof(buf)), 1);
        QUANTAP_NATIVE_EXPECT(std::strstr(buf, "DACIOPhase force egress R=705600") != nullptr);
    }

    s.logKind = quantapEgressLogCoalesce;
    s.coalescePendingOS = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_egress_format_session_log(&s, buf, sizeof(buf)), 1);
    QUANTAP_NATIVE_EXPECT(
        std::strcmp(buf, "DACIOPhase coalesce egress R=705600 (skip USB+AUHAL)") == 0);
    s.coalescePendingOS = 1;
    s.finalHz = 705600.0;
    s.playHz = kPCMRate44100;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_egress_format_session_log(&s, buf, sizeof(buf)), 1);
    QUANTAP_NATIVE_EXPECT(
        std::strcmp(buf, "DACIOPhase skip Mix R=44100 — dest Mix×L final=705600") == 0);

    s.logKind = 999;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_egress_format_session_log(&s, buf, sizeof(buf)), 0);

    std::vector<std::string> logs;
    gBoundMixLogs = &logs;
    Recorder rec;
    QuantapHostPipeCommitCallbacks cb{};
    cb.sessionHostBound = 1;
    cb.perform = recordPerform;
    cb.sample = recordSample;
    cb.postLock.dacSense = [](void*, const QuantapHostPostLockPipe*, QuantapHostPostLockDACSense*) {};
    cb.postLock.logMixClock = recordBoundMixLog;
    hostPipeCommitInstall(cb);
    s.logKind = quantapEgressLogVolumeWireHold;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_egress_host_op(&rec, &s, quantapEgressHostLog), 1);
    QUANTAP_NATIVE_EXPECT_EQ(logs.size(), 1u);
    QUANTAP_NATIVE_EXPECT_EQ(rec.actions.size(), 0u);
    uninstall();
    quantap_host_post_lock_register(nullptr);
    gBoundMixLogs = nullptr;
}

} // namespace

int runEgressHostOpsPolicyTestsMore() {
    const int start = quantap::native_test::failureCount();
    testPipeCommitOffEpochZeroAndNoteFinalZeroLocal();
    testSessionLogFormatAndBoundHostOp();
    return quantap::native_test::failureCount() - start;
}

} // namespace more_section

int runEgressHostOpsPolicyTestsMore() { return more_section::runEgressHostOpsPolicyTestsMore(); }
