#pragma once

/// C ABI for LockFreePCMRingBuffer (keeps C++ header off the Swift bridging graph).
#include "PCMRingMeterBridge.h"
#include <stddef.h>
#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

typedef struct QuantapPCMRing QuantapPCMRing;

QuantapPCMRing* _Nullable quantap_pcm_ring_storage_create(intptr_t physicalCapacityBytes);
void quantap_pcm_ring_storage_destroy(QuantapPCMRing* _Nullable ring);
void* _Nullable quantap_pcm_ring_storage_raw(QuantapPCMRing* _Nullable ring);

size_t quantap_pcm_ring_storage_write(QuantapPCMRing* _Nullable ring, const void* _Nullable data, intptr_t length);
size_t quantap_pcm_ring_storage_read(QuantapPCMRing* _Nullable ring, void* _Nullable dest, intptr_t maxLength);
size_t quantap_pcm_ring_storage_drop(QuantapPCMRing* _Nullable ring, intptr_t length);
size_t quantap_pcm_ring_storage_discard_newest(QuantapPCMRing* _Nullable ring, intptr_t length);
void quantap_pcm_ring_storage_wipe(QuantapPCMRing* _Nullable ring);
#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_pcm_ring_storage_reset_generation(QuantapPCMRing* _Nullable ring);
#endif

size_t quantap_pcm_ring_storage_available(const QuantapPCMRing* _Nullable ring);
size_t quantap_pcm_ring_storage_published(const QuantapPCMRing* _Nullable ring);
size_t quantap_pcm_ring_storage_free_space(const QuantapPCMRing* _Nullable ring);
size_t quantap_pcm_ring_storage_capacity(const QuantapPCMRing* _Nullable ring);
size_t quantap_pcm_ring_storage_physical_capacity(const QuantapPCMRing* _Nullable ring);

size_t quantap_pcm_ring_storage_set_capacity(QuantapPCMRing* _Nullable ring, intptr_t capacityBytes);
#if defined(__cplusplus) || !defined(__OBJC__)
uint64_t quantap_pcm_ring_producer_epoch(const QuantapPCMRing* _Nullable ring);
#endif
int quantap_pcm_ring_io_busy(const QuantapPCMRing* _Nullable ring);
void quantap_pcm_ring_storage_set_producer_ceiling(QuantapPCMRing* _Nullable ring, int bytes);
int quantap_pcm_ring_storage_producer_ceiling(const QuantapPCMRing* _Nullable ring);
void quantap_pcm_ring_set_consumer_floor(QuantapPCMRing* _Nullable ring, int bytes);
#if defined(__cplusplus) || !defined(__OBJC__)
uint64_t quantap_pcm_ring_stale_refused(const QuantapPCMRing* _Nullable ring);
uint64_t quantap_pcm_ring_total_written(const QuantapPCMRing* _Nullable ring);
uint64_t quantap_pcm_ring_total_consumed(const QuantapPCMRing* _Nullable ring);
#endif

typedef struct QuantapPCMRingFormat {
    double sampleRate;
    int32_t bitDepth;
    int32_t channels;
    int32_t isFloat;
} QuantapPCMRingFormat;

void quantap_pcm_ring_set_format(QuantapPCMRing* _Nullable ring, QuantapPCMRingFormat format);
QuantapPCMRingFormat quantap_pcm_ring_load_format(const QuantapPCMRing* _Nullable ring);

QUANTAP_C_BRIDGE_END
