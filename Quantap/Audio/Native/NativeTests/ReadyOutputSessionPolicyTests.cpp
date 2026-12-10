#include "NativeTestAssert.hpp"
#include "ReadyOutputSession.h"
#include "ReclockState.h"

#include "NativeTestAssert.hpp"
#include "ReadyOutputSession.h"
#include "ReclockState.h"

namespace ReadyOutputSessionPolicyTestsSupport {

inline int32_t pull(QuantapReadyOutputSession* session) {
    return quantap_ready_output_session_step(session);
}

struct Answers {
    int32_t upsampling = 0;
    int32_t huntHolds = 0;
    int32_t gateOpen = 0;
    int32_t holdsUntilLock = 0;
    int32_t firstMark = 0;
    int32_t reclockPhaseCode = 0;
    int32_t uncheckedOk = 0;
    int32_t beginOk = 0;
    int32_t secondMark = 0;
    int32_t pipeReady = 0;
    int32_t playbackLive = 0;
    int32_t restored = 0;
    int32_t openGate = 0;
};

inline void note(QuantapReadyOutputSession* session, int32_t op, const Answers& answers, int* marks) {
    switch (op) {
    case quantapReadyOutputHostAdopt:
        session->upsampling = answers.upsampling;
        break;
    case quantapReadyOutputHostSampleHunt:
        session->huntHolds = answers.huntHolds;
        break;
    case quantapReadyOutputHostSampleMarkGate:
        session->gateOpen = answers.gateOpen;
        break;
    case quantapReadyOutputHostSampleLock:
        session->holdsUntilLock = answers.holdsUntilLock;
        break;
    case quantapReadyOutputHostTryMark:
        *marks += 1;
        session->markOk = *marks == 1 ? answers.firstMark : answers.secondMark;
        break;
    case quantapReadyOutputHostReadPhase:
        session->reclockPhaseCode = answers.reclockPhaseCode;
        break;
    case quantapReadyOutputHostTryUnchecked:
        session->uncheckedOk = answers.uncheckedOk;
        break;
    case quantapReadyOutputHostBeginReclock:
        session->beginOk = answers.beginOk;
        break;
    case quantapReadyOutputHostSamplePipe:
        session->pipeReady = answers.pipeReady;
        break;
    case quantapReadyOutputHostSamplePlayback:
        session->playbackLive = answers.playbackLive;
        break;
    case quantapReadyOutputHostRestoreSwitch:
        session->restored = answers.restored;
        break;
    case quantapReadyOutputHostSampleOpenGate:
        session->openGate = answers.openGate;
        break;
    default:
        break;
    }
}

inline int collect(const Answers& answers, int32_t* got, int cap) {
    QuantapReadyOutputSession session{};
    int marks = 0;
    int n = 0;
    while (n < cap) {
        const int32_t op = pull(&session);
        got[n++] = op;
        if (op == quantapReadyOutputHostDone) break;
        note(&session, op, answers, &marks);
    }
    return n;
}

inline void expectOps(const Answers& answers, const int32_t* want, int wantCount) {
    int32_t got[48];
    const int n = collect(answers, got, 48);
    const int limit = n < wantCount ? n : wantCount;
    for (int i = 0; i < limit; ++i) QUANTAP_NATIVE_EXPECT_EQ(got[i], want[i]);
    QUANTAP_NATIVE_EXPECT_EQ(n, wantCount);
}

inline int add(int32_t* out, int n, int32_t op) {
    out[n] = op;
    return n + 1;
}

inline int prefix(int32_t* out, int dsp) {
    int n = 0;
    n = add(out, n, quantapReadyOutputHostDisableIngest);
    n = add(out, n, quantapReadyOutputHostResolve);
    n = add(out, n, quantapReadyOutputHostTapClock);
    n = add(out, n, quantapReadyOutputHostMultiplier);
    n = add(out, n, quantapReadyOutputHostAdopt);
    if (dsp != 0) n = add(out, n, quantapReadyOutputHostReconfigureDSP);
    n = add(out, n, quantapReadyOutputHostPublishFormat);
    n = add(out, n, quantapReadyOutputHostLiveBuffer);
    n = add(out, n, quantapReadyOutputHostTapFormat);
    n = add(out, n, quantapReadyOutputHostDLNA);
    n = add(out, n, quantapReadyOutputHostRings);
    n = add(out, n, quantapReadyOutputHostHTTP);
    n = add(out, n, quantapReadyOutputHostLiveMode);
    n = add(out, n, quantapReadyOutputHostRestamp);
    n = add(out, n, quantapReadyOutputHostSampleHunt);
    return n;
}

inline int usb(int32_t* out, int n) {
    n = add(out, n, quantapReadyOutputHostEnsureMedia);
    n = add(out, n, quantapReadyOutputHostRearmHTTP);
    n = add(out, n, quantapReadyOutputHostRequestEgress);
    n = add(out, n, quantapReadyOutputHostSampleMarkGate);
    return n;
}

inline int holdTail(int32_t* out, int n) {
    n = add(out, n, quantapReadyOutputHostHoldPlay);
    n = add(out, n, quantapReadyOutputHostSyncUI);
    n = add(out, n, quantapReadyOutputHostDone);
    return n;
}

inline int formatTail(int32_t* out, int n) {
    n = add(out, n, quantapReadyOutputHostSyncUI);
    n = add(out, n, quantapReadyOutputHostLogFormat);
    n = add(out, n, quantapReadyOutputHostDone);
    return n;
}

} // namespace ReadyOutputSessionPolicyTestsSupport

namespace {
using namespace ReadyOutputSessionPolicyTestsSupport;

int huntTail(int32_t* out, int n) {
    n = add(out, n, quantapReadyOutputHostHoldPlay);
    n = add(out, n, quantapReadyOutputHostSetHoldCause);
    n = add(out, n, quantapReadyOutputHostPhaseReclocking);
    n = add(out, n, quantapReadyOutputHostSyncLive);
    n = add(out, n, quantapReadyOutputHostSyncUI);
    n = add(out, n, quantapReadyOutputHostLogHunt);
    n = add(out, n, quantapReadyOutputHostDone);
    return n;
}

void testNullSessionIsDone() {
    QUANTAP_NATIVE_EXPECT_EQ(pull(nullptr), quantapReadyOutputHostDone);
}

void testUnknownPhaseIsDone() {
    QuantapReadyOutputSession session{};
    session.phase = 99;
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapReadyOutputHostDone);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapReadyOutputHostDone);
}

void testIngestDisabledBeforeAdoptAndDSPOnlyWhenUpsampling() {
    Answers off{};
    int32_t want[48];
    int n = usb(want, prefix(want, 0));
    n = add(want, n, quantapReadyOutputHostSampleLock);
    n = holdTail(want, n);
    expectOps(off, want, n);

    Answers on{};
    on.upsampling = 1;
    n = usb(want, prefix(want, 1));
    n = add(want, n, quantapReadyOutputHostSampleLock);
    n = holdTail(want, n);
    expectOps(on, want, n);
}

void testHuntHoldReturnsBeforeUSB() {
    Answers answers{};
    answers.upsampling = 1;
    answers.huntHolds = 1;
    answers.gateOpen = 1;
    answers.firstMark = 1;
    answers.pipeReady = 1;
    answers.playbackLive = 1;
    answers.openGate = 1;
    int32_t want[48];
    const int n = huntTail(want, prefix(want, 1));
    expectOps(answers, want, n);
}

void testGateFailHoldsWithoutMarkReady() {
    Answers answers{};
    answers.gateOpen = 0;
    answers.firstMark = 1;
    answers.holdsUntilLock = 0;
    int32_t want[48];
    int n = usb(want, prefix(want, 0));
    n = add(want, n, quantapReadyOutputHostSampleLock);
    n = holdTail(want, n);
    expectOps(answers, want, n);

    answers.holdsUntilLock = 1;
    n = usb(want, prefix(want, 0));
    n = add(want, n, quantapReadyOutputHostSampleLock);
    n = add(want, n, quantapReadyOutputHostSetHoldCause);
    n = holdTail(want, n);
    expectOps(answers, want, n);
}

void testPipeRebuildDoesNotBeginReclocking() {
    Answers answers{};
    answers.gateOpen = 1;
    answers.reclockPhaseCode = quantapReclockPipeRebuild;
    answers.uncheckedOk = 1;
    answers.beginOk = 1;
    answers.pipeReady = 1;
    int32_t want[48];
    int n = usb(want, prefix(want, 0));
    n = add(want, n, quantapReadyOutputHostTryMark);
    n = add(want, n, quantapReadyOutputHostReadPhase);
    n = add(want, n, quantapReadyOutputHostTryUnchecked);
    n = add(want, n, quantapReadyOutputHostPhaseReady);
    n = add(want, n, quantapReadyOutputHostSamplePipe);
    n = add(want, n, quantapReadyOutputHostSamplePlayback);
    n = add(want, n, quantapReadyOutputHostSampleOpenGate);
    n = formatTail(want, n);
    expectOps(answers, want, n);

    answers.uncheckedOk = 0;
    n = usb(want, prefix(want, 0));
    n = add(want, n, quantapReadyOutputHostTryMark);
    n = add(want, n, quantapReadyOutputHostReadPhase);
    n = add(want, n, quantapReadyOutputHostTryUnchecked);
    n = holdTail(want, n);
    expectOps(answers, want, n);
}

} // namespace

int runReadyOutputSessionPolicyTestsMore();

QUANTAP_NATIVE_BELT(ReadyOutputSessionPolicyTests) {
    const int start = quantap::native_test::failureCount();
    testNullSessionIsDone();
    testUnknownPhaseIsDone();
    testIngestDisabledBeforeAdoptAndDSPOnlyWhenUpsampling();
    testHuntHoldReturnsBeforeUSB();
    testGateFailHoldsWithoutMarkReady();
    testPipeRebuildDoesNotBeginReclocking();
    if (runReadyOutputSessionPolicyTestsMore() != 0) return 1;
    return quantap::native_test::failureCount() - start;
}

namespace more_section {

namespace {
using namespace ReadyOutputSessionPolicyTestsSupport;

int pipeHoldTail(int32_t* out, int n) {
    n = add(out, n, quantapReadyOutputHostHoldSilent);
    n = add(out, n, quantapReadyOutputHostHoldPlay);
    n = add(out, n, quantapReadyOutputHostClearHold);
    n = add(out, n, quantapReadyOutputHostSyncUI);
    n = add(out, n, quantapReadyOutputHostLogPipeClock);
    n = add(out, n, quantapReadyOutputHostLogPipeHold);
    n = add(out, n, quantapReadyOutputHostDone);
    return n;
}

void testPipeModeNotReadyHoldsSilent() {
    Answers answers{};
    answers.gateOpen = 1;
    answers.firstMark = 1;
    answers.pipeReady = 0;
    answers.playbackLive = 1;
    answers.restored = 1;
    answers.openGate = 1;
    int32_t want[48];
    int n = usb(want, prefix(want, 0));
    n = add(want, n, quantapReadyOutputHostTryMark);
    n = add(want, n, quantapReadyOutputHostPhaseReady);
    n = add(want, n, quantapReadyOutputHostSamplePipe);
    n = pipeHoldTail(want, n);
    expectOps(answers, want, n);
}

void testBeginReclockingThenSecondMark() {
    Answers answers{};
    answers.gateOpen = 1;
    answers.reclockPhaseCode = quantapReclockMatching;
    answers.beginOk = 1;
    answers.secondMark = 1;
    answers.pipeReady = 1;
    answers.openGate = 1;
    int32_t want[48];
    int n = usb(want, prefix(want, 0));
    n = add(want, n, quantapReadyOutputHostTryMark);
    n = add(want, n, quantapReadyOutputHostReadPhase);
    n = add(want, n, quantapReadyOutputHostBeginReclock);
    n = add(want, n, quantapReadyOutputHostTryMark);
    n = add(want, n, quantapReadyOutputHostPhaseReady);
    n = add(want, n, quantapReadyOutputHostSamplePipe);
    n = add(want, n, quantapReadyOutputHostSamplePlayback);
    n = add(want, n, quantapReadyOutputHostSampleOpenGate);
    n = add(want, n, quantapReadyOutputHostAcceptEgress);
    n = add(want, n, quantapReadyOutputHostClearHold);
    n = add(want, n, quantapReadyOutputHostSyncLive);
    n = formatTail(want, n);
    expectOps(answers, want, n);
}

void testAbortedReclockRestoresAndReturns() {
    Answers answers{};
    answers.gateOpen = 1;
    answers.reclockPhaseCode = quantapReclockReclocking;
    answers.beginOk = 0;
    answers.uncheckedOk = 1;
    answers.pipeReady = 1;
    answers.playbackLive = 1;
    int32_t want[48];
    int n = usb(want, prefix(want, 0));
    n = add(want, n, quantapReadyOutputHostTryMark);
    n = add(want, n, quantapReadyOutputHostReadPhase);
    n = add(want, n, quantapReadyOutputHostBeginReclock);
    n = add(want, n, quantapReadyOutputHostTryUnchecked);
    n = add(want, n, quantapReadyOutputHostPhaseReady);
    n = add(want, n, quantapReadyOutputHostSyncLive);
    n = add(want, n, quantapReadyOutputHostRestoreAborted);
    n = add(want, n, quantapReadyOutputHostLogAbort);
    n = add(want, n, quantapReadyOutputHostSyncUI);
    n = add(want, n, quantapReadyOutputHostDone);
    expectOps(answers, want, n);

    answers.beginOk = 1;
    answers.secondMark = 0;
    answers.uncheckedOk = 0;
    n = usb(want, prefix(want, 0));
    n = add(want, n, quantapReadyOutputHostTryMark);
    n = add(want, n, quantapReadyOutputHostReadPhase);
    n = add(want, n, quantapReadyOutputHostBeginReclock);
    n = add(want, n, quantapReadyOutputHostTryMark);
    n = add(want, n, quantapReadyOutputHostTryUnchecked);
    n = holdTail(want, n);
    expectOps(answers, want, n);
}

void testPlaybackRestoreFalseHoldsThenLogs() {
    Answers answers{};
    answers.gateOpen = 1;
    answers.firstMark = 1;
    answers.pipeReady = 1;
    answers.playbackLive = 1;
    answers.restored = 0;
    answers.openGate = 1;
    int32_t want[48];
    int n = usb(want, prefix(want, 0));
    n = add(want, n, quantapReadyOutputHostTryMark);
    n = add(want, n, quantapReadyOutputHostPhaseReady);
    n = add(want, n, quantapReadyOutputHostSamplePipe);
    n = add(want, n, quantapReadyOutputHostSamplePlayback);
    n = add(want, n, quantapReadyOutputHostRestoreSwitch);
    n = add(want, n, quantapReadyOutputHostHoldPlay);
    n = formatTail(want, n);
    expectOps(answers, want, n);
}

void testDoneStaysDone() {
    Answers answers{};
    QuantapReadyOutputSession session{};
    int marks = 0;
    int32_t op = 0;
    for (int i = 0; i < 48; ++i) {
        op = pull(&session);
        if (op == quantapReadyOutputHostDone) break;
        note(&session, op, answers, &marks);
    }
    QUANTAP_NATIVE_EXPECT_EQ(op, quantapReadyOutputHostDone);
    QUANTAP_NATIVE_EXPECT_EQ(pull(&session), quantapReadyOutputHostDone);
}

} // namespace

int runReadyOutputSessionPolicyTestsMore() {
    const int start = quantap::native_test::failureCount();
    testPipeModeNotReadyHoldsSilent();
    testBeginReclockingThenSecondMark();
    testAbortedReclockRestoresAndReturns();
    testPlaybackRestoreFalseHoldsThenLogs();
    testDoneStaysDone();
    return quantap::native_test::failureCount() - start;
}

} // namespace more_section

int runReadyOutputSessionPolicyTestsMore() { return more_section::runReadyOutputSessionPolicyTestsMore(); }
