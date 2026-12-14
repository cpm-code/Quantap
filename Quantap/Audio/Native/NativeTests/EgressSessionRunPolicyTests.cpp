#include "TapPathTestSupport.hpp"
#include "GridHuntListen.h"
#include "GridSessionDoor.h"
#include "KeepLeaveDoor.h"
#include "NativeTestAssert.hpp"
#include "EgressRateDoor.h"
#include "MixPlaybackDoor.h"
#include "TrackRateNotify.h"
#include "QuantapTestHooks.h"
#include "QuantapWake.hpp"
#include "DACDeadline.h"
#include "LoopbackPull.h"
#include "TapHALDoor.h"
#include "TapPathHandoff.h"
#include "QuantapThreadPolicy.hpp"
#include <AudioToolbox/AudioToolbox.h>
#include <cstring>
#include <mach/mach.h>
#include <pthread.h>
#include <thread>
#include "FileDecodeEncodeDoor.h"
#include <cstdint>
#include <vector>

namespace sub_0 {
namespace {

int pull(QuantapEgressSession* session) { return quantap_egress_session_step(session); }

void arm(QuantapEgressSession* session, int reason) {
    *session = QuantapEgressSession{};
    session->reason = reason;
    session->staySilent = 1;
    session->wantHz = kPCMRate44100;
    session->wantBits = 24;
    session->wantChannels = 2;
    session->readyR = kPCMRate44100;
    session->mixHz = kPCMRate44100;
    session->multiplier = 1;
    session->pipeReady = 1;
    session->device = 7;
    session->intendedFinalHz = 88200.0;
}

void fillPlaying(QuantapEgressSession* session, int ringAtWant, int clientOK) {
    session->sensorLive = 1;
    session->sensorExclusive = 0;
    session->sensorClientOK = clientOK;
    session->sensorRingAtWant = ringAtWant;
    session->sensorRenderingOK = 1;
    session->sensorPhysicalOK = 1;
    session->sensorOutputDevice = 7;
    session->ioPhase = quantapDACIOPhaseReady;
    session->ioPhaseTargetHz = kPCMRate44100;
    session->clockMatched = 1;
    session->finalHz = kPCMRate44100;
}

void testPipeReadyOffHeldSkipsUSB() {
    QuantapEgressSession session{};
    arm(&session, quantapEgressReasonPipeReadyOff);
    session.holdsPipeReady = 1;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostNoteFinal);
    QUANTAP_NATIVE_EXPECT_EQ(session.noteHz, 88200.0);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostLog);
    QUANTAP_NATIVE_EXPECT_EQ(session.logKind, quantapEgressLogCommit);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostNoteFinal);
    QUANTAP_NATIVE_EXPECT_EQ(session.noteHz, 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostLog);
    QUANTAP_NATIVE_EXPECT_EQ(session.logKind, quantapEgressLogPipeReadyOffHold);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostDone);
}

void testPipeReadyOffStampGateFailsHolds() {
    QuantapEgressSession session{};
    arm(&session, quantapEgressReasonPipeReadyOff);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostNoteFinal);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostLog);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostGate);
    QUANTAP_NATIVE_EXPECT_EQ(session.gateLabel, quantapEgressGateLabelPipeReadyOffStamp);
    session.gateOpen = 0;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostNoteFinal);
    QUANTAP_NATIVE_EXPECT_EQ(session.noteHz, 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostHold);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostDone);
}

void testPipeReadyOnPlaysWhenRingMisses() {
    QuantapEgressSession session{};
    arm(&session, quantapEgressReasonPipeReadyOn);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostNoteFinal);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostLog);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostRefresh);
    fillPlaying(&session, 0, 1);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostGate);
    QUANTAP_NATIVE_EXPECT_EQ(session.playRingKind, quantapEgressPlayRingSession);
    QUANTAP_NATIVE_EXPECT_EQ(session.forceReason, quantapEgressForceReasonNone);
    QUANTAP_NATIVE_EXPECT_EQ(session.gateLabel, quantapEgressGateLabelPlayOrHog);
    session.gateOpen = 1;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostRefresh);
    session.sensorLive = 1;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostDone);
}

void testUnprovenDSPStaysHeld() {
    QuantapEgressSession session{};
    arm(&session, quantapEgressReasonColdStart);
    session.dspOn = 1;
    session.holdsUntilProven = 1;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostNoteFinal);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostLog);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostLog);
    QUANTAP_NATIVE_EXPECT_EQ(session.logKind, quantapEgressLogReasonHold);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostDone);
}

void testColdStartHeldDoesNotHog() {
    QuantapEgressSession session{};
    arm(&session, quantapEgressReasonColdStart);
    session.holdsUntilProven = 1;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostNoteFinal);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostLog);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostLog);
    QUANTAP_NATIVE_EXPECT_EQ(session.logKind, quantapEgressLogReasonHold);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostDone);
}

void testColdStartHogsThenPlays() {
    QuantapEgressSession session{};
    arm(&session, quantapEgressReasonColdStart);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostNoteFinal);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostLog);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostHog);
    QUANTAP_NATIVE_EXPECT_EQ(session.hogPlayWillFollow, 1);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostGate);
    QUANTAP_NATIVE_EXPECT_EQ(session.playRingKind, quantapEgressPlayRingCold);
    QUANTAP_NATIVE_EXPECT_EQ(session.gateLabel, quantapEgressGateLabelColdStart);
    session.gateOpen = 0;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostRefresh);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostHold);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostDone);
}

void testClockOnlyHoldSkipsNoteFinal() {
    QuantapEgressSession session{};
    arm(&session, quantapEgressReasonVolumeWire);
    session.clockOnly = 1;
    session.holdsPipeReady = 1;
    session.staySilent = 0;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostLog);
    QUANTAP_NATIVE_EXPECT_EQ(session.logKind, quantapEgressLogVolumeWireHold);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostDone);
}

void testClockOnlyRestamp() {
    QuantapEgressSession session{};
    arm(&session, quantapEgressReasonVolumeWire);
    session.clockOnly = 1;
    session.staySilent = 0;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostNoteFinal);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostLog);
    QUANTAP_NATIVE_EXPECT_EQ(session.logKind, quantapEgressLogCommit);
    QUANTAP_NATIVE_EXPECT_EQ(session.logSilent, 0);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostDone);
    QUANTAP_NATIVE_EXPECT_EQ(session.wireRetry, 1);
}

void testBelowFloorStopsAfterNote() {
    QuantapEgressSession session{};
    arm(&session, quantapEgressReasonHuntPlay);
    session.wantHz = 1000.0;
    session.readyR = 0;
    session.mixHz = 0;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostNoteFinal);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostDone);
}

void testReadyOutputIdleHints() {
    QuantapEgressSession session{};
    arm(&session, quantapEgressReasonReadyOutput);
    session.isLocalDACMode = 1;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostNoteFinal);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostLog);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostRefresh);
    session.sensorLive = 0;
    session.sensorExclusive = 0;
    session.monitorLive = 0;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostHint);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostDone);
}

void testVolumeWireDeviceMissingStopsAfterCommit() {
    QuantapEgressSession session{};
    arm(&session, quantapEgressReasonVolumeWire);
    session.device = 0;
    session.staySilent = 0;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostNoteFinal);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostLog);
    QUANTAP_NATIVE_EXPECT_EQ(session.logKind, quantapEgressLogCommit);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostDone);
}

void testCoalesceSkipsPlay() {
    QuantapEgressSession session{};
    arm(&session, quantapEgressReasonPipeReadyOn);
    session.monitorLive = 1;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostNoteFinal);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostLog);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostRefresh);
    fillPlaying(&session, 1, 1);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostLog);
    QUANTAP_NATIVE_EXPECT_EQ(session.logKind, quantapEgressLogCoalesce);
    QUANTAP_NATIVE_EXPECT_EQ(session.coalescePendingOS, 0);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostRefresh);
    session.sensorLive = 0;
    session.sensorExclusive = 0;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapEgressHostDone);
}

void testNullSessionIsDone() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_egress_session_step(nullptr), quantapEgressHostDone);
}

void testHuntEgressPendingOpenLatch() {
    quantap_hunt_egress_set_pending_open(1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_egress_pending_open(), 1);
    quantap_hunt_egress_set_pending_open(0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_egress_pending_open(), 0);
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(EgressSessionRunPolicyTests) {
    testPipeReadyOffHeldSkipsUSB();
    testPipeReadyOffStampGateFailsHolds();
    testPipeReadyOnPlaysWhenRingMisses();
    testUnprovenDSPStaysHeld();
    testColdStartHeldDoesNotHog();
    testColdStartHogsThenPlays();
    testClockOnlyHoldSkipsNoteFinal();
    testClockOnlyRestamp();
    testBelowFloorStopsAfterNote();
    testReadyOutputIdleHints();
    testVolumeWireDeviceMissingStopsAfterCommit();
    testCoalesceSkipsPlay();
    testNullSessionIsDone();
    testHuntEgressPendingOpenLatch();
}

} // namespace sub_0

namespace sub_1 {
namespace {

AudioBufferList makeSilentABL(int bytesPerBuffer) {
    static uint8_t storage[8192];
    auto list = quantap::native_test::makeStereoABL(storage, static_cast<UInt32>(bytesPerBuffer));
    std::memset(storage, 0, sizeof(storage));
    return list;
}

void testPreferFeederEnablesFTZDAZ() {
    quantap_clear_ftz_daz();
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ftz_daz_enabled(), 0);
    (void)quantap_prefer_feeder();
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ftz_daz_enabled(), 1);
}

void testPreferPathWorkerEnablesFTZDAZ() {
    quantap_clear_ftz_daz();
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ftz_daz_enabled(), 0);
    quantap_prefer_path_worker();
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ftz_daz_enabled(), 1);
    bool workerPinned = true;
    std::thread worker([&] {
        quantap_prefer_path_worker();
        QUANTAP_NATIVE_EXPECT_EQ(quantap_ftz_daz_enabled(), 1);
        thread_time_constraint_policy_data_t got{};
        mach_msg_type_number_t count = THREAD_TIME_CONSTRAINT_POLICY_COUNT;
        boolean_t isDefault = FALSE;
        const kern_return_t status = thread_policy_get(
            pthread_mach_thread_np(pthread_self()),
            THREAD_TIME_CONSTRAINT_POLICY,
            reinterpret_cast<thread_policy_t>(&got),
            &count,
            &isDefault);
        workerPinned = status == KERN_SUCCESS && !isDefault;
    });
    worker.join();
    QUANTAP_NATIVE_EXPECT(!workerPinned);
}

void testPreferFTZDAZHelperSticks() {
    quantap_clear_ftz_daz();
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ftz_daz_enabled(), 0);
    quantap_prefer_ftz_daz();
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ftz_daz_enabled(), 1);
    quantap_prefer_ftz_daz();
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ftz_daz_enabled(), 1);
}

void testFTZScopeRestoresWhenCallerHadNone() {
    quantap_clear_ftz_daz();
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ftz_daz_enabled(), 0);
    {
        QuantapFTZScope ftz;
        QUANTAP_NATIVE_EXPECT_EQ(quantap_ftz_daz_enabled(), 1);
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ftz_daz_enabled(), 0);
}

void testFTZScopeLeavesPriorFTZ() {
    quantap_prefer_ftz_daz();
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ftz_daz_enabled(), 1);
    {
        QuantapFTZScope ftz;
        QUANTAP_NATIVE_EXPECT_EQ(quantap_ftz_daz_enabled(), 1);
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ftz_daz_enabled(), 1);
}

bool callingThreadHasTimeConstraint() {
    thread_time_constraint_policy_data_t got{};
    mach_msg_type_number_t count = THREAD_TIME_CONSTRAINT_POLICY_COUNT;
    // get_default=FALSE reads this thread's current policy (TRUE reads defaults).
    boolean_t isDefault = FALSE;
    const kern_return_t status = thread_policy_get(
        pthread_mach_thread_np(pthread_self()),
        THREAD_TIME_CONSTRAINT_POLICY,
        reinterpret_cast<thread_policy_t>(&got),
        &count,
        &isDefault);
    return status == KERN_SUCCESS && !isDefault;
}

void testPreferSoftRTIsPreemptibleNotFeederBand() {
    quantap_clear_ftz_daz();
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ftz_daz_enabled(), 0);

    thread_time_constraint_policy_data_t softGot{};
    mach_msg_type_number_t softCount = THREAD_TIME_CONSTRAINT_POLICY_COUNT;
    boolean_t softDefault = FALSE;
    int softCode = -2;
    bool softPinned = false;
    std::thread softWorker([&] {
        softCode = quantap_prefer_soft_rt();
        QUANTAP_NATIVE_EXPECT_EQ(quantap_ftz_daz_enabled(), 0);
        softPinned = callingThreadHasTimeConstraint();
        softCount = THREAD_TIME_CONSTRAINT_POLICY_COUNT;
        softDefault = FALSE;
        (void)thread_policy_get(
            pthread_mach_thread_np(pthread_self()),
            THREAD_TIME_CONSTRAINT_POLICY,
            reinterpret_cast<thread_policy_t>(&softGot),
            &softCount,
            &softDefault);
    });
    softWorker.join();
    QUANTAP_NATIVE_EXPECT_EQ(softCode, 0);
    QUANTAP_NATIVE_EXPECT(softPinned);
    QUANTAP_NATIVE_EXPECT(softGot.preemptible != 0);
    QUANTAP_NATIVE_EXPECT(softDefault == FALSE);

    thread_time_constraint_policy_data_t feederGot{};
    mach_msg_type_number_t feederCount = THREAD_TIME_CONSTRAINT_POLICY_COUNT;
    boolean_t feederDefault = FALSE;
    int feederCode = -2;
    std::thread feederWorker([&] {
        feederCode = quantap_prefer_feeder_time_constraint();
        feederCount = THREAD_TIME_CONSTRAINT_POLICY_COUNT;
        feederDefault = FALSE;
        (void)thread_policy_get(
            pthread_mach_thread_np(pthread_self()),
            THREAD_TIME_CONSTRAINT_POLICY,
            reinterpret_cast<thread_policy_t>(&feederGot),
            &feederCount,
            &feederDefault);
    });
    feederWorker.join();
    QUANTAP_NATIVE_EXPECT_EQ(feederCode, 0);
    QUANTAP_NATIVE_EXPECT(feederGot.preemptible != 0);
    mach_timebase_info_data_t timebase{};
    mach_timebase_info(&timebase);
    const double tickScale = timebase.numer == 0 ? 1.0 : (double)timebase.denom / (double)timebase.numer;
    auto msTicks = [&](double millis) -> uint64_t {
        return (uint64_t)(millis * 1.0e6 * tickScale);
    };
    // Kernel floors computation at half period; slice must stay <= 1 ms.
    QUANTAP_NATIVE_EXPECT(feederGot.period > 0);
    QUANTAP_NATIVE_EXPECT((uint64_t)feederGot.period <= msTicks(1.05));
    QUANTAP_NATIVE_EXPECT((uint64_t)feederGot.computation <= msTicks(1.0));
    QUANTAP_NATIVE_EXPECT((uint64_t)feederGot.computation * 2 <= (uint64_t)feederGot.period + 1);
    QUANTAP_NATIVE_EXPECT(softGot.period > feederGot.period);
}

void testPreferInteractiveDropsFeederConstraint() {
    std::thread worker([&] {
        (void)quantap_prefer_feeder();
        QUANTAP_NATIVE_EXPECT(callingThreadHasTimeConstraint());
        QUANTAP_NATIVE_EXPECT_EQ(quantap_ftz_daz_enabled(), 1);
        quantap_prefer_interactive();
        QUANTAP_NATIVE_EXPECT(!callingThreadHasTimeConstraint());
        QUANTAP_NATIVE_EXPECT_EQ(quantap_ftz_daz_enabled(), 0);
    });
    worker.join();
}

void testPreferSoftRTSkipsMainThread() {
    QUANTAP_NATIVE_EXPECT(pthread_main_np() != 0);
    thread_standard_policy_data_t standard{};
    QUANTAP_NATIVE_EXPECT_EQ(
        thread_policy_set(
            pthread_mach_thread_np(pthread_self()),
            THREAD_STANDARD_POLICY,
            reinterpret_cast<thread_policy_t>(&standard),
            THREAD_STANDARD_POLICY_COUNT),
        KERN_SUCCESS);
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
    QUANTAP_NATIVE_EXPECT(!callingThreadHasTimeConstraint());
    QUANTAP_NATIVE_EXPECT_EQ(quantap_prefer_soft_rt(), -1);
    QUANTAP_NATIVE_EXPECT(!callingThreadHasTimeConstraint());
}

/// Every synthetic HAL entry that enables FTZ must restore it on return.
void testSyntheticHALEntriesRestoreFTZ() {
    quantap_clear_ftz_daz();
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ftz_daz_enabled(), 0);

    QuantapTapHandoff* handoff = quantap_tap_handoff_create(nullptr, nullptr);
    QUANTAP_NATIVE_EXPECT(handoff != nullptr);
    AudioBufferList abl = makeSilentABL(256);

    (void)quantapTapIOProc(0, nullptr, &abl, nullptr, nullptr, nullptr, handoff);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ftz_daz_enabled(), 0);

    QUANTAP_NATIVE_EXPECT(
        quantap_tap_handoff_belt_ensure_pending(handoff, &abl, quantapTapHandoffBeltEnsureMaxCalls) > 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ftz_daz_enabled(), 0);

    QuantapLoopbackPull* pull = quantap_loopback_pull_create();
    QUANTAP_NATIVE_EXPECT(pull != nullptr);
    quantap_loopback_pull_bind(pull, nullptr, &abl, 1, 2, 1, 8, 256, handoff);
    quantap_loopback_pull_publish(pull);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ftz_daz_enabled(), 0);

    (void)quantapLoopbackAURender(pull, nullptr, nullptr, 0, 8, nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ftz_daz_enabled(), 0);

    quantap_loopback_pull_bind(pull, nullptr, nullptr, 0, 0, 0, 0, 0, nullptr);
    quantap_tap_handoff_finish_destroy(handoff);
    quantap_loopback_pull_destroy(pull);

    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    QUANTAP_NATIVE_EXPECT(deadline != nullptr);
    float samples[4] = {0.f, 0.f, 0.f, 0.f};
    auto dacABL = quantap::native_test::makeStereoABL(samples, (UInt32)(sizeof(float) * 4));
    (void)quantapLocalDACAURender(deadline, nullptr, nullptr, 0, 2, &dacABL);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ftz_daz_enabled(), 0);
    quantap_dac_deadline_destroy(deadline);

    (void)quantapLocalDACAURender(nullptr, nullptr, nullptr, 0, 0, nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ftz_daz_enabled(), 0);
}

void testWorkgroupToggleJoinsAndLeaves() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_thread_workgroup_enabled(), 0);
    quantap_tap_hal_workgroup_set(1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_thread_workgroup_enabled(), 1);
    quantap_tap_hal_workgroup_set(0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_thread_workgroup_enabled(), 0);

    if (!__builtin_available(macOS 14.0, *)) return;
    os_workgroup_t workgroup = AudioWorkIntervalCreate("quantap.test", OS_CLOCK_MACH_ABSOLUTE_TIME, nullptr);
    if (workgroup == nullptr) return;
    quantap_thread_workgroup_publish(0xFFFFFFF0u, workgroup);
    QuantapWorkgroupMember member;
    member.refresh();
    QUANTAP_NATIVE_EXPECT(member.joined == nullptr);
    QUANTAP_NATIVE_EXPECT(member.tried == nullptr);
    quantap_tap_hal_workgroup_set(1);
    member.refresh();
    QUANTAP_NATIVE_EXPECT(member.tried == workgroup);
    os_workgroup_t joined = member.joined;
    member.refresh();
    QUANTAP_NATIVE_EXPECT(member.joined == joined);
    quantap_tap_hal_workgroup_set(0);
    member.refresh();
    QUANTAP_NATIVE_EXPECT(member.joined == nullptr);
    QUANTAP_NATIVE_EXPECT(member.tried == nullptr);
}

} // namespace

void testFeederFTZDAZPolicy(void) {
    testPreferFeederEnablesFTZDAZ();
    testPreferPathWorkerEnablesFTZDAZ();
    testPreferFTZDAZHelperSticks();
    testFTZScopeRestoresWhenCallerHadNone();
    testFTZScopeLeavesPriorFTZ();
    testPreferSoftRTIsPreemptibleNotFeederBand();
    testPreferInteractiveDropsFeederConstraint();
    testPreferSoftRTSkipsMainThread();
    testSyntheticHALEntriesRestoreFTZ();
    testWorkgroupToggleJoinsAndLeaves();
    quantap_clear_ftz_daz();
}

QUANTAP_NATIVE_BELT_VOID(FeederFTZDAZPolicyTests) {
    testFeederFTZDAZPolicy();
}

} // namespace sub_1

namespace sub_2 {
namespace {

void storeOne(const uint8_t* s, int packedBytes, int high, uint8_t* d) {
    if (packedBytes == 3) {
        if (high != 0) {
            d[0] = s[1];
            d[1] = s[2];
            d[2] = s[3];
        } else {
            d[0] = s[0];
            d[1] = s[1];
            d[2] = s[2];
        }
        return;
    }
    if (high != 0) {
        d[0] = s[2];
        d[1] = s[3];
    } else {
        d[0] = s[0];
        d[1] = s[1];
    }
}

void expectPack(int samples, int validBits, int highCount) {
    const int packedBytes = validBits == 24 ? 3 : 2;
    std::vector<uint8_t> pcm(static_cast<size_t>(samples) * 4);
    for (int i = 0; i < samples; ++i) {
        uint8_t* s = pcm.data() + i * 4;
        s[0] = i < highCount ? 0 : static_cast<uint8_t>(0xA0 + (i & 15));
        s[1] = static_cast<uint8_t>(0x10 + (i & 63));
        s[2] = static_cast<uint8_t>(0x40 + ((i * 3) & 63));
        s[3] = static_cast<uint8_t>(0x80 + ((i * 5) & 63));
    }
    const int high = quantap_bitexact_wav_is_high_aligned(pcm.data(), samples, 4);
    const int need = samples * packedBytes;
    std::vector<uint8_t> got(static_cast<size_t>(need) + 8, 0xA5);
    std::vector<uint8_t> want(got);
    for (int i = 0; i < samples; ++i)
        storeOne(pcm.data() + i * 4, packedBytes, high, want.data() + i * packedBytes);
    int outCount = -1;
    const int code = quantap_bitexact_wav_pack_integer_pcm(
        pcm.data(), samples * 4, 1, 4, validBits, got.data(), need + 8, &outCount);
    QUANTAP_NATIVE_EXPECT_EQ(code, quantapBitExactWAVOk);
    QUANTAP_NATIVE_EXPECT_EQ(outCount, need);
    QUANTAP_NATIVE_EXPECT_EQ(std::memcmp(got.data(), want.data(), got.size()), 0);
}

void testWidthsAndTails() {
    const int counts[] = {1, 3, 4, 5, 7, 8, 9, 513};
    for (int samples : counts) {
        expectPack(samples, 24, samples);
        expectPack(samples, 24, 0);
        expectPack(samples, 16, samples);
        expectPack(samples, 16, 0);
    }
}

void testAlignmentVoteCoversTheTail() {
    expectPack(4, 24, 3);
    expectPack(4, 16, 3);
    expectPack(4, 24, 2);
    expectPack(4, 16, 2);
    expectPack(513, 24, 512);
    expectPack(513, 16, 512);
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(FileDecodePackWidePolicyTests) {
    testWidthsAndTails();
    testAlignmentVoteCoversTheTail();
}

} // namespace sub_2
