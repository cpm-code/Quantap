#include "AudioDecoder.hpp"
#include "DACClockIntent.h"
#include "DACDeadline.h"
#include "DACDeadlineInternal.hpp"
#include "DSPParameterPresentationBridge.h"
#include "DSPToneCurveBridge.h"
#include "GridHuntInternal.hpp"
#include "GridHuntListen.h"
#include "HTTPServeBridge.h"
#include "HTTPServeBridgePolicyTestsSupport.hpp"
#include "HostDiagPresentationBridge.h"
#include "NativeTestAssert.hpp"
#include "SettingsManagerBridge.h"
#include "SignalPathPresentationBridge.h"
#include "SourceToSinkInternal.hpp"
#include "UpsamplerDSPDesignInternal.hpp"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <dispatch/dispatch.h>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {

using namespace HTTPServeBridgePolicyTestsSupport;

void testHTTPServeBridgeConcurrentHandleAndStream() {
    dispatch_queue_t q = dispatch_queue_create("com.quantap.test.httpserve.sync", DISPATCH_QUEUE_SERIAL);
    QuantapPCMHTTPServer* srv = quantap_pcmhttp_server_create(q);
    QUANTAP_NATIVE_EXPECT(srv != nullptr);

    LoopbackPair pairA = openLoopbackPair(q);
    LoopbackPair pairB = openLoopbackPair(q);
    std::atomic<bool> stop{false};

    std::thread updater([&]() {
        for (int i = 0; i < 80; ++i) {
            quantap_pcmhttp_server_push_state(
                srv,
                (i & 1) ? 96000.0 : 48000.0,
                (i & 1) ? 24 : 16,
                2,
                (i & 1) ? 6 : 4,
                8,
                0,
                i & 1,
                i & 1,
                0.0,
                (i & 1) ? "Title A" : "Title B",
                "Artist",
                "http-get:*:audio/wav:*",
                "uuid:httpserve-sync",
                "Quantap",
                "CPM",
                static_cast<uint16_t>(9200 + (i & 15)));
        }
        stop.store(true, std::memory_order_release);
    });

    std::thread handler([&]() {
        while (!stop.load(std::memory_order_acquire)) {
            quantap_pcmhttp_server_handle(
                srv,
                quantapHTTPMethodGet,
                "/description.xml",
                nullptr,
                nullptr,
                0,
                "http://127.0.0.1:9200/stream.wav",
                "http://127.0.0.1:9200",
                pairA.accepted);
            quantap_pcmhttp_server_send_stream_head(srv, pairB.accepted);
        }
    });

    updater.join();
    handler.join();

    quantap_pcmhttp_server_serve_stream(srv, pairA.accepted);
    quantap_pcmhttp_server_drop_live(srv);
    quantap_pcmhttp_server_destroy(srv);
    closeLoopbackPair(pairA);
    closeLoopbackPair(pairB);
    dispatch_release(q);
}

void testDACDeadlineIOPhaseAtomicReadWrite() {
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    QUANTAP_NATIVE_EXPECT(deadline != nullptr);

    std::atomic<bool> stop{false};
    std::atomic<bool> readerReady{false};
    std::thread writer([&]() {
        while (!readerReady.load(std::memory_order_acquire)) {
            std::this_thread::yield();
        }
        for (int i = 0; i < 4000; ++i) {
            if (i % 3 == 0) {
                quantap_dac_deadline_io_phase_apply_clock_program_began(deadline, 96000.0);
            } else if (i % 3 == 1) {
                quantap_dac_deadline_io_phase_apply_physical_settle(deadline, 96000.0, 96000.0, 1);
            } else {
                quantap_dac_deadline_io_phase_apply_mute_stop(deadline);
            }
        }
        stop.store(true, std::memory_order_release);
    });

    int readCount = 0;
    readerReady.store(true, std::memory_order_release);
    do {
        int phase = -1;
        double hz = -1.0;
        quantap_dac_deadline_io_phase_read(deadline, &phase, &hz);
        QUANTAP_NATIVE_EXPECT(phase >= 0);
        readCount += 1;
    } while (!stop.load(std::memory_order_acquire));
    writer.join();
    QUANTAP_NATIVE_EXPECT(readCount > 0);
    quantap_dac_deadline_release(deadline);
}

void testGridHuntMailboxConcurrentPostedArmAndOverflow() {
    QuantapGridHunt* hunt = quantap_grid_hunt_create();
    QUANTAP_NATIVE_EXPECT(hunt != nullptr);
    hunt->leased.store(1, std::memory_order_release);

    std::thread tA([&]() {
        for (int i = 0; i < 200; ++i) {
            QuantapGridHunt::HuntCmd c{};
            c.kind = (i & 1) ? kHuntCmdArm : kHuntCmdDisarm;
            c.state = quantapGridHuntStateHunting;
            postHuntCmd(hunt, c);
        }
    });
    std::thread tB([&]() {
        for (int i = 0; i < 200; ++i) {
            QuantapGridHunt::HuntCmd c{};
            c.kind = (i & 1) ? kHuntCmdDisarm : kHuntCmdArm;
            c.state = quantapGridHuntStateIdle;
            postHuntCmd(hunt, c);
        }
    });
    tA.join();
    tB.join();

    const uint64_t expectedTicket = hunt->nextCmdTicket.load(std::memory_order_acquire);
    const uint64_t posted = hunt->postedArm.load(std::memory_order_acquire);
    QUANTAP_NATIVE_EXPECT_EQ(posted >> 8, expectedTicket);
    drainHuntCmds(hunt);
    quantap_grid_hunt_destroy(hunt);
}

void testDACClockIntentForgetClearsReusedAddress() {
    int dummy = 0;
    void* ctx = &dummy;
    quantap_dac_clock_intent_forget(ctx);
    (void)quantap_dac_clock_intent_mix(ctx, 192000.0, 1);
    QUANTAP_NATIVE_EXPECT_NEAR(quantap_dac_clock_intent_mix(ctx, 0.0, 0), 192000.0);

    quantap_dac_clock_intent_forget(ctx);
    QUANTAP_NATIVE_EXPECT_NEAR(quantap_dac_clock_intent_mix(ctx, 0.0, 0), 0.0);
    quantap_dac_clock_intent_forget(ctx);
}

void testHALObjectIDsAreMonotonic() {
    const uint64_t first = quantap::sourcesink::nextHALObjectID();
    const uint64_t second = quantap::sourcesink::nextHALObjectID();
    QUANTAP_NATIVE_EXPECT(first > 0);
    QUANTAP_NATIVE_EXPECT(second > first);
}

void testCBridgeBridgeNullNegativeCapAndNonFiniteGuards() {
    char canary[16];
    std::memset(canary, 0x5A, sizeof(canary));

    quantap_signal_path_sink_detail("FiiO KA3", nullptr, 32);
    quantap_signal_path_sink_detail("FiiO KA3", canary, -4);
    quantap_signal_path_dsp_filter_name("MQT", 0, 0, 8, nullptr, 32);
    quantap_signal_path_dsp_filter_name("MQT", 0, 0, 8, canary, 0);
    quantap_signal_path_dsp_status_filter_short("MQT half-band", nullptr, 32);
    quantap_signal_path_dsp_status_filter_short("MQT half-band", canary, -1);
    quantap_signal_path_music_hygiene_detail(1, 1, 0, 1, 1, 100, nullptr, 32);
    quantap_signal_path_music_hygiene_detail(1, 1, 0, 1, 1, 100, canary, -2);

    quantap_paths_app_support_name(nullptr, 32);
    quantap_paths_app_support_name(canary, -3);
    quantap_lan_pick_ipv4(nullptr, "", nullptr, 32);
    quantap_lan_pick_ipv4(nullptr, "", canary, 0);
    quantap_lan_system_image("wifi", "Wi-Fi", nullptr, 32);
    quantap_lan_system_image("wifi", "Wi-Fi", canary, -5);

    quantap_settings_manager_named_key(0, nullptr, 32);
    quantap_settings_manager_named_key(0, canary, -1);
    quantap_settings_manager_action_title(0, nullptr, 32);
    quantap_settings_manager_action_title(0, canary, 0);
    quantap_settings_manager_action_help(0, nullptr, 32);
    quantap_settings_manager_action_help(0, canary, -8);

    quantap_dsp_multiplier_mode_picker_label(0, nullptr, 32);
    quantap_dsp_multiplier_mode_picker_label(0, canary, -2);
    quantap_dsp_remote_renderer_menu_tag(1, 0, nullptr, 32);
    quantap_dsp_remote_renderer_menu_tag(1, 0, canary, 0);

    for (unsigned char byte : canary) {
        QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(byte), 0x5A);
    }

    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_tone_curve_is_shaping(1, NAN, 0, 0, nullptr, 0, nullptr, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_tone_curve_is_shaping(1, 0.0, 0, 1, nullptr, 4, nullptr, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_tone_curve_is_shaping(1, 0.0, 0, 0, nullptr, 0, nullptr, 4), 0);

    char capBuf[32]{};
    quantap_dsp_tone_curve_trim_caption(NAN, capBuf, sizeof(capBuf));
    QUANTAP_NATIVE_EXPECT(std::strcmp(capBuf, "0 dB") == 0);
    quantap_dsp_tone_curve_trim_caption(INFINITY, capBuf, sizeof(capBuf));
    QUANTAP_NATIVE_EXPECT(std::strcmp(capBuf, "0 dB") == 0);

    int32_t outCount = -1;
    quantap_dsp_tone_curve_cookbook_bands(nullptr, 4, nullptr, 4, &outCount);
    QUANTAP_NATIVE_EXPECT_EQ(outCount, 0);
    QuantapDSPToneBand dummyBand{};
    outCount = -1;
    quantap_dsp_tone_curve_cookbook_bands(&dummyBand, -2, &dummyBand, 1, &outCount);
    QUANTAP_NATIVE_EXPECT_EQ(outCount, 0);
}

void testTruncatedAIFCRejectedAndLinearKernelValid() {
    const std::string path = "/tmp/quantap_truncated_aifc_" + std::to_string(getpid()) + ".aifc";
    // FORM(12) + COMM header(8) + 18-byte COMM payload (missing 4-byte compression FourCC).
    const uint8_t bytes[] = {
        'F', 'O', 'R', 'M', 0x00, 0x00, 0x00, 0x1E, 'A', 'I', 'F', 'C',
        'C', 'O', 'M', 'M', 0x00, 0x00, 0x00, 0x12,
        0x00, 0x02,
        0x00, 0x00, 0x00, 0x10,
        0x00, 0x10,
        0x40, 0x0E, 0xAC, 0x44, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    FILE* fp = std::fopen(path.c_str(), "wb");
    QUANTAP_NATIVE_EXPECT(fp != nullptr);
    if (fp == nullptr) {
        return;
    }
    QUANTAP_NATIVE_EXPECT_EQ(std::fwrite(bytes, 1, sizeof(bytes), fp), sizeof(bytes));
    std::fclose(fp);

    auto decoded = quantap::file::AudioDecoderRegistry::openFile(path.c_str(), false, false);
    std::remove(path.c_str());
    QUANTAP_NATIVE_EXPECT(decoded == nullptr);

    std::vector<double> taps(63, 0.0);
    quantap::dsp::designLinearKernel(taps.data(), static_cast<int>(taps.size()), 4, 0, 0, 1);
    double sum = 0.0;
    for (double t : taps) {
        QUANTAP_NATIVE_EXPECT(std::isfinite(t));
        sum += t;
    }
    QUANTAP_NATIVE_EXPECT(sum > 0.5);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(NativeBridgeGuardsAndSyncTests) {
    testHTTPServeBridgeConcurrentHandleAndStream();
    testDACDeadlineIOPhaseAtomicReadWrite();
    testGridHuntMailboxConcurrentPostedArmAndOverflow();
    testDACClockIntentForgetClearsReusedAddress();
    testHALObjectIDsAreMonotonic();
    testCBridgeBridgeNullNegativeCapAndNonFiniteGuards();
    testTruncatedAIFCRejectedAndLinearKernelValid();
}
