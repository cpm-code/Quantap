#include "HostHuntPackCallbacks.h"
#include "NativeTestAssert.hpp"
#include "TrackRateNotify.h"
#include <cstdio>
#include <cstring>
#include "GridHuntMixExecutionBridge.h"
#include "NativeTestFixedLog.hpp"
#include "InterpolatorDSP.h"
#include <cmath>
#include <vector>

namespace sub_0 {
namespace {

struct RebuildHost {
    int up = 0;
    int hasIngress = 0;
    int dspLive = 0;
    int phase = quantapTrackRatePhaseHunting;
    double ring = kPCMRate48000;
    QuantapHuntPackFormat buffer{};
    QuantapHuntPackFormat requested{};
    double rates[8] = {};
    int rateCount = 0;
    int rateCursor = 0;
    int stamps = 0;
    int adopts = 0;
    int rebuilds = 0;
    int syncs = 0;
    int logs = 0;
    char log[192] = {};
    char reasons[3][128] = {};
    int reasonCount = 0;
    double stampHz[6] = {};
};

double takeRate(RebuildHost* host, double fallback) {
    if (host->rateCount == 0) {
        return fallback;
    }
    if (host->rateCursor < host->rateCount) {
        return host->rates[host->rateCursor++];
    }
    return host->rates[host->rateCount - 1];
}

void syncPlan(void* ctx) { static_cast<RebuildHost*>(ctx)->syncs += 1; }
int32_t up(void* ctx) { return static_cast<RebuildHost*>(ctx)->up; }
int32_t ingress(void* ctx) { return static_cast<RebuildHost*>(ctx)->hasIngress; }
double ring(void* ctx) {
    auto* host = static_cast<RebuildHost*>(ctx);
    host->ring = takeRate(host, host->ring);
    return host->ring;
}
int32_t live(void* ctx) { return static_cast<RebuildHost*>(ctx)->dspLive; }
int32_t phase(void* ctx) { return static_cast<RebuildHost*>(ctx)->phase; }
void buffer(void* ctx, QuantapHuntPackFormat* out) {
    auto* host = static_cast<RebuildHost*>(ctx);
    if (host->up == 0) {
        host->buffer.sampleRate = takeRate(host, host->buffer.sampleRate);
    }
    *out = host->buffer;
}
void requested(void* ctx, QuantapHuntPackFormat* out) { *out = static_cast<RebuildHost*>(ctx)->requested; }
void native(void*, const QuantapHuntPackFormat* music, QuantapHuntPackFormat* out) {
    *out = *music;
}
void pipe(void*, const QuantapHuntPackFormat* music, QuantapHuntPackFormat* out) {
    *out = *music;
}
void adopt(void* ctx, double) { static_cast<RebuildHost*>(ctx)->adopts += 1; }
void rebuild(void* ctx, const QuantapHuntPackFormat*, const char* reason) {
    auto* host = static_cast<RebuildHost*>(ctx);
    if (host->reasonCount < 3 && reason != nullptr) {
        std::snprintf(host->reasons[host->reasonCount], sizeof host->reasons[host->reasonCount], "%s", reason);
        host->reasonCount += 1;
    }
    host->rebuilds += 1;
}
void stamp(void* ctx, double hz) {
    auto* host = static_cast<RebuildHost*>(ctx);
    if (host->stamps < 6) {
        host->stampHz[host->stamps] = hz;
    }
    host->stamps += 1;
}
void logLine(void* ctx, int32_t, const char* message) {
    auto* host = static_cast<RebuildHost*>(ctx);
    host->logs += 1;
    if (message != nullptr) {
        std::snprintf(host->log, sizeof host->log, "%s", message);
    }
}

void bind(RebuildHost* host) {
    host->buffer.bitDepth = 24;
    host->buffer.channels = 2;
    host->requested.bitDepth = 24;
    host->requested.channels = 2;
    QuantapHostHuntPack table{};
    table.syncTapPackPlan = syncPlan;
    table.upsamplingEnabled = up;
    table.dspIngressPresent = ingress;
    table.dspTapRingHz = ring;
    table.dspLoopLive = live;
    table.gridHuntPhase = phase;
    table.bufferFormat = buffer;
    table.requestedFormat = requested;
    table.nativeFormat = native;
    table.pipeFormat = pipe;
    table.adoptDSPTapClock = adopt;
    table.rebuildDownstream = rebuild;
    table.stampHuntMixPack = stamp;
    table.logMixClock = logLine;
    quantap_host_hunt_pack_register(&table);
}

void run(RebuildHost* host, double candidate, const char* reason, int hasBits, int bits) {
    bind(host);
    QuantapHuntPackRebuildArgs args{};
    args.candidateHz = candidate;
    args.hasBitDepth = hasBits;
    args.bitDepth = bits;
    args.reason = reason;
    quantap_hunt_pack_flow_run(quantapHuntPackFlowRebuild, host, &args);
}

void testSkipDoesNotLog() {
    RebuildHost host;
    host.buffer.sampleRate = kPCMRate48000;
    host.rates[0] = kPCMRate48000;
    host.rates[1] = kPCMRate48000;
    host.rates[2] = kPCMRate48000;
    host.rateCount = 3;
    run(&host, kPCMRate48000, "grid hunt park pack", 0, 0);
    QUANTAP_NATIVE_EXPECT_EQ(host.stamps, 1);
    QUANTAP_NATIVE_EXPECT(host.stampHz[0] == kPCMRate48000);
    QUANTAP_NATIVE_EXPECT_EQ(host.syncs, 2);
    QUANTAP_NATIVE_EXPECT_EQ(host.rebuilds, 0);
    QUANTAP_NATIVE_EXPECT_EQ(host.adopts, 0);
    QUANTAP_NATIVE_EXPECT_EQ(host.logs, 0);
}

void testDSPOffRebuildThenRestamp() {
    RebuildHost host;
    host.rates[0] = kPCMRate44100;
    host.rates[1] = kPCMRate44100;
    host.rates[2] = kPCMRate48000;
    host.rates[3] = kPCMRate44100;
    host.rates[4] = kPCMRate48000;
    host.rateCount = 5;
    run(&host, kPCMRate48000, "grid hunt park pack", 1, 16);
    QUANTAP_NATIVE_EXPECT_EQ(host.rebuilds, 1);
    QUANTAP_NATIVE_EXPECT_EQ(host.adopts, 0);
    QUANTAP_NATIVE_EXPECT_EQ(host.stamps, 3);
    QUANTAP_NATIVE_EXPECT(std::strcmp(host.reasons[0], "grid hunt park pack") == 0);
    QUANTAP_NATIVE_EXPECT(std::strcmp(host.log, "grid-hunt pack rebuilt want=48000 was=44100 now=48000") == 0);
}

void testDSPOnAdoptRebuildAdopt() {
    RebuildHost host;
    host.up = 1;
    host.hasIngress = 1;
    host.dspLive = 0;
    host.buffer.sampleRate = kPCMRate44100;
    host.buffer.bitDepth = 16;
    host.rates[0] = kPCMRate44100;
    host.rates[1] = kPCMRate44100;
    host.rates[2] = kPCMRate44100;
    host.rates[3] = kPCMRate48000;
    host.rateCount = 4;
    run(&host, kPCMRate48000, "step pack", 0, 0);
    QUANTAP_NATIVE_EXPECT_EQ(host.rebuilds, 1);
    QUANTAP_NATIVE_EXPECT_EQ(host.adopts, 2);
    QUANTAP_NATIVE_EXPECT_EQ(host.stamps, 2);
    QUANTAP_NATIVE_EXPECT(std::strcmp(host.reasons[0], "step pack dsp egress") == 0);
    QUANTAP_NATIVE_EXPECT(std::strcmp(host.log, "grid-hunt pack rebuilt want=48000 was=44100 now=48000") == 0);
}

void testDSPOnStampOnlyWhileLocked() {
    RebuildHost host;
    host.up = 1;
    host.hasIngress = 1;
    host.dspLive = 1;
    host.phase = quantapTrackRatePhasePlaying;
    host.buffer.sampleRate = kPCMRate44100;
    host.rates[0] = kPCMRate44100;
    host.rates[1] = kPCMRate44100;
    host.rates[2] = kPCMRate48000;
    host.rateCount = 3;
    run(&host, kPCMRate48000, "park", 0, 0);
    QUANTAP_NATIVE_EXPECT_EQ(host.rebuilds, 0);
    QUANTAP_NATIVE_EXPECT_EQ(host.adopts, 1);
    QUANTAP_NATIVE_EXPECT_EQ(host.stamps, 1);
    QUANTAP_NATIVE_EXPECT(std::strcmp(host.log, "grid-hunt pack rebuilt want=48000 was=44100 now=48000") == 0);
}

void testDSPOnLiveMissStillStampsWhenEgressDiffers() {
    RebuildHost host;
    host.up = 1;
    host.hasIngress = 1;
    host.dspLive = 1;
    host.buffer.bitDepth = 16;
    host.rates[0] = kPCMRate48000;
    host.rates[1] = kPCMRate48000;
    host.rates[2] = kPCMRate48000;
    host.rateCount = 3;
    run(&host, kPCMRate48000, "park", 0, 0);
    QUANTAP_NATIVE_EXPECT_EQ(host.rebuilds, 1);
    QUANTAP_NATIVE_EXPECT_EQ(host.adopts, 0);
    QUANTAP_NATIVE_EXPECT_EQ(host.stamps, 2);
}

void testStillLaggingLog() {
    RebuildHost host;
    host.rates[0] = kPCMRate44100;
    host.rates[1] = kPCMRate44100;
    host.rates[2] = kPCMRate48000;
    host.rates[3] = kPCMRate44100;
    host.rates[4] = kPCMRate44100;
    host.rateCount = 5;
    run(&host, kPCMRate48000, "park", 0, 0);
    QUANTAP_NATIVE_EXPECT(std::strcmp(host.log, "grid-hunt pack still-lagging want=48000 was=44100 now=44100") == 0);
    QUANTAP_NATIVE_EXPECT_EQ(host.stamps, 3);
}

void testBitDepthFallsBack() {
    RebuildHost host;
    host.requested.bitDepth = 32;
    host.buffer.sampleRate = kPCMRate48000;
    host.rates[0] = kPCMRate48000;
    host.rates[1] = kPCMRate48000;
    host.rates[2] = kPCMRate48000;
    host.rateCount = 3;
    run(&host, kPCMRate48000, "park", 1, 32);
    QUANTAP_NATIVE_EXPECT_EQ(host.logs, 0);
    QUANTAP_NATIVE_EXPECT_EQ(host.stamps, 1);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(HuntPackFlowRebuildPolicyTests) {
    testSkipDoesNotLog();
    testDSPOffRebuildThenRestamp();
    testDSPOnAdoptRebuildAdopt();
    testDSPOnStampOnlyWhileLocked();
    testDSPOnLiveMissStillStampsWhenEgressDiffers();
    testStillLaggingLog();
    testBitDepthFallsBack();
    quantap_host_hunt_pack_register(nullptr);
}

} // namespace sub_0

namespace sub_1 {
namespace {

struct RunHost {
    int follows = 1;
    int phase = quantapTrackRatePhaseHunting;
    double candidate = kPCMRate48000;
    double loopback = kPCMRate48000;
    int hasSeed = 0;
    int resolveCalls = 0;
    int forceCold = -1;
    double resolvedHz = kPCMRate44100;
    int resolvedSeeded = 1;
    uint64_t epoch = 7;
    uint64_t epochAfter = 7;
    int epochReads = 0;
    int inFlight = -1;
    int clears = 0;
    int taskCleared = 0;
    quantap::native_test::AmountLineLog<4, 160> mixLog{};
    quantap::native_test::IntTrace<8> trace{};
    int cancelled = 0;
    int minted = 0;
    int clearedPending = 0;
};

/// Jobs queued off-main by earlier tests can reach these callbacks with a
/// null context once the worker drains; route them to a scratch host.
RunHost* hostOf(void* ctx) {
    static RunHost stray{};
    return ctx != nullptr ? static_cast<RunHost*>(ctx) : &stray;
}

void push(RunHost* host, int event) { (void)host->trace.push(event); }

void logLine(void* ctx, int32_t amount, const char* message) {
    RunHost* host = hostOf(ctx);
    (void)host->mixLog.push(amount, message);
}

int32_t follows(void* ctx) { return hostOf(ctx)->follows; }

void cancel(void* ctx) {
    hostOf(ctx)->cancelled = 1;
}

uint64_t mint(void* ctx) {
    hostOf(ctx)->minted = 1;
    return hostOf(ctx)->epoch;
}

uint64_t epoch(void* ctx) {
    RunHost* host = hostOf(ctx);
    host->epochReads += 1;
    return host->epochReads >= 2 ? host->epochAfter : host->epoch;
}

void clearPending(void* ctx) { hostOf(ctx)->clearedPending = 1; }

int32_t hasSeed(void* ctx) { return hostOf(ctx)->hasSeed; }

void resolve(void* ctx, int32_t force, double* hz, int32_t* seeded) {
    RunHost* host = hostOf(ctx);
    host->resolveCalls += 1;
    host->forceCold = force;
    *hz = host->resolvedHz;
    *seeded = host->resolvedSeeded;
}

int32_t phase(void* ctx) { return hostOf(ctx)->phase; }

double candidate(void* ctx) { return hostOf(ctx)->candidate; }

void applyPhase(void* ctx, double hz) { hostOf(ctx)->candidate = hz; }

double loopback(void* ctx) { return hostOf(ctx)->loopback; }

void clearTask(void* ctx) { hostOf(ctx)->taskCleared = 1; }

void setFlight(void* ctx, int32_t on) {
    RunHost* host = hostOf(ctx);
    host->inFlight = on;
    if (on == 0) {
        host->clears += 1;
    }
}

void note(void* ctx) { push(hostOf(ctx), 1); }
int32_t silent(void* ctx) { return hostOf(ctx)->follows; }
void fade(void* ctx) { push(hostOf(ctx), 2); }
void holdSilent(void* ctx) { push(hostOf(ctx), 3); }
void holdDown(void* ctx) { push(hostOf(ctx), 4); }

QuantapHostHuntPack parkTable() {
    QuantapHostHuntPack table{};
    table.logMixClock = logLine;
    table.followsMusic = follows;
    table.cancelCadenceWait = cancel;
    table.mintMixEpoch = mint;
    table.parkEpoch = epoch;
    table.clearPendingLock = clearPending;
    table.hasParkSeedChrome = hasSeed;
    table.resolveParkSeed = resolve;
    table.gridHuntPhase = phase;
    table.gridHuntCandidateHz = candidate;
    table.applyParkPhase = applyPhase;
    table.sessionLoopbackHz = loopback;
    table.clearHuntTask = clearTask;
    table.setParkJobInFlight = setFlight;
    table.noteMixHuntHold = note;
    table.digitallySilent = silent;
    table.muteFadeThenWipe = fade;
    table.holdSilentOnEngine = holdSilent;
    table.holdDownstream = holdDown;
    return table;
}

void bind(RunHost*) {
    QuantapHostHuntPack table = parkTable();
    quantap_host_hunt_pack_register(&table);
}

void testUnregistered() {
    quantap_host_hunt_pack_register(nullptr);
    RunHost host;
    QuantapHuntPackParkArgs args{};
    quantap_hunt_pack_flow_run(quantapHuntPackFlowPark, &host, &args);
    QUANTAP_NATIVE_EXPECT_EQ(host.inFlight, -1);
    QUANTAP_NATIVE_EXPECT_EQ(host.mixLog.lines.count, 0);
}

void testSkipPicker() {
    RunHost host;
    host.follows = 0;
    bind(&host);
    QuantapHuntPackParkArgs args{};
    quantap_hunt_pack_flow_run(quantapHuntPackFlowPark, &host, &args);
    QUANTAP_NATIVE_EXPECT_EQ(host.inFlight, 0);
    QUANTAP_NATIVE_EXPECT_EQ(host.clears, 1);
    QUANTAP_NATIVE_EXPECT_EQ(host.minted, 0);
    QUANTAP_NATIVE_EXPECT_EQ(host.mixLog.lines.count, 1);
    QUANTAP_NATIVE_EXPECT_EQ(host.mixLog.amountAt(0), 0);
    QUANTAP_NATIVE_EXPECT(host.mixLog.lines.containsExact("grid-hunt park skipped — mix picker override"));
}

void testPreselectedDedupe() {
    RunHost host;
    host.hasSeed = 1;
    host.loopback = kPCMRate48000;
    host.candidate = kPCMRate48000;
    host.phase = quantapTrackRatePhaseHunting;
    bind(&host);
    QuantapHuntPackParkArgs args{};
    args.preselectedHz = kPCMRate48000;
    args.hasPreselected = 1;
    quantap_hunt_pack_flow_run(quantapHuntPackFlowPark, &host, &args);
    QUANTAP_NATIVE_EXPECT_EQ(host.resolveCalls, 0);
    QUANTAP_NATIVE_EXPECT_EQ(host.cancelled, 1);
    QUANTAP_NATIVE_EXPECT_EQ(host.minted, 1);
    QUANTAP_NATIVE_EXPECT_EQ(host.clearedPending, 1);
    QUANTAP_NATIVE_EXPECT_EQ(host.taskCleared, 1);
    QUANTAP_NATIVE_EXPECT(
        host.mixLog.lines.containsExact("grid-hunt park 48000 Hz deduped (mix already at candidate)"));
}

void testResolveAndAbort() {
    RunHost host;
    host.loopback = kPCMRate44100;
    bind(&host);
    QuantapHuntPackParkArgs args{};
    args.forceColdStart = 1;
    args.preselectedHz = 1000;
    args.hasPreselected = 1;
    quantap_hunt_pack_flow_run(quantapHuntPackFlowPark, &host, &args);
    QUANTAP_NATIVE_EXPECT_EQ(host.resolveCalls, 1);
    QUANTAP_NATIVE_EXPECT_EQ(host.forceCold, 1);
    QUANTAP_NATIVE_EXPECT_EQ(host.taskCleared, 1);
    QUANTAP_NATIVE_EXPECT(host.mixLog.lines.containsExact("grid-hunt park 44100 Hz (db seed)"));
}

void testEpochMoved() {
    RunHost host;
    host.epochAfter = 8;
    host.loopback = kPCMRate44100;
    host.resolvedSeeded = 0;
    bind(&host);
    QuantapHuntPackParkArgs args{};
    quantap_hunt_pack_flow_run(quantapHuntPackFlowPark, &host, &args);
    QUANTAP_NATIVE_EXPECT_EQ(host.taskCleared, 0);
    QUANTAP_NATIVE_EXPECT(host.mixLog.lines.containsExact("grid-hunt park 44100 Hz"));
    QUANTAP_NATIVE_EXPECT_EQ(host.mixLog.lines.count, 1);
}

void testArmOrder() {
    RunHost loud;
    loud.follows = 0;
    bind(&loud);
    quantap_hunt_pack_flow_run(quantapHuntPackFlowArmMute, &loud, nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(loud.trace.count, 3);
    QUANTAP_NATIVE_EXPECT_EQ(loud.trace[0], 1);
    QUANTAP_NATIVE_EXPECT_EQ(loud.trace[1], 2);
    QUANTAP_NATIVE_EXPECT_EQ(loud.trace[2], 4);
    RunHost quiet;
    quiet.follows = 1;
    bind(&quiet);
    quantap_hunt_pack_flow_run(quantapHuntPackFlowArmMute, &quiet, nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(quiet.trace[0], 1);
    QUANTAP_NATIVE_EXPECT_EQ(quiet.trace[1], 3);
    QUANTAP_NATIVE_EXPECT_EQ(quiet.trace[2], 4);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(HuntPackFlowRunPolicyTests) {
    testUnregistered();
    testSkipPicker();
    testPreselectedDedupe();
    testResolveAndAbort();
    testEpochMoved();
    testArmOrder();
    quantap_host_hunt_pack_register(nullptr);
}

} // namespace sub_1

namespace sub_2 {
namespace {

constexpr int kTaps = 32;
constexpr int kBlock = 32;

void fillTone(std::vector<double>& x) {
    for (size_t i = 0; i < x.size(); ++i) {
        x[i] = 0.4 * std::sin(0.07 * (double)i) + 0.15 * std::cos(0.23 * (double)i);
    }
}

std::vector<double> hannSincKernel(int taps, int L) {
    std::vector<double> kernel((size_t)taps, 0.0);
    for (int k = 0; k < taps; ++k) {
        const double x = (double)k - 0.5 * (double)(taps - 1);
        const double w = 0.5 * (1.0 - std::cos(2.0 * M_PI * (double)k / (double)(taps - 1)));
        const double s = std::fabs(x) < 1e-12 ? 1.0 : std::sin(M_PI * x / (double)L) / (M_PI * x / (double)L);
        kernel[(size_t)k] = s * w;
    }
    return kernel;
}

void testUnpartitionedL1ProcessIsBitIdenticalAcrossInstances() {
    auto kernel = hannSincKernel(kTaps, 1);
    std::vector<double> xin((size_t)kBlock);
    fillTone(xin);
    QuantapInterpolator* a = quantap_interpolator_create(kTaps, kBlock, 1);
    QuantapInterpolator* b = quantap_interpolator_create(kTaps, kBlock, 1);
    QUANTAP_NATIVE_EXPECT(a != nullptr);
    QUANTAP_NATIVE_EXPECT(b != nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_interpolator_load_kernel(a, kernel.data(), kTaps), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_interpolator_load_kernel(b, kernel.data(), kTaps), 1);
    std::vector<double> outA((size_t)kBlock, 0.0);
    std::vector<double> outB((size_t)kBlock, 0.0);
    quantap_interpolator_process(a, xin.data(), outA.data());
    quantap_interpolator_process(b, xin.data(), outB.data());
    QUANTAP_NATIVE_EXPECT(std::memcmp(outA.data(), outB.data(), outA.size() * sizeof(double)) == 0);
    bool any = false;
    for (double v : outA) {
        QUANTAP_NATIVE_EXPECT(std::isfinite(v));
        if (v != 0.0) any = true;
    }
    QUANTAP_NATIVE_EXPECT(any);
    quantap_interpolator_destroy(a);
    quantap_interpolator_destroy(b);
}

void testUnpartitionedL1ProcessDualMatchesProcess() {
    auto kernel = hannSincKernel(kTaps, 1);
    std::vector<double> xin((size_t)kBlock);
    fillTone(xin);
    QuantapInterpolator* dsp = quantap_interpolator_create(kTaps, kBlock, 1);
    QUANTAP_NATIVE_EXPECT(dsp != nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_interpolator_load_kernel(dsp, kernel.data(), kTaps), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_interpolator_load_second_kernel(dsp, kernel.data(), kTaps), 1);
    std::vector<double> mono((size_t)kBlock, 0.0);
    quantap_interpolator_process(dsp, xin.data(), mono.data());
    quantap_interpolator_reset(dsp);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_interpolator_load_kernel(dsp, kernel.data(), kTaps), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_interpolator_load_second_kernel(dsp, kernel.data(), kTaps), 1);
    std::vector<double> outA((size_t)kBlock, 0.0);
    std::vector<double> outB((size_t)kBlock, 0.0);
    quantap_interpolator_process_dual(dsp, xin.data(), outA.data(), outB.data());
    QUANTAP_NATIVE_EXPECT(std::memcmp(mono.data(), outA.data(), mono.size() * sizeof(double)) == 0);
    QUANTAP_NATIVE_EXPECT(std::memcmp(outA.data(), outB.data(), outA.size() * sizeof(double)) == 0);
    quantap_interpolator_destroy(dsp);
}

} // namespace

QUANTAP_NATIVE_TEST(InterpolatorWriteThroughPolicyTests) {
    testUnpartitionedL1ProcessIsBitIdenticalAcrossInstances();
    testUnpartitionedL1ProcessDualMatchesProcess();
    return 0;
}

} // namespace sub_2
