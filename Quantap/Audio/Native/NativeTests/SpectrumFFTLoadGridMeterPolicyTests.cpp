#include "NativeTestAssert.hpp"
#include "SpectrumFFTInternal.h"
#include "SpectrumFFTInternal.hpp"

#include <cmath>
#include <cstring>
#include <vector>

namespace {
constexpr double kScale16 = 32768.0;
constexpr double kScale24 = 8388608.0;

void testLoadGridMatchesQuantizeThenLoad() {
    constexpr int n = 64;
    std::vector<float> interleaved((size_t)n * 2);
    for (int i = 0; i < n; ++i) {
        interleaved[(size_t)i * 2] = (float)i * 0.01f - 0.3f;
        interleaved[(size_t)i * 2 + 1] = (float)(n - i) * 0.007f - 0.2f;
    }
    interleaved[3] = NAN;
    interleaved[8] = INFINITY;
    interleaved[9] = -INFINITY;
    interleaved[10] = 1.25f;
    interleaved[11] = -1.25f;
    QuantapSpectrumFFTKernel* kernel = quantap_spectrum_fft_create();
    QuantapSpectrumFFTKernel* k2 = quantap_spectrum_fft_create();
    if (kernel == nullptr || k2 == nullptr) {
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    quantap_spectrum_fft_kernel_set_size(kernel, n, quantapSpectrumFFTWindowRectangular);
    quantap_spectrum_fft_kernel_set_size(k2, n, quantapSpectrumFFTWindowRectangular);
    std::vector<float> q = interleaved;
    quantap_spectrum_grid_quantize_interleaved(q.data(), n, 16);
    quantap_spectrum_fft_kernel_load_grid(kernel, interleaved.data(), 16);
    quantap_spectrum_fft_kernel_load(k2, q.data());
    std::vector<double> magA((size_t)n / 2 + 1);
    std::vector<double> magB((size_t)n / 2 + 1);
    quantap_spectrum_fft_kernel_forward_loaded(kernel, quantapSpectrumFFTChannelSum, magA.data());
    quantap_spectrum_fft_kernel_forward_loaded(k2, quantapSpectrumFFTChannelSum, magB.data());
    for (size_t k = 0; k < magA.size(); ++k) {
        QUANTAP_NATIVE_EXPECT_DBL(magA[k], magB[k]);
    }
    quantap_spectrum_fft_kernel_destroy(kernel);
    quantap_spectrum_fft_kernel_destroy(k2);
}

void testGridLoadHushAtInt16NotInt24() {
    constexpr int n = 2048;
    QuantapSpectrumFFTKernel* kernel = quantap_spectrum_fft_create();
    if (kernel == nullptr) {
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    quantap_spectrum_fft_kernel_set_size(kernel, n, quantapSpectrumFFTWindowHann);
    std::vector<float> hush((size_t)n * 2);
    const float under16 = (float)(0.25 / kScale16);
    for (int i = 0; i < n; ++i) {
        hush[(size_t)i * 2] = under16;
        hush[(size_t)i * 2 + 1] = under16;
    }
    std::vector<double> mag16((size_t)n / 2 + 1, 1.0);
    std::vector<double> mag24((size_t)n / 2 + 1, 1.0);
    std::vector<double> magRaw((size_t)n / 2 + 1, 1.0);
    quantap_spectrum_fft_kernel_load_grid(kernel, hush.data(), 16);
    quantap_spectrum_fft_kernel_forward_loaded(kernel, quantapSpectrumFFTChannelSum, mag16.data());
    quantap_spectrum_fft_kernel_load_grid(kernel, hush.data(), 24);
    quantap_spectrum_fft_kernel_forward_loaded(kernel, quantapSpectrumFFTChannelSum, mag24.data());
    quantap_spectrum_fft_kernel_load(kernel, hush.data());
    quantap_spectrum_fft_kernel_forward_loaded(kernel, quantapSpectrumFFTChannelSum, magRaw.data());
    double peak16 = 0;
    double peak24 = 0;
    double peakRaw = 0;
    for (double v : mag16) {
        peak16 = std::max(peak16, v);
    }
    for (double v : mag24) {
        peak24 = std::max(peak24, v);
    }
    for (double v : magRaw) {
        peakRaw = std::max(peakRaw, v);
    }
    QUANTAP_NATIVE_EXPECT(peak16 < 1e-12);
    QUANTAP_NATIVE_EXPECT(peak24 > peak16);
    QUANTAP_NATIVE_EXPECT(peakRaw > peak16);
    quantap_spectrum_fft_kernel_destroy(kernel);
}

void testMeterPushScrubsNonFiniteLikePrezeroed() {
    QuantapSpectrumMeterKernel* meter = quantap_spectrum_meter_create();
    if (meter == nullptr) {
        QUANTAP_NATIVE_EXPECT(false);
        return;
    }
    quantap_spectrum_meter_kernel_set_rate(meter, kPCMRate48000);
    constexpr int frames = 32;
    std::vector<float> interleaved((size_t)frames * 2);
    for (int i = 0; i < frames; ++i) {
        interleaved[(size_t)i * 2] = (float)i * 0.01f;
        interleaved[(size_t)i * 2 + 1] = (float)i * -0.005f;
    }
    interleaved[2] = NAN;
    interleaved[5] = INFINITY;
    interleaved[7] = -INFINITY;
    std::vector<float> scrubbed = interleaved;
    for (float& v : scrubbed) {
        if (!std::isfinite(v)) {
            v = 0.f;
        }
    }
    quantap_spectrum_meter_kernel_reset(meter);
    quantap_spectrum_meter_kernel_push(meter, interleaved.data(), frames, kPCMRate48000, 0.3, 0);
    QuantapSpectrumMeterAccum dirty{};
    quantap_spectrum_meter_kernel_copy(meter, &dirty);
    quantap_spectrum_meter_kernel_reset(meter);
    quantap_spectrum_meter_kernel_push(meter, scrubbed.data(), frames, kPCMRate48000, 0.3, 0);
    QuantapSpectrumMeterAccum clean{};
    quantap_spectrum_meter_kernel_copy(meter, &clean);
    QUANTAP_NATIVE_EXPECT_DBL(dirty.truePeakAbs, clean.truePeakAbs);
    QUANTAP_NATIVE_EXPECT_DBL(dirty.rmsMeanSq, clean.rmsMeanSq);
    QUANTAP_NATIVE_EXPECT(dirty.clipCount == clean.clipCount);
    QUANTAP_NATIVE_EXPECT(clean.truePeakAbs > 0.0);
    quantap_spectrum_meter_kernel_destroy(meter);
}

void testPushPaintsOnlyOnceTheHopIsFull() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_push(nullptr), 0);
    QuantapSpectrumTrio trio{};
    quantap_spectrum_trio_create(&trio);
    quantap_spectrum_fft_kernel_set_size(trio.fft, 8, quantapSpectrumFFTWindowHann);
    quantap_spectrum_hop_state_rebuild(trio.hop, 8, -120.0f);
    float silence[16] = {};
    QuantapSpectrumPushRequest request{};
    request.fft = trio.fft;
    request.meters = trio.meters;
    request.hop = trio.hop;
    request.interleaved = silence;
    request.frames = 4;
    request.sampleRate = kPCMRate48000;
    request.runMeters = 1;
    request.runFFT = 1;
    request.fftN = 8;
    request.channel = quantapSpectrumFFTChannelSum;
    request.floorDb = -120.0;
    request.peakHoldSeconds = 1.7;
    request.secondary = 1;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_push(&request), 0);
    request.frames = 8;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_push(&request), 1);
    quantap_spectrum_hop_state_lane(nullptr, 0, 1, nullptr);
    QuantapSpectrumHopLane empty{};
    quantap_spectrum_hop_state_lane(nullptr, 0, 1, &empty);
    QUANTAP_NATIVE_EXPECT(empty.db == nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(empty.dbCount, 0);
    QUANTAP_NATIVE_EXPECT_EQ(empty.secondaryCount, 0);
    QuantapSpectrumHopLane lane{};
    quantap_spectrum_hop_state_lane(trio.hop, 0, 0, &lane);
    QUANTAP_NATIVE_EXPECT_EQ(lane.dbCount, quantap_spectrum_hop_state_paint_live_count(trio.hop, 0));
    QUANTAP_NATIVE_EXPECT(lane.db == quantap_spectrum_hop_state_mag_db(trio.hop, 0));
    QUANTAP_NATIVE_EXPECT(lane.secondary == nullptr);
    quantap_spectrum_hop_state_lane(trio.hop, 0, 1, &lane);
    QUANTAP_NATIVE_EXPECT(lane.secondary == quantap_spectrum_hop_state_secondary(trio.hop));
    QUANTAP_NATIVE_EXPECT_EQ(lane.secondaryCount, quantap_spectrum_hop_state_secondary_count(trio.hop));
    quantap_spectrum_trio_destroy(&trio);
}

void quantizeOneFrame(float* stereo, int bits) {
    quantap_spectrum_grid_quantize_interleaved(stereo, 1, bits);
}

void testQuantizeBulkMatchesPerFrameOracle() {
    std::vector<float> samples = {
        0.f,
        -0.f,
        1.f,
        -1.f,
        0.5f,
        -0.5f,
        (float)(1.0 / kScale16),
        (float)(1.0 / kScale24),
        NAN,
        INFINITY,
        -INFINITY,
        1.5f,
        -1.5f,
        (float)(32767.0 / kScale16),
        -1.f,
        0.123456789f,
    };
    for (int i = 0; i < 98; ++i) {
        samples.push_back((float)i * 0.001f - 0.05f);
    }
    const int count = (int)samples.size();
    QUANTAP_NATIVE_EXPECT(count % 2 == 0);
    const int frames = count / 2;
    const float rail16 = (float)((kScale16 - 1.0) / kScale16);
    const float rail24 = (float)((kScale24 - 1.0) / kScale24);
    for (int bits : {16, 24}) {
        std::vector<float> bulk = samples;
        quantap_spectrum_grid_quantize_interleaved(bulk.data(), frames, bits);
        std::vector<float> scalar = samples;
        for (int offset = 0; offset < count; offset += 2) {
            quantizeOneFrame(scalar.data() + offset, bits);
        }
        for (int i = 0; i < count; ++i) {
            QUANTAP_NATIVE_EXPECT(std::isfinite(bulk[(size_t)i]));
            QUANTAP_NATIVE_EXPECT_FLOAT6(bulk[(size_t)i], scalar[(size_t)i]);
        }
        std::vector<float> again = bulk;
        quantap_spectrum_grid_quantize_interleaved(again.data(), frames, bits);
        QUANTAP_NATIVE_EXPECT(std::memcmp(again.data(), bulk.data(), bulk.size() * sizeof(float)) == 0);
        const float rail = bits == 16 ? rail16 : rail24;
        QUANTAP_NATIVE_EXPECT_FLOAT6(bulk[2], rail);
        QUANTAP_NATIVE_EXPECT_FLOAT6(bulk[3], -(1.f));
        QUANTAP_NATIVE_EXPECT(bulk[8] == 0.f);
        QUANTAP_NATIVE_EXPECT(bulk[9] == 0.f);
        QUANTAP_NATIVE_EXPECT(bulk[10] == 0.f);
        if (bits == 16) {
            QUANTAP_NATIVE_EXPECT_FLOAT6(bulk[6], (float)(1.0 / kScale16));
            QUANTAP_NATIVE_EXPECT(bulk[7] == 0.f);
        } else {
            QUANTAP_NATIVE_EXPECT_FLOAT6(bulk[7], (float)(1.0 / kScale24));
        }
    }
}

void testExactGridWordsRoundTripInFloat() {
    auto snapped = [](float x, int bits) {
        float frame[2] = {x, 0.f};
        quantap_spectrum_grid_quantize_interleaved(frame, 1, bits);
        return frame[0];
    };
    for (int32_t word : {0, 1, -1, 12345, -12345, 32767, -32768}) {
        const float x = (float)((double)word / kScale16);
        QUANTAP_NATIVE_EXPECT_FLOAT6(snapped(x, 16), x);
    }
    for (int32_t word : {0, 1, -1, 100, 8388607, -8388608}) {
        const float x = (float)((double)word / kScale24);
        QUANTAP_NATIVE_EXPECT_FLOAT6(snapped(x, 24), x);
    }
    const float under16 = (float)(0.25 / kScale16);
    QUANTAP_NATIVE_EXPECT(snapped(under16, 16) == 0.f);
    const float at24 = snapped(under16, 24);
    QUANTAP_NATIVE_EXPECT(at24 != 0.f);
    QUANTAP_NATIVE_EXPECT_FLOAT6(snapped(at24, 24), at24);
}

} // namespace

int runSpectrumFFTLoadGridMeterPolicyTestsMore();

QUANTAP_NATIVE_TEST(SpectrumFFTLoadGridMeterPolicyTests) {
    const int start = quantap::native_test::failureCount();
    testLoadGridMatchesQuantizeThenLoad();
    testGridLoadHushAtInt16NotInt24();
    testMeterPushScrubsNonFiniteLikePrezeroed();
    testPushPaintsOnlyOnceTheHopIsFull();
    testQuantizeBulkMatchesPerFrameOracle();
    testExactGridWordsRoundTripInFloat();
    if (runSpectrumFFTLoadGridMeterPolicyTestsMore() != 0) return 1;
    return quantap::native_test::failureCount() - start;
}

namespace more_section {

namespace {

void testPaintPassbandFromPipeMatchesDirectPassbandAndGuards() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_paint_passband_from_pipe(nullptr, nullptr), 0);
    QuantapSpectrumTrio pipe{};
    QuantapSpectrumTrio band{};
    QuantapSpectrumTrio ref{};
    quantap_spectrum_trio_create(&pipe);
    quantap_spectrum_trio_create(&band);
    quantap_spectrum_trio_create(&ref);
    constexpr int pipeN = 256;
    constexpr int passN = 64; // L = 4
    quantap_spectrum_fft_kernel_set_size(pipe.fft, pipeN, quantapSpectrumFFTWindowHann);
    quantap_spectrum_hop_state_rebuild(pipe.hop, pipeN, -120.f);
    quantap_spectrum_fft_kernel_set_size(band.fft, passN, quantapSpectrumFFTWindowHann);
    quantap_spectrum_hop_state_rebuild(band.hop, passN, -120.f);
    quantap_spectrum_fft_kernel_set_size(ref.fft, passN, quantapSpectrumFFTWindowHann);
    quantap_spectrum_hop_state_rebuild(ref.hop, passN, -120.f);

    // Coherent tone at bin 8 (f = 8 * 48000 / 64 = 6 kHz), plus ultrasonic energy at bin 80.
    std::vector<float> pipePCM(pipeN * 2);
    std::vector<float> passPCM(passN * 2);
    for (int i = 0; i < pipeN; ++i) {
        const double phTone = 2.0 * M_PI * 8.0 * (double)i / (double)pipeN;
        const double phUltra = 2.0 * M_PI * 80.0 * (double)i / (double)pipeN;
        const float l = (float)(0.5 * std::cos(phTone) + 0.4 * std::cos(phUltra));
        const float r = (float)(0.25 * std::cos(phTone));
        pipePCM[(size_t)i * 2] = l;
        pipePCM[(size_t)i * 2 + 1] = r;
    }
    for (int i = 0; i < passN; ++i) {
        const double phTone = 2.0 * M_PI * 8.0 * (double)i / (double)passN;
        passPCM[(size_t)i * 2] = (float)(0.5 * std::cos(phTone));
        passPCM[(size_t)i * 2 + 1] = (float)(0.25 * std::cos(phTone));
    }

    QuantapSpectrumPushRequest pReq{};
    pReq.fft = pipe.fft;
    pReq.hop = pipe.hop;
    pReq.interleaved = pipePCM.data();
    pReq.frames = pipeN;
    pReq.sampleRate = 192000.0;
    pReq.runFFT = 1;
    pReq.fftN = pipeN;
    pReq.channel = quantapSpectrumFFTChannelLeft;
    pReq.otherChannel = quantapSpectrumFFTChannelRight;
    pReq.underlayOther = 1;
    pReq.floorDb = -120.0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_push(&pReq), 1);

    QuantapSpectrumPushRequest rReq = pReq;
    rReq.fft = ref.fft;
    rReq.hop = ref.hop;
    rReq.interleaved = passPCM.data();
    rReq.frames = passN;
    rReq.sampleRate = kPCMRate48000;
    rReq.fftN = passN;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_push(&rReq), 1);

    QuantapSpectrumPushRequest bReq = rReq;
    bReq.fft = band.fft;
    bReq.hop = band.hop;
    bReq.interleaved = nullptr;
    bReq.hold = 1;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_paint_passband_from_pipe(&bReq, pipe.hop), 0);
    bReq.hold = 0;
    bReq.runFFT = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_paint_passband_from_pipe(&bReq, pipe.hop), 0);
    bReq.runFFT = 1;
    bReq.fft = nullptr;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_paint_passband_from_pipe(&bReq, pipe.hop), 0);
    bReq.fft = band.fft;
    // pipeBins < passBins guard (ref.hop has passBins, pipe has pipeBins > passBins -> swap to test <):
    QuantapSpectrumPushRequest tooWide = pReq;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_paint_passband_from_pipe(&tooWide, band.hop), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_paint_passband_from_pipe(&bReq, pipe.hop), 1);

    const float* bandDb = quantap_spectrum_hop_state_mag_db(band.hop, 0);
    const float* refDb = quantap_spectrum_hop_state_mag_db(ref.hop, 0);
    const float* bandOther = quantap_spectrum_hop_state_mag_db(band.hop, 1);
    QUANTAP_NATIVE_EXPECT(bandDb != nullptr);
    QUANTAP_NATIVE_EXPECT(refDb != nullptr);
    QUANTAP_NATIVE_EXPECT(bandOther != nullptr);
    if (bandDb != nullptr && refDb != nullptr && bandOther != nullptr) {
        // Tone peak at bin 8 matches direct Mix FFT with zero boxcar droop or ultrasonic alias.
        QUANTAP_NATIVE_EXPECT(std::fabs(bandDb[8] - refDb[8]) < 0.05f);
        QUANTAP_NATIVE_EXPECT(std::fabs((bandDb[8] - bandOther[8]) - 6.0206f) < 0.1f);
    }
    quantap_spectrum_trio_destroy(&pipe);
    quantap_spectrum_trio_destroy(&band);
    quantap_spectrum_trio_destroy(&ref);
}

void testSpectrumRingClearsStaleSamplesOnRateSwitch() {
    QuantapSpectrumRing* ring = quantap_spectrum_ring_create(64, 64);
    QUANTAP_NATIVE_EXPECT(ring != nullptr);
    if (ring == nullptr) return;
    quantap_spectrum_ring_set_armed(ring, 1);
    std::vector<float> oldRate(32 * 2, 0.75f);
    std::vector<float> newRate(8 * 2, 0.25f);
    quantap_spectrum_ring_write_interleaved(ring, oldRate.data(), 32, 768000.0, 1, 400);
    quantap_spectrum_ring_write_interleaved(ring, newRate.data(), 8, 705600.0, 1, 50);
    std::vector<float> out(32 * 2, -1.f);
    double rate = 0;
    uint64_t seq = 0;
    const int got = quantap_spectrum_ring_copy_latest(ring, out.data(), 32, &rate, &seq);
    QUANTAP_NATIVE_EXPECT_EQ(got, 8);
    QUANTAP_NATIVE_EXPECT_DBL(rate, 705600.0);
    QUANTAP_NATIVE_EXPECT_FLOAT6(out[0], 0.25f);
    quantap_spectrum_ring_destroy(ring);
}

} // namespace

void testNullSetupIsCreatedAgainAtTheSameSize() {
    QuantapSpectrumFFTKernel* kernel = quantap_spectrum_fft_create();
    QUANTAP_NATIVE_EXPECT(kernel != nullptr);
    if (kernel == nullptr) return;
    quantap_spectrum_fft_kernel_set_size(kernel, 64, quantapSpectrumFFTWindowRectangular);
    QUANTAP_NATIVE_EXPECT(kernel->setup != nullptr);
    vDSP_destroy_fftsetupD(kernel->setup);
    kernel->setup = nullptr;
    quantap_spectrum_fft_kernel_set_size(kernel, 64, quantapSpectrumFFTWindowRectangular);
    QUANTAP_NATIVE_EXPECT(kernel->setup != nullptr);
    std::vector<float> interleaved(128, 0.f);
    interleaved[0] = 1.f;
    std::vector<double> mag(33, 0.0);
    quantap_spectrum_fft_kernel_load(kernel, interleaved.data());
    quantap_spectrum_fft_kernel_forward_loaded(kernel, quantapSpectrumFFTChannelLeft, mag.data());
    double energy = 0.0;
    for (double bin : mag) energy += bin * bin;
    QUANTAP_NATIVE_EXPECT(energy > 0.0);
    quantap_spectrum_fft_kernel_destroy(kernel);
}

int runSpectrumFFTLoadGridMeterPolicyTestsMore() {
    const int start = quantap::native_test::failureCount();
    testPaintPassbandFromPipeMatchesDirectPassbandAndGuards();
    testSpectrumRingClearsStaleSamplesOnRateSwitch();
    testNullSetupIsCreatedAgainAtTheSameSize();
    return quantap::native_test::failureCount() - start;
}

} // namespace more_section

int runSpectrumFFTLoadGridMeterPolicyTestsMore() { return more_section::runSpectrumFFTLoadGridMeterPolicyTestsMore(); }
