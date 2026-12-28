#include "AudioDeadlinePolicy.h"
#include "HALPropertyBridge.h"
#include "NativeTestAssert.hpp"
#include "USBPhysicalFormatBridge.h"
#include <CoreAudio/AudioHardware.h>
#include <cmath>
#include <cstring>
#include "HALScopedPropertyListener.hpp"
#include "SerialQueueDispatch.hpp"
#include <atomic>
#include <memory>
#include <os/lock.h>

namespace sub_0 {
namespace {

void testMergeRejectsEmpty() {
    double out[4] = {1, 2, 3, 4};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_device_merge_nominal_rates(nullptr, 0, 0, nullptr, 4), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_device_merge_nominal_rates(nullptr, 0, 0, out, 0), 0);
    const double rates[] = {kPCMRate44100};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_device_merge_nominal_rates(rates, 1, 0, out, 0), 0);
}

void testMergeRoundsFiltersUniquesAndSorts() {
    const double minRate = quantap_pcm_min_rate();
    const double rates[] = {
        96000.4, 8000.0, 44100.4, kPCMRate44100, -1.0, NAN, kPCMRate96000, kPCMRate48000};
    double out[8] = {};
    const int32_t n = quantap_hal_device_merge_nominal_rates(
        rates, static_cast<int32_t>(sizeof rates / sizeof rates[0]), 0, out, 8);
    QUANTAP_NATIVE_EXPECT_EQ(n, 3);
    QUANTAP_NATIVE_EXPECT_EQ(out[0], kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_EQ(out[1], kPCMRate48000);
    QUANTAP_NATIVE_EXPECT_EQ(out[2], 96000.0);
    QUANTAP_NATIVE_EXPECT(minRate <= out[0]);
}

void testMergeExpandsUSBGrid() {
    const double rates[] = {kPCMRate44100};
    double out[16] = {};
    const int32_t n = quantap_hal_device_merge_nominal_rates(rates, 1, 1, out, 16);
    double expect[16];
    const int32_t expectCount = quantap_usb_pcm_rates(expect, 16);
    QUANTAP_NATIVE_EXPECT_EQ(n, expectCount);
    for (int32_t i = 0; i < n; ++i) {
        QUANTAP_NATIVE_EXPECT_EQ(out[i], expect[i]);
    }
}

void testMergeRespectsCap() {
    const double rates[] = {kPCMRate192000, kPCMRate44100, kPCMRate48000};
    double out[2] = {0, 0};
    const int32_t n = quantap_hal_device_merge_nominal_rates(rates, 3, 0, out, 2);
    QUANTAP_NATIVE_EXPECT_EQ(n, 2);
    QUANTAP_NATIVE_EXPECT_EQ(out[0], kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_EQ(out[1], kPCMRate48000);
}

void testUnknownDeviceProducesNothing() {
    char name[8] = {'x', 'x', 'x', 'x', 'x', 'x', 'x', 'x'};
    char uid[8] = {'y', 'y', 'y', 'y', 'y', 'y', 'y', 'y'};
    int32_t inCh = 9;
    int32_t outCh = 9;
    double rates[4] = {1, 2, 3, 4};
    int32_t rateCount = 9;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_audio_device_probe(0, name, 8, uid, 8, &inCh, &outCh, rates, 4, &rateCount), 0);
    QUANTAP_NATIVE_EXPECT_EQ(name[0], '\0');
    QUANTAP_NATIVE_EXPECT_EQ(uid[0], '\0');
    QUANTAP_NATIVE_EXPECT_EQ(inCh, 0);
    QUANTAP_NATIVE_EXPECT_EQ(outCh, 0);
    QUANTAP_NATIVE_EXPECT_EQ(rateCount, 0);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hal_audio_device_probe(
            kAudioObjectUnknown, nullptr, 0, nullptr, 0, nullptr, nullptr, nullptr, 0, nullptr),
        0);

    int32_t count = 7;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_device_nominal_rates(0, rates, 4, &count), 0);
    QUANTAP_NATIVE_EXPECT_EQ(count, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_device_nominal_rates(0, nullptr, 4, nullptr), 0);
}

QuantapHALFormatSample sample(double rate, double lo, double hi, uint32_t bits, uint32_t flags = 0) {
    QuantapHALFormatSample row{};
    row.sampleRate = rate;
    row.rangeMin = lo;
    row.rangeMax = hi;
    row.formatID = kAudioFormatLinearPCM;
    row.formatFlags = flags;
    row.bitsPerChannel = bits;
    return row;
}

void testPCMDepth() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_pcm_depth(kAudioFormatLinearPCM, 0, 16), 16);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_pcm_depth(kAudioFormatLinearPCM, 0, 20), 16);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_pcm_depth(kAudioFormatLinearPCM, 0, 24), 24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_pcm_depth(kAudioFormatLinearPCM, 0, 32), 32);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_pcm_depth(0, 0, 24), 24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_pcm_depth(kAudioFormatLinearPCM, 0, 8), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hal_pcm_depth(kAudioFormatLinearPCM, kAudioFormatFlagIsFloat, 32), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_pcm_depth(1, 0, 16), 0);
}

void testOutputModesFromFormats() {
    const QuantapHALFormatSample rows[] = {
        sample(kPCMRate44100, kPCMRate44100, kPCMRate96000, 24),
        sample(kPCMRate44100, kPCMRate44100, kPCMRate96000, 16),
        sample(kPCMRate48000, 0.0, 0.0, 32, kAudioFormatFlagIsFloat),
    };
    QuantapHALOutputMode out[8] = {};
    const int32_t n = quantap_hal_output_modes_from_formats(0, rows, 3, out, 8);
    QUANTAP_NATIVE_EXPECT_EQ(n, 8);
    QUANTAP_NATIVE_EXPECT_EQ(out[0].sampleRate, kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_EQ(out[0].bitDepth, 16);
    QUANTAP_NATIVE_EXPECT_EQ(out[1].sampleRate, kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_EQ(out[1].bitDepth, 24);
    QUANTAP_NATIVE_EXPECT_EQ(out[6].sampleRate, 96000.0);
    QUANTAP_NATIVE_EXPECT_EQ(out[6].bitDepth, 16);
    QUANTAP_NATIVE_EXPECT_EQ(out[7].bitDepth, 24);

    QuantapHALOutputMode one[1] = {};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_output_modes_from_formats(0, rows, 3, one, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(one[0].sampleRate, kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_EQ(one[0].bitDepth, 16);

    QuantapHALOutputMode usb[32] = {};
    const QuantapHALFormatSample only24[] = {sample(kPCMRate44100, kPCMRate44100, kPCMRate44100, 24)};
    const int32_t expanded = quantap_hal_output_modes_from_formats(1, only24, 1, usb, 32);
    QUANTAP_NATIVE_EXPECT_EQ(expanded, 10);
    QUANTAP_NATIVE_EXPECT_EQ(usb[0].sampleRate, kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_EQ(usb[0].bitDepth, 24);
    QUANTAP_NATIVE_EXPECT_EQ(usb[9].sampleRate, 768000.0);
    QUANTAP_NATIVE_EXPECT_EQ(usb[9].bitDepth, 24);

    const QuantapHALFormatSample quiet[] = {sample(8000.0, 0.0, 0.0, 16)};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_output_modes_from_formats(1, quiet, 1, usb, 32), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_output_modes_from_formats(0, nullptr, 0, nullptr, 4), 0);
}

void testOutputModesUnknownDevice() {
    QuantapHALOutputMode out[4] = {};
    int32_t count = 9;
    int32_t channels = 9;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_device_output_modes(0, out, 4, &count, &channels), 0);
    QUANTAP_NATIVE_EXPECT_EQ(count, 0);
    QUANTAP_NATIVE_EXPECT_EQ(channels, 2);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(HALAudioDevicePolicyTests) {
    testMergeRejectsEmpty();
    testMergeRoundsFiltersUniquesAndSorts();
    testMergeExpandsUSBGrid();
    testMergeRespectsCap();
    testUnknownDeviceProducesNothing();
    testPCMDepth();
    testOutputModesFromFormats();
    testOutputModesUnknownDevice();
}

} // namespace sub_0

namespace sub_1 {
namespace {

void testAddRemoveRejectNullAddressAndBlock() {
    AudioObjectPropertyAddress addr{};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hal_add_property_listener_block(1, nullptr, nullptr, nullptr),
        kAudioHardwareIllegalOperationError);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hal_remove_property_listener_block(1, nullptr, nullptr, nullptr),
        kAudioHardwareIllegalOperationError);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hal_add_property_listener_block(1, &addr, nullptr, nullptr),
        kAudioHardwareIllegalOperationError);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_hal_remove_property_listener_block(1, &addr, nullptr, nullptr),
        kAudioHardwareIllegalOperationError);
}

void testStoreRecordsOnlySuccessfulAdds() {
    QuantapHALHealthListenerStore store{};
    quantap_hal_health_listener_store_clear(&store);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_health_listener_count(&store), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_health_listener_count(nullptr), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_test_hal_health_listener_record(&store, 0, 1, 1, noErr),
        kAudioHardwareIllegalOperationError);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_test_hal_health_listener_record(nullptr, 11, 1, 1, noErr),
        kAudioHardwareIllegalOperationError);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_test_hal_health_listener_record(&store, 11, 1, 1, kAudioHardwareIllegalOperationError),
        kAudioHardwareIllegalOperationError);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_health_listener_count(&store), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_test_hal_health_listener_record(&store, 11, 1, 1, noErr), noErr);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_test_hal_health_listener_record(&store, 11, 2, 1, noErr), noErr);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_test_hal_health_listener_record(&store, 22, 1, 0, noErr), noErr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_health_listener_count(&store), 3);
}

void testStoreDetachMatchingAndAll() {
    QuantapHALHealthListenerStore store{};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_test_hal_health_listener_record(&store, 11, 1, 1, noErr), noErr);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_test_hal_health_listener_record(&store, 11, 2, 1, noErr), noErr);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_test_hal_health_listener_record(&store, 22, 1, 0, noErr), noErr);
    quantap_test_hal_health_listener_drop(&store, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_health_listener_count(&store), 3);
    quantap_test_hal_health_listener_drop(&store, 11);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_health_listener_count(&store), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_test_hal_health_listener_record(&store, 11, 1, 1, noErr), noErr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_health_listener_count(&store), 2);
    quantap_test_hal_health_listener_drop_all(&store);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_health_listener_count(&store), 0);
}

void testStoreRejectsWhenFull() {
    QuantapHALHealthListenerStore store{};
    for (int i = 0; i < quantapHALHealthListenerCap; ++i) {
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_test_hal_health_listener_record(
                &store, static_cast<uint32_t>(i + 1), 1, 0, noErr),
            noErr);
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_health_listener_count(&store), quantapHALHealthListenerCap);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_test_hal_health_listener_record(&store, 99, 1, 0, noErr),
        kAudioHardwareIllegalOperationError);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_health_listener_count(&store), quantapHALHealthListenerCap);
    quantap_test_hal_health_listener_drop(&store, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_health_listener_count(&store), quantapHALHealthListenerCap - 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_test_hal_health_listener_record(&store, 99, 1, 0, noErr), noErr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_hal_health_listener_count(&store), quantapHALHealthListenerCap);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(HALHealthListenerPolicyTests) {
    testAddRemoveRejectNullAddressAndBlock();
    testStoreRecordsOnlySuccessfulAdds();
    testStoreDetachMatchingAndAll();
    testStoreRejectsWhenFull();
}

} // namespace sub_1

namespace sub_2 {
namespace {

struct WatchState {
    os_unfair_lock lock = OS_UNFAIR_LOCK_INIT;
    std::atomic<int32_t>* dirty = nullptr;
    quantap::hal::HALScopedPropertyListener* listener = nullptr;
    int marker = 11;
    int fires = 0;
    int stores = 0;
    int useAfterReset = 0;
};

struct Hooks {
    int adds = 0;
    int removes = 0;
    int failAdd = 0;
    int invokeOnRemove = 0;
    void* block = nullptr;
    AudioObjectID object = 0;

    static OSStatus add(
        void* ctx,
        AudioObjectID object,
        const AudioObjectPropertyAddress*,
        dispatch_queue_t,
        AudioObjectPropertyListenerBlock block) {
        auto* hooks = static_cast<Hooks*>(ctx);
        hooks->adds += 1;
        hooks->object = object;
        hooks->block = reinterpret_cast<void*>(block);
        if (hooks->failAdd != 0) {
            return kAudioHardwareIllegalOperationError;
        }
        return noErr;
    }

    static OSStatus remove(
        void* ctx,
        AudioObjectID,
        const AudioObjectPropertyAddress* address,
        dispatch_queue_t,
        AudioObjectPropertyListenerBlock block) {
        auto* hooks = static_cast<Hooks*>(ctx);
        hooks->removes += 1;
        if (hooks->invokeOnRemove != 0 && block != nullptr && address != nullptr) {
            block(1, address);
        }
        return noErr;
    }

    quantap::hal::HALScopedPropertyListenerHooks asHooks() {
        quantap::hal::HALScopedPropertyListenerHooks out;
        out.ctx = this;
        out.add = &Hooks::add;
        out.remove = &Hooks::remove;
        return out;
    }
};

AudioObjectPropertyAddress anyAddress() {
    return AudioObjectPropertyAddress{
        kAudioDevicePropertyNominalSampleRate,
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain,
    };
}

void detach(WatchState& state) {
    os_unfair_lock_lock(&state.lock);
    state.dirty = nullptr;
    os_unfair_lock_unlock(&state.lock);
}

void fireStore(const std::shared_ptr<WatchState>& state) {
    os_unfair_lock_lock(&state->lock);
    if (state->dirty != nullptr) {
        state->dirty->fetch_add(1, std::memory_order_relaxed);
        state->stores += 1;
    }
    state->fires += 1;
    os_unfair_lock_unlock(&state->lock);
}

void fireReset(const std::shared_ptr<WatchState>& state) {
    if (state->listener != nullptr) {
        state->listener->reset();
    }
    state->marker = 12;
    state->useAfterReset = static_cast<int>(state.use_count());
}

dispatch_queue_t makeQueue() {
    dispatch_queue_t queue = dispatch_queue_create("com.quantap.hal-listener-test", DISPATCH_QUEUE_SERIAL);
    quantap::support::tagSerialQueue(queue);
    return queue;
}

void testInstallRejectsEmptyInputs() {
    quantap::hal::HALScopedPropertyListener listener;
    Hooks hooks;
    const auto hooked = hooks.asHooks();
    dispatch_queue_t queue = makeQueue();
    auto state = std::make_shared<WatchState>();
    const OSStatus illegal = kAudioHardwareIllegalOperationError;
    QUANTAP_NATIVE_EXPECT_EQ(
        listener.installWithHooks(0, anyAddress(), queue, state, fireStore, detach, &hooked), illegal);
    QUANTAP_NATIVE_EXPECT_EQ(
        listener.installWithHooks(7, anyAddress(), nullptr, state, fireStore, detach, &hooked), illegal);
    QUANTAP_NATIVE_EXPECT_EQ(
        listener.installWithHooks(
            7, anyAddress(), queue, std::shared_ptr<WatchState>{}, fireStore, detach, &hooked),
        illegal);
    quantap::hal::HALScopedPropertyListener::FireFn<WatchState> noFire = nullptr;
    quantap::hal::HALScopedPropertyListener::DetachFn<WatchState> noDetach = nullptr;
    QUANTAP_NATIVE_EXPECT_EQ(
        listener.installWithHooks(7, anyAddress(), queue, state, noFire, detach, &hooked), illegal);
    QUANTAP_NATIVE_EXPECT_EQ(
        listener.installWithHooks(7, anyAddress(), queue, state, fireStore, noDetach, &hooked), illegal);
    QUANTAP_NATIVE_EXPECT_EQ(hooks.adds, 0);
    QUANTAP_NATIVE_EXPECT(!listener.installed());
    listener.testInvoke();
    quantap::support::detail::releaseDispatchObject(queue);
}

void testFailedAddReleasesTheBlock() {
    quantap::hal::HALScopedPropertyListener listener;
    Hooks hooks;
    hooks.failAdd = 1;
    const auto hooked = hooks.asHooks();
    dispatch_queue_t queue = makeQueue();
    auto state = std::make_shared<WatchState>();
    const OSStatus status =
        listener.installWithHooks(7, anyAddress(), queue, state, fireStore, detach, &hooked);
    QUANTAP_NATIVE_EXPECT_EQ(status, kAudioHardwareIllegalOperationError);
    QUANTAP_NATIVE_EXPECT_EQ(hooks.adds, 1);
    QUANTAP_NATIVE_EXPECT_EQ(hooks.removes, 0);
    QUANTAP_NATIVE_EXPECT(!listener.installed());
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<long long>(state.use_count()), 1);
    listener.reset();
    quantap::support::detail::releaseDispatchObject(queue);
}

void testDetachNullsDirtyBeforeAnInFlightRemoveCallback() {
    quantap::hal::HALScopedPropertyListener listener;
    Hooks hooks;
    const auto hooked = hooks.asHooks();
    dispatch_queue_t queue = makeQueue();
    auto state = std::make_shared<WatchState>();
    std::atomic<int32_t> dirty{0};
    state->dirty = &dirty;
    QUANTAP_NATIVE_EXPECT_EQ(
        listener.installWithHooks(7, anyAddress(), queue, state, fireStore, detach, &hooked), noErr);
    QUANTAP_NATIVE_EXPECT(listener.installed());
    QUANTAP_NATIVE_EXPECT_EQ(hooks.object, 7);
    listener.testInvoke();
    QUANTAP_NATIVE_EXPECT_EQ(state->fires, 1);
    QUANTAP_NATIVE_EXPECT_EQ(state->stores, 1);
    QUANTAP_NATIVE_EXPECT_EQ(dirty.load(), 1);
    hooks.invokeOnRemove = 1;
    listener.reset();
    QUANTAP_NATIVE_EXPECT_EQ(hooks.removes, 1);
    QUANTAP_NATIVE_EXPECT_EQ(state->fires, 2);
    QUANTAP_NATIVE_EXPECT_EQ(state->stores, 1);
    QUANTAP_NATIVE_EXPECT_EQ(dirty.load(), 1);
    listener.reset();
    QUANTAP_NATIVE_EXPECT_EQ(hooks.removes, 1);
    QUANTAP_NATIVE_EXPECT(!listener.installed());
    quantap::support::detail::releaseDispatchObject(queue);
}

void testReentrantResetKeepsStateAliveUntilTheBlockIsReleased() {
    quantap::hal::HALScopedPropertyListener listener;
    Hooks hooks;
    const auto hooked = hooks.asHooks();
    dispatch_queue_t queue = makeQueue();
    auto state = std::make_shared<WatchState>();
    state->listener = &listener;
    QUANTAP_NATIVE_EXPECT_EQ(
        listener.installWithHooks(7, anyAddress(), queue, state, fireReset, detach, &hooked), noErr);
    dispatch_suspend(queue);
    listener.testInvoke();
    QUANTAP_NATIVE_EXPECT_EQ(state->marker, 12);
    QUANTAP_NATIVE_EXPECT(state->useAfterReset >= 2);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<long long>(state.use_count()), 2);
    QUANTAP_NATIVE_EXPECT(!listener.installed());
    dispatch_resume(queue);
    quantap::support::drainSerialQueue(queue);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<long long>(state.use_count()), 1);
    QUANTAP_NATIVE_EXPECT_EQ(state->marker, 12);
    quantap::support::detail::releaseDispatchObject(queue);
}

void testOffQueueResetReleasesTheBlockImmediately() {
    quantap::hal::HALScopedPropertyListener listener;
    Hooks hooks;
    const auto hooked = hooks.asHooks();
    dispatch_queue_t queue = makeQueue();
    auto state = std::make_shared<WatchState>();
    QUANTAP_NATIVE_EXPECT_EQ(
        listener.installWithHooks(4, anyAddress(), queue, state, fireStore, detach, &hooked), noErr);
    const auto again = hooks.asHooks();
    QUANTAP_NATIVE_EXPECT_EQ(
        listener.installWithHooks(9, anyAddress(), queue, state, fireStore, detach, &again), noErr);
    QUANTAP_NATIVE_EXPECT_EQ(hooks.adds, 2);
    QUANTAP_NATIVE_EXPECT_EQ(hooks.removes, 1);
    QUANTAP_NATIVE_EXPECT_EQ(hooks.object, 9);
    listener.reset();
    QUANTAP_NATIVE_EXPECT_EQ(hooks.removes, 2);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<long long>(state.use_count()), 1);
    quantap::support::detail::releaseDispatchObject(queue);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(HALScopedPropertyListenerLifetimeTests) {
    testInstallRejectsEmptyInputs();
    testFailedAddReleasesTheBlock();
    testDetachNullsDirtyBeforeAnInFlightRemoveCallback();
    testReentrantResetKeepsStateAliveUntilTheBlockIsReleased();
    testOffQueueResetReleasesTheBlockImmediately();
}

} // namespace sub_2
