#include "HALPropertyBridge.h"

#include <CoreAudio/AudioHardware.h>

extern "C" OSStatus quantap_hal_add_property_listener_block(
    AudioObjectID object,
    const AudioObjectPropertyAddress* address,
    dispatch_queue_t queue,
    AudioObjectPropertyListenerBlock block) {
    if (address == nullptr || block == nullptr) {
        return kAudioHardwareIllegalOperationError;
    }
    AudioObjectPropertyAddress addr = *address;
    return AudioObjectAddPropertyListenerBlock(object, &addr, queue, block);
}

extern "C" OSStatus quantap_hal_remove_property_listener_block(
    AudioObjectID object,
    const AudioObjectPropertyAddress* address,
    dispatch_queue_t queue,
    AudioObjectPropertyListenerBlock block) {
    if (address == nullptr || block == nullptr) {
        return kAudioHardwareIllegalOperationError;
    }
    AudioObjectPropertyAddress addr = *address;
    return AudioObjectRemovePropertyListenerBlock(object, &addr, queue, block);
}

#include <cstring>
#include "UnfairLock.hpp"

namespace {

constexpr int kCap = quantapHALHealthListenerCap;
quantap::support::UnfairLock gStoreLock;

void recount(QuantapHALHealthListenerStore* store) {
    int32_t n = 0;
    for (int i = 0; i < kCap; ++i) {
        if (store->entries[i].occupied) ++n;
    }
    store->count = n;
}

int firstFree(const QuantapHALHealthListenerStore* store) {
    for (int i = 0; i < kCap; ++i) {
        if (store->entries[i].occupied == 0) return i;
    }
    return -1;
}

int32_t recordStatus(QuantapHALHealthListenerStore* store,
                     uint32_t id,
                     uint32_t selector,
                     int32_t tap,
                     OSStatus status) {
    if (status != noErr) return status;
    const int slot = firstFree(store);
    if (slot < 0) return kAudioHardwareIllegalOperationError;
    QuantapHALHealthListenerEntry& e = store->entries[slot];
    e.id = id;
    e.selector = selector;
    e.tap = tap != 0 ? 1 : 0;
    e.occupied = 1;
    recount(store);
    return noErr;
}

void dropMatching(QuantapHALHealthListenerStore* store,
                  uint32_t id,
                  int all,
                  dispatch_queue_t queue,
                  AudioObjectPropertyListenerBlock tapBlock,
                  AudioObjectPropertyListenerBlock outputBlock,
                  int invokeRemove) {
    if (store == nullptr) return;
    if (!all && id == 0) return;
    struct PendingRemove {
        uint32_t id = 0;
        uint32_t selector = 0;
        int32_t tap = 0;
    };
    PendingRemove pending[kCap]{};
    int pendingCount = 0;
    {
        quantap::support::UnfairLockGuard lock(gStoreLock);
        for (int i = 0; i < kCap; ++i) {
            QuantapHALHealthListenerEntry& e = store->entries[i];
            if (e.occupied == 0) continue;
            if (!all && e.id != id) continue;
            if (invokeRemove && pendingCount < kCap) {
                pending[pendingCount++] = PendingRemove{e.id, e.selector, e.tap};
            }
            e = QuantapHALHealthListenerEntry{};
        }
        recount(store);
    }
    for (int i = 0; i < pendingCount; ++i) {
        AudioObjectPropertyAddress addr{
            pending[i].selector, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
        AudioObjectPropertyListenerBlock block = pending[i].tap != 0 ? tapBlock : outputBlock;
        if (block != nullptr) {
            (void)quantap_hal_remove_property_listener_block(pending[i].id, &addr, queue, block);
        }
    }
}

} // namespace

extern "C" {

void quantap_hal_health_listener_store_clear(QuantapHALHealthListenerStore* store) {
    if (store == nullptr) return;
    quantap::support::UnfairLockGuard lock(gStoreLock);
    std::memset(store, 0, sizeof(*store));
}

OSStatus quantap_hal_health_listener_listen(
    QuantapHALHealthListenerStore* store,
    AudioObjectID id,
    AudioObjectPropertySelector selector,
    int32_t tap,
    dispatch_queue_t queue,
    AudioObjectPropertyListenerBlock block) {
    if (store == nullptr || id == 0 || block == nullptr) {
        return kAudioHardwareIllegalOperationError;
    }
    {
        quantap::support::UnfairLockGuard lock(gStoreLock);
        if (firstFree(store) < 0) return kAudioHardwareIllegalOperationError;
    }
    AudioObjectPropertyAddress addr{
        selector, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
    const OSStatus status = quantap_hal_add_property_listener_block(id, &addr, queue, block);
    OSStatus recorded = noErr;
    {
        quantap::support::UnfairLockGuard lock(gStoreLock);
        recorded = recordStatus(store, id, selector, tap, status);
    }
    if (status == noErr && recorded != noErr) {
        (void)quantap_hal_remove_property_listener_block(id, &addr, queue, block);
    }
    return recorded == noErr ? status : recorded;
}

void quantap_hal_health_listener_detach(
    QuantapHALHealthListenerStore* store,
    AudioObjectID id,
    dispatch_queue_t queue,
    AudioObjectPropertyListenerBlock tapBlock,
    AudioObjectPropertyListenerBlock outputBlock) {
    dropMatching(store, id, 0, queue, tapBlock, outputBlock, 1);
}

void quantap_hal_health_listener_detach_all(
    QuantapHALHealthListenerStore* store,
    dispatch_queue_t queue,
    AudioObjectPropertyListenerBlock tapBlock,
    AudioObjectPropertyListenerBlock outputBlock) {
    dropMatching(store, 0, 1, queue, tapBlock, outputBlock, 1);
}

int32_t quantap_hal_health_listener_count(const QuantapHALHealthListenerStore* store) {
    if (store == nullptr) return 0;
    quantap::support::UnfairLockGuard lock(gStoreLock);
    return store->count;
}

#if defined(QUANTAP_TEST_HOOKS)
int32_t quantap_test_hal_health_listener_record(
    QuantapHALHealthListenerStore* store,
    uint32_t id,
    uint32_t selector,
    int32_t tap,
    int32_t addStatus) {
    if (store == nullptr || id == 0) return kAudioHardwareIllegalOperationError;
    quantap::support::UnfairLockGuard lock(gStoreLock);
    return recordStatus(store, id, selector, tap, addStatus);
}

void quantap_test_hal_health_listener_drop(
    QuantapHALHealthListenerStore* store,
    uint32_t id) {
    dropMatching(store, id, 0, nullptr, nullptr, nullptr, 0);
}

void quantap_test_hal_health_listener_drop_all(QuantapHALHealthListenerStore* store) {
    dropMatching(store, 0, 1, nullptr, nullptr, nullptr, 0);
}
#endif

} // extern "C"
