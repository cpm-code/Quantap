#include "DSPOverlapTestSupport.hpp"
#include "DSPToneEQ.h"
#include "NativeTestAssert.hpp"

#include <cmath>
#include <cstring>
#include <vector>

extern "C" void quantap_dsp_tone_eq_graphic_set_test_serial(int on);
extern "C" int quantap_dsp_tone_eq_graphic_worker_live_for_test(void);
extern "C" int quantap_dsp_tone_eq_graphic_overlap_posts_for_test(void);

namespace {

void makeIR(std::vector<double>& ir, int taps, double scale) {
    ir.assign((size_t)taps, 0.0);
    if (taps <= 0) return;
    ir[0] = 0.6 * scale;
    if (taps > 1) ir[1] = 0.2 * scale;
    if (taps > 3) ir[3] = -0.05 * scale;
    ir[(size_t)taps - 1] += 0.01 * scale;
}

void seedHist(std::vector<double>& hist, double scale) {
    for (int i = 0; i < (int)hist.size(); ++i) hist[(size_t)i] = scale * std::sin(0.3 * i);
}

void expectMatch(int taps, int frames, bool stereoIR) {
    std::vector<double> irL, irR;
    makeIR(irL, taps, 1.0);
    if (stereoIR) makeIR(irR, taps, 0.7);
    const double* rightIR = stereoIR ? irR.data() : irL.data();
    const int histN = taps > 1 ? taps - 1 : 0;
    const int workN = histN + frames;
    std::vector<double> hLs((size_t)histN), hRs((size_t)histN), hLo((size_t)histN), hRo((size_t)histN);
    seedHist(hLs, 0.01);
    seedHist(hRs, -0.02);
    hLo = hLs;
    hRo = hRs;
    std::vector<double> wLs((size_t)workN), wRs((size_t)workN), wLo((size_t)workN), wRo((size_t)workN);
    std::vector<double> inL((size_t)frames), inR((size_t)frames);
    double* histLs = histN > 0 ? hLs.data() : nullptr;
    double* histRs = histN > 0 ? hRs.data() : nullptr;
    double* histLo = histN > 0 ? hLo.data() : nullptr;
    double* histRo = histN > 0 ? hRo.data() : nullptr;
    double* workLs = histN > 0 ? wLs.data() : nullptr;
    double* workRs = histN > 0 ? wRs.data() : nullptr;
    double* workLo = histN > 0 ? wLo.data() : nullptr;
    double* workRo = histN > 0 ? wRo.data() : nullptr;
    for (int pass = 0; pass < 3; ++pass) {
        quantap::native_test::fillOverlapInput(inL, inR, pass);
        std::vector<double> sL = inL, sR = inR, oL = inL, oR = inR;
        quantap_dsp_tone_eq_process_graphic(irL.data(), taps, histLs, workLs, sL.data(), frames);
        quantap_dsp_tone_eq_process_graphic(rightIR, taps, histRs, workRs, sR.data(), frames);
        quantap_dsp_tone_eq_process_graphic_overlap(
            irL.data(), rightIR, taps, histLo, histRo, workLo, workRo, oL.data(), oR.data(), frames);
        QUANTAP_NATIVE_EXPECT(std::memcmp(sL.data(), oL.data(), (size_t)frames * sizeof(double)) == 0);
        QUANTAP_NATIVE_EXPECT(std::memcmp(sR.data(), oR.data(), (size_t)frames * sizeof(double)) == 0);
        if (histN > 0) {
            QUANTAP_NATIVE_EXPECT(std::memcmp(hLs.data(), hLo.data(), (size_t)histN * sizeof(double)) == 0);
            QUANTAP_NATIVE_EXPECT(std::memcmp(hRs.data(), hRo.data(), (size_t)histN * sizeof(double)) == 0);
        }
    }
}

void expectShared(int taps, int frames) {
    std::vector<double> ir;
    makeIR(ir, taps, 1.0);
    const int histN = taps - 1;
    const int workN = histN + frames;
    std::vector<double> hist((size_t)histN), histO((size_t)histN);
    seedHist(hist, 0.03);
    histO = hist;
    std::vector<double> workL((size_t)workN), workR((size_t)workN), workO((size_t)workN);
    std::vector<double> inL((size_t)frames), inR((size_t)frames);
    quantap::native_test::fillOverlapInput(inL, inR, 2);
    std::vector<double> sL = inL, sR = inR, oL = inL, oR = inR;
    quantap_dsp_tone_eq_process_graphic(ir.data(), taps, hist.data(), workL.data(), sL.data(), frames);
    quantap_dsp_tone_eq_process_graphic(ir.data(), taps, hist.data(), workR.data(), sR.data(), frames);
    quantap_dsp_tone_eq_process_graphic_overlap(
        ir.data(), ir.data(), taps, histO.data(), histO.data(), workO.data(), workO.data(), oL.data(), oR.data(), frames);
    QUANTAP_NATIVE_EXPECT(std::memcmp(sL.data(), oL.data(), (size_t)frames * sizeof(double)) == 0);
    QUANTAP_NATIVE_EXPECT(std::memcmp(sR.data(), oR.data(), (size_t)frames * sizeof(double)) == 0);
    QUANTAP_NATIVE_EXPECT(std::memcmp(hist.data(), histO.data(), (size_t)histN * sizeof(double)) == 0);

    std::vector<double> shared((size_t)frames), sharedO((size_t)frames);
    quantap::native_test::fillOverlapInput(shared, inR, 4);
    sharedO = shared;
    std::vector<double> hL((size_t)histN), hR((size_t)histN), hLo((size_t)histN), hRo((size_t)histN);
    seedHist(hL, 0.01);
    seedHist(hR, -0.01);
    hLo = hL;
    hRo = hR;
    std::vector<double> wL((size_t)workN), wR((size_t)workN), wLo((size_t)workN), wRo((size_t)workN);
    quantap_dsp_tone_eq_process_graphic(ir.data(), taps, hL.data(), wL.data(), shared.data(), frames);
    quantap_dsp_tone_eq_process_graphic(ir.data(), taps, hR.data(), wR.data(), shared.data(), frames);
    quantap_dsp_tone_eq_process_graphic_overlap(
        ir.data(), ir.data(), taps, hLo.data(), hRo.data(), wLo.data(), wRo.data(), sharedO.data(), sharedO.data(), frames);
    QUANTAP_NATIVE_EXPECT(std::memcmp(shared.data(), sharedO.data(), (size_t)frames * sizeof(double)) == 0);
}

void testOverlapMatchesSerial() {
    quantap_dsp_tone_eq_graphic_prepare();
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_tone_eq_graphic_worker_live_for_test(), 1);
    const int tapsList[] = {1, 8, 9, 64};
    const int framesList[] = {1, 17, 64};
    quantap::native_test::expectOverlapMatchesSerialWithFTZ(
        nullptr,
        quantap_dsp_tone_eq_graphic_set_test_serial,
        quantap_dsp_tone_eq_graphic_overlap_posts_for_test,
        [&]() {
            for (int taps : tapsList) {
                for (int frames : framesList) {
                    expectMatch(taps, frames, false);
                    if (taps > 1) expectMatch(taps, frames, true);
                }
            }
        });
    const int posts = quantap_dsp_tone_eq_graphic_overlap_posts_for_test();
    expectShared(8, 16);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_tone_eq_graphic_overlap_posts_for_test(), posts);

    double y = 1.25;
    double z = 2.5;
    double ir[4] = {0.5, 0.1, 0.0, -0.05};
    double hist[3] = {0.1, 0.2, 0.3};
    double work[7] = {};
    quantap_dsp_tone_eq_process_graphic_overlap(nullptr, ir, 4, hist, hist, work, work, &y, &z, 4);
    quantap_dsp_tone_eq_process_graphic_overlap(ir, ir, 0, hist, hist, work, work, &y, &z, 4);
    quantap_dsp_tone_eq_process_graphic_overlap(ir, ir, 4, hist, hist, work, work, &y, &z, 0);
    quantap_dsp_tone_eq_process_graphic_overlap(ir, ir, 4, nullptr, nullptr, work, work, &y, &z, 4);
    QUANTAP_NATIVE_EXPECT(y == 1.25);
    QUANTAP_NATIVE_EXPECT(z == 2.5);
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(DSPToneGraphicConvOverlapTests) {
    testOverlapMatchesSerial();
}
