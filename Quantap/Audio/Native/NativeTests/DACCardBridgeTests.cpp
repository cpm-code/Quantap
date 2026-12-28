#include "NativeTestAssert.hpp"
#include "DACCardBridge.h"
#include "USBDeviceForUID.h"
#include <cstring>
#include "USBChainBridge.h"

namespace sub_USBChainBridgeWatchTests {
namespace {

void onFire(void* ctx) {
    if (ctx) {
        *static_cast<int*>(ctx) += 1;
    }
}

void testWatchFiresAndStops() {
    int fires = 0;
    quantap_usb_chain_watch_stop();
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_chain_watch_start(&onFire, &fires), 1);
    quantap_usb_chain_watch_test_fire();
    QUANTAP_NATIVE_EXPECT_EQ(fires, 1);
    quantap_usb_chain_watch_test_fire();
    QUANTAP_NATIVE_EXPECT_EQ(fires, 2);
    quantap_usb_chain_watch_stop();
    quantap_usb_chain_watch_test_fire();
    QUANTAP_NATIVE_EXPECT_EQ(fires, 2);
}

void testWatchRejectsNullCallback() {
    int fires = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_chain_watch_start(nullptr, &fires), 0);
    quantap_usb_chain_watch_test_fire();
    QUANTAP_NATIVE_EXPECT_EQ(fires, 0);
}

void testWatchPortFailDoesNotStart() {
    int fires = 0;
    quantap_usb_chain_watch_stop();
    quantap_usb_chain_watch_test_fail_port(1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_chain_watch_start(&onFire, &fires), 0);
    quantap_usb_chain_watch_test_fire();
    QUANTAP_NATIVE_EXPECT_EQ(fires, 0);
    quantap_usb_chain_watch_test_fail_port(0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_chain_watch_start(&onFire, &fires), 1);
    quantap_usb_chain_watch_test_fire();
    QUANTAP_NATIVE_EXPECT_EQ(fires, 1);
    quantap_usb_chain_watch_stop();
}

void testWatchRestartReplacesCallback() {
    int first = 0;
    int second = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_chain_watch_start(&onFire, &first), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_chain_watch_start(&onFire, &second), 1);
    quantap_usb_chain_watch_test_fire();
    QUANTAP_NATIVE_EXPECT_EQ(first, 0);
    QUANTAP_NATIVE_EXPECT_EQ(second, 1);
    quantap_usb_chain_watch_stop();
}

} // namespace

int runUSBChainBridgeWatchTests() {
    const int before = quantap::native_test::failureCount();
    testWatchFiresAndStops();
    testWatchRejectsNullCallback();
    testWatchPortFailDoesNotStart();
    testWatchRestartReplacesCallback();
    quantap_usb_chain_watch_stop();
    return quantap::native_test::failureCount() - before;
}
} // namespace sub_USBChainBridgeWatchTests

namespace {

QuantapUSBAudioInterface makeRow(
    int ifaceClass, int subclass, int protocol, int hasEndpoint, int address, int attributes) {
    QuantapUSBAudioInterface row{};
    row.interfaceClass = ifaceClass;
    row.interfaceSubclass = subclass;
    row.interfaceProtocol = protocol;
    row.hasEndpoint = hasEndpoint;
    row.endpointAddress = address;
    row.bmAttributes = attributes;
    return row;
}

void inspect(
    const QuantapUSBAudioInterface* rows, int count, int* audioClass, int* sync) {
    quantap_usb_audio_inspect(rows, count, audioClass, sync);
}

void testInspectUAC2Async() {
    const QuantapUSBAudioInterface rows[] = {
        makeRow(1, 1, 0x20, 0, 0, 0),
        makeRow(1, 2, 0x20, 1, 0x01, 0x05),
    };
    int audioClass = 0;
    int sync = 0;
    inspect(rows, 2, &audioClass, &sync);
    QUANTAP_NATIVE_EXPECT_EQ(audioClass, quantapUSBAudioClass2);
    QUANTAP_NATIVE_EXPECT_EQ(sync, quantapUSBAudioSyncAsynchronous);
}

void testInspectUAC1Synchronous() {
    const QuantapUSBAudioInterface rows[] = {
        makeRow(1, 1, 0, 0, 0, 0),
        makeRow(1, 2, 0, 1, 0x01, 0x0D),
    };
    int audioClass = 0;
    int sync = 0;
    inspect(rows, 2, &audioClass, &sync);
    QUANTAP_NATIVE_EXPECT_EQ(audioClass, quantapUSBAudioClass1);
    QUANTAP_NATIVE_EXPECT_EQ(sync, quantapUSBAudioSyncSynchronous);
}

void testInspectPrefersControlAndFirstIsoOut() {
    const QuantapUSBAudioInterface rows[] = {
        makeRow(1, 2, 0x30, 1, 0x81, 0x05),
        makeRow(1, 1, 0x20, 0, 0, 0),
        makeRow(1, 2, 0, 1, 0x01, 0x09),
        makeRow(1, 2, 0, 1, 0x02, 0x05),
    };
    int audioClass = 0;
    int sync = 0;
    inspect(rows, 4, &audioClass, &sync);
    QUANTAP_NATIVE_EXPECT_EQ(audioClass, quantapUSBAudioClass2);
    QUANTAP_NATIVE_EXPECT_EQ(sync, quantapUSBAudioSyncAdaptive);
}

void testInspectEmpty() {
    int audioClass = 99;
    int sync = 99;
    inspect(nullptr, 0, &audioClass, &sync);
    QUANTAP_NATIVE_EXPECT_EQ(audioClass, quantapUSBAudioClassUnknown);
    QUANTAP_NATIVE_EXPECT_EQ(sync, quantapUSBAudioSyncUnknown);
}

void testDriftPPM() {
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(quantap_dac_card_drift_ppm(48'000, 48'000.048), 1.0, 1e-6);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(quantap_dac_card_drift_ppm(48'000, 47'999.952), -1.0, 1e-6);
    QUANTAP_NATIVE_EXPECT_DBL(quantap_dac_card_drift_ppm(48'000, 48'000), 0.0);
    QUANTAP_NATIVE_EXPECT_DBL(quantap_dac_card_drift_ppm(0, 48'000), 0.0);
    QUANTAP_NATIVE_EXPECT_DBL(quantap_dac_card_drift_ppm(48'000, 0), 0.0);
}

void testHistoryRangeAndSpark() {
    QuantapDACCardHistory history;
    quantap_dac_card_history_clear(&history);
    double lo = 1;
    double hi = 1;
    quantap_dac_card_history_range(&history, &lo, &hi);
    QUANTAP_NATIVE_EXPECT_DBL(lo, 0.0);
    QUANTAP_NATIVE_EXPECT_DBL(hi, 0.0);
    char spark[64];
    quantap_dac_card_history_spark(&history, spark, 64);
    QUANTAP_NATIVE_EXPECT(spark[0] == 0);

    quantap_dac_card_history_push(&history, 0.020);
    quantap_dac_card_history_push(&history, 0.040);
    quantap_dac_card_history_push(&history, 0.080);
    quantap_dac_card_history_push(&history, 0.010);
    quantap_dac_card_history_range(&history, &lo, &hi);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(lo, 0.010, 1e-6);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(hi, 0.080, 1e-6);
    quantap_dac_card_history_spark(&history, spark, 64);
    QUANTAP_NATIVE_EXPECT(spark[0] != 0);

    for (int i = 0; i < 40; ++i) {
        quantap_dac_card_history_push(&history, 0.050 + (i % 3) * 0.001);
    }
    QUANTAP_NATIVE_EXPECT_EQ(history.count, quantapDACCardHistoryCap);
    quantap_dac_card_history_range(&history, &lo, &hi);
    QUANTAP_NATIVE_EXPECT(lo >= 0.049);
    QUANTAP_NATIVE_EXPECT(hi <= 0.053);
}

void testFormatModeDriftBuffer() {
    QuantapDACCardHistory history;
    quantap_dac_card_history_clear(&history);
    quantap_dac_card_history_push(&history, 0.038);
    quantap_dac_card_history_push(&history, 0.051);
    quantap_dac_card_history_push(&history, 0.042);
    QuantapDACCardLines lines{};
    quantap_dac_card_format(
        quantapUSBAudioClass2,
        quantapUSBAudioSyncAsynchronous,
        1,
        48'000,
        48'000.048,
        1,
        0.042,
        0.080,
        &history,
        &lines);
    QUANTAP_NATIVE_EXPECT(std::strcmp(lines.mode, "UAC2 · Async") == 0);
    QUANTAP_NATIVE_EXPECT_EQ(lines.warnSync, 0);
    QUANTAP_NATIVE_EXPECT(std::strcmp(lines.drift, " +1.0 ppm · 48 kHz") == 0);
    QUANTAP_NATIVE_EXPECT(std::strstr(lines.buffer, " 42 ms · ") != nullptr);
    QUANTAP_NATIVE_EXPECT(std::strstr(lines.buffer, " of ") == nullptr);
    QUANTAP_NATIVE_EXPECT(std::strstr(lines.buffer, " 38– 51 ms") != nullptr);

    QuantapDACCardLines twoDigit{};
    quantap_dac_card_format(
        quantapUSBAudioClass2,
        quantapUSBAudioSyncAsynchronous,
        1,
        48'000,
        48'000.48,
        0,
        0,
        -1,
        nullptr,
        &twoDigit);
    QUANTAP_NATIVE_EXPECT(std::strcmp(twoDigit.drift, "+10.0 ppm · 48 kHz") == 0);
    QUANTAP_NATIVE_EXPECT_EQ(std::strlen(lines.drift), std::strlen(twoDigit.drift));

    QuantapDACCardLines adaptive{};
    quantap_dac_card_format(quantapUSBAudioClass2, quantapUSBAudioSyncAdaptive, 0, 0, 0, 0, 0, 0, nullptr, &adaptive);
    QUANTAP_NATIVE_EXPECT(std::strcmp(adaptive.mode, "UAC2 · Adaptive") == 0);
    QUANTAP_NATIVE_EXPECT_EQ(adaptive.warnSync, 1);
    QUANTAP_NATIVE_EXPECT(adaptive.drift[0] == 0);
    QUANTAP_NATIVE_EXPECT(adaptive.buffer[0] == 0);

    QuantapDACCardLines builtIn{};
    quantap_dac_card_format(
        quantapUSBAudioClassUnknown,
        quantapUSBAudioSyncUnknown,
        1,
        44'100,
        44'100,
        1,
        0.020,
        -1,
        nullptr,
        &builtIn);
    QUANTAP_NATIVE_EXPECT(builtIn.mode[0] == 0);
    QUANTAP_NATIVE_EXPECT_EQ(builtIn.warnSync, 0);
    QUANTAP_NATIVE_EXPECT(std::strcmp(builtIn.drift, " +0.0 ppm · 44.1 kHz") == 0);
    QUANTAP_NATIVE_EXPECT(std::strcmp(builtIn.buffer, " 20 ms") == 0);

    QuantapDACCardLines negTiny{};
    quantap_dac_card_format(
        quantapUSBAudioClassUnknown,
        quantapUSBAudioSyncUnknown,
        1,
        44'100,
        44'099.9995,
        0,
        0,
        -1,
        nullptr,
        &negTiny);
    QUANTAP_NATIVE_EXPECT(std::strcmp(negTiny.drift, " +0.0 ppm · 44.1 kHz") == 0);
}

void testParseUSBAudioUID() {
    char product[64];
    char serial[64];
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_usb_uid_parse("AppleUSBAudioEngine:FiiO:FiiO KA3:FiiO KA3:1", product, 64, serial, 64), 1);
    QUANTAP_NATIVE_EXPECT(std::strcmp(product, "FiiO KA3") == 0);
    QUANTAP_NATIVE_EXPECT(std::strcmp(serial, "FiiO KA3") == 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_usb_uid_parse("AppleUSBAudioEngine:Vendor:DAC::1,2", product, 64, serial, 64), 1);
    QUANTAP_NATIVE_EXPECT(std::strcmp(product, "DAC") == 0);
    QUANTAP_NATIVE_EXPECT(serial[0] == '\0');
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_uid_parse("BuiltInSpeakerDevice", product, 64, serial, 64), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_uid_parse("AppleUSBAudioEngine:FiiO", product, 64, serial, 64), 0);
}

void testParseUSBModelUID() {
    int vendor = 0;
    int product = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_model_parse("FiiO KA3:2972:0053", &vendor, &product), 1);
    QUANTAP_NATIVE_EXPECT_EQ(vendor, 0x2972);
    QUANTAP_NATIVE_EXPECT_EQ(product, 0x53);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_model_parse("Name:With:Colons:2972:53", &vendor, &product), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_model_parse("FiiO KA3", &vendor, &product), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_model_parse("FiiO KA3:zz:0053", &vendor, &product), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_model_parse("FiiO KA3:0:0", &vendor, &product), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_model_parse("FiiO KA3:2972:", &vendor, &product), 0);
}

} // namespace

static int runDACCardBridgeTestsBase() {
    const int before = quantap::native_test::failureCount();
    testInspectUAC2Async();
    testInspectUAC1Synchronous();
    testInspectPrefersControlAndFirstIsoOut();
    testInspectEmpty();
    testDriftPPM();
    testHistoryRangeAndSpark();
    testFormatModeDriftBuffer();
    testParseUSBAudioUID();
    testParseUSBModelUID();
    return quantap::native_test::failureCount() - before;
}

int runDACCardBridgeTestsMore();

QUANTAP_NATIVE_TEST(DACCardBridgeTests) {
    if (runDACCardBridgeTestsBase() != 0) return 1;
    if (sub_USBChainBridgeWatchTests::runUSBChainBridgeWatchTests() != 0) return 1;
    if (runDACCardBridgeTestsMore() != 0) return 1;
    return 0;
}

namespace more_section {

namespace {

void testParseUSBConfigDescriptor() {
    // Config, AC interface (UAC2), AS alt 0, AS alt 1 with async iso OUT and feedback IN.
    const unsigned char config[] = {
        9,
        2,
        52,
        0,
        2,
        1,
        0,
        0x80,
        50,
        9,
        4,
        0,
        0,
        0,
        1,
        1,
        0x20,
        0,
        9,
        4,
        1,
        0,
        0,
        1,
        2,
        0x20,
        0,
        9,
        4,
        1,
        1,
        2,
        1,
        2,
        0x20,
        0,
        7,
        5,
        0x81,
        0x11,
        4,
        0,
        1,
        7,
        5,
        0x01,
        0x05,
        0,
        2,
        1,
    };
    QuantapUSBAudioInterface rows[8];
    const int count = quantap_usb_config_parse(config, static_cast<int>(sizeof(config)), rows, 8);
    QUANTAP_NATIVE_EXPECT_EQ(count, 3);
    QUANTAP_NATIVE_EXPECT_EQ(rows[2].hasEndpoint, 1);
    QUANTAP_NATIVE_EXPECT_EQ(rows[2].endpointAddress, 0x01);
    int audioClass = 0;
    int sync = 0;
    quantap_usb_audio_inspect(rows, count, &audioClass, &sync);
    QUANTAP_NATIVE_EXPECT_EQ(audioClass, quantapUSBAudioClass2);
    QUANTAP_NATIVE_EXPECT_EQ(sync, quantapUSBAudioSyncAsynchronous);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_config_parse(config, 5, rows, 8), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_config_parse(nullptr, 0, rows, 8), 0);
}

} // namespace

int runDACCardBridgeTestsMore() {
    const int start = quantap::native_test::failureCount();
    testParseUSBConfigDescriptor();
    return quantap::native_test::failureCount() - start;
}

} // namespace more_section

int runDACCardBridgeTestsMore() { return more_section::runDACCardBridgeTestsMore(); }
