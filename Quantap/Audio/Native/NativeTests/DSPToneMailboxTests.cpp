#include "DSPBlockInternal.hpp"
#include "DSPToneEQ.h"
#include "NativeTestAssert.hpp"

#include <array>
#include <cstring>
#include <vector>

namespace quantap_tone_mailbox_tests {

constexpr double kRate = kPCMRate44100;

struct Blobs {
    QuantapToneSOSCoeff sos{};
    std::array<double, 5> coef{};

    QuantapToneBlob make(bool peq) {
        QuantapToneBlob blob{};
        blob.trimGain = 1.0;
        blob.bypass = 1;
        blob.kind = "bypass";
        if (peq) {
            QUANTAP_NATIVE_EXPECT_EQ(quantap_tone_sos_make(0, 0, 1, 1000.0, 6.0, 1.0, kRate, &sos), 1);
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
    QuantapToneEQ* eq = quantap_tone_eq_create(kRate, 0);
    QUANTAP_NATIVE_EXPECT(eq != nullptr);
    if (eq == nullptr) return;
    toneEQAttach(eq);
    Blobs blobs;
    const QuantapToneBlob bypass = blobs.make(false);
    for (size_t i = 0; i < QuantapToneEQ::kCommandSlots + 8; ++i) quantap_tone_eq_load(eq, &bypass);
    QUANTAP_NATIVE_EXPECT(eq->mailState.load() == QuantapToneEQ::kMailFull);
    const QuantapToneBlob moved = blobs.make(false);
    quantap_tone_eq_move_rate(eq, kPCMRate96000, &moved);
    quantap_tone_eq_reset(eq);
    const QuantapToneBlob peq = blobs.make(true);
    quantap_tone_eq_set_pending(eq, &peq);
    for (int i = 0; i < 4; ++i) toneEQServiceRT(eq);
    QUANTAP_NATIVE_EXPECT(eq->mailState.load() == QuantapToneEQ::kMailEmpty);
    QUANTAP_NATIVE_EXPECT_EQ(eq->commands.size(), static_cast<size_t>(0));
    QUANTAP_NATIVE_EXPECT(eq->current != nullptr && std::strcmp(eq->current->kind, "peq") == 0);
    QUANTAP_NATIVE_EXPECT_EQ(eq->sampleRate, kPCMRate96000);
    toneEQDetach(eq);
    quantap_tone_eq_destroy(eq);
}

// Detach with an overflow still held applies it on the control thread.
void testDetachAppliesHeldChange() {
    QuantapToneEQ* eq = quantap_tone_eq_create(kRate, 0);
    QUANTAP_NATIVE_EXPECT(eq != nullptr);
    if (eq == nullptr) return;
    toneEQAttach(eq);
    Blobs blobs;
    const QuantapToneBlob bypass = blobs.make(false);
    for (size_t i = 0; i < QuantapToneEQ::kCommandSlots; ++i) quantap_tone_eq_load(eq, &bypass);
    const QuantapToneBlob peq = blobs.make(true);
    quantap_tone_eq_load(eq, &peq);
    toneEQDetach(eq);
    QUANTAP_NATIVE_EXPECT(eq->mailState.load() == QuantapToneEQ::kMailEmpty);
    QUANTAP_NATIVE_EXPECT(eq->current != nullptr && std::strcmp(eq->current->kind, "peq") == 0);
    quantap_tone_eq_destroy(eq);
}

void testCrossfadeScratchFollowsTheLiveBlock() {
    constexpr int kBlock = 8192;
    QuantapToneEQ* eq = quantap_tone_eq_create(kRate, 0);
    QUANTAP_NATIVE_EXPECT(eq != nullptr);
    if (eq == nullptr) return;
    QuantapDSPBlock* block = quantap_dsp_block_create(
        kBlock, 1, kRate, 24, 0, 0.0, 0, nullptr, nullptr, nullptr, nullptr, eq, nullptr);
    QUANTAP_NATIVE_EXPECT(block != nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(eq->blockHint, kBlock);
    std::vector<double> left((size_t)kBlock, 0.1);
    std::vector<double> right((size_t)kBlock, -0.1);
    quantap_tone_eq_process(eq, left.data(), right.data(), kBlock);
    Blobs blobs;
    const QuantapToneBlob peq = blobs.make(true);
    quantap_tone_eq_set_pending(eq, &peq);
    quantap_tone_eq_process(eq, left.data(), right.data(), kBlock);
    QUANTAP_NATIVE_EXPECT(eq->crossfadeCount >= 1);
    quantap_dsp_block_destroy(block);
    quantap_tone_eq_destroy(eq);
}

} // namespace quantap_tone_mailbox_tests

QUANTAP_NATIVE_BELT_VOID(DSPToneMailboxTests) {
    quantap_tone_mailbox_tests::testFullRingKeepsNewestChange();
    quantap_tone_mailbox_tests::testDetachAppliesHeldChange();
    quantap_tone_mailbox_tests::testCrossfadeScratchFollowsTheLiveBlock();
}
