#include "NativeTestAssert.hpp"
#include "AudioDeadlineShared.h"
#include "DACControl.h"
#include "SourceToSinkSessionPathTestSupport.hpp"

#include "EgressRateBridge.h"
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

#include "EgressRateBridge.h"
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
    auto* deadline = quantap_source_to_sink_copy_deadline();
    QUANTAP_NATIVE_EXPECT(deadline != nullptr);
    QUANTAP_NATIVE_EXPECT(deadline == slot->hal.deadline);

    QuantapReadyOutputSession ready{};

    quantap_play_path_clear();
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
    for (double held : kPCMRates) {
        const double egress = lockedEgress(0, kLock44, kL);
        if (quantap_hal_rate_matches(held, egress) != 0) {
            continue;
        }
        quantap_local_dac_program_test_set_physical_follows_nominal(0);
        quantap_local_dac_program_test_set_physical(1, held, 24);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_ready_gate_op(&ready, quantapReadyOutputHostAcceptEgress), 1);
        QUANTAP_NATIVE_EXPECT_EQ(accepting(*slot), 1);
        QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::halMayAcceptEgress(slot), 0);
        quantap_local_dac_program_test_set_physical(1, egress, 24);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_ready_gate_op(&ready, quantapReadyOutputHostAcceptEgress), 1);
        QUANTAP_NATIVE_EXPECT_EQ(accepting(*slot), 1);
    }
    quantap_play_path_clear();
    quantap_dac_deadline_destroy(pathDeadline);
    quantap_dac_deadline_release(deadline);

    shutdownSlot(*slot);
    slot->control = nullptr;
    slot->loop = nullptr;
    quantap_control_destroy(control);
    disableHarness();
    QUANTAP_NATIVE_EXPECT(quantap_source_to_sink_copy_deadline() == nullptr);
}

void testVolumeModeSwitchFailClosesWhenQueueIsFull() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_dac_volume_mode_switch(nullptr, nullptr, nullptr), 0u);
    for (int mode : {quantapDACVolumeHardware, quantapDACVolumeSoftware}) {
        QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
        QUANTAP_NATIVE_EXPECT(control != nullptr);
        quantap_control_dac_bind(control, nullptr, 7);
        quantap_control_pump(control, UINT32_MAX);
        QuantapDACVolumeRequest req{};
        req.mode = mode;
        req.scalar = 0.4f;
        req.pcmGain = 0.4f;
        req.rangeLoDb = -60.f;
        req.rangeHiDb = 0.f;
        req.stages = 1;
        QUANTAP_NATIVE_EXPECT(quantap_control_dac_volume_mode_switch(control, &req, nullptr) != 0);
        quantap_control_pump(control, UINT32_MAX);
        if (mode == quantapDACVolumeSoftware) {
            // Muted software handoff must remain silent even if pcmGain is 1.0f.
            QuantapDACVolumeRequest mutedReq = req;
            mutedReq.muted = 1;
            mutedReq.pcmGain = 1.0f;
            QUANTAP_NATIVE_EXPECT(quantap_control_dac_volume_mode_switch(control, &mutedReq, nullptr) != 0);
            quantap_control_pump(control, UINT32_MAX);
            QuantapDACControlSnapshot snap{};
            quantap_control_dac_snapshot(control, &snap);
            QUANTAP_NATIVE_EXPECT_DBL(static_cast<double>(snap.gainTarget), 0.0);
        }
        quantap_control_destroy(control);

        QuantapControl* threaded =
            quantap_control_create(quantapControlModeThreaded, quantapControlClockSteady);
        QUANTAP_NATIVE_EXPECT(threaded != nullptr);
        quantap_control_stop(threaded);
        for (;;) {
            QuantapControlCommand ping{};
            ping.kind = quantapControlCommandPing;
            if (quantap_control_post(threaded, &ping) == 0) {
                break;
            }
        }
        QUANTAP_NATIVE_EXPECT_EQ(quantap_control_dac_volume_mode_switch(threaded, &req, nullptr), 0u);
        quantap_control_destroy(threaded);
    }
}

void testResumeGainHoldsWhilePhysicalLags() {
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
    quantap_control_dac_bind(control, slot->hal.deadline, kOut);
    quantap_control_pump(control, UINT32_MAX);
    const double egress = lockedEgress(0, kLock44, kL);
    for (double held : kPCMRates) {
        if (quantap_hal_rate_matches(held, egress) != 0) {
            continue;
        }
        quantap_local_dac_program_test_set_physical_follows_nominal(0);
        quantap_local_dac_program_test_set_physical(1, held, 24);
        slot->hal.physicalHz = held;
        quantap_dac_deadline_set_egress_accepting(
            slot->hal.deadline, 1);
        (void)quantap_control_dac_resume(control, 1.f);
        quantap_control_pump(control, UINT32_MAX);
        QUANTAP_NATIVE_EXPECT_EQ(accepting(*slot), 1);
        quantap_local_dac_program_test_set_physical(1, egress, 24);
        slot->hal.physicalHz = egress;
        (void)quantap_control_dac_resume(control, 1.f);
        quantap_control_pump(control, UINT32_MAX);
        QUANTAP_NATIVE_EXPECT_EQ(accepting(*slot), 1);
    }
    shutdownSlot(*slot);
    slot->control = nullptr;
    slot->loop = nullptr;
    quantap_control_destroy(control);
    disableHarness();
}

} // namespace

int runEgressHostOpsPolicyTestsMore();

QUANTAP_NATIVE_TEST(EgressHostOpsPolicyTests) {
    const int start = quantap::native_test::failureCount();
    testHoldAndAcceptFlipSourceToSinkDeadline();
    testVolumeModeSwitchFailClosesWhenQueueIsFull();
    testResumeGainHoldsWhilePhysicalLags();
    if (runEgressHostOpsPolicyTestsMore() != 0) return 1;
    return quantap::native_test::failureCount() - start;
}

namespace more_section {

namespace {
using namespace EgressHostOpsPolicyTestsSupport;
using namespace quantap::sourcesink;
using namespace quantap::sourcesink::session_path_test;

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
