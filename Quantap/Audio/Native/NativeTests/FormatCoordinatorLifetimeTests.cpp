// Format coordinator apply blocks must keep CoordinatorState alive after
// the caller returns, including when the coordinator is destroyed first.

#include "FormatCoordinatorBridge.h"
#include "NativeTestAssert.hpp"

#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <thread>
#include <vector>

#if QUANTAP_TEST_HOOKS
extern "C" void quantap_format_coordinator_test_handle_player_info(
    QuantapFormatCoordinator* coordinator, CFDictionaryRef userInfo);
#endif

namespace {

CFDictionaryRef playingInfo() {
    const void* keys[] = {CFSTR("Player State")};
    const void* values[] = {CFSTR("Playing")};
    return CFDictionaryCreate(
        kCFAllocatorDefault,
        keys,
        values,
        1,
        &kCFTypeDictionaryKeyCallBacks,
        &kCFTypeDictionaryValueCallBacks);
}

void noopWork(void*) {}

void drain(dispatch_queue_t queue) {
    dispatch_sync_f(queue, nullptr, noopWork);
}

void testApplyBlockUpdatesPlaying() {
#if QUANTAP_TEST_HOOKS
    dispatch_queue_t queue =
        dispatch_queue_create("com.quantap.music.playerinfo", DISPATCH_QUEUE_SERIAL);
    QUANTAP_NATIVE_EXPECT(queue != nullptr);
    QuantapFormatCoordinator* fc = quantap_format_coordinator_create();
    QUANTAP_NATIVE_EXPECT(fc != nullptr);
    quantap_format_coordinator_start(fc, queue);
    CFDictionaryRef info = playingInfo();
    QUANTAP_NATIVE_EXPECT(info != nullptr);
    quantap_format_coordinator_test_handle_player_info(fc, info);
    CFRelease(info);
    drain(queue);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_format_coordinator_notified_playing(fc), 1);
    quantap_format_coordinator_destroy(fc);
    dispatch_release(queue);
#endif
}

void testApplyBlockSurvivesDestroy() {
#if QUANTAP_TEST_HOOKS
    dispatch_queue_t queue =
        dispatch_queue_create("com.quantap.music.playerinfo", DISPATCH_QUEUE_SERIAL);
    QUANTAP_NATIVE_EXPECT(queue != nullptr);
    QuantapFormatCoordinator* fc = quantap_format_coordinator_create();
    QUANTAP_NATIVE_EXPECT(fc != nullptr);
    quantap_format_coordinator_start(fc, queue);
    CFDictionaryRef info = playingInfo();
    QUANTAP_NATIVE_EXPECT(info != nullptr);
    quantap_format_coordinator_test_handle_player_info(fc, info);
    CFRelease(info);
    quantap_format_coordinator_destroy(fc);
    drain(queue);
    dispatch_release(queue);
#endif
}

void testConcurrentPlayerInfoDoesNotRacePacking() {
#if QUANTAP_TEST_HOOKS
    dispatch_queue_t queue =
        dispatch_queue_create("com.quantap.music.playerinfo.concurrent", DISPATCH_QUEUE_SERIAL);
    QuantapFormatCoordinator* fc = quantap_format_coordinator_create();
    quantap_format_coordinator_start(fc, queue);
    CFDictionaryRef info = playingInfo();
    std::vector<std::thread> threads;
    threads.reserve(4);
    for (int t = 0; t < 4; ++t) {
        threads.emplace_back([fc, info]() {
            for (int i = 0; i < 32; ++i) {
                quantap_format_coordinator_test_handle_player_info(fc, info);
            }
        });
    }
    for (auto& th : threads) {
        th.join();
    }
    drain(queue);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_format_coordinator_notified_playing(fc), 1);
    CFRelease(info);
    quantap_format_coordinator_destroy(fc);
    dispatch_release(queue);
#endif
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(FormatCoordinatorLifetimeTests) {
    testApplyBlockUpdatesPlaying();
    testApplyBlockSurvivesDestroy();
    testConcurrentPlayerInfoDoesNotRacePacking();
}
