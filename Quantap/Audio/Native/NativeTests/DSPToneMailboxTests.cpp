#include "AudioDeadlineShared.h"
#include "DSPBlockXInternal.h"
#include "DSPBlockInternal.hpp"
#include "DSPToneEQ.h"
#include "DSPToneCurveBridge.h"
#include "DSPToneSynthesis.hpp"
#include "SourceToSink.h"
#include "SourceToSinkAB.hpp"
#include "SourceToSinkInternal.hpp"
#include "SourceToSinkInternalHAL.hpp"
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

std::string statusKind(const QuantapToneEQ* eq) {
    QuantapToneStatus st{};
    quantap_tone_eq_status(eq, &st);
    return st.kind;
}

void testToneSpecResynthesizesOnRateChangeInCpp() {
    QuantapDSPToneBand bands[2]{};
    bands[0] = QuantapDSPToneBand{1, quantapDSPTonePeak, 1, -1, 1000.0, 3.0, 1.0};
    bands[1] = QuantapDSPToneBand{1, quantapDSPToneHighShelf, 0, -1, 8000.0, -2.0, 0.707};

    // 1. PEQ minimum-phase across 44.1 -> 96 -> 192 kHz with zero Swift round-trip.
    QuantapToneSpec peqMin{};
    peqMin.on = 1;
    peqMin.trimDb = -6.0;
    peqMin.linearPhase = 0;
    peqMin.bands = bands;
    peqMin.bandCount = 2;
    quantap_source_to_sink_stage_tone_spec(0, &peqMin);

    for (double hz : {44100.0, 96000.0, 192000.0}) {
        QuantapToneEQ* eq = quantap_tone_eq_create(hz, 1);
        QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::halAttachTone(eq, hz), 1);
        int32_t stale = -1;
        QUANTAP_NATIVE_EXPECT_DBL(quantap_source_to_sink_tone_rate(&stale), hz);
        QUANTAP_NATIVE_EXPECT_EQ(stale, 0);
        QUANTAP_NATIVE_EXPECT(statusKind(eq) == "sos 2");
        QUANTAP_NATIVE_EXPECT_EQ(quantap_tone_eq_group_delay_tap_frames(eq), 0);
        quantap::sourcesink::halDetachTone(eq);
    }

    // 2. PEQ linear-phase across 44.1 -> 96 -> 192 kHz: group delay scales with rate.
    QuantapToneSpec peqLin = peqMin;
    peqLin.linearPhase = 1;
    quantap_source_to_sink_stage_tone_spec(0, &peqLin);

    int prevDelay = 0;
    for (double hz : {44100.0, 96000.0, 192000.0}) {
        QuantapToneEQ* eq = quantap_tone_eq_create(hz, 1);
        QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::halAttachTone(eq, hz), 1);
        QUANTAP_NATIVE_EXPECT(statusKind(eq) == "linear-peq");
        const int delay = quantap_tone_eq_group_delay_tap_frames(eq);
        QUANTAP_NATIVE_EXPECT(delay > prevDelay);
        prevDelay = delay;
        quantap::sourcesink::halDetachTone(eq);
    }

    // 3. Graphic EQ (min-phase & linear-phase) across rate changes.
    QuantapDSPToneGraphicNode nodes[3] = {{60.0, 2.0}, {1000.0, -3.0}, {12000.0, 1.5}};
    QuantapToneSpec geq{};
    geq.on = 1;
    geq.trimDb = -3.0;
    geq.linearPhase = 1;
    geq.nodes = nodes;
    geq.nodeCount = 3;
    quantap_source_to_sink_stage_tone_spec(0, &geq);
    {
        QuantapToneEQ* eq44 = quantap_tone_eq_create(44100.0, 1);
        QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::halAttachTone(eq44, 44100.0), 1);
        QUANTAP_NATIVE_EXPECT(statusKind(eq44) == "linear-graphic");
        const int d44 = quantap_tone_eq_group_delay_tap_frames(eq44);
        quantap::sourcesink::halDetachTone(eq44);

        QuantapToneEQ* eq96 = quantap_tone_eq_create(96000.0, 1);
        QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::halAttachTone(eq96, 96000.0), 1);
        QUANTAP_NATIVE_EXPECT(statusKind(eq96) == "linear-graphic");
        QUANTAP_NATIVE_EXPECT(quantap_tone_eq_group_delay_tap_frames(eq96) > d44);
        quantap::sourcesink::halDetachTone(eq96);
    }

    geq.linearPhase = 0;
    quantap_source_to_sink_stage_tone_spec(0, &geq);
    {
        QuantapToneEQ* eq = quantap_tone_eq_create(96000.0, 1);
        QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::halAttachTone(eq, 96000.0), 1);
        QUANTAP_NATIVE_EXPECT(statusKind(eq).rfind("graphic ", 0) == 0);
        quantap::sourcesink::halDetachTone(eq);
    }

    // 4. Convolution IR (stereo) resamples from 48 kHz to 96 kHz; missing IR falls back to bypass.
    std::vector<double> irL(64, 0.0);
    std::vector<double> irR(64, 0.0);
    irL[0] = 1.0;
    irR[0] = 0.5;
    QuantapToneSpec conv{};
    conv.on = 1;
    conv.trimDb = 0.0;
    conv.hasConvolution = 1;
    conv.irSampleRate = 48000.0;
    conv.irLeft = irL.data();
    conv.irRight = irR.data();
    conv.irTapCount = 64;
    quantap_source_to_sink_stage_tone_spec(0, &conv);
    {
        QuantapToneEQ* eq = quantap_tone_eq_create(96000.0, 1);
        QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::halAttachTone(eq, 96000.0), 1);
        QUANTAP_NATIVE_EXPECT(statusKind(eq) == "convolution 128");
        quantap::sourcesink::halDetachTone(eq);
    }
    conv.irLeft = nullptr;
    conv.irRight = nullptr;
    conv.irTapCount = 0;
    quantap_source_to_sink_stage_tone_spec(0, &conv);
    {
        QuantapToneEQ* eq = quantap_tone_eq_create(48000.0, 1);
        QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::halAttachTone(eq, 48000.0), 1);
        QUANTAP_NATIVE_EXPECT(statusKind(eq) == "bypass");
        quantap::sourcesink::halDetachTone(eq);
    }

    // 5. Trim-only & bypass + live push while attached + compare tone spec on rate change.
    QuantapToneSpec trimOnly{};
    trimOnly.on = 1;
    trimOnly.trimDb = -6.020599913279624; // ~0.5 linear
    quantap_source_to_sink_stage_tone_spec(0, &trimOnly);
    QuantapToneEQ* live = quantap_tone_eq_create(44100.0, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::halAttachTone(live, 44100.0), 1);
    QUANTAP_NATIVE_EXPECT(statusKind(live) == "trim");
    double l = 1.0, r = 1.0;
    quantap_tone_eq_process(live, &l, &r, 1);
    QUANTAP_NATIVE_EXPECT(std::fabs(l - 0.5) < 1e-4);
    QUANTAP_NATIVE_EXPECT(std::fabs(r - 0.5) < 1e-4);

    // Live spec push updates attached EQ immediately.
    quantap_source_to_sink_stage_tone_spec(0, &peqMin);
    QUANTAP_NATIVE_EXPECT(statusKind(live) == "sos 2");

    // Compare tone spec synthesizes on demand at new rate without Swift round-trip.
    quantap_source_to_sink_stage_tone_spec(1, &peqLin);
    int32_t stale = -1;
    quantap_source_to_sink_tone_rate(&stale);
    QUANTAP_NATIVE_EXPECT_EQ(stale, 0);
    QuantapToneEQ* cmp = quantap::sourcesink::halCompareTone(192000.0, false, true);
    QUANTAP_NATIVE_EXPECT(cmp != nullptr);
    QUANTAP_NATIVE_EXPECT(statusKind(cmp) == "linear-peq");
    quantap::sourcesink::halDetachCompareTone(cmp);
    quantap_source_to_sink_stage_tone_spec(1, nullptr);

    // Off spec -> bypass.
    QuantapToneSpec off{};
    off.on = 0;
    off.trimDb = -6.0;
    off.bands = bands;
    off.bandCount = 2;
    quantap_source_to_sink_stage_tone_spec(0, &off);
    QUANTAP_NATIVE_EXPECT(statusKind(live) == "bypass");
    quantap::sourcesink::halDetachTone(live);
}

void testToneSpecEdgeCasesAndCompareMirror() {
    // Non-monotonic graphic nodes synthesize identically to sorted nodes.
    QuantapDSPToneGraphicNode unsorted[3] = {{12000.0, 1.5}, {60.0, 2.0}, {1000.0, -3.0}};
    QuantapDSPToneGraphicNode sorted[3] = {{60.0, 2.0}, {1000.0, -3.0}, {12000.0, 1.5}};
    QuantapToneSpec specA{};
    specA.on = 1;
    specA.linearPhase = 1;
    specA.nodes = unsorted;
    specA.nodeCount = 3;
    QuantapToneSpec specB = specA;
    specB.nodes = sorted;
    const auto builtA = quantap::dsp::synthesizeToneBlob(quantap::dsp::copyToneSpec(specA), 96000.0);
    const auto builtB = quantap::dsp::synthesizeToneBlob(quantap::dsp::copyToneSpec(specB), 96000.0);
    QUANTAP_NATIVE_EXPECT(builtA.kind == "linear-graphic");
    QUANTAP_NATIVE_EXPECT_EQ(builtA.ir.size(), builtB.ir.size());
    for (size_t i = 0; i < builtA.ir.size(); ++i) {
        QUANTAP_NATIVE_EXPECT_DBL(builtA.ir[i], builtB.ir[i]);
    }

    // Multi-slope high-cut / low-cut bands (6, 18, 24, 30 dB/oct) produce expected SOS section counts.
    const int slopes[] = {6, 18, 24, 30};
    const int wantSections[] = {1, 2, 2, 3};
    for (int i = 0; i < 4; ++i) {
        QuantapDSPToneBand b{1, quantapDSPToneHighCut, 0, slopes[i], 4000.0, 0.0, 0.707};
        QuantapToneSpec sp{};
        sp.on = 1;
        sp.linearPhase = 0;
        sp.bands = &b;
        sp.bandCount = 1;
        const auto built = quantap::dsp::synthesizeToneBlob(quantap::dsp::copyToneSpec(sp), 48000.0);
        QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(built.sos.size() / 5), wantSections[i]);
        QUANTAP_NATIVE_EXPECT_EQ(built.bypass, 0);
    }

    // Extreme convolution rate ratio clamps output count without signed integer overflow UB.
    std::vector<double> tinyIR(4, 0.0);
    tinyIR[0] = 1.0;
    QuantapToneSpec extremeConv{};
    extremeConv.on = 1;
    extremeConv.hasConvolution = 1;
    extremeConv.irSampleRate = 1e-100;
    extremeConv.irLeft = tinyIR.data();
    extremeConv.irTapCount = 4;
    const auto extremeBuilt = quantap::dsp::synthesizeToneBlob(quantap::dsp::copyToneSpec(extremeConv), 192000.0);
    QUANTAP_NATIVE_EXPECT(extremeBuilt.ir.size() <= 65536u);

    // Compare tone mirror receives live spec pushes at both matching and mismatched rates.
    QuantapDSPToneBand band{1, quantapDSPTonePeak, 1, -1, 1000.0, 3.0, 1.0};
    QuantapToneSpec peqMin{};
    peqMin.on = 1;
    peqMin.linearPhase = 0;
    peqMin.bands = &band;
    peqMin.bandCount = 1;
    quantap_source_to_sink_stage_tone_spec(0, &peqMin);

    QuantapToneEQ* live = quantap_tone_eq_create(48000.0, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::halAttachTone(live, 48000.0), 1);
    QuantapToneEQ* mirror = quantap::sourcesink::halCompareTone(96000.0, false, false);
    QUANTAP_NATIVE_EXPECT(mirror != nullptr);
    QUANTAP_NATIVE_EXPECT(statusKind(mirror) == "sos 1");

    QuantapToneSpec peqLin = peqMin;
    peqLin.linearPhase = 1;
    quantap_source_to_sink_stage_tone_spec(0, &peqLin);
    QUANTAP_NATIVE_EXPECT(statusKind(live) == "linear-peq");
    QUANTAP_NATIVE_EXPECT(statusKind(mirror) == "linear-peq");
    QUANTAP_NATIVE_EXPECT(
        quantap_tone_eq_group_delay_tap_frames(mirror) > quantap_tone_eq_group_delay_tap_frames(live));

    quantap::sourcesink::halDetachCompareTone(mirror);
    QuantapToneSpec off{};
    off.on = 0;
    quantap_source_to_sink_stage_tone_spec(0, &off);
    quantap::sourcesink::halDetachTone(live);
}

void testToneSpecEvaluateMagnitudeMatchesSynthesis() {
    QuantapDSPToneBand bands[2]{};
    bands[0] = QuantapDSPToneBand{1, quantapDSPTonePeak, 1, -1, 1000.0, 6.0, 1.0};
    bands[1] = QuantapDSPToneBand{1, quantapDSPToneLowShelf, 0, -1, 120.0, -3.0, 0.707};

    // 1. PEQ trace, single-point, peak, and meanDb agree across linear and min phase.
    QuantapToneSpec peq{};
    peq.on = 1;
    peq.trimDb = -2.0;
    peq.linearPhase = 1;
    peq.bands = bands;
    peq.bandCount = 2;

    double hz[65]{};
    double db[65]{};
    QuantapToneMagnitudeResult traceRes{};
    quantap_tone_spec_evaluate_magnitude(&peq, 48000.0, 20.0, 20000.0, 64, 1000.0, hz, db, 65, &traceRes);
    QUANTAP_NATIVE_EXPECT_EQ(traceRes.traceWritten, 65);
    QUANTAP_NATIVE_EXPECT(std::fabs(traceRes.pointDb - 4.0) < 0.35);
    QUANTAP_NATIVE_EXPECT(std::isfinite(traceRes.meanDb));

    QuantapToneMagnitudeResult peakRes{};
    quantap_tone_spec_evaluate_magnitude(&peq, 48000.0, 20.0, 20000.0, 128, 0.0, nullptr, nullptr, 0, &peakRes);
    QUANTAP_NATIVE_EXPECT(peakRes.peakHz > 700.0 && peakRes.peakHz < 1400.0);
    QUANTAP_NATIVE_EXPECT(std::fabs(peakRes.peakDb - 4.0) < 0.35);

    // 2. Graphic EQ evaluates interpolated nodes + trim without synthesizing FIR.
    QuantapDSPToneGraphicNode nodes[3] = {{60.0, 0.0}, {1000.0, -4.0}, {16000.0, 0.0}};
    QuantapToneSpec geq{};
    geq.on = 1;
    geq.trimDb = -2.0;
    geq.linearPhase = 1;
    geq.nodes = nodes;
    geq.nodeCount = 3;
    QuantapToneMagnitudeResult geqRes{};
    quantap_tone_spec_evaluate_magnitude(&geq, 48000.0, 20.0, 20000.0, 0, 1000.0, nullptr, nullptr, 0, &geqRes);
    QUANTAP_NATIVE_EXPECT(std::fabs(geqRes.pointDb - -6.0) < 0.05);

    // 3. Convolution IR resamples from 48 kHz to 96 kHz and evaluates DFT magnitude.
    std::vector<double> halfGainIR(64, 0.0);
    halfGainIR[32] = 0.5;
    QuantapToneSpec conv{};
    conv.on = 1;
    conv.trimDb = 0.0;
    conv.hasConvolution = 1;
    conv.irSampleRate = 48000.0;
    conv.irLeft = halfGainIR.data();
    conv.irTapCount = 64;
    QuantapToneMagnitudeResult convRes{};
    quantap_tone_spec_evaluate_magnitude(&conv, 96000.0, 20.0, 20000.0, 32, 1000.0, nullptr, nullptr, 0, &convRes);
    QUANTAP_NATIVE_EXPECT(std::fabs(convRes.pointDb - -6.0206) < 0.15);
    QUANTAP_NATIVE_EXPECT(std::fabs(convRes.peakDb - -6.0206) < 0.15);

    // 4. Bypass / off / null / non-finite sampleRate edge cases stay safe and flat 0 dB.
    QuantapToneSpec off = peq;
    off.on = 0;
    QuantapToneMagnitudeResult offRes{};
    quantap_tone_spec_evaluate_magnitude(&off, 48000.0, 20.0, 20000.0, 8, 1000.0, hz, db, 9, &offRes);
    QUANTAP_NATIVE_EXPECT_EQ(offRes.traceWritten, 9);
    QUANTAP_NATIVE_EXPECT_DBL(offRes.pointDb, 0.0);
    QUANTAP_NATIVE_EXPECT_DBL(offRes.meanDb, 0.0);

    QuantapToneMagnitudeResult nullRes{};
    quantap_tone_spec_evaluate_magnitude(nullptr, NAN, 0.0, 0.0, 0, 1000.0, nullptr, nullptr, 0, &nullRes);
    QUANTAP_NATIVE_EXPECT_EQ(nullRes.traceWritten, 0);
    QUANTAP_NATIVE_EXPECT_DBL(nullRes.pointDb, 0.0);
}

double processDC(QuantapToneEQ* eq, int frames) {
    double outL = 0.0;
    for (int i = 0; i < frames; ++i) {
        double l = 1.0, r = 1.0;
        quantap_tone_eq_process(eq, &l, &r, 1);
        outL = l;
    }
    return outL;
}

void testGaplessTrackPreGainPromoteAndClear() {
    QuantapToneSpec off{};
    off.on = 0;
    quantap_source_to_sink_stage_track_pre_gain(0.0, 1, -6.020599913279624);
    quantap_source_to_sink_stage_tone_spec(0, &off);
    quantap_source_to_sink_stage_tone_spec(1, &off);

    QuantapToneEQ* live = quantap_tone_eq_create(48000.0, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::halAttachTone(live, 48000.0), 1);
    QuantapToneEQ* mirror = quantap::sourcesink::halCompareTone(48000.0, false, false);
    QuantapToneEQ* customCmp = quantap::sourcesink::halCompareTone(48000.0, false, true);
    QUANTAP_NATIVE_EXPECT(statusKind(live) == "bypass");
    QUANTAP_NATIVE_EXPECT(std::fabs(processDC(live, 64) - 1.0) < 1e-4);

    // Gapless transition Track A -> Track B applies -6.02 dB (~0.5 linear) across live, mirror, and custom compare.
    quantap::sourcesink::halPromoteNextTrackPreGain();
    QUANTAP_NATIVE_EXPECT(statusKind(live) == "trim");
    QUANTAP_NATIVE_EXPECT(statusKind(customCmp) == "trim");
    QUANTAP_NATIVE_EXPECT(std::fabs(processDC(live, 8192) - 0.5) < 1e-3);
    QUANTAP_NATIVE_EXPECT(std::fabs(processDC(customCmp, 8192) - 0.5) < 1e-3);

    // 2. Edit base PEQ while Track B plays and Track C (0 dB) is pre-armed: Track B retains -6.02 dB,
    //    then gapless promote to Track C keeps the edited PEQ curve without Track B's -6.02 dB trim.
    QuantapToneSpec baseTrim{};
    baseTrim.on = 1;
    baseTrim.trimDb = -6.020599913279624;
    quantap_source_to_sink_stage_tone_spec(0, &baseTrim);
    quantap_source_to_sink_stage_track_pre_gain(-6.020599913279624, 1, 0.0);
    // Track B: base -6.02 dB + preGain -6.02 dB = -12.04 dB (~0.25 linear).
    QUANTAP_NATIVE_EXPECT(std::fabs(processDC(live, 8192) - 0.25) < 1e-3);

    quantap::sourcesink::halPromoteNextTrackPreGain();
    // Track C: base -6.02 dB + preGain 0 dB = -6.02 dB (~0.5 linear).
    QUANTAP_NATIVE_EXPECT(std::fabs(processDC(live, 8192) - 0.5) < 1e-3);

    // 3. halClearNextTrackPreGain prevents stale promotion.
    quantap_source_to_sink_stage_track_pre_gain(0.0, 1, -12.0);
    quantap::sourcesink::halClearNextTrackPreGain();
    quantap::sourcesink::halPromoteNextTrackPreGain();
    QUANTAP_NATIVE_EXPECT(std::fabs(processDC(live, 8192) - 0.5) < 1e-3);

    // 4. halResetTrackPreGain clears active and next pre-gain (e.g. on upstream source switch).
    quantap_source_to_sink_stage_tone_spec(0, &off);
    quantap_source_to_sink_stage_track_pre_gain(-6.020599913279624, 1, -12.0);
    QUANTAP_NATIVE_EXPECT(std::fabs(processDC(live, 8192) - 0.5) < 1e-3);
    quantap::sourcesink::halResetTrackPreGain();
    QUANTAP_NATIVE_EXPECT(std::fabs(processDC(live, 8192) - 1.0) < 1e-3);
    quantap::sourcesink::halPromoteNextTrackPreGain();
    QUANTAP_NATIVE_EXPECT(std::fabs(processDC(live, 8192) - 1.0) < 1e-3);

    quantap::sourcesink::halDetachCompareTone(customCmp);
    quantap::sourcesink::halDetachCompareTone(mirror);
    quantap_source_to_sink_stage_tone_spec(1, nullptr);
    quantap_source_to_sink_stage_tone_spec(0, &off);
    quantap_source_to_sink_stage_track_pre_gain(0.0, 0, 0.0);
    quantap::sourcesink::halDetachTone(live);
}

void testTrackPreGainBeforeToneSpecStaging() {
    quantap_source_to_sink_stage_track_pre_gain(0.0, 1, -6.020599913279624);
    QuantapToneEQ* live = quantap_tone_eq_create(48000.0, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::halAttachTone(live, 48000.0), 1);
    QUANTAP_NATIVE_EXPECT(std::fabs(processDC(live, 64) - 1.0) < 1e-4);

    quantap::sourcesink::halPromoteNextTrackPreGain();
    QUANTAP_NATIVE_EXPECT(statusKind(live) == "trim");
    QUANTAP_NATIVE_EXPECT(std::fabs(processDC(live, 8192) - 0.5) < 1e-3);

    quantap::sourcesink::halResetTrackPreGain();
    QUANTAP_NATIVE_EXPECT(std::fabs(processDC(live, 8192) - 1.0) < 1e-3);
    quantap::sourcesink::halDetachTone(live);
}

void expectSplitBlock(
    QuantapToneEQ* eq, int block, uint64_t startByte, int split, double beforeGain, double afterGain) {
    std::vector<double> l(block, 1.0), r(block, 1.0);
    toneEQProcessRT(eq, l.data(), r.data(), block, startByte, true);
    for (int i = 0; i < block; ++i) {
        const double want = i < split ? beforeGain : afterGain;
        QUANTAP_NATIVE_EXPECT(std::fabs(l[static_cast<size_t>(i)] - want) < 1e-4);
        QUANTAP_NATIVE_EXPECT(std::fabs(r[static_cast<size_t>(i)] - want) < 1e-4);
    }
}

void testSampleExactScheduledPreGainBoundaryAndReset() {
    QuantapToneSpec off{};
    off.on = 0;
    quantap_source_to_sink_stage_tone_spec(0, &off);
    quantap_source_to_sink_stage_tone_spec(1, &off);
    quantap_source_to_sink_stage_track_pre_gain(0.0, 1, -6.020599913279624);

    QuantapToneEQ* live = quantap_tone_eq_create(48000.0, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::halAttachTone(live, 48000.0), 1);
    QuantapToneEQ* mirror = quantap::sourcesink::halCompareTone(48000.0, false, false);
    QuantapToneEQ* customCmp = quantap::sourcesink::halCompareTone(48000.0, false, true);
    for (QuantapToneEQ* eq : {live, mirror, customCmp}) toneEQAttach(eq);

    constexpr int kBlock = 256;
    constexpr int kSplit = 137;
    quantap::sourcesink::halPromoteNextTrackPreGainAt(static_cast<uint64_t>(kBlock + kSplit) * 8u);
    for (QuantapToneEQ* eq : {live, mirror, customCmp}) {
        expectSplitBlock(eq, kBlock, 0u, kBlock, 1.0, 1.0);
        expectSplitBlock(eq, kBlock, static_cast<uint64_t>(kBlock) * 8u, kSplit, 1.0, 0.5);
    }

    quantap_source_to_sink_stage_track_pre_gain(0.0, 1, -12.041199826559248);
    quantap::sourcesink::halPromoteNextTrackPreGainAt(static_cast<uint64_t>(kBlock * 10) * 8u);
    quantap::sourcesink::halResetTrackPreGain();
    std::vector<double> l(kBlock, 1.0), r(kBlock, 1.0);
    for (int blk = 0; blk < 20; ++blk) {
        std::fill(l.begin(), l.end(), 1.0);
        std::fill(r.begin(), r.end(), 1.0);
        toneEQProcessRT(live, l.data(), r.data(), kBlock, static_cast<uint64_t>(blk * kBlock) * 8u, true);
    }
    QUANTAP_NATIVE_EXPECT(std::fabs(l.back() - 1.0) < 1e-3);

    for (QuantapToneEQ* eq : {customCmp, mirror, live}) toneEQDetach(eq);
    quantap::sourcesink::halDetachCompareTone(customCmp);
    quantap::sourcesink::halDetachCompareTone(mirror);
    quantap_source_to_sink_stage_tone_spec(1, nullptr);
    quantap_source_to_sink_stage_tone_spec(0, &off);
    quantap_source_to_sink_stage_track_pre_gain(0.0, 0, 0.0);
    quantap::sourcesink::halDetachTone(live);
}

void testScheduledBoundaryNullCurrentMultiSplitAndSOS() {
    constexpr int kBlock = 256;
    QuantapToneEQ* eq = quantap_tone_eq_create(48000.0, 1);
    toneEQAttach(eq);

    // 1. eq->current == nullptr + two scheduled boundaries in one block ([0,64)=1.0, [64,192)=0.5, [192,256)=0.25).
    QuantapToneBlob bHalf{};
    bHalf.trimGain = 0.5;
    bHalf.kind = "trim";
    QuantapToneBlob bQuarter = bHalf;
    bQuarter.trimGain = 0.25;
    quantap_tone_eq_push_scheduled(eq, &bHalf, 64u * 8u);
    quantap_tone_eq_push_scheduled(eq, &bQuarter, 192u * 8u);
    std::vector<double> l(kBlock, 1.0), r(kBlock, 1.0);
    toneEQProcessRT(eq, l.data(), r.data(), kBlock, 0u, true);
    for (int i = 0; i < kBlock; ++i) {
        QUANTAP_NATIVE_EXPECT(std::fabs(l[static_cast<size_t>(i)] - (i < 64 ? 1.0 : (i < 192 ? 0.5 : 0.25))) < 1e-6);
    }

    // 2. Active IIR SOS preserves filter state across an in-place scheduled trim switch.
    const double lpSOS[5] = {0.2, 0.2, 0.0, -0.6, 0.0};
    QuantapToneBlob sosA{};
    sosA.trimGain = 1.0;
    sosA.sos = lpSOS;
    sosA.nSections = 1;
    sosA.kind = "iir";
    QuantapToneBlob sosB = sosA;
    sosB.trimGain = 0.5;
    QuantapToneEQ* ref = quantap_tone_eq_create(48000.0, 1);
    toneEQAttach(ref);
    quantap_tone_eq_load(eq, &sosA);
    quantap_tone_eq_load(ref, &sosA);
    quantap_tone_eq_push_scheduled(eq, &sosB, static_cast<uint64_t>(kBlock + 64) * 8u);

    std::vector<double> refL(kBlock, 1.0), refR(kBlock, 1.0);
    l.assign(kBlock, 1.0);
    r.assign(kBlock, 1.0);
    toneEQProcessRT(eq, l.data(), r.data(), kBlock, 0u, true);
    toneEQProcessRT(ref, refL.data(), refR.data(), kBlock, 0u, true);
    l.assign(kBlock, 1.0);
    r.assign(kBlock, 1.0);
    refL.assign(kBlock, 1.0);
    std::fill(refL.begin() + 64, refL.end(), 0.5);
    refR = refL;
    toneEQProcessRT(eq, l.data(), r.data(), kBlock, static_cast<uint64_t>(kBlock) * 8u, true);
    toneEQProcessRT(ref, refL.data(), refR.data(), kBlock, static_cast<uint64_t>(kBlock) * 8u, true);
    for (int i = 0; i < kBlock; ++i) QUANTAP_NATIVE_EXPECT(std::fabs(l[static_cast<size_t>(i)] - refL[static_cast<size_t>(i)]) < 1e-12);

    toneEQDetach(ref);
    toneEQDetach(eq);
    quantap_tone_eq_destroy(ref);
    quantap_tone_eq_destroy(eq);
}

void testCompareBypassTonePromotesPreGainAtBoundary() {
    constexpr int kBlock = 128;
    constexpr int kSplit = 47;
    // Stage an earlier preset first to confirm bypass compare ToneEQ starts flat and ignores stale curves.
    QuantapToneSpec stalePreset{};
    stalePreset.on = 1;
    stalePreset.trimDb = -12.041199826559248;
    quantap_source_to_sink_stage_tone_spec(1, &stalePreset);
    quantap_source_to_sink_stage_track_pre_gain(0.0, 1, -6.020599913279624);

    QuantapToneEQ* cmp = quantap::sourcesink::halCompareTone(48000.0, true, false);
    QUANTAP_NATIVE_EXPECT(cmp != nullptr);
    toneEQAttach(cmp);
    QUANTAP_NATIVE_EXPECT(statusKind(cmp) == "bypass");

    // Promote 0 dB -> -6.02 dB -> 0 dB at exact sample boundaries without rebuilding cmp.
    quantap::sourcesink::halPromoteNextTrackPreGainAt(static_cast<uint64_t>(kSplit) * 8u);
    expectSplitBlock(cmp, kBlock, 0u, kSplit, 1.0, 0.5);

    quantap_source_to_sink_stage_track_pre_gain(-6.020599913279624, 1, 0.0);
    quantap::sourcesink::halPromoteNextTrackPreGainAt(static_cast<uint64_t>(kBlock + kSplit) * 8u);
    expectSplitBlock(cmp, kBlock, static_cast<uint64_t>(kBlock) * 8u, kSplit, 0.5, 1.0);

    toneEQDetach(cmp);
    quantap::sourcesink::halDetachCompareTone(cmp);
    quantap_source_to_sink_stage_tone_spec(1, nullptr);
    quantap_source_to_sink_stage_track_pre_gain(0.0, 0, 0.0);
}

} // namespace quantap_tone_mailbox_tests

QUANTAP_NATIVE_TEST_VOID(DSPToneMailboxTests) {
    quantap_tone_mailbox_tests::testTrackPreGainBeforeToneSpecStaging();
    quantap_tone_mailbox_tests::testSampleExactScheduledPreGainBoundaryAndReset();
    quantap_tone_mailbox_tests::testScheduledBoundaryNullCurrentMultiSplitAndSOS();
    quantap_tone_mailbox_tests::testCompareBypassTonePromotesPreGainAtBoundary();
    quantap_tone_mailbox_tests::testFullRingKeepsNewestChange();
    quantap_tone_mailbox_tests::testDetachAppliesHeldChange();
    quantap_tone_mailbox_tests::testCrossfadeScratchFollowsTheLiveBlock();
    quantap_tone_mailbox_tests::testCrossfadeStatusKeepsAudibleKind();
    quantap_tone_mailbox_tests::testOrfanidisHighFreqPeakAndSOSNaNRecovery();
    quantap_tone_mailbox_tests::testToneSpecResynthesizesOnRateChangeInCpp();
    quantap_tone_mailbox_tests::testToneSpecEdgeCasesAndCompareMirror();
    quantap_tone_mailbox_tests::testToneSpecEvaluateMagnitudeMatchesSynthesis();
    quantap_tone_mailbox_tests::testGaplessTrackPreGainPromoteAndClear();
}
