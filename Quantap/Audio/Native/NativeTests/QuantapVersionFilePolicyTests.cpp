#include "NativeTestAssert.hpp"
#include "QuantapVersionBridge.h"
#include <cstring>
#include <string>
#include <vector>
#include "Control.h"
#include "ControlClock.hpp"
#include "ControlLoop.hpp"
#include "ControlTestHelpers.hpp"
#include "QuantapNow.h"
#include <chrono>
#include <thread>

namespace sub_ControlRunPolicyTests {
namespace {

using quantap::control::ControlLoop;
using quantap::control::VirtualClock;
using quantap::native_test::FakeHALPort;

int32_t addSeven(void* ctx) {
    auto* value = static_cast<int32_t*>(ctx);
    *value += 7;
    return *value;
}

void testRunCallsFunctionOnPumpAndCompletesWithItsResult() {
    FakeHALPort hal;
    VirtualClock clock;
    ControlLoop loop(ControlLoop::Mode::kManual, hal, clock);
    int32_t value = 5;
    QuantapControlCommand command{};
    command.kind = quantapControlCommandRun;
    command.token = 6;
    const QuantapControlRunPayload payload{addSeven, &value, nullptr};
    std::memcpy(command.payload, static_cast<const void*>(&payload), sizeof(payload));
    QUANTAP_NATIVE_EXPECT(loop.post(command));
    QUANTAP_NATIVE_EXPECT_EQ(value, 5);
    QUANTAP_NATIVE_EXPECT_EQ(loop.pump(1), 1U);
    QUANTAP_NATIVE_EXPECT_EQ(value, 12);
    QuantapControlCompletion done{};
    QUANTAP_NATIVE_EXPECT(loop.takeCompletion(done));
    QUANTAP_NATIVE_EXPECT_EQ(done.token, 6U);
    QUANTAP_NATIVE_EXPECT_EQ(done.kind, quantapControlCommandRun);
    QUANTAP_NATIVE_EXPECT_EQ(done.status, 12);
    QUANTAP_NATIVE_EXPECT(hal.mCalls.empty());
}

} // namespace

int runControlRunPolicyTests() {
    testRunCallsFunctionOnPumpAndCompletesWithItsResult();
    return 0;
}
} // namespace sub_ControlRunPolicyTests

namespace sub_QuantapNowPolicyTests {
namespace {

struct NowGuard {
    NowGuard() = default;
    ~NowGuard() { quantap_now_test_enable(0); }
};

void testDisabledUsesRealClock() {
    NowGuard guard;
    quantap_now_test_enable(0);
    const uint64_t a = quantap_now_ns();
    QUANTAP_NATIVE_EXPECT(a > 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
    const uint64_t b = quantap_now_ns();
    QUANTAP_NATIVE_EXPECT(b >= a);
    quantap_now_test_enable(1);
    quantap_now_test_set(777);
    quantap_now_test_enable(0);
    const uint64_t c = quantap_now_ns();
    QUANTAP_NATIVE_EXPECT(c != 777);
}

void testEnabledScriptedValue() {
    NowGuard guard;
    quantap_now_test_enable(1);
    quantap_now_test_set(123);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_now_ns(), 123ULL);
    quantap_now_test_set(0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_now_ns(), 0ULL);
    quantap_now_test_enable(0);
    const uint64_t real = quantap_now_ns();
    QUANTAP_NATIVE_EXPECT(real > 0);
}

} // namespace

int runQuantapNowPolicyTests() {
    const int start = quantap::native_test::failureCount();
    testDisabledUsesRealClock();
    testEnabledScriptedValue();
    return quantap::native_test::failureCount() - start;
}
} // namespace sub_QuantapNowPolicyTests

namespace {

std::string applyOrSet(
    int32_t (*fn)(const char*, int32_t, char*, int), const char* text, int32_t code) {
    const int cap = int(std::strlen(text)) + 64;
    std::vector<char> buf(static_cast<size_t>(cap), '\0');
    if (fn(text, code, buf.data(), cap) == 0) return {};
    return std::string(buf.data());
}

void testVersionFileParseRejectsBadAssignment() {
    const char* base =
        "QUANTAP_MAJOR = 0\nQUANTAP_MINOR = 1\nQUANTAP_REVISION = 1\n"
        "QUANTAP_MATURITY = alpha\n";
    QuantapVersion parsed{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_version_file_parse(base, &parsed), 1);
    QUANTAP_NATIVE_EXPECT_EQ(parsed.major, 0);
    QUANTAP_NATIVE_EXPECT_EQ(parsed.minor, 1);
    QUANTAP_NATIVE_EXPECT_EQ(parsed.revision, 1);
    QUANTAP_NATIVE_EXPECT_EQ(parsed.maturityCode, quantapQuantapMaturityAlpha);

    const std::string dup = std::string(base) + "QUANTAP_MAJOR = 2\n";
    QUANTAP_NATIVE_EXPECT_EQ(quantap_version_file_parse(dup.c_str(), &parsed), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_version_file_parse("QUANTAP_MINOR = 1\nQUANTAP_REVISION = 1\n", &parsed), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_version_file_parse(
            "QUANTAP_MAJOR = 01\nQUANTAP_MINOR = 1\nQUANTAP_REVISION = 1\n", &parsed),
        0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_version_file_parse(
            "QUANTAP_MAJOR=0\nQUANTAP_MINOR = 1\nQUANTAP_REVISION = 1\n", &parsed),
        0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_version_file_parse(
            "QUANTAP_MAJOR = 0 \nQUANTAP_MINOR = 1\nQUANTAP_REVISION = 1\n", &parsed),
        0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_version_file_parse(
            "QUANTAP_MAJOR = 0\nQUANTAP_MINOR = 1\nQUANTAP_REVISION = 1\n", &parsed),
        0);
    const std::string twoMat = std::string(base) + "QUANTAP_MATURITY = beta\n";
    QUANTAP_NATIVE_EXPECT_EQ(quantap_version_file_parse(twoMat.c_str(), &parsed), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_version_file_parse(
            "QUANTAP_MAJOR = 0\nQUANTAP_MINOR = 1\nQUANTAP_REVISION = 1\n"
            "QUANTAP_MATURITY = rc\n",
            &parsed),
        0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_version_file_parse(nullptr, &parsed), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_version_file_parse(base, nullptr), 0);
}

void testVersionFileApplyAndSetting() {
    const char* seed =
        "QUANTAP_MAJOR = 0\nQUANTAP_MINOR = 1\nQUANTAP_REVISION = 1\n"
        "QUANTAP_MATURITY = alpha\n// keep\n";
    const char* capped =
        "QUANTAP_MAJOR = 0\nQUANTAP_MINOR = 1\nQUANTAP_REVISION = 999999999\n"
        "QUANTAP_MATURITY = alpha\n";
    QUANTAP_NATIVE_EXPECT(applyOrSet(quantap_version_file_applying, "nope",
                                     quantapQuantapVersionBumpBuild)
                              .empty());
    QUANTAP_NATIVE_EXPECT(applyOrSet(quantap_version_file_setting, "nope", quantapQuantapMaturityGold).empty());
    QUANTAP_NATIVE_EXPECT(applyOrSet(quantap_version_file_applying, capped, quantapQuantapVersionBumpBuild).empty());

    QuantapVersion parsed{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_version_file_parse(capped, &parsed), 1);
    QUANTAP_NATIVE_EXPECT_EQ(parsed.revision, 999999999);

    const std::string updated =
        applyOrSet(quantap_version_file_applying, seed, quantapQuantapVersionBumpUpdate);
    QUANTAP_NATIVE_EXPECT(updated.find("// keep") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(updated.find("QUANTAP_MINOR = 2") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(updated.find("QUANTAP_REVISION = 1") != std::string::npos);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_version_file_parse(updated.c_str(), &parsed), 1);
    QUANTAP_NATIVE_EXPECT_EQ(parsed.major, 0);
    QUANTAP_NATIVE_EXPECT_EQ(parsed.minor, 2);
    QUANTAP_NATIVE_EXPECT_EQ(parsed.revision, 1);

    const std::string gold =
        applyOrSet(quantap_version_file_setting, seed, quantapQuantapMaturityGold);
    QUANTAP_NATIVE_EXPECT(gold.find("QUANTAP_MATURITY = gold") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(gold.find("// keep") != std::string::npos);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_version_file_parse(gold.c_str(), &parsed), 1);
    QUANTAP_NATIVE_EXPECT_EQ(parsed.maturityCode, quantapQuantapMaturityGold);
}

void testVersionFilePreservesMarketingLines() {
    const char* text =
        "// The app build increments this.\n"
        "QUANTAP_MAJOR = 0\nQUANTAP_MINOR = 1\nQUANTAP_REVISION = 4\n"
        "QUANTAP_MATURITY = alpha\n"
        "MARKETING_VERSION = $(QUANTAP_MAJOR).$(QUANTAP_MINOR).$(QUANTAP_REVISION)\n"
        "CURRENT_PROJECT_VERSION = $(QUANTAP_REVISION)\n";
    QuantapVersion parsed{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_version_file_parse(text, &parsed), 1);
    QUANTAP_NATIVE_EXPECT_EQ(parsed.major, 0);
    QUANTAP_NATIVE_EXPECT_EQ(parsed.minor, 1);
    QUANTAP_NATIVE_EXPECT_EQ(parsed.revision, 4);
    QUANTAP_NATIVE_EXPECT_EQ(parsed.hasBuilt, 0);
    QUANTAP_NATIVE_EXPECT_EQ(parsed.maturityCode, quantapQuantapMaturityAlpha);
    const std::string updated =
        applyOrSet(quantap_version_file_applying, text, quantapQuantapVersionBumpUpdate);
    QUANTAP_NATIVE_EXPECT(updated.find("The app build increments this.") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(
        updated.find("MARKETING_VERSION = $(QUANTAP_MAJOR).$(QUANTAP_MINOR).$(QUANTAP_REVISION)") !=
        std::string::npos);
    QUANTAP_NATIVE_EXPECT(
        updated.find("CURRENT_PROJECT_VERSION = $(QUANTAP_REVISION)") != std::string::npos);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_version_file_parse(updated.c_str(), &parsed), 1);
    QUANTAP_NATIVE_EXPECT_EQ(parsed.minor, 2);
    QUANTAP_NATIVE_EXPECT_EQ(parsed.revision, 4);
    int minorHits = 0;
    for (size_t at = 0; (at = updated.find("QUANTAP_MINOR = ", at)) != std::string::npos;
         at += 1) {
        ++minorHits;
    }
    QUANTAP_NATIVE_EXPECT_EQ(minorHits, 1);
}

} // namespace

static int runQuantapVersionFilePolicyTestsBase() {
    const int start = quantap::native_test::failureCount();
    testVersionFileParseRejectsBadAssignment();
    testVersionFileApplyAndSetting();
    testVersionFilePreservesMarketingLines();
    return quantap::native_test::failureCount() - start;
}

QUANTAP_NATIVE_TEST(QuantapVersionFilePolicyTests) {
    if (runQuantapVersionFilePolicyTestsBase() != 0) return 1;
    if (sub_ControlRunPolicyTests::runControlRunPolicyTests() != 0) return 1;
    if (sub_QuantapNowPolicyTests::runQuantapNowPolicyTests() != 0) return 1;
    return 0;
}
