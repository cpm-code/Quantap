#include "HostHuntPackCallbacks.h"

#include "AudioDeadlinePolicy.h"
#include "NativeTestAssert.hpp"
#include "NativeTestFixedLog.hpp"

#include <cmath>
#include <cstring>

namespace {

void testShouldAdopt() {
    struct Row {
        int a;
        int b;
        int want;
    };
    static const Row kRows[] = {{1, 1, 0}, {1, 0, 1}, {0, 1, 1}, {0, 0, 1}};
    for (const auto& row : kRows) {
        QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_pack_should_adopt_dsp(row.a, row.b), row.want);
    }
}

void testSensor() {
    const double minR = quantap_pcm_min_rate();
    QUANTAP_NATIVE_EXPECT(quantap_hunt_pack_sensor_hz(1, 1, kPCMRate96000, kPCMRate44100, kPCMRate48000) == kPCMRate96000);
    QUANTAP_NATIVE_EXPECT(quantap_hunt_pack_sensor_hz(1, 1, minR - 1.0, kPCMRate44100, kPCMRate48000) == kPCMRate44100);
    QUANTAP_NATIVE_EXPECT(quantap_hunt_pack_sensor_hz(1, 0, kPCMRate96000, kPCMRate44100, kPCMRate48000) == kPCMRate44100);
    QUANTAP_NATIVE_EXPECT(quantap_hunt_pack_sensor_hz(0, 1, kPCMRate96000, kPCMRate48000, kPCMRate44100) == kPCMRate48000);
    QUANTAP_NATIVE_EXPECT(quantap_hunt_pack_sensor_hz(0, 0, 0.0, 0.0, 192000.0) == 192000.0);
    QUANTAP_NATIVE_EXPECT(std::isnan(quantap_hunt_pack_sensor_hz(0, 0, 0.0, 0.0, NAN)));
}

void testAcceptNative() {
    double out = -1.0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_pack_accept_native_hz(kPCMRate48000, 0, 0.0, 0.0, &out), 1);
    QUANTAP_NATIVE_EXPECT(out == kPCMRate48000);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_pack_accept_native_hz(0.0, 0, 0.0, 0.0, &out), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_pack_accept_native_hz(0.0, 0, 0.0, kPCMRate48000, &out), 1);
    QUANTAP_NATIVE_EXPECT(out == 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_pack_accept_native_hz(48000.4, 1, kPCMRate48000, 0.0, &out), 1);
    QUANTAP_NATIVE_EXPECT(out == kPCMRate48000);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_pack_accept_native_hz(kPCMRate44100, 1, kPCMRate48000, 0.0, &out), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_pack_accept_native_hz(kPCMRate44100, 1, 1000.0, 0.0, &out), 1);
    QUANTAP_NATIVE_EXPECT(out == kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_pack_accept_native_hz(kPCMRate48000, 0, 0.0, kPCMRate48000, &out), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_pack_accept_native_hz(NAN, 0, 0.0, kPCMRate48000, &out), 1);
    QUANTAP_NATIVE_EXPECT(out == 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_pack_accept_native_hz(kPCMRate48000, 0, 0.0, 0.0, nullptr), 1);
}

void testRefreshDue() {
    double want = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_pack_refresh_due(0.0, 0.0, 0.0, 0, 0, 80, &want), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_pack_refresh_due(kPCMRate48000, 0.0, kPCMRate48000, 100, 0, 80, &want), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_pack_refresh_due(kPCMRate48000, kPCMRate44100, kPCMRate44100, 100, 0, 80, &want), 1);
    QUANTAP_NATIVE_EXPECT(want == kPCMRate48000);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_pack_refresh_due(0.0, 96000.0, 0.0, 100, 0, 80, &want), 1);
    QUANTAP_NATIVE_EXPECT(want == 96000.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_pack_refresh_due(kPCMRate48000, 0.0, 0.0, 150, 100, 80, &want), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_pack_refresh_due(kPCMRate48000, 0.0, 0.0, 180, 100, 80, &want), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_pack_refresh_due(kPCMRate48000, 0.0, 0.0, 100, 90, 0, &want), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_pack_refresh_due(NAN, kPCMRate44100, 0.0, 0, 0, 0, &want), 1);
    QUANTAP_NATIVE_EXPECT(want == kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_pack_music_refresh_due(0, 0, 250), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_pack_music_refresh_due(100, 100, 250), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_pack_music_refresh_due(350, 100, 250), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_pack_music_refresh_due(100, 90, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hunt_pack_music_refresh_due(1, 50, 250), 1);
}

void testStampPlan() {
    QuantapHuntPackStampPlan plan{};
    quantap_hunt_pack_stamp_plan(1000.0, 0, 0, 16, 0, 16, 2, 0, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.proceed, 0);
    quantap_hunt_pack_stamp_plan(NAN, kPCMRate48000, kPCMRate48000, 16, kPCMRate48000, 16, 2, 1, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.proceed, 0);
    quantap_hunt_pack_stamp_plan(48000.4, kPCMRate44100, kPCMRate44100, 16, kPCMRate44100, 24, 6, 1, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.proceed, 1);
    QUANTAP_NATIVE_EXPECT(plan.want == kPCMRate48000);
    QUANTAP_NATIVE_EXPECT_EQ(plan.setLoopback, 1);
    QUANTAP_NATIVE_EXPECT_EQ(plan.setRequested, 1);
    QUANTAP_NATIVE_EXPECT_EQ(plan.dspIngress, 1);
    QUANTAP_NATIVE_EXPECT_EQ(plan.ensureNoop, 0);
    QUANTAP_NATIVE_EXPECT_EQ(plan.resetBuffer, 0);
    quantap_hunt_pack_stamp_plan(kPCMRate48000, kPCMRate48000, kPCMRate48000, 16, kPCMRate48000, 16, 2, 0, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.setLoopback, 0);
    QUANTAP_NATIVE_EXPECT_EQ(plan.setRequested, 0);
    QUANTAP_NATIVE_EXPECT_EQ(plan.dspIngress, 0);
    QUANTAP_NATIVE_EXPECT_EQ(plan.ensureNoop, 1);
    QUANTAP_NATIVE_EXPECT_EQ(plan.resetBuffer, 0);
    quantap_hunt_pack_stamp_plan(kPCMRate96000, kPCMRate48000, kPCMRate48000, 16, kPCMRate48000, 24, 1, 0, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.resetBuffer, 1);
    QUANTAP_NATIVE_EXPECT_EQ(plan.bufferBits, 16);
    QUANTAP_NATIVE_EXPECT_EQ(plan.bufferChannels, 2);
    quantap_hunt_pack_stamp_plan(kPCMRate96000, kPCMRate48000, kPCMRate48000, 32, kPCMRate48000, 24, 6, 0, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.bufferBits, 24);
    QUANTAP_NATIVE_EXPECT_EQ(plan.bufferChannels, 6);
    quantap_hunt_pack_stamp_plan(kPCMRate96000, kPCMRate48000, kPCMRate48000, 32, kPCMRate48000, 32, 2, 0, &plan);
    QUANTAP_NATIVE_EXPECT_EQ(plan.bufferBits, 24);
    quantap_hunt_pack_stamp_plan(kPCMRate48000, 0, 0, 16, 0, 16, 2, 0, nullptr);
}

struct StampHost {
    double loopback = kPCMRate44100;
    QuantapHuntPackFormat requested{};
    QuantapHuntPackFormat buffer{};
    int up = 0;
    quantap::native_test::StepTrace<6> order{};
    int bits = 0;
    int channels = 0;
};

void stampStep(StampHost* host, int step) { host->order.note(step); }

double stampLoop(void* ctx) { return static_cast<StampHost*>(ctx)->loopback; }
void stampSetLoop(void* ctx, double) { stampStep(static_cast<StampHost*>(ctx), 1); }
void stampSetReq(void* ctx, double) { stampStep(static_cast<StampHost*>(ctx), 2); }
void stampDSP(void* ctx, double) { stampStep(static_cast<StampHost*>(ctx), 3); }
void stampReset(void* ctx, double, int32_t bits, int32_t channels) {
    auto* host = static_cast<StampHost*>(ctx);
    host->bits = bits;
    host->channels = channels;
    stampStep(host, 4);
}
void stampNoop(void* ctx, double) { stampStep(static_cast<StampHost*>(ctx), 5); }
void stampSync(void* ctx) { stampStep(static_cast<StampHost*>(ctx), 6); }
int32_t stampUp(void* ctx) { return static_cast<StampHost*>(ctx)->up; }
void stampRequested(void* ctx, QuantapHuntPackFormat* out) { *out = static_cast<StampHost*>(ctx)->requested; }
void stampBuffer(void* ctx, QuantapHuntPackFormat* out) { *out = static_cast<StampHost*>(ctx)->buffer; }

void bindStamp() {
    QuantapHostHuntPack table{};
    table.engineLoopbackHz = stampLoop;
    table.setEngineLoopbackHz = stampSetLoop;
    table.setRequestedFormat = stampSetReq;
    table.stampDSPIngress = stampDSP;
    table.resetMixBuffer = stampReset;
    table.ensureNoopIngress = stampNoop;
    table.syncTapPackPlan = stampSync;
    table.upsamplingEnabled = stampUp;
    table.requestedFormat = stampRequested;
    table.bufferFormat = stampBuffer;
    quantap_host_hunt_pack_register(&table);
}

void testStampOrder() {
    bindStamp();
    StampHost dsp;
    dsp.up = 1;
    dsp.requested.sampleRate = kPCMRate44100;
    dsp.requested.bitDepth = 24;
    QuantapHuntPackStampArgs args{};
    args.hz = 96000;
    quantap_hunt_pack_flow_run(quantapHuntPackFlowStamp, &dsp, &args);
    QUANTAP_NATIVE_EXPECT_EQ(dsp.order.count, 4);
    QUANTAP_NATIVE_EXPECT_EQ(dsp.order.steps[0], 1);
    QUANTAP_NATIVE_EXPECT_EQ(dsp.order.steps[1], 2);
    QUANTAP_NATIVE_EXPECT_EQ(dsp.order.steps[2], 3);
    QUANTAP_NATIVE_EXPECT_EQ(dsp.order.steps[3], 6);
    StampHost mix;
    mix.buffer.sampleRate = kPCMRate44100;
    mix.buffer.bitDepth = 32;
    mix.buffer.channels = 1;
    mix.requested.bitDepth = 32;
    args.hz = kPCMRate48000;
    quantap_hunt_pack_flow_run(quantapHuntPackFlowStamp, &mix, &args);
    QUANTAP_NATIVE_EXPECT_EQ(mix.order.steps[2], 4);
    QUANTAP_NATIVE_EXPECT_EQ(mix.order.steps[3], 5);
    QUANTAP_NATIVE_EXPECT_EQ(mix.order.steps[4], 6);
    QUANTAP_NATIVE_EXPECT_EQ(mix.bits, 24);
    QUANTAP_NATIVE_EXPECT_EQ(mix.channels, 2);
    args.hz = 1000;
    StampHost low;
    quantap_hunt_pack_flow_run(quantapHuntPackFlowStamp, &low, &args);
    QUANTAP_NATIVE_EXPECT_EQ(low.order.count, 0);
}

struct RefreshHost {
    double cached = 0;
    uint64_t now = 1000;
    uint64_t lastTap = 0;
    uint64_t lastMusic = 0;
    int taps = 0;
    int music = 0;
    double want = 0;
    int stores = 0;
    double stored = -1;
};

double refreshLoop(void*) { return kPCMRate44100; }
double refreshCached(void* ctx) { return static_cast<RefreshHost*>(ctx)->cached; }
uint64_t refreshNow(void* ctx) { return static_cast<RefreshHost*>(ctx)->now; }
uint64_t refreshLastTap(void* ctx) { return static_cast<RefreshHost*>(ctx)->lastTap; }
void refreshSetTap(void* ctx, uint64_t ns) { static_cast<RefreshHost*>(ctx)->lastTap = ns; }
uint64_t refreshLastMusic(void* ctx) { return static_cast<RefreshHost*>(ctx)->lastMusic; }
void refreshSetMusic(void* ctx, uint64_t ns) { static_cast<RefreshHost*>(ctx)->lastMusic = ns; }
void refreshProbe(void* ctx, double want) {
    auto* host = static_cast<RefreshHost*>(ctx);
    host->taps += 1;
    host->want = want;
}
void refreshMusic(void* ctx) { static_cast<RefreshHost*>(ctx)->music += 1; }
void refreshStore(void* ctx, double hz) {
    auto* host = static_cast<RefreshHost*>(ctx);
    host->stores += 1;
    host->stored = hz;
    host->cached = hz;
}

void bindRefresh() {
    QuantapHostHuntPack table{};
    table.engineLoopbackHz = refreshLoop;
    table.tapHuntNativeHz = refreshCached;
    table.nowNs = refreshNow;
    table.lastTapRefreshNs = refreshLastTap;
    table.setLastTapRefreshNs = refreshSetTap;
    table.lastMusicRefreshNs = refreshLastMusic;
    table.setLastMusicRefreshNs = refreshSetMusic;
    table.scheduleTapProbe = refreshProbe;
    table.scheduleMusicProbe = refreshMusic;
    table.storeTapHuntNativeHz = refreshStore;
    quantap_host_hunt_pack_register(&table);
}

void testRefreshAndNative() {
    bindRefresh();
    RefreshHost host;
    QuantapHuntPackRefreshTapArgs tap{};
    tap.candidateHz = kPCMRate48000;
    tap.minIntervalNs = 80;
    quantap_hunt_pack_flow_run(quantapHuntPackFlowRefreshTap, &host, &tap);
    QUANTAP_NATIVE_EXPECT_EQ(host.taps, 1);
    QUANTAP_NATIVE_EXPECT(host.want == kPCMRate48000);
    QUANTAP_NATIVE_EXPECT(host.lastTap == 1000);
    quantap_hunt_pack_flow_run(quantapHuntPackFlowRefreshTap, &host, &tap);
    QUANTAP_NATIVE_EXPECT_EQ(host.taps, 1);
    host.cached = kPCMRate48000;
    host.now = 5000;
    quantap_hunt_pack_flow_run(quantapHuntPackFlowRefreshTap, &host, &tap);
    QUANTAP_NATIVE_EXPECT_EQ(host.taps, 1);
    QuantapHuntPackRefreshMusicArgs music{};
    music.minIntervalNs = 250;
    quantap_hunt_pack_flow_run(quantapHuntPackFlowRefreshMusic, &host, &music);
    QUANTAP_NATIVE_EXPECT_EQ(host.music, 1);
    quantap_hunt_pack_flow_run(quantapHuntPackFlowRefreshMusic, &host, &music);
    QUANTAP_NATIVE_EXPECT_EQ(host.music, 1);
    QuantapHuntPackNativeArgs native{};
    native.hz = kPCMRate44100;
    native.candidateHz = kPCMRate48000;
    native.hasCandidate = 1;
    quantap_hunt_pack_flow_run(quantapHuntPackFlowApplyNative, &host, &native);
    QUANTAP_NATIVE_EXPECT_EQ(host.stores, 0);
    native.hz = 48000.2;
    quantap_hunt_pack_flow_run(quantapHuntPackFlowApplyNative, &host, &native);
    QUANTAP_NATIVE_EXPECT_EQ(host.stores, 0);
    host.cached = 0;
    quantap_hunt_pack_flow_run(quantapHuntPackFlowApplyNative, &host, &native);
    QUANTAP_NATIVE_EXPECT_EQ(host.stores, 1);
    QUANTAP_NATIVE_EXPECT(host.stored == kPCMRate48000);
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(HuntPackFlowPolicyMicroTests) {
    testShouldAdopt();
    testSensor();
    testAcceptNative();
    testRefreshDue();
    testStampPlan();
    testStampOrder();
    testRefreshAndNative();
}
