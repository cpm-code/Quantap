#include "NativeTestAssert.hpp"

#include "AudioDeadlineShared.h"
#include "SilenceKindBridgeTestSupport.hpp"

#include "StagePathPresentationBridge.h"

#include <cstring>
#include <string>

namespace {

using namespace quantap::silence_bridge_test;

void testPackRoundTrip() {
    for (int32_t kind = 0; kind <= quantapSilenceKindZeros; ++kind) {
        for (int32_t sub = 0; sub <= quantapSilenceSubDAC; ++sub) {
            for (int32_t skip = 0; skip <= quantapTapWriteSkipStaleGen; ++skip) {
                for (int32_t tone : {0, 2, 3}) {
                    const QuantapSilenceVerdict v{kind, quantap_silence_card(kind, sub), sub, skip, tone};
                    const QuantapSilenceVerdict u = quantap_silence_unpack(quantap_silence_pack(v));
                    QUANTAP_NATIVE_EXPECT_EQ(u.kind, v.kind);
                    QUANTAP_NATIVE_EXPECT_EQ(u.card, v.card);
                    QUANTAP_NATIVE_EXPECT_EQ(u.sub, v.sub);
                    QUANTAP_NATIVE_EXPECT_EQ(u.skip, v.skip);
                    QUANTAP_NATIVE_EXPECT_EQ(u.tone, v.tone);
                }
            }
        }
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_silence_pack(QuantapSilenceVerdict{}), 0);
}

void testLabelsAndHelp() {
    const struct {
        int32_t kind, sub;
        const char* label;
        int32_t card;
    } rows[] = {
        {quantapSilenceKindMuted, 0, "muted", quantapSilenceCardDAC},
        {quantapSilenceKindPaused, 0, "paused", quantapSilenceCardSource},
        {quantapSilenceKindSwitching, 0, "switching", quantapSilenceCardDAC},
        {quantapSilenceKindNoInput, 0, "no input", quantapSilenceCardSource},
        {quantapSilenceKindLost, quantapSilenceSubSource, "dropped", quantapSilenceCardSource},
        {quantapSilenceKindLost, quantapSilenceSubDSPNoInput, "stalled", quantapSilenceCardDSP},
        {quantapSilenceKindLost, quantapSilenceSubDSPIdle, "stalled", quantapSilenceCardDSP},
        {quantapSilenceKindLost, quantapSilenceSubDAC, "starved", quantapSilenceCardDAC},
        {quantapSilenceKindZeros, 0, "silent", quantapSilenceCardSource},
    };
    for (const auto& r : rows) {
        char label[32];
        QUANTAP_NATIVE_EXPECT(quantap_silence_label(r.kind, r.sub, label, sizeof(label)) > 0);
        QUANTAP_NATIVE_EXPECT(std::strcmp(label, r.label) == 0);
        QUANTAP_NATIVE_EXPECT(std::strlen(label) < sizeof(QuantapTapHopChromePresentation{}.label));
        QUANTAP_NATIVE_EXPECT_EQ(quantap_silence_card(r.kind, r.sub), r.card);
        for (int32_t skip = 0; skip <= quantapTapWriteSkipStaleGen; ++skip) {
            char help[256];
            const int32_t n = quantap_silence_help(r.kind, r.sub, skip, help, sizeof(help));
            QUANTAP_NATIVE_EXPECT(n > 0);
            QUANTAP_NATIVE_EXPECT(n < 255);
        }
    }
    const char* reasons[] = {"Source buffers dropped", "ingest off", "held", "pre-roll closed", "cadence",
                             "pack failed", "rate mismatch", "no data", "bad frame count", "old format"};
    for (int32_t skip = 0; skip <= quantapTapWriteSkipStaleGen; ++skip) {
        char help[256];
        quantap_silence_help(quantapSilenceKindLost, quantapSilenceSubSource, skip, help, sizeof(help));
        const std::string want =
            std::string("Source audio arrives but isn't reaching the next stage (reason: ") + reasons[skip] + ").";
        QUANTAP_NATIVE_EXPECT(want == help);
    }
    char help[256];
    quantap_silence_help(quantapSilenceKindNoInput, 0, 0, help, sizeof(help));
    QUANTAP_NATIVE_EXPECT(std::strcmp(help, "Music is playing but no Source audio has arrived for over a second. "
                                            "Quantap can't hear Music. Try pausing and playing Music, or Stop/Start.") ==
                          0);
    quantap_silence_help(quantapSilenceKindZeros, 0, 0, help, sizeof(help));
    QUANTAP_NATIVE_EXPECT(std::strcmp(help, "Music is playing digital silence (all-zero samples). Nothing is wrong in "
                                            "Quantap.") == 0);
    quantap_silence_help(quantapSilenceKindSwitching, 0, 0, help, sizeof(help));
    QUANTAP_NATIVE_EXPECT(std::strcmp(help, "Changing rate or DSP — sound resumes in a moment.") == 0);
    quantap_silence_help(quantapSilenceKindMuted, 0, 0, help, sizeof(help));
    QUANTAP_NATIVE_EXPECT(std::strcmp(help, "Output muted on purpose — fading for a switch or hold.") == 0);
    quantap_silence_help(quantapSilenceKindPaused, 0, 0, help, sizeof(help));
    QUANTAP_NATIVE_EXPECT(std::strcmp(help, "Source paused — play Music") == 0);
    quantap_silence_help(quantapSilenceKindLost, quantapSilenceSubDSPNoInput, 0, help, sizeof(help));
    QUANTAP_NATIVE_EXPECT(std::strcmp(help, "Source audio isn't reaching DSP.") == 0);
    quantap_silence_help(quantapSilenceKindLost, quantapSilenceSubDSPIdle, 0, help, sizeof(help));
    QUANTAP_NATIVE_EXPECT(std::strcmp(help, "DSP has input but isn't producing output.") == 0);
    quantap_silence_help(quantapSilenceKindLost, quantapSilenceSubDAC, 0, help, sizeof(help));
    QUANTAP_NATIVE_EXPECT(std::strcmp(help, "DAC is running but its buffer is empty — audio is lost before the DAC.") ==
                          0);
    char label[32] = "x";
    QUANTAP_NATIVE_EXPECT_EQ(quantap_silence_label(quantapSilenceKindNone, 0, label, sizeof(label)), 0);
    QUANTAP_NATIVE_EXPECT_EQ(label[0], '\0');
    QUANTAP_NATIVE_EXPECT_EQ(quantap_silence_label(quantapSilenceKindLost, quantapSilenceSubNone, label, 32), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_silence_help(42, 0, 0, help, sizeof(help)), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_silence_label(quantapSilenceKindMuted, 0, nullptr, 32), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_silence_card(quantapSilenceKindLost, quantapSilenceSubNone), quantapSilenceCardNone);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_silence_card(quantapSilenceKindNone, 0), quantapSilenceCardNone);
}

void testPaintRouting() {
    const int32_t cards[] = {quantapSilenceCardNone, quantapSilenceCardSource, quantapSilenceCardDSP,
                             quantapSilenceCardDAC};
    for (int32_t kind = 0; kind <= quantapSilenceKindZeros; ++kind) {
        for (int32_t sub = 0; sub <= quantapSilenceSubDAC; ++sub) {
            const int32_t home = quantap_silence_card(kind, sub);
            for (int32_t tone : {0, 2, 3}) {
                const int32_t code = quantap_silence_pack({kind, home, sub, 1, tone});
                for (int32_t card : cards) {
                    char label[32] = "x";
                    char help[256] = "x";
                    const int32_t got = quantap_silence_presentation(code, card, label, 32, help, 256);
                    const bool paints = kind != quantapSilenceKindNone && kind != quantapSilenceKindPaused &&
                                        card != quantapSilenceCardNone && home == card;
                    QUANTAP_NATIVE_EXPECT_EQ(got, paints ? tone : -1);
                    QUANTAP_NATIVE_EXPECT_EQ(label[0] != '\0', paints);
                    QUANTAP_NATIVE_EXPECT_EQ(help[0] != '\0', paints);
                }
            }
        }
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_silence_presentation(0, quantapSilenceCardSource, nullptr, 0, nullptr, 0), -1);
}

QuantapTapHopChromePresentation hop(int32_t silence, int32_t musicPlaying = 1, int32_t huntActive = 0) {
    QuantapTapHopChromeFacts f{};
    f.musicPlaying = musicPlaying;
    f.huntActive = huntActive;
    f.slidingOn = 1;
    f.tapHasGridLock = 1;
    f.gridPhaseIdle = 1;
    f.silence = silence;
    QuantapTapHopChromePresentation out{};
    quantap_tap_hop_chrome_presentation(&f, "bit-perfect", &out);
    return out;
}

int32_t code(int32_t kind, int32_t sub = 0, int32_t tone = quantapSilenceToneOrange) {
    return quantap_silence_pack({kind, quantap_silence_card(kind, sub), sub, 0, tone});
}

void testHopPaint() {
    QuantapTapHopChromePresentation p = hop(0);
    QUANTAP_NATIVE_EXPECT(std::strcmp(p.label, "bit-perfect") == 0);
    QUANTAP_NATIVE_EXPECT_EQ(p.tone, 1);
    QuantapTapHopChromePresentation nullPaint{};
    quantap_tap_hop_chrome_presentation(nullptr, nullptr, &nullPaint);
    QUANTAP_NATIVE_EXPECT(std::strcmp(nullPaint.label, "no data") == 0);
    QUANTAP_NATIVE_EXPECT_EQ(nullPaint.helpCode, 6);
    QuantapTapHopChromeFacts paused{};
    QuantapTapHopChromePresentation out{};
    quantap_tap_hop_chrome_presentation(&paused, nullptr, &out);
    QUANTAP_NATIVE_EXPECT(std::strcmp(out.label, "paused") == 0);
    QUANTAP_NATIVE_EXPECT_EQ(out.helpCode, 3);
    QuantapTapHopChromeFacts missing{};
    missing.noData = 1;
    quantap_tap_hop_chrome_presentation(&missing, nullptr, &out);
    QUANTAP_NATIVE_EXPECT(std::strcmp(out.label, "no data") == 0);
    QUANTAP_NATIVE_EXPECT_EQ(out.tone, 0);
    QUANTAP_NATIVE_EXPECT_EQ(out.helpCode, 6);
    missing.streaming = 1;
    missing.musicPlaying = 1;
    quantap_tap_hop_chrome_presentation(&missing, nullptr, &out);
    QUANTAP_NATIVE_EXPECT(std::strcmp(out.label, "no data") == 0);
    QUANTAP_NATIVE_EXPECT_EQ(out.tone, 2);
    QuantapTapHopChromeFacts dead{};
    dead.musicPlaying = 1;
    dead.huntActive = 1;
    dead.silent = 1;
    quantap_tap_hop_chrome_presentation(&dead, nullptr, &out);
    QUANTAP_NATIVE_EXPECT(std::strcmp(out.label, "silent") == 0);
    QuantapTapHopChromeFacts off{};
    off.musicPlaying = 1;
    off.slidingOff = 1;
    quantap_tap_hop_chrome_presentation(&off, nullptr, &out);
    QUANTAP_NATIVE_EXPECT(std::strcmp(out.label, "off-grid") == 0);
    QUANTAP_NATIVE_EXPECT_EQ(out.tone, 2);
    const struct {
        int32_t code;
        const char* label;
        const char* huntLabel;
        int32_t tone;
    } rows[] = {
        {code(quantapSilenceKindNoInput), "no data", "no data", 2},
        {code(quantapSilenceKindNoInput, 0, quantapSilenceToneRed), "no data", "no data", 3},
        {code(quantapSilenceKindLost, quantapSilenceSubSource), "dropped", "proving", 2},
    };
    for (const auto& r : rows) {
        p = hop(r.code);
        QUANTAP_NATIVE_EXPECT(std::strcmp(p.label, r.label) == 0);
        QUANTAP_NATIVE_EXPECT_EQ(p.tone, r.tone);
        QUANTAP_NATIVE_EXPECT_EQ(p.helpCode, 5);
        QUANTAP_NATIVE_EXPECT(std::strcmp(hop(r.code, 0).label, "bit-perfect") == 0);
        QUANTAP_NATIVE_EXPECT(std::strcmp(hop(r.code, 1, 1).label, r.huntLabel) == 0);
    }
    const int32_t zeros = code(quantapSilenceKindZeros, 0, quantapSilenceToneSecondary);
    p = hop(zeros);
    QUANTAP_NATIVE_EXPECT(std::strcmp(p.label, "bit-perfect") == 0);
    QUANTAP_NATIVE_EXPECT_EQ(p.tone, 1);
    QUANTAP_NATIVE_EXPECT_EQ(p.helpCode, 0);
    QUANTAP_NATIVE_EXPECT_EQ(p.showsBitPerfect, 1);
    QUANTAP_NATIVE_EXPECT(std::strcmp(hop(zeros, 0).label, "bit-perfect") == 0);
    QUANTAP_NATIVE_EXPECT(std::strcmp(hop(zeros, 1, 1).label, "proving") == 0);
    for (int32_t c : {code(quantapSilenceKindMuted), code(quantapSilenceKindPaused), code(quantapSilenceKindSwitching),
                      code(quantapSilenceKindLost, quantapSilenceSubDSPIdle),
                      code(quantapSilenceKindLost, quantapSilenceSubDAC)}) {
        p = hop(c);
        QUANTAP_NATIVE_EXPECT(std::strcmp(p.label, "bit-perfect") == 0);
        QUANTAP_NATIVE_EXPECT_EQ(p.helpCode, 0);
    }
}

void testSourceIoprocRowPaint() {
    char buf[64];
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_ioproc_row_presentation(0, 0, 0, 0, 0, 0, nullptr, 64), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_ioproc_row_presentation(0, 0, 0, 0, 0, 0, buf, 0), 0);
    quantap_source_ioproc_row_presentation(0, 0, 0, 0, 0, 0, buf, sizeof(buf));
    QUANTAP_NATIVE_EXPECT(std::strcmp(buf, "0/0/0 \xC2\xB7 cadence \xE2\x80\x94") == 0);
    quantap_source_ioproc_row_presentation(-1, -2, -3, kPCMRate44100, 22050.0, 0, buf, sizeof(buf));
    QUANTAP_NATIVE_EXPECT(std::strcmp(buf, "0/0/0 \xC2\xB7 cadence \xE2\x80\x94") == 0);
    quantap_source_ioproc_row_presentation(4, 2, 21, 0, kPCMRate44100, 1, buf, sizeof(buf));
    QUANTAP_NATIVE_EXPECT(std::strcmp(buf, "4/2/21 \xC2\xB7 cadence lost") == 0);
    quantap_source_ioproc_row_presentation(0, 0, 21, 44095.0, kPCMRate44100, 0, buf, sizeof(buf));
    QUANTAP_NATIVE_EXPECT(std::strcmp(buf, "0/0/21 \xC2\xB7 cadence  0.0% off") == 0);
    char plusBuf[64];
    char minusBuf[64];
    quantap_source_ioproc_row_presentation(0, 0, 21, 44144.1, kPCMRate44100, 0, plusBuf, sizeof(plusBuf));
    quantap_source_ioproc_row_presentation(0, 0, 21, 44055.9, kPCMRate44100, 0, minusBuf, sizeof(minusBuf));
    QUANTAP_NATIVE_EXPECT(std::strcmp(plusBuf, "0/0/21 \xC2\xB7 cadence +0.1% off") == 0);
    QUANTAP_NATIVE_EXPECT(std::strcmp(minusBuf, "0/0/21 \xC2\xB7 cadence -0.1% off") == 0);
    QUANTAP_NATIVE_EXPECT_EQ(std::strlen(buf), std::strlen(plusBuf));
    QUANTAP_NATIVE_EXPECT_EQ(std::strlen(buf), std::strlen(minusBuf));
    quantap_source_ioproc_row_presentation(4, 2, 21, kPCMRate48000, kPCMRate44100, 0, buf, sizeof(buf));
    QUANTAP_NATIVE_EXPECT(std::strcmp(buf, "4/2/21 \xC2\xB7 cadence +8.8% off") == 0);
    quantap_source_ioproc_row_presentation(4, 2, 21, kPCMRate48000, kPCMRate96000, 0, buf, sizeof(buf));
    QUANTAP_NATIVE_EXPECT(std::strcmp(buf, "4/2/21 \xC2\xB7 cadence -50.0% off") == 0);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(SilenceKindBridgePresentationPolicyTests) {
    testPackRoundTrip();
    testLabelsAndHelp();
    testPaintRouting();
    testHopPaint();
    testSourceIoprocRowPaint();
}
