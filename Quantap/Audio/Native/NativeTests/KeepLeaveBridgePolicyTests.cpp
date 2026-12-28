#include "NativeTestAssert.hpp"
#include "KeepLeaveBridge.h"
#include "GridHuntListen.h"
#include "AudioDeadlinePolicy.h"
#include "AudioDeadlineShared.h"
#include "MixPlaybackBridge.h"
#include "PolicyTables.h"
#include "TapGridBins.h"
#include <initializer_list>
#include <tuple>
#include "LocalDACProgram.h"
#include "LocalDACProgramInternal.hpp"
#include "LocalDACProgramTest.h"
#include "TapHALBridge.h"
#include "RendererCapabilitiesBridge.h"
#include "SourceToSinkInternal.hpp"
#include "SourceToSinkInternalHAL.hpp"
#include "QuantapRTLog.h"
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <limits>
#include "MeterSyntheticBridge.h"
#include <cmath>
#include <cstdint>
#include "DACCardBridge.h"
#include "PolicyTablesSourceToSink.h"

namespace sub_0 {
namespace {

void testKeepNotifyEgress() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_keep_notify_wipes_ring(1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_keep_notify_wipes_ring(0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_keep_notify_soft_release_must_reopen(1, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_keep_notify_soft_release_must_reopen(1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_keep_notify_soft_release_must_reopen(0, 1), 0);
    for (const auto& row :
         std::initializer_list<std::tuple<int, int, int, int, int, int, int>>{
             {0, 1, 0, 0, 0, 0, 1},
             {1, 1, 0, 0, 0, 0, 0},
             {0, 0, 0, 0, 0, 0, 0},
             {0, 1, 1, 0, 0, 0, 0},
             {0, 1, 0, 1, 0, 0, 0},
             {0, 1, 0, 0, 1, 1, 0},
             {0, 1, 0, 0, 1, 0, 1}}) {
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_keep_notify_should_reopen_swift_downstream_after_open_egress(
                std::get<0>(row),
                std::get<1>(row),
                std::get<2>(row),
                std::get<3>(row),
                std::get<4>(row),
                std::get<5>(row)),
            std::get<6>(row));
    }
}

void testProveMaskTables() {
    struct Row {
        int state;
        int kind;
        int event;
        int want;
    };
    static const Row kRows[] = {
        {quantapGridProveStateIdle, quantapGridProveKindNone, quantapGridProveEventTrackNotifyKeep,
         quantapGridProveActionArmKeep},
        {quantapGridProveStateIdle, quantapGridProveKindKeep, quantapGridProveEventPostLockUnmute,
         quantapGridProveActionNone},
        {quantapGridProveStateProving, quantapGridProveKindScrub, quantapGridProveEventPostLockUnmute,
         quantapGridProveActionNone},
        {quantapGridProveStateIdle, quantapGridProveKindNone, quantapGridProveEventPostLockUnmute,
         quantapGridProveActionArmScrub},
        {quantapGridProveStateIdle, quantapGridProveKindKeep, quantapGridProveEventProvenSame,
         quantapGridProveActionRelease},
        {quantapGridProveStateIdle, quantapGridProveKindScrub, quantapGridProveEventProvenSame,
         quantapGridProveActionNone},
        {quantapGridProveStateProving, quantapGridProveKindScrub, quantapGridProveEventProvenClean,
         quantapGridProveActionRelease},
        {quantapGridProveStateIdle, quantapGridProveKindScrub, quantapGridProveEventProvenClean,
         quantapGridProveActionNone},
        {quantapGridProveStateIdle, quantapGridProveKindNone, quantapGridProveEventDropRehunt,
         quantapGridProveActionWipeAndClear},
        {quantapGridProveStateIdle, quantapGridProveKindNone, quantapGridProveEventClear,
         quantapGridProveActionNone},
        {quantapGridProveStateProving, quantapGridProveKindKeep, quantapGridProveEventClear,
         quantapGridProveActionClearOnly},
    };
    for (const auto& row : kRows) {
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_grid_prove_mask_action(row.state, row.kind, row.event), row.want);
    }
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_prove_mask_next_state(quantapGridProveStateIdle, quantapGridProveActionArmKeep),
        quantapGridProveStateIdle);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_prove_mask_next_kind(quantapGridProveKindNone, quantapGridProveActionArmKeep),
        quantapGridProveKindKeep);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_prove_mask_next_state(quantapGridProveStateIdle, quantapGridProveActionArmScrub),
        quantapGridProveStateProving);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_prove_mask_shields_rehunt(quantapGridProveStateProving, quantapGridProveKindScrub), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_prove_mask_may_rehunt(quantapGridProveStateProving, quantapGridProveKindScrub), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_prove_mask_may_rehunt(quantapGridProveStateIdle, quantapGridProveKindKeep), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_prove_mask_may_release_keep(quantapGridProveStateIdle, quantapGridProveKindKeep), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_prove_mask_may_use_gapless_pre_fence(1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_prove_mask_may_skip_grid_reset_on_arm(0), 0);
}

void testGridMixHuntChromeDecide() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_pack_match_early_go_applies(quantapKeepLeavePhaseHunting), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_pack_match_early_go_applies(quantapKeepLeavePhasePlaying), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_may_open_keep_egress(0, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_may_open_keep_egress(1, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_hunt_should_log_skip_play(quantapKeepLeavePhaseHunting, 96000.0, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_hunt_should_log_skip_play(quantapKeepLeavePhaseHunting, 96000.0, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_hunt_should_log_skip_play(quantapKeepLeavePhasePlaying, 96000.0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_mix_clock_hunt_grid_verdict(1, 0, 0, 0, 0), quantapMixClockHuntGridVerdictSilent);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_mix_clock_hunt_grid_verdict(0, 1, 0, 0, 0), quantapMixClockHuntGridVerdictDark);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_mix_clock_hunt_grid_verdict(0, 0, 1, 0, 0), quantapMixClockHuntGridVerdictPerfect16);
}

void testScrubFreshWindowAndSkipOffVote() {
    for (const auto& row : std::initializer_list<std::tuple<int, int, int>>{
             {0, 0, 0}, {1, 0, 1}, {2, 1, 1}, {1, 1, 0}}) {
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_scrub_fresh_window_is_fresh_clean(std::get<0>(row), std::get<1>(row)),
            std::get<2>(row));
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_scrub_fresh_window_may_release_scrub(0, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_scrub_fresh_window_may_release_scrub(1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_scrub_fresh_window_may_release_scrub(1, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_sliding_feed_skip_off_vote(0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_sliding_feed_skip_off_vote(1, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_sliding_feed_skip_off_vote(1, 0), 1);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(KeepLeaveBridgePolicyTests) {
    testKeepNotifyEgress();
    testProveMaskTables();
    testGridMixHuntChromeDecide();
    testScrubFreshWindowAndSkipOffVote();
}

} // namespace sub_0

namespace sub_1 {
namespace {

struct Note {
    int amount;
    std::string text;
};

/// Scripted DAC: Nominal and physical at 48 kHz, 44.1 and 48 kHz on offer, empty skip cache and RT log.
void reset(int amount = quantapLogAmountGeneral) {
    quantap_local_dac_program_test_reset();
    quantap_local_dac_program_test_enable(1);
    quantap_local_dac_program_test_set_rates(kPCMRates, kPCMRateCount);
    quantap_local_dac_program_test_set_nominal(1, kPCMRate48000);
    quantap_local_dac_program_test_set_physical(1, kPCMRate48000, 24);
    quantap_local_dac_program_test_set_physical_accepts_set(1);
    quantap_rt_log_reset_for_tests();
    quantap_rt_log_set_amount(amount);
    quantap_rt_log_set_components(
        amount >= quantapLogAmountDebug ? quantapLogComponentMixClock : 0);
}

std::vector<Note> drainNotes() {
    std::vector<Note> out;
    QuantapRTLogRecord record{};
    while (quantap_rt_log_pop(&record)) {
        QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(record.kind), static_cast<int>(quantapRTLogKindNote));
        out.push_back({record.amount, record.text});
    }
    return out;
}

void expectOneNote(int amount, const char* text) {
    const auto notes = drainNotes();
    QUANTAP_NATIVE_EXPECT_EQ(notes.size(), 1u);
    if (notes.size() == 1) {
        QUANTAP_NATIVE_EXPECT_EQ(notes[0].amount, amount);
        QUANTAP_NATIVE_EXPECT(notes[0].text == text);
    }
}

std::string ops() {
    char buf[16];
    quantap_local_dac_program_test_copy_ops(buf, 16);
    return buf;
}

QuantapOutputClockSkipView skip() {
    QuantapOutputClockSkipView view{};
    quantap_local_dac_program_test_copy_skip(&view);
    return view;
}

int setRate(uint32_t device, double rate, int mixDump = 0) {
    return quantap_local_dac_program_set_output_sample_rate(device, rate, 24, 0, 0, 0, mixDump);
}

void expectEntry(uint32_t device, double rate, double target) {
    const QuantapOutputClockSkipView view = skip();
    QUANTAP_NATIVE_EXPECT_EQ(view.hasEntry, 1);
    QUANTAP_NATIVE_EXPECT_EQ(view.device, device);
    QUANTAP_NATIVE_EXPECT_NEAR(view.rate, rate);
    QUANTAP_NATIVE_EXPECT_EQ(view.bitDepth, 24);
    QUANTAP_NATIVE_EXPECT_EQ(view.matchPipe, 0);
    QUANTAP_NATIVE_EXPECT_EQ(view.hasWantDeviceBits, 0);
    QUANTAP_NATIVE_EXPECT_EQ(view.wantDeviceBits, 0);
    QUANTAP_NATIVE_EXPECT_NEAR(view.target, target);
    QUANTAP_NATIVE_EXPECT_EQ(view.depth, 24);
}

double heldAwayFrom(double want) {
    return quantap_hal_rate_matches(want, kPCMRate48000) != 0 ? kPCMRate44100 : kPCMRate48000;
}

void expectPhysicalNote(double rate) {
    char text[64];
    std::snprintf(text, sizeof(text), "localDAC-clock physical %.0f Hz", rate);
    expectOneNote(quantapLogAmountGeneral, text);
}

void expectNominalNote(double rate) {
    char text[64];
    std::snprintf(text, sizeof(text), "localDAC-clock Nominal %.0f Hz", rate);
    expectOneNote(quantapLogAmountGeneral, text);
}

void testPhysicalWriteLogsAndRemembers() {
    for (double want : kPCMRates) {
        reset();
        const double held = heldAwayFrom(want);
        quantap_local_dac_program_test_set_physical(1, held, 24);
        quantap_local_dac_program_test_set_nominal(1, held);
        QUANTAP_NATIVE_EXPECT_EQ(skip().hasEntry, 0);
        QUANTAP_NATIVE_EXPECT_EQ(setRate(5, want), 1);
        QUANTAP_NATIVE_EXPECT(ops() == "P");
        expectPhysicalNote(want);
        expectEntry(5, want, want);
    }
}

void testNominalWriteLogsAndRemembers() {
    for (double want : kPCMRates) {
        reset();
        const double held = heldAwayFrom(want);
        quantap_local_dac_program_test_set_physical(1, want, 24);
        quantap_local_dac_program_test_set_nominal(1, held);
        QUANTAP_NATIVE_EXPECT_EQ(setRate(5, want), 1);
        QUANTAP_NATIVE_EXPECT(ops() == "N");
        expectNominalNote(want);
        expectEntry(5, want, want);
    }
}

void testLoopbackIsNominalOnly() {
    for (double want : kPCMRates) {
        reset();
        const double held = heldAwayFrom(want);
        quantap_local_dac_program_test_set_physical(1, held, 24);
        quantap_local_dac_program_test_set_nominal(1, held);
        quantap_local_dac_program_test_set_loopback(1);
        QUANTAP_NATIVE_EXPECT_EQ(setRate(5, want), 1);
        QUANTAP_NATIVE_EXPECT(ops() == "N");
        expectNominalNote(want);
        expectEntry(5, want, want);
    }
}

void testLoopbackDriverFromProbe() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap::dacprog::loopbackDriverFromProbe(1, 2, 2, 1, 1, "BlackHole 2ch", "blackhole"), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap::dacprog::loopbackDriverFromProbe(0, 0, 0, 1, 1, "BlackHole 2ch", "blackhole"), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap::dacprog::loopbackDriverFromProbe(0, 2, 2, 0, 0, "BlackHole 2ch", "blackhole"), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap::dacprog::loopbackDriverFromProbe(0, 2, 2, 1, 0, "BlackHole 2ch", ""), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap::dacprog::loopbackDriverFromProbe(0, 0, 2, 0, 1, "", "BlackHole2ch_UID"), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap::dacprog::loopbackDriverFromProbe(0, 0, 2, 1, 1, "USB DAC", "usb-dac"), 0);
}

void testFailedChannelGetStillProgramsPhysical() {
    for (double want : kPCMRates) {
        reset();
        const double held = heldAwayFrom(want);
        quantap_local_dac_program_test_set_physical(1, held, 24);
        quantap_local_dac_program_test_set_nominal(1, held);
        quantap_local_dac_program_test_set_loopback(1);
        quantap_local_dac_program_test_set_channel_get_fails(1);
        QUANTAP_NATIVE_EXPECT_EQ(setRate(5, want), 1);
        QUANTAP_NATIVE_EXPECT(ops() == "P");
        expectPhysicalNote(want);
        expectEntry(5, want, want);
    }
}

void testAlreadySetRemembersWithoutLog() {
    for (double rate : kPCMRates) {
        reset();
        quantap_local_dac_program_test_set_physical(1, rate, 24);
        quantap_local_dac_program_test_set_nominal(1, rate);
        QUANTAP_NATIVE_EXPECT_EQ(setRate(5, rate), 1);
        QUANTAP_NATIVE_EXPECT(ops().empty());
        QUANTAP_NATIVE_EXPECT(drainNotes().empty());
        expectEntry(5, rate, rate);
    }
}

void testCheapHitUntilReset() {
    reset();
    quantap_local_dac_program_test_set_physical(1, kPCMRate44100, 24);
    QUANTAP_NATIVE_EXPECT_EQ(setRate(5, kPCMRate44100), 1);
    QUANTAP_NATIVE_EXPECT(ops() == "N");
    (void)drainNotes();
    quantap_local_dac_program_test_set_physical(1, kPCMRate48000, 24);
    QUANTAP_NATIVE_EXPECT_EQ(setRate(5, kPCMRate44100), 1);
    QUANTAP_NATIVE_EXPECT(ops() == "N");
    QUANTAP_NATIVE_EXPECT(drainNotes().empty());
    expectEntry(5, kPCMRate44100, kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_EQ(setRate(6, kPCMRate44100), 1);
    QUANTAP_NATIVE_EXPECT(ops() == "NP");
    expectOneNote(quantapLogAmountGeneral, "localDAC-clock physical 44100 Hz");
    expectEntry(6, kPCMRate44100, kPCMRate44100);
    quantap_local_dac_program_test_set_physical(1, kPCMRate48000, 24);
    quantap_local_dac_program_test_reset_skip();
    QUANTAP_NATIVE_EXPECT_EQ(skip().hasEntry, 0);
    QUANTAP_NATIVE_EXPECT_EQ(setRate(6, kPCMRate44100), 1);
    QUANTAP_NATIVE_EXPECT(ops() == "NPP");
    expectOneNote(quantapLogAmountGeneral, "localDAC-clock physical 44100 Hz");
}

void testMixDumpSkipsSet() {
    for (double want : kPCMRates) {
        reset(quantapLogAmountDebug);
        const double held = heldAwayFrom(want);
        quantap_local_dac_program_test_set_physical(1, held, 24);
        quantap_local_dac_program_test_set_nominal(1, held);
        QUANTAP_NATIVE_EXPECT_EQ(setRate(5, want, 1), 1);
        QUANTAP_NATIVE_EXPECT(ops().empty());
        QUANTAP_NATIVE_EXPECT_EQ(skip().hasEntry, 0);
        expectOneNote(quantapLogAmountDebug, "mix-clock skip mix-dump Set");
        reset();
        quantap_local_dac_program_test_set_physical(1, held, 24);
        quantap_local_dac_program_test_set_nominal(1, held);
        QUANTAP_NATIVE_EXPECT_EQ(setRate(5, want, 1), 1);
        QUANTAP_NATIVE_EXPECT(drainNotes().empty());
    }
}

void testQuietDropsClockNotes() {
    for (double want : kPCMRates) {
        reset(quantapLogAmountQuiet);
        const double held = heldAwayFrom(want);
        quantap_local_dac_program_test_set_physical(1, held, 24);
        quantap_local_dac_program_test_set_nominal(1, held);
        QUANTAP_NATIVE_EXPECT_EQ(setRate(5, want), 1);
        QUANTAP_NATIVE_EXPECT(ops() == "P");
        QUANTAP_NATIVE_EXPECT(drainNotes().empty());
        expectEntry(5, want, want);
    }
}

void testFailedPhysicalSetDoesNotRemember() {
    for (double held : kPCMRates) {
        for (double want : kPCMRates) {
            if (quantap_hal_rate_matches(held, want) != 0) {
                continue;
            }
            reset();
            quantap_local_dac_program_test_set_physical(1, held, 24);
            quantap_local_dac_program_test_set_nominal(1, held);
            quantap_local_dac_program_test_set_physical_set_fails(1);
            QUANTAP_NATIVE_EXPECT_EQ(setRate(5, want), 0);
            QUANTAP_NATIVE_EXPECT(ops() == "P");
            QUANTAP_NATIVE_EXPECT_EQ(skip().hasEntry, 0);
        }
    }
}

void testFailedNominalSetDoesNotRemember() {
    for (double held : kPCMRates) {
        for (double want : kPCMRates) {
            if (quantap_hal_rate_matches(held, want) != 0) {
                continue;
            }
            reset();
            quantap_local_dac_program_test_set_physical(1, want, 24);
            quantap_local_dac_program_test_set_nominal(1, held);
            quantap_local_dac_program_test_set_nominal_set_fails(1);
            QUANTAP_NATIVE_EXPECT_EQ(setRate(5, want), 0);
            QUANTAP_NATIVE_EXPECT(ops() == "N");
            QUANTAP_NATIVE_EXPECT_EQ(skip().hasEntry, 0);
        }
    }
}

void testMissingInventoryDoesNotFabricate() {
    for (double held : kPCMRates) {
        for (double want : kPCMRates) {
            if (quantap_hal_rate_matches(held, want) != 0) {
                continue;
            }
            reset();
            quantap_local_dac_program_test_set_rates(nullptr, 0);
            quantap_local_dac_program_test_set_physical(1, held, 24);
            quantap_local_dac_program_test_set_nominal(1, held);
            QUANTAP_NATIVE_EXPECT_EQ(setRate(5, want), 0);
            QUANTAP_NATIVE_EXPECT(ops().empty());
            QUANTAP_NATIVE_EXPECT_EQ(skip().hasEntry, 0);
            reset();
            quantap_local_dac_program_test_set_physical(0, 0.0, 0);
            quantap_local_dac_program_test_set_nominal(1, held);
            QUANTAP_NATIVE_EXPECT_EQ(setRate(5, want), 0);
            QUANTAP_NATIVE_EXPECT_EQ(skip().hasEntry, 0);
        }
    }
}

void testReadBackKeepsDriverFormat() {
    reset();
    quantap_local_dac_program_test_set_physical_accepts_set(0);
    QUANTAP_NATIVE_EXPECT_EQ(setRate(5, kPCMRate44100), 1);
    QUANTAP_NATIVE_EXPECT(ops() == "P");
    const auto notes = drainNotes();
    QUANTAP_NATIVE_EXPECT_EQ(notes.size(), 2u);
    if (notes.size() == 2) {
        QUANTAP_NATIVE_EXPECT(notes[0].text.rfind("localDAC-clock physical read-back want=44100/24/6/", 0) == 0);
        QUANTAP_NATIVE_EXPECT(notes[0].text.find("got=48000/24/6/") != std::string::npos);
        QUANTAP_NATIVE_EXPECT(notes[1].text == "localDAC-clock physical 44100 Hz");
    }
    QuantapPhysicalASBD got{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap::dacprog::readFirstPhysical(5, &got), 1);
    QUANTAP_NATIVE_EXPECT_NEAR(got.sampleRate, kPCMRate48000);
    quantap::sourcesink::Slot slot{};
    quantap::sourcesink::halNotePhysical(&slot, got);
    QUANTAP_NATIVE_EXPECT_NEAR(slot.hal.physicalHz, kPCMRate48000);
    QuantapPhysicalFacts facts{};
    quantap_usb_physical_facts(&slot.hal.physical, &facts);
    QUANTAP_NATIVE_EXPECT_EQ(facts.hop, quantapHopWidthInt24);
    QUANTAP_NATIVE_EXPECT_EQ(facts.bits, 24);
    QUANTAP_NATIVE_EXPECT_EQ(facts.containerBytes, 3);
    QUANTAP_NATIVE_EXPECT_EQ(facts.isFloat, 0);
}

uint32_t bufferFrames() {
    uint32_t frames = 0;
    quantap_local_dac_program_test_copy_buffer_frames(&frames);
    return frames;
}

void testBufferFollowsEachWrittenRate() {
    const int wasDouble = quantap_tap_hal_buffer_double_enabled();
    const double catalog[] = {
        kPCMRate44100, kPCMRate48000, kPCMRate88200, kPCMRate96000,
        kPCMRate176400, kPCMRate192000, kPCMRate352800, kPCMRate384000, 768000.0};
    const struct {
        double hz;
        uint32_t off;
        uint32_t on;
    } rows[] = {
        {kPCMRate44100, 512u, 1024u},
        {kPCMRate48000, 512u, 1024u},
        {kPCMRate88200, 1024u, 2048u},
        {kPCMRate96000, 1024u, 2048u},
        {kPCMRate176400, 2048u, 4096u},
        {kPCMRate192000, 2048u, 4096u},
        {kPCMRate352800, 4096u, 8192u},
        {kPCMRate384000, 4096u, 8192u},
        {768000.0, 4096u, 8192u},
    };
    for (int doubled = 0; doubled <= 1; ++doubled) {
        quantap_tap_hal_buffer_double_set(doubled);
        for (const auto& row : rows) {
            reset();
            quantap_local_dac_program_test_set_rates(catalog, 9);
            quantap_local_dac_program_test_set_nominal(1, row.hz);
            quantap_local_dac_program_test_set_physical(1, row.hz, 24);
            QUANTAP_NATIVE_EXPECT_EQ(setRate(5, row.hz), 1);
            QUANTAP_NATIVE_EXPECT(ops().empty());
            const uint32_t want = doubled ? row.on : row.off;
            QUANTAP_NATIVE_EXPECT_EQ(bufferFrames(), want);
            QUANTAP_NATIVE_EXPECT_EQ(bufferFrames(), quantap_tap_hal_buffer_frames(row.hz));
        }
    }
    reset();
    quantap_tap_hal_buffer_double_set(1);
    quantap_local_dac_program_test_set_rates(catalog, 9);
    QUANTAP_NATIVE_EXPECT_EQ(setRate(5, 768000.0), 1);
    QUANTAP_NATIVE_EXPECT(ops() == "P");
    QUANTAP_NATIVE_EXPECT_EQ(bufferFrames(), 8192u);
    reset();
    quantap_local_dac_program_test_set_rates(catalog, 9);
    quantap_local_dac_program_test_set_nominal(1, 768000.0);
    quantap_local_dac_program_test_set_physical(1, 768000.0, 24);
    QUANTAP_NATIVE_EXPECT_EQ(setRate(5, 768000.0, 1), 1);
    QUANTAP_NATIVE_EXPECT(ops().empty());
    QUANTAP_NATIVE_EXPECT_EQ(bufferFrames(), 0u);
    quantap_tap_hal_buffer_double_set(wasDouble);
}

void testRejectsEmptyDevice() {
    const double badRates[] = {0.0, -1.0, 22050.0, std::numeric_limits<double>::quiet_NaN()};
    for (double rate : kPCMRates) {
        reset();
        QUANTAP_NATIVE_EXPECT_EQ(setRate(0, rate), 0);
        QUANTAP_NATIVE_EXPECT(ops().empty());
        QUANTAP_NATIVE_EXPECT(drainNotes().empty());
        QUANTAP_NATIVE_EXPECT_EQ(skip().hasEntry, 0);
    }
    for (double rate : badRates) {
        reset();
        QUANTAP_NATIVE_EXPECT_EQ(setRate(5, rate), 0);
        QUANTAP_NATIVE_EXPECT(ops().empty());
        QUANTAP_NATIVE_EXPECT(drainNotes().empty());
        QUANTAP_NATIVE_EXPECT_EQ(skip().hasEntry, 0);
    }
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(LocalDACProgramPolicyTests) {
    const int amount = quantap_rt_log_get_amount();
    testPhysicalWriteLogsAndRemembers();
    testNominalWriteLogsAndRemembers();
    testLoopbackIsNominalOnly();
    testLoopbackDriverFromProbe();
    testFailedChannelGetStillProgramsPhysical();
    testAlreadySetRemembersWithoutLog();
    testCheapHitUntilReset();
    testMixDumpSkipsSet();
    testQuietDropsClockNotes();
    testFailedPhysicalSetDoesNotRemember();
    testFailedNominalSetDoesNotRemember();
    testMissingInventoryDoesNotFabricate();
    testReadBackKeepsDriverFormat();
    testBufferFollowsEachWrittenRate();
    testRejectsEmptyDevice();
    quantap_local_dac_program_test_reset();
    quantap_rt_log_reset_for_tests();
    quantap_rt_log_set_amount(amount);
}

} // namespace sub_1

namespace sub_2 {
namespace {

void testPumpGateCadenceEnable() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_pump_may_start_fft(0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_pump_may_start_fft(1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_pump_shares_tap_vu(1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_pump_shares_tap_vu(0), 0);
    QUANTAP_NATIVE_EXPECT_DBL(quantap_spectrum_pump_cadence_hz(), 120.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_enable_runs_fft(1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_enable_runs_fft(0), 0);
}

void testHopAndMeterSpan() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_hop_should(0, 0, 2048), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_hop_should(100, 100, 2048), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_hop_should(0, 1, 2048), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_hop_should(100, 200, 2048), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_hop_should(100, 2148, 2048), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_hop_should(5, 6, 0), 1);

    uint64_t cursor = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_hop_cursor(0, 0, 2048, &cursor), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_hop_cursor(0, 50, 2048, &cursor), 1);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<long long>(cursor), 50);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_hop_cursor(100, 2148, 2048, &cursor), 1);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<long long>(cursor), 2148);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_hop_cursor(100, 200, 2048, &cursor), 0);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_meter_span_frames(0, 0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_meter_span_frames(10, 300, -4), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_meter_span_frames(0, 32768, 32768), 32768);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_meter_span_frames(0, 100, 2048), 2048);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_meter_span_frames(500, 500, 2048), 2048);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_meter_span_frames(900, 500, 2048), 2048);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_meter_span_frames(32768, 33024, 32768), 256);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_meter_span_frames(100, 2148, 2048), 2048);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_meter_span_frames(100, 90000, 2048), 2048);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_meter_span_frames(UINT64_MAX - 10, UINT64_MAX, 2048), 10);
}

void testSoloMayAppend() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_solo_may_append(1, 4096, 4096, kPCMRate44100, kPCMRate44100, 10, 0, 2048), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_solo_may_append(0, 4096, 4096, kPCMRate44100, kPCMRate44100, 10, 0, 2048), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_solo_may_append(1, 100, 4096, kPCMRate44100, kPCMRate44100, 10, 0, 2048), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_solo_may_append(1, 4096, 4096, kPCMRate44100, kPCMRate48000, 10, 0, 2048), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_spectrum_solo_may_append(1, 4096, 4096, kPCMRate44100, kPCMRate44100, 10, 10, 2048), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_solo_should_clear(0, 5), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_solo_should_clear(1, 5), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_solo_should_clear(0, 0), 0);
}

void testMeterPeaks() {
    std::vector<uint8_t> pcm = {0x00, 0x40, 0x00, 0x80};
    QuantapMeterPeaks p = quantap_meter_peaks(
        pcm.data(), nullptr, 1, 0, 2, 2, 16, 0);
    QUANTAP_NATIVE_EXPECT_FLOAT5(p.l, 0.5f);
    QUANTAP_NATIVE_EXPECT_FLOAT5(p.r, 1.0f);

    QuantapMeterPeaks empty = quantap_meter_peaks(nullptr, nullptr, 8, 0, 2, 2, 16, 0);
    QUANTAP_NATIVE_EXPECT_EQ(empty.l == 0.0f ? 1 : 0, 1);
    QUANTAP_NATIVE_EXPECT_EQ(empty.r == 0.0f ? 1 : 0, 1);

    std::vector<uint8_t> left = {0xFF, 0x7F};
    std::vector<uint8_t> right = {0x00, 0x00};
    QuantapMeterPeaks planar = quantap_meter_peaks(
        left.data(), right.data(), 1, 1, 2, 2, 16, 0);
    QUANTAP_NATIVE_EXPECT_FLOAT5(planar.l, (32767.0f / 32768.0f));
    QUANTAP_NATIVE_EXPECT_EQ(planar.r == 0.0f ? 1 : 0, 1);
}

void testMeterFloatPeaksAndCopy() {
    const float interleaved[] = {-0.5f, 0.25f, 0.75f, -1.0f};
    QuantapMeterPeaks il = quantap_meter_float_peaks(interleaved, nullptr, 2, 0, 2);
    QUANTAP_NATIVE_EXPECT_FLOAT6(il.l, 0.75f);
    QUANTAP_NATIVE_EXPECT_FLOAT6(il.r, 1.0f);

    const float left[] = {0.1f, -0.9f};
    const float right[] = {0.2f, 0.3f};
    QuantapMeterPeaks pl = quantap_meter_float_peaks(left, right, 2, 1, 2);
    QUANTAP_NATIVE_EXPECT_FLOAT6(pl.l, 0.9f);
    QUANTAP_NATIVE_EXPECT_FLOAT6(pl.r, 0.3f);

    QuantapMeterPeaks mono = quantap_meter_float_peaks(left, nullptr, 2, 0, 1);
    QUANTAP_NATIVE_EXPECT_FLOAT6(mono.l, 0.9f);
    QUANTAP_NATIVE_EXPECT_EQ(mono.r == 0.0f ? 1 : 0, 1);

    QuantapMeterPeaks monoPlanar = quantap_meter_float_peaks(left, nullptr, 2, 1, 1);
    QUANTAP_NATIVE_EXPECT_FLOAT6(monoPlanar.l, 0.9f);
    QUANTAP_NATIVE_EXPECT_FLOAT6(monoPlanar.r, monoPlanar.l);

    const float src[] = {1.0f, 2.0f, 3.0f, 4.0f};
    float dest[4] = {0};
    quantap_meter_copy_float(src, 2, dest, 1, 2);
    QUANTAP_NATIVE_EXPECT_FLOAT6(dest[0], 1.0f);
    QUANTAP_NATIVE_EXPECT_FLOAT6(dest[1], 3.0f);

    const float hold[] = {1.0f, 2.0f, 3.0f, 4.0f};
    const float fir[] = {0.5f, 1.0f, 1.0f, 2.0f};
    float solo[4] = {0};
    quantap_spectrum_solo_subtract_interleaved(hold, fir, solo, 4);
    QUANTAP_NATIVE_EXPECT_FLOAT6(solo[0], 0.5f);
    QUANTAP_NATIVE_EXPECT_FLOAT6(solo[1], 1.0f);
    QUANTAP_NATIVE_EXPECT_FLOAT6(solo[2], 2.0f);
    QUANTAP_NATIVE_EXPECT_FLOAT6(solo[3], 2.0f);
}

void testSyntheticIngest() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_synthetic_ingest_accept(0, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_synthetic_ingest_accept(1, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_synthetic_ingest_accept(1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_synthetic_ingest_accept(0, 1), 0);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_synthetic_ingest_feed_spectrum(1, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_synthetic_ingest_feed_spectrum(0, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_synthetic_ingest_feed_spectrum(0, 1), 0);
}

} // namespace

void testDSPMeterLaneAndInput() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_meter_magnitude(0.5f) == 0.5f ? 1 : 0, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_meter_magnitude(-1.0f) == 0.0f ? 1 : 0, 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_meter_magnitude(std::numeric_limits<float>::quiet_NaN()) == 0.0f ? 1 : 0, 1);

    QuantapMeterPeaks silent = quantap_dsp_meter_lane(0, 0.9f, 0.8f);
    QUANTAP_NATIVE_EXPECT_EQ(silent.l == 0.0f ? 1 : 0, 1);
    QUANTAP_NATIVE_EXPECT_EQ(silent.r == 0.0f ? 1 : 0, 1);
    QuantapMeterPeaks live = quantap_dsp_meter_lane(1, 0.5f, 0.25f);
    QUANTAP_NATIVE_EXPECT_FLOAT6(live.l, 0.5f);
    QUANTAP_NATIVE_EXPECT_FLOAT6(live.r, 0.25f);
}

void testDACIntegerRead() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_integer_sign_extend_24(0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_integer_sign_extend_24(1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_integer_sign_extend_24(-1), -1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_integer_sign_extend_24(0x7fffff), 0x7fffff);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_integer_sign_extend_24(0x800000), static_cast<int32_t>(0xff800000));

    const uint8_t i16[] = {0x00, 0x80};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_integer_read_client(i16, 0, 2, 16, 0), static_cast<int32_t>(-32768));
    const uint8_t i24[] = {0x00, 0x00, 0x80};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_integer_read_client(i24, 0, 3, 24, 0), static_cast<int32_t>(0xff800000));
    const uint8_t word[] = {0x00, 0x00, 0x00, 0x01};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_integer_read_client(word, 0, 4, 32, 0), static_cast<int32_t>(0x01000000));
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_integer_read_client(word, 0, 4, 24, 1), static_cast<int32_t>(0x00010000));
    const uint8_t low24[] = {0xff, 0xff, 0xff, 0x00};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_integer_read_client(low24, 0, 4, 24, 0), static_cast<int32_t>(-1));
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_integer_read_client(nullptr, 0, 2, 16, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_integer_layout(nullptr, nullptr), 0);
}

QUANTAP_NATIVE_TEST_VOID(MeterSyntheticBridgePolicyTests) {
    testPumpGateCadenceEnable();
    testDACIntegerRead();
    testHopAndMeterSpan();
    testSoloMayAppend();
    testMeterPeaks();
    testMeterFloatPeaksAndCopy();
    testSyntheticIngest();
    testDSPMeterLaneAndInput();
}

} // namespace sub_2

namespace sub_3 {
void testSilentNudgeDueSkipsCapAndGapBeforeHAL() {
    const uint64_t gap = quantap_sourcesink_silent_nudge_gap_ns();
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_silent_nudge_due(0, 0, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_silent_nudge_due(0, 100, 50), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_silent_nudge_due(0, 100, 100 + gap - 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_silent_nudge_due(0, 100, 100 + gap), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_silent_nudge_due(quantapSilentNudgeCap, 100, 100 + gap), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_silent_nudge_due(quantapSilentNudgeCap - 1, 100, 100 + gap), 1);
}

void testDACCardCopyThrottlesRatesAndSpark() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_card_copy_may_refresh_rates(1, 0, 7, 7), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_card_copy_may_refresh_rates(1, 1, 8, 7), 1);
    const uint64_t interval = (uint64_t)quantapDACCardRateRefreshNs;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_card_copy_may_refresh_rates(100 + interval - 1, 100, 7, 7), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dac_card_copy_may_refresh_rates(100 + interval, 100, 7, 7), 1);
    const uint64_t pushInterval = (uint64_t)quantapDACCardHistoryPushNs;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_card_history_may_push(1, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_card_history_may_push(100 + pushInterval - 1, 100), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_card_history_may_push(100 + pushInterval, 100), 1);
}

QUANTAP_NATIVE_TEST_VOID(MeterTickHALPolicyTests) {
    testSilentNudgeDueSkipsCapAndGapBeforeHAL();
    testDACCardCopyThrottlesRatesAndSpark();
}

} // namespace sub_3
