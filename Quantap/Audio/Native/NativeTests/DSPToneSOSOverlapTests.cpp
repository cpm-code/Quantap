#include "DSPOverlapTestSupport.hpp"
#include "DSPToneEQ.h"
#include "NativeTestAssert.hpp"

#include <cmath>
#include <cstring>
#include <vector>

extern "C" void quantap_dsp_tone_eq_sos_set_test_serial(int on);
extern "C" int quantap_dsp_tone_eq_sos_worker_live_for_test(void);
extern "C" int quantap_dsp_tone_eq_sos_overlap_posts_for_test(void);

namespace {

const double kCoeffs[10] = {0.5, 0.1, 0.05, -0.3, 0.1, 0.8, 0.0, 0.0, -0.1, 0.0};

void seedState(std::vector<double>& state) {
    const double s[] = {0.01, -0.02, 0.03, -0.04};
    for (size_t i = 0; i < state.size(); ++i) state[i] = s[i & 3];
}

void fillIn(std::vector<double>& left, std::vector<double>& right) {
    for (int i = 0; i < (int)left.size(); ++i) {
        left[(size_t)i] = 0.5 * std::sin(0.17 * i);
        right[(size_t)i] = 0.25 * std::cos(0.13 * i);
    }
    if (!left.empty()) left[0] = 1e-320;
    if (right.size() > 1) right[1] = -1.0;
}

void expectMatch(int nSections, int frames) {
    const int stateN = nSections * 4;
    std::vector<double> sL((size_t)stateN), sR((size_t)stateN);
    seedState(sL);
    seedState(sR);
    std::vector<double> oL = sL, oR = sR;
    std::vector<double> lS((size_t)frames), rS((size_t)frames);
    fillIn(lS, rS);
    std::vector<double> lO = lS, rO = rS;
    for (int pass = 0; pass < 2; ++pass) {
        if (pass == 1) fillIn(lS, rS);
        lO = lS;
        rO = rS;
        quantap_dsp_tone_eq_process_sos(
            kCoeffs, nSections, sL.data(), sR.data(), lS.data(), rS.data(), frames);
        quantap_dsp_tone_eq_process_sos_overlap(
            kCoeffs, nSections, oL.data(), oR.data(), lO.data(), rO.data(), frames);
        QUANTAP_NATIVE_EXPECT(std::memcmp(lS.data(), lO.data(), (size_t)frames * sizeof(double)) == 0);
        QUANTAP_NATIVE_EXPECT(std::memcmp(rS.data(), rO.data(), (size_t)frames * sizeof(double)) == 0);
        QUANTAP_NATIVE_EXPECT(std::memcmp(sL.data(), oL.data(), (size_t)stateN * sizeof(double)) == 0);
        QUANTAP_NATIVE_EXPECT(std::memcmp(sR.data(), oR.data(), (size_t)stateN * sizeof(double)) == 0);
    }
}

void expectSameBuffer(int frames) {
    std::vector<double> sL(4), sR(4);
    seedState(sL);
    seedState(sR);
    std::vector<double> oL = sL, oR = sR;
    std::vector<double> serial((size_t)frames), over((size_t)frames);
    for (int i = 0; i < frames; ++i) serial[(size_t)i] = 0.2 * std::sin(0.3 * i);
    over = serial;
    quantap_dsp_tone_eq_process_sos(kCoeffs, 1, sL.data(), sR.data(), serial.data(), serial.data(), frames);
    quantap_dsp_tone_eq_process_sos_overlap(kCoeffs, 1, oL.data(), oR.data(), over.data(), over.data(), frames);
    QUANTAP_NATIVE_EXPECT(std::memcmp(serial.data(), over.data(), (size_t)frames * sizeof(double)) == 0);
    QUANTAP_NATIVE_EXPECT(std::memcmp(sL.data(), oL.data(), 4 * sizeof(double)) == 0);
    QUANTAP_NATIVE_EXPECT(std::memcmp(sR.data(), oR.data(), 4 * sizeof(double)) == 0);
}

void expectSameState(int frames) {
    std::vector<double> serialL((size_t)frames), serialR((size_t)frames);
    std::vector<double> overL = serialL, overR = serialR;
    fillIn(serialL, serialR);
    overL = serialL;
    overR = serialR;
    double sState[4] = {0.01, -0.02, 0.03, -0.04};
    double oState[4] = {0.01, -0.02, 0.03, -0.04};
    quantap_dsp_tone_eq_process_sos(kCoeffs, 1, sState, sState, serialL.data(), serialR.data(), frames);
    quantap_dsp_tone_eq_process_sos_overlap(kCoeffs, 1, oState, oState, overL.data(), overR.data(), frames);
    QUANTAP_NATIVE_EXPECT(std::memcmp(serialL.data(), overL.data(), (size_t)frames * sizeof(double)) == 0);
    QUANTAP_NATIVE_EXPECT(std::memcmp(serialR.data(), overR.data(), (size_t)frames * sizeof(double)) == 0);
    QUANTAP_NATIVE_EXPECT(std::memcmp(sState, oState, sizeof(sState)) == 0);
}

void testOverlapMatchesSerial() {
    quantap_dsp_tone_eq_sos_prepare();
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_tone_eq_sos_worker_live_for_test(), 1);
    const int lengths[] = {1, 3, 64, 8192, 8193};
    quantap::native_test::expectOverlapMatchesSerialWithFTZ(
        nullptr,
        quantap_dsp_tone_eq_sos_set_test_serial,
        quantap_dsp_tone_eq_sos_overlap_posts_for_test,
        [&]() {
            for (int sections = 1; sections <= 2; ++sections) {
                for (int n : lengths) expectMatch(sections, n);
            }
        });
    const int posts = quantap_dsp_tone_eq_sos_overlap_posts_for_test();
    expectSameBuffer(8);
    expectSameState(8);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_tone_eq_sos_overlap_posts_for_test(), posts);

    double y = 1.25;
    double z = 2.5;
    double a[4] = {1, 2, 3, 4};
    double b[4] = {5, 6, 7, 8};
    quantap_dsp_tone_eq_process_sos_overlap(nullptr, 1, a, b, &y, &z, 4);
    quantap_dsp_tone_eq_process_sos_overlap(kCoeffs, 0, a, b, &y, &z, 4);
    quantap_dsp_tone_eq_process_sos_overlap(kCoeffs, 1, a, b, &y, &z, 0);
    QUANTAP_NATIVE_EXPECT(y == 1.25);
    QUANTAP_NATIVE_EXPECT(z == 2.5);
    QUANTAP_NATIVE_EXPECT(a[0] == 1 && b[3] == 8);
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(DSPToneSOSOverlapTests) {
    testOverlapMatchesSerial();
}
