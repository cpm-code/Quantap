#include "AudioDeadlineShared.h"
#include "DSPBlockXInternal.h"
#include "DSPBlockInternal.hpp"
#include "DSPToneEQ.h"
#include "DSPToneCurveBridge.h"
#include "FileDecodeEncodeBridge.h"
#include "MixPlaybackBridge.h"
#include "NativeTestAssert.hpp"
#include "PCMRateConverter.h"
#include "UpsamplerDSP.h"

#include <array>
#include <cmath>
#include <complex>
#include <cstring>
#include <limits>
#include <vector>

namespace quantap_tone_mailbox_tests {

constexpr double kRate = kPCMRate44100;

struct Blobs {
    QuantapToneSOSCoeff sos{};
    std::array<double, 5> coef{};

    QuantapToneBlob make(bool peq, double rate = kRate) {
        QuantapToneBlob blob{};
        blob.trimGain = 1.0;
        blob.bypass = 1;
        blob.kind = "bypass";
        if (peq) {
            QUANTAP_NATIVE_EXPECT_EQ(quantap_tone_sos_make(0, 0, 1, 1000.0, 6.0, 1.0, rate, &sos), 1);
            coef = {sos.b0, sos.b1, sos.b2, sos.a1, sos.a2};
            blob.sos = coef.data();
            blob.nSections = 1;
            blob.bypass = 0;
            blob.kind = "peq";
        }
        return blob;
    }
};

// A stalled run thread fills the ring; the newest change still lands.
void testFullRingKeepsNewestChange() {
    for (double rate : kPCMRates) {
        for (double movedTo : kPCMRates) {
            if (quantap_hal_rate_matches(rate, movedTo) != 0) {
                continue;
            }
            QuantapToneEQ* eq = quantap_tone_eq_create(rate, 0);
            QUANTAP_NATIVE_EXPECT(eq != nullptr);
            if (eq == nullptr) return;
            toneEQAttach(eq);
            Blobs blobs;
            const QuantapToneBlob bypass = blobs.make(false, rate);
            for (size_t i = 0; i < QuantapToneEQ::kCommandSlots + 8; ++i) quantap_tone_eq_load(eq, &bypass);
            QUANTAP_NATIVE_EXPECT(eq->mailState.load() == QuantapToneEQ::kMailFull);
            const QuantapToneBlob moved = blobs.make(false, movedTo);
            quantap_tone_eq_move_rate(eq, movedTo, &moved);
            quantap_tone_eq_reset(eq);
            const QuantapToneBlob peq = blobs.make(true, movedTo);
            quantap_tone_eq_set_pending(eq, &peq);
            for (int i = 0; i < 4; ++i) toneEQServiceRT(eq);
            QUANTAP_NATIVE_EXPECT(eq->mailState.load() == QuantapToneEQ::kMailEmpty);
            QUANTAP_NATIVE_EXPECT_EQ(eq->commands.size(), static_cast<size_t>(0));
            QUANTAP_NATIVE_EXPECT(eq->current != nullptr && std::strcmp(eq->current->kind, "peq") == 0);
            QUANTAP_NATIVE_EXPECT_EQ(eq->sampleRate, movedTo);
            toneEQDetach(eq);
            quantap_tone_eq_destroy(eq);
        }
    }
}

// Detach with an overflow still held applies it on the control thread.
void testDetachAppliesHeldChange() {
    for (double rate : kPCMRates) {
        QuantapToneEQ* eq = quantap_tone_eq_create(rate, 0);
        QUANTAP_NATIVE_EXPECT(eq != nullptr);
        if (eq == nullptr) return;
        toneEQAttach(eq);
        Blobs blobs;
        const QuantapToneBlob bypass = blobs.make(false, rate);
        for (size_t i = 0; i < QuantapToneEQ::kCommandSlots; ++i) quantap_tone_eq_load(eq, &bypass);
        const QuantapToneBlob peq = blobs.make(true, rate);
        quantap_tone_eq_load(eq, &peq);
        toneEQDetach(eq);
        QUANTAP_NATIVE_EXPECT(eq->mailState.load() == QuantapToneEQ::kMailEmpty);
        QUANTAP_NATIVE_EXPECT(eq->current != nullptr && std::strcmp(eq->current->kind, "peq") == 0);
        quantap_tone_eq_destroy(eq);
    }
}

void testCrossfadeScratchFollowsTheLiveBlock() {
    constexpr int kBlock = 8192;
    for (double rate : kPCMRates) {
        QuantapToneEQ* eq = quantap_tone_eq_create(rate, 0);
        QUANTAP_NATIVE_EXPECT(eq != nullptr);
        if (eq == nullptr) return;
        QuantapDSPBlock* block = quantap_dsp_block_create(
            kBlock, 1, rate, 24, 0, 0.0, 0, nullptr, nullptr, nullptr, nullptr, eq, nullptr);
        QUANTAP_NATIVE_EXPECT(block != nullptr);
        QUANTAP_NATIVE_EXPECT_EQ(eq->blockHint, kBlock);
        std::vector<double> left((size_t)kBlock, 0.1);
        std::vector<double> right((size_t)kBlock, -0.1);
        quantap_tone_eq_process(eq, left.data(), right.data(), kBlock);
        Blobs blobs;
        const QuantapToneBlob peq = blobs.make(true, rate);
        quantap_tone_eq_set_pending(eq, &peq);
        quantap_tone_eq_process(eq, left.data(), right.data(), kBlock);
        QUANTAP_NATIVE_EXPECT(eq->crossfadeCount >= 1);
        quantap_dsp_block_destroy(block);
        quantap_tone_eq_destroy(eq);
    }
}

void testCrossfadeStatusKeepsAudibleKind() {
    struct Row {
        int fromPEQ;
        int processPending;
        const char* audible;
    };
    const Row rows[] = {
        {0, 1, "bypass"},
        {1, 1, "peq"},
        {0, 0, "peq"},
        {1, 0, "bypass"},
    };
    for (double rate : kPCMRates) {
        for (const Row& row : rows) {
            QuantapToneEQ* eq = quantap_tone_eq_create(rate, 0);
            QUANTAP_NATIVE_EXPECT(eq != nullptr);
            if (eq == nullptr) return;
            toneEQAttach(eq);
            Blobs blobs;
            const QuantapToneBlob from = blobs.make(row.fromPEQ != 0, rate);
            const QuantapToneBlob to = blobs.make(row.fromPEQ == 0, rate);
            quantap_tone_eq_load(eq, &from);
            std::vector<double> left(64, 0.1);
            std::vector<double> right(64, -0.1);
            quantap_tone_eq_process(eq, left.data(), right.data(), 64);
            quantap_tone_eq_set_pending(eq, &to);
            quantap_tone_eq_process(eq, left.data(), right.data(), 64);
            QuantapToneStatus st{};
            quantap_tone_eq_status(eq, &st);
            if (row.processPending != 0) {
                QUANTAP_NATIVE_EXPECT(st.crossfading != 0 || st.hasPending != 0);
                QUANTAP_NATIVE_EXPECT(std::strcmp(st.kind, row.audible) == 0);
            } else {
                const int need = quantap_tone_crossfade_history_frames(rate) +
                                 quantap_tone_crossfade_frames(rate);
                const int blocks = need / 64 + 8;
                for (int i = 0; i < blocks && (st.crossfading != 0 || st.hasPending != 0); ++i) {
                    quantap_tone_eq_process(eq, left.data(), right.data(), 64);
                    quantap_tone_eq_status(eq, &st);
                }
                QUANTAP_NATIVE_EXPECT_EQ(st.crossfading, 0);
                QUANTAP_NATIVE_EXPECT_EQ(st.hasPending, 0);
                QUANTAP_NATIVE_EXPECT(std::strcmp(st.kind, row.audible) == 0);
            }
            toneEQDetach(eq);
            quantap_tone_eq_destroy(eq);
        }
    }
}

void testOrfanidisHighFreqPeakAndSOSNaNRecovery() {
    // R1-DSP-1: Orfanidis 16 kHz +12 dB Q=2 at 48 kHz should evaluate to +12 dB within 0.05 dB.
    QuantapToneSOSCoeff c{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tone_sos_make(0, 1, 1, 16000.0, 12.0, 2.0, 48000.0, &c), 1);
    const double w = 2.0 * 3.14159265358979323846 * 16000.0 / 48000.0;
    const std::complex<double> z1 = std::polar(1.0, -w);
    const std::complex<double> z2 = std::polar(1.0, -2.0 * w);
    const std::complex<double> num = c.b0 + c.b1 * z1 + c.b2 * z2;
    const std::complex<double> den = 1.0 + c.a1 * z1 + c.a2 * z2;
    const double magDb = 20.0 * std::log10(std::abs(num / den));
    QUANTAP_NATIVE_EXPECT(std::fabs(magDb - 12.0) < 0.05);

    // R1-DSP-4a: A single NaN sample does not permanently latch SOS filter state.
    const double coeffs[5] = {c.b0, c.b1, c.b2, c.a1, c.a2};
    double stL[4] = {};
    double stR[4] = {};
    double l[4] = {0.1, std::numeric_limits<double>::quiet_NaN(), 0.2, 0.3};
    double r[4] = {0.1, 0.2, 0.3, 0.4};
    quantap_dsp_tone_eq_process_sos(coeffs, 1, stL, stR, l, r, 4);
    double lNext[4] = {0.2, 0.2, 0.2, 0.2};
    double rNext[4] = {0.2, 0.2, 0.2, 0.2};
    quantap_dsp_tone_eq_process_sos(coeffs, 1, stL, stR, lNext, rNext, 4);
    for (int i = 0; i < 4; ++i) {
        QUANTAP_NATIVE_EXPECT(std::isfinite(lNext[i]));
        QUANTAP_NATIVE_EXPECT(std::isfinite(rNext[i]));
    }
    // R2-DSP-1: Orfanidis 14 kHz +6 dB Q=0.7 at 44.1 kHz keeps 2 kHz skirt close to analog (~0.27 dB).
    QuantapToneSOSCoeff c14{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tone_sos_make(0, 1, 1, 14000.0, 6.0, 0.7, 44100.0, &c14), 1);
    const double w2k = 2.0 * 3.14159265358979323846 * 2000.0 / 44100.0;
    const std::complex<double> z1_2k = std::polar(1.0, -w2k);
    const std::complex<double> z2_2k = std::polar(1.0, -2.0 * w2k);
    const double mag2kDb = 20.0 * std::log10(std::abs((c14.b0 + c14.b1 * z1_2k + c14.b2 * z2_2k) / (1.0 + c14.a1 * z1_2k + c14.a2 * z2_2k)));
    QUANTAP_NATIVE_EXPECT(mag2kDb < 0.75);

    // R2-DSP-1: Wide dw >= pi (12 kHz, Q=0.5, +6 dB @ 44.1 kHz) falls back cleanly to a finite stable SOS.
    QuantapToneSOSCoeff cWide{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tone_sos_make(0, 1, 1, 12000.0, 6.0, 0.5, 44100.0, &cWide), 1);
    QUANTAP_NATIVE_EXPECT(std::isfinite(cWide.b0) && std::fabs(cWide.a2) < 1.0);

    // R2-DSP-2: Cepstral liftered-phase (alpha=0.5) preserves anti-causal taps and >50 dB stopband rejection.
    constexpr long kTaps = 127;
    std::vector<double> taps(kTaps, 0.0);
    const long mid = (kTaps - 1) / 2;
    constexpr double kPi = 3.14159265358979323846;
    double sum = 0.0;
    for (long i = 0; i < kTaps; ++i) {
        const long k = i - mid;
        const double w = 0.5 * (1.0 - std::cos(2.0 * kPi * (double)i / (double)(kTaps - 1)));
        const double s = k == 0 ? 0.25 : std::sin(0.25 * kPi * (double)k) / (kPi * (double)k);
        taps[(size_t)i] = w * s;
        sum += taps[(size_t)i];
    }
    for (double& v : taps) v /= sum;
    quantap_dsp_make_liftered_phase(taps.data(), kTaps, 0.5);
    double maxStop = 0.0;
    for (int b = 128; b < 256; ++b) {
        const double omega = kPi * (double)b / 256.0;
        std::complex<double> acc(0.0, 0.0);
        for (long i = 0; i < kTaps; ++i) {
            acc += taps[(size_t)i] * std::polar(1.0, -omega * (double)i);
        }
        maxStop = std::max(maxStop, std::abs(acc));
    }
    QUANTAP_NATIVE_EXPECT(20.0 * std::log10(std::max(maxStop, 1e-12)) < -50.0);

    // R3-DSP-1: quantap_ir_resample preserves pre-roll so unit impulse DC sum is ~1.0 at 48 -> 96 kHz.
    std::vector<double> impulseIn(64, 0.0);
    impulseIn[0] = 1.0;
    const int lead = quantap_ir_resample_lead(48000.0, 96000.0);
    QUANTAP_NATIVE_EXPECT(lead > 0);
    std::vector<double> impulseOut((size_t)(128 + lead), 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_ir_resample(impulseIn.data(), (int)impulseIn.size(), 48000.0, 96000.0, impulseOut.data(), (int)impulseOut.size()),
        (int)impulseOut.size());
    double irSum = 0.0;
    for (double v : impulseOut) irSum += v;
    QUANTAP_NATIVE_EXPECT(std::fabs(irSum - 1.0) < 0.01);

    // R3-DSP-4: labeledNumber must not match trailing 'Q' inside HPQ/PEQ tokens.
    const QuantapToneImportFilter parsed = quantap_tone_import_filter_line("Filter 1: ON HPQ 12 dB Fc 80 Hz Q 0.707");
    QUANTAP_NATIVE_EXPECT_EQ(parsed.ok, 1);
    QUANTAP_NATIVE_EXPECT(std::fabs(parsed.q - 0.707) < 1e-6);

    // R3-HAL-3: leading digital silence must not force low-aligned 24-in-32 to be classified high-aligned.
    std::vector<uint8_t> low24(520u * 4u, 0);
    low24[512u * 4u] = 0x55;
    low24[512u * 4u + 1] = 0x33;
    low24[512u * 4u + 2] = 0x11;
    low24[512u * 4u + 3] = 0x00;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_bitexact_wav_is_high_aligned(low24.data(), 520, 4), 0);
}

} // namespace quantap_tone_mailbox_tests

QUANTAP_NATIVE_TEST_VOID(DSPToneMailboxTests) {
    quantap_tone_mailbox_tests::testFullRingKeepsNewestChange();
    quantap_tone_mailbox_tests::testDetachAppliesHeldChange();
    quantap_tone_mailbox_tests::testCrossfadeScratchFollowsTheLiveBlock();
    quantap_tone_mailbox_tests::testCrossfadeStatusKeepsAudibleKind();
    quantap_tone_mailbox_tests::testOrfanidisHighFreqPeakAndSOSNaNRecovery();
}
