#include "QuantapRTLog.h"
#include "QuantapRTLogDrainBridge.h"
#include "PolicyTablesSourceToSink.h"
#include "SilenceKindBridge.h"

#include "NativeTestAssert.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

namespace {

std::string milliText(const char* bytes, int cap) {
    const int end = (int)::strnlen(bytes, (size_t)cap);
    return std::string(bytes, bytes + end);
}

void testRoundHzAndFmtMilli() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_round_hz(44100.4), kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_round_hz(44100.5), 44101);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_round_hz(NAN), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_round_hz(INFINITY), 0);
    char milli[24] = {};
    QUANTAP_NATIVE_EXPECT(quantap_fmt_milli(milli, 24, 1.2344) > 0);
    QUANTAP_NATIVE_EXPECT(milliText(milli, 24) == "1.234");
    QUANTAP_NATIVE_EXPECT(quantap_fmt_milli(milli, 24, -0.0006) > 0);
    QUANTAP_NATIVE_EXPECT(milliText(milli, 24) == "-0.001");
    QUANTAP_NATIVE_EXPECT(quantap_fmt_milli(milli, 24, NAN) > 0);
    QUANTAP_NATIVE_EXPECT(milliText(milli, 24) == "0.000");
}

void noopHealth(void*, const char*) {}
void noopDSP(void*, const char*) {}
void noopProbe(void*, const QuantapRTLogRecord*) {}

void testIntervalAndLabel() {
    QUANTAP_NATIVE_EXPECT(quantap_rt_log_drain_interval_ms() == 20);
    QUANTAP_NATIVE_EXPECT(
        std::strcmp(quantap_rt_log_drain_queue_label(), "com.quantap.tap-probe-log") == 0);
}

void testNullSafe() {
    quantap_rt_log_drain_bridge_destroy(nullptr);
    quantap_rt_log_drain_bridge_set_health(nullptr, noopHealth, nullptr);
    quantap_rt_log_drain_bridge_set_dsp(nullptr, noopDSP, nullptr);
    quantap_rt_log_drain_bridge_set_probe(nullptr, noopProbe, nullptr);
    quantap_rt_log_drain_bridge_once(nullptr);
    quantap_rt_log_drain_bridge_start(nullptr, dispatch_get_main_queue());
    quantap_rt_log_drain_bridge_stop(nullptr);
}

void testDrainOnceHealthCallback() {
    quantap_rt_log_reset_for_tests();
    QuantapRTLogDrainBridge* bridge = quantap_rt_log_drain_bridge_create();
    QUANTAP_NATIVE_EXPECT(bridge != nullptr);

    struct Ctx {
        int healthCalls = 0;
        char last[512]{};
    } ctx{};

    auto healthFn = +[](void* raw, const char* line) {
        auto* c = static_cast<Ctx*>(raw);
        if (c == nullptr || line == nullptr) {
            return;
        }
        c->healthCalls += 1;
        std::strncpy(c->last, line, sizeof(c->last) - 1);
        c->last[sizeof(c->last) - 1] = '\0';
    };

    quantap_rt_log_drain_bridge_set_health(bridge, healthFn, &ctx);

    QuantapRTLogRecord rec = quantap_rt_log_record_zero();
    rec.amount = quantapLogAmountQuiet;
    rec.kind = quantapRTLogKindHealthOverload;
    rec.flags = quantapRTLogFlagIsTap;
    rec.i0 = 2;
    rec.i1 = 1;
    QUANTAP_NATIVE_EXPECT(quantap_rt_log_push(&rec) == quantapRTLogPushEnqueued);

    quantap_rt_log_drain_bridge_once(bridge);
    QUANTAP_NATIVE_EXPECT(ctx.healthCalls == 1);
    QUANTAP_NATIVE_EXPECT(std::strstr(ctx.last, "Source 2") != nullptr);
    QUANTAP_NATIVE_EXPECT(std::strstr(ctx.last, "DAC 1") != nullptr);

    QuantapRTLogRecord leftover = quantap_rt_log_record_zero();
    QUANTAP_NATIVE_EXPECT(!quantap_rt_log_pop(&leftover));

    quantap_rt_log_drain_bridge_destroy(bridge);
}

// Worst-case play-health args, in QUANTAP_SOURCESINK_PLAY_HEALTH_FMT order.
#define QUANTAP_TEST_PLAY_HEALTH_WORST_ARGS                                                      \
    2, 16896, 16384, 512, 512, 21264, 999999999LL, 705636.0, 705636.0, 705600.0, 8, 999999ULL,   \
        99999999ULL, 0ULL, 0ULL, 999999ULL, 0ULL, 1, 22253568ULL, static_cast<size_t>(99999999), \
        static_cast<size_t>(99999999), 16384, 0, 0.1577, 0.0182, 5, 2, 1, 1, 4, 999999ULL,       \
        999999ULL, 999999ULL, 999999ULL, 999999ULL, 99999999ULL, 99999999ULL

void testPlayHealthLineFitsRTLogText() {
    // The production format, deferred and rendered the way the RT log does it.
    char want[1024];
    const int n = std::snprintf(want, sizeof(want), QUANTAP_SOURCESINK_PLAY_HEALTH_FMT, QUANTAP_TEST_PLAY_HEALTH_WORST_ARGS);
    QUANTAP_NATIVE_EXPECT(std::strncmp(want, "play health ", 12) == 0);
    QUANTAP_NATIVE_EXPECT(n > 192);
    QUANTAP_NATIVE_EXPECT(static_cast<size_t>(n) + 1u <= sizeof(((QuantapRTLogRecord*)nullptr)->text));

    QuantapRTLogRecord rec = quantap_rt_log_record_zero();
    quantap_rt_log_defer(&rec, QUANTAP_SOURCESINK_PLAY_HEALTH_FMT, QUANTAP_TEST_PLAY_HEALTH_WORST_ARGS);
    quantap_rt_log_render_deferred(&rec);
    QUANTAP_NATIVE_EXPECT(std::strcmp(rec.text, want) == 0);
    QUANTAP_NATIVE_EXPECT(std::strstr(rec.text, "skip=5 hop=2") != nullptr);
    QUANTAP_NATIVE_EXPECT(std::strstr(rec.text, " cont=4 cb+999999 tdrop+999999 stale+999999 rstReq+999999 ioff+999999 inW+99999999 inX+99999999") != nullptr);
}

// A mid-play why-change, a silence change, and play-health share the play prefix
// and the skip=/hop= and dac why=/lead=/want=/got=/under= field names, and each still fits the cap.
void testPlayHealthSkipHopTrailIsConsistent() {
    char health[1024];
    char why[256];
    char silence[256];
    const int hn = std::snprintf(
        health, sizeof(health), QUANTAP_SOURCESINK_PLAY_HEALTH_FMT, QUANTAP_TEST_PLAY_HEALTH_WORST_ARGS);
    const int wn = std::snprintf(why, sizeof(why), QUANTAP_SOURCESINK_PLAY_DAC_WHY_FMT, 2, 1, 1, 0, 1, 16384, 512, 512, 3);
    const int sn = std::snprintf(
        silence,
        sizeof(silence),
        QUANTAP_SOURCESINK_PLAY_SILENCE_FMT,
        quantap_silence_kind_label(quantapSilenceKindLost),
        quantap_silence_sub_label(quantapSilenceSubSource),
        5,
        2,
        0,
        0,
        3,
        1,
        2,
        1.0);
    QUANTAP_NATIVE_EXPECT(hn > 0 && wn > 0 && sn > 0);
    QUANTAP_NATIVE_EXPECT(std::strncmp(health, "play ", 5) == 0);
    QUANTAP_NATIVE_EXPECT(std::strncmp(why, "play ", 5) == 0);
    QUANTAP_NATIVE_EXPECT(std::strncmp(silence, "play ", 5) == 0);
    QUANTAP_NATIVE_EXPECT(std::strstr(health, "dac why=2") != nullptr);
    QUANTAP_NATIVE_EXPECT(std::strstr(why, "dac why=2") != nullptr);
    QUANTAP_NATIVE_EXPECT(std::strstr(health, " lead=16384") != nullptr);
    QUANTAP_NATIVE_EXPECT(std::strstr(why, " lead=16384") != nullptr);
    QUANTAP_NATIVE_EXPECT(std::strstr(health, " want=512") != nullptr);
    QUANTAP_NATIVE_EXPECT(std::strstr(why, " want=512") != nullptr);
    QUANTAP_NATIVE_EXPECT(std::strstr(health, " got=512") != nullptr);
    QUANTAP_NATIVE_EXPECT(std::strstr(why, " got=512") != nullptr);
    QUANTAP_NATIVE_EXPECT(std::strstr(health, "skip=5 hop=2") != nullptr);
    QUANTAP_NATIVE_EXPECT(std::strstr(silence, "kind=5-lost sub=1-source") != nullptr);
    QUANTAP_NATIVE_EXPECT(std::strstr(silence, "skip=5 hop=2") != nullptr);
    QUANTAP_NATIVE_EXPECT(std::strstr(health, " under=21264") != nullptr);
    QUANTAP_NATIVE_EXPECT(std::strstr(why, " under=3") != nullptr);

    QuantapRTLogRecord rec = quantap_rt_log_record_zero();
    quantap_rt_log_defer(
        &rec,
        QUANTAP_SOURCESINK_PLAY_SILENCE_FMT,
        quantap_silence_kind_label(quantapSilenceKindLost),
        quantap_silence_sub_label(quantapSilenceSubSource),
        5,
        2,
        0,
        0,
        3,
        1,
        2,
        1.0);
    quantap_rt_log_render_deferred(&rec);
    QUANTAP_NATIVE_EXPECT(std::strcmp(rec.text, silence) == 0);
    QUANTAP_NATIVE_EXPECT(static_cast<size_t>(hn) + 1u <= sizeof(rec.text));
    QUANTAP_NATIVE_EXPECT(static_cast<size_t>(wn) + 1u <= sizeof(rec.text));
    QUANTAP_NATIVE_EXPECT(static_cast<size_t>(sn) + 1u <= sizeof(rec.text));
}

#undef QUANTAP_TEST_PLAY_HEALTH_WORST_ARGS

void testDeferredStringOutlivesTheCallerBuffer() {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "gridHunt");
    QuantapRTLogRecord rec = quantap_rt_log_record_zero();
    quantap_rt_log_defer(&rec, "mix-clock stamp %d Hz mix=%d (%s)", kPCMIntRate48000, kPCMIntRate48000, buf);
    std::memset(buf, 'X', sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = '\0';
    quantap_rt_log_render_deferred(&rec);
    QUANTAP_NATIVE_EXPECT(std::strcmp(rec.text, "mix-clock stamp 48000 Hz mix=48000 (gridHunt)") == 0);

    QuantapRTLogRecord empty = quantap_rt_log_record_zero();
    quantap_rt_log_defer(&empty, "why=%s", static_cast<const char*>(nullptr));
    quantap_rt_log_render_deferred(&empty);
    QUANTAP_NATIVE_EXPECT(std::strcmp(empty.text, "why=") == 0);
}

void testComponentMaskGatesDebugOnly() {
    quantap_rt_log_reset_for_tests();
    QUANTAP_NATIVE_EXPECT_EQ((int)quantap_rt_log_get_components(), 0);
    QUANTAP_NATIVE_EXPECT(quantap_rt_log_allows_at(quantapLogAmountGeneral, quantapLogComponentHunt));
    QUANTAP_NATIVE_EXPECT(!quantap_rt_log_allows_at(quantapLogAmountDebug, quantapLogComponentHunt));

    quantap_rt_log_set_amount(quantapLogAmountDebug);
    QUANTAP_NATIVE_EXPECT(!quantap_rt_log_allows_at(quantapLogAmountDebug, quantapLogComponentHunt));
    QUANTAP_NATIVE_EXPECT(quantap_rt_log_allows_at(quantapLogAmountDebug, quantapLogComponentNone));
    QUANTAP_NATIVE_EXPECT(quantap_rt_log_allows_at(quantapLogAmountGeneral, quantapLogComponentHunt));

    quantap_rt_log_set_components(quantapLogComponentHunt);
    QUANTAP_NATIVE_EXPECT(quantap_rt_log_allows_at(quantapLogAmountDebug, quantapLogComponentHunt));
    QUANTAP_NATIVE_EXPECT(!quantap_rt_log_allows_at(quantapLogAmountDebug, quantapLogComponentDSP));

    quantap_rt_log_notef_at(quantapLogAmountDebug, quantapLogComponentDSP, "dsp verbose hidden");
    QUANTAP_NATIVE_EXPECT_EQ((int)quantap_rt_log_pending(), 0);
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDSP, "dsp lead");
    QUANTAP_NATIVE_EXPECT_EQ((int)quantap_rt_log_pending(), 1);
    QuantapRTLogRecord rec = quantap_rt_log_record_zero();
    QUANTAP_NATIVE_EXPECT(quantap_rt_log_pop(&rec));
    QUANTAP_NATIVE_EXPECT(std::strcmp(rec.text, "dsp lead") == 0);
    QUANTAP_NATIVE_EXPECT_EQ((int)rec.component, (int)quantapLogComponentDSP);

    quantap_rt_log_notef_at(quantapLogAmountDebug, quantapLogComponentHunt, "hunt verbose");
    QUANTAP_NATIVE_EXPECT(quantap_rt_log_pop(&rec));
    QUANTAP_NATIVE_EXPECT(std::strcmp(rec.text, "hunt verbose") == 0);

    quantap_rt_log_reset_for_tests();
    QUANTAP_NATIVE_EXPECT_EQ((int)quantap_rt_log_get_components(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_rt_log_get_amount(), quantapLogAmountGeneral);
}

void testPushStampsUptimeAndPreservesExplicit() {
    quantap_rt_log_reset_for_tests();
    quantap_rt_log_set_amount(quantapLogAmountDebug);

    QuantapRTLogRecord autoRec = quantap_rt_log_record_zero();
    autoRec.amount = quantapLogAmountGeneral;
    autoRec.kind = quantapRTLogKindNote;
    quantap_rt_log_record_set_text(&autoRec, "auto-stamp");
    QUANTAP_NATIVE_EXPECT_EQ(quantap_rt_log_push(&autoRec), quantapRTLogPushEnqueued);

    QuantapRTLogRecord explicitRec = quantap_rt_log_record_zero();
    explicitRec.amount = quantapLogAmountGeneral;
    explicitRec.kind = quantapRTLogKindNote;
    explicitRec.pushedUptimeNs = 123456789ULL;
    quantap_rt_log_record_set_text(&explicitRec, "explicit-stamp");
    QUANTAP_NATIVE_EXPECT_EQ(quantap_rt_log_push(&explicitRec), quantapRTLogPushEnqueued);

    QuantapRTLogRecord out = quantap_rt_log_record_zero();
    QUANTAP_NATIVE_EXPECT(quantap_rt_log_pop(&out) != 0);
    QUANTAP_NATIVE_EXPECT(out.pushedUptimeNs != 0);
    QUANTAP_NATIVE_EXPECT(quantap_rt_log_pop(&out) != 0);
    QUANTAP_NATIVE_EXPECT_EQ(out.pushedUptimeNs, 123456789ULL);
    quantap_rt_log_reset_for_tests();
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(QuantapRTLogBridgeMicroPolicyTests) {
    testRoundHzAndFmtMilli();
    testIntervalAndLabel();
    testNullSafe();
    testDrainOnceHealthCallback();
    testPlayHealthLineFitsRTLogText();
    testPlayHealthSkipHopTrailIsConsistent();
    testDeferredStringOutlivesTheCallerBuffer();
    testComponentMaskGatesDebugOnly();
    testPushStampsUptimeAndPreservesExplicit();
}
