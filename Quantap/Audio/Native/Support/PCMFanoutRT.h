#pragma once

#include <stdint.h>
#include <stddef.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

int quantap_pcm_ring_read(
    void* _Nullable ring,
    void* _Nullable dest,
    int maxLength,
    int bytesPerFrame,
    int channels,
    int bits,
    int isFloat,
    float* _Nullable peakL,
    float* _Nullable peakR) QUANTAP_RT;

int quantap_pcm_ring_sink_scratch_arm_bytes(void);
void quantap_pcm_ring_sink_scratch_reserve(int bytes);
#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_pcm_ring_sink_scratch_capacity(void);
uint8_t* _Nullable quantap_pcm_ring_sink_scratch_ensure(size_t need);
#endif

int quantap_pcm_ring_read_sink(
    void* _Nullable ring,
    void* _Nullable dest,
    int maxLength,
    int ringBytesPerFrame,
    int outBytesPerFrame,
    int channels,
    int outBits,
    int isFloat,
    float* _Nullable peakL,
    float* _Nullable peakR);

int quantap_pcm_ring_write(
    void* _Nullable ring,
    const void* _Nullable bytes,
    int length,
    int bytesPerFrame,
    int channels,
    int bits,
    int isFloat,
    int* _Nullable dropped,
    float* _Nullable peakL,
    float* _Nullable peakR) QUANTAP_RT;

typedef struct QuantapFanout QuantapFanout;
QuantapFanout* _Nullable quantap_fanout_create(void* _Nullable source, void* _Nullable http);
void quantap_fanout_set_format(
    QuantapFanout* fan,
    int bytesPerFrame,
    int chunkFrames,
    double emptySeconds) QUANTAP_RT;
void quantap_fanout_set_lead_frames(QuantapFanout* fan, int frames) QUANTAP_RT;
void quantap_fanout_start(QuantapFanout* fan);
void quantap_fanout_stop(QuantapFanout* fan);
#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_fanout_is_running(const QuantapFanout* _Nullable fan) QUANTAP_RT;
#endif
/// Dekker barrier so ring wipes cannot race in-flight fanout copies into HTTP.
void quantap_fanout_begin_wipe_barrier(QuantapFanout* fan);
void quantap_fanout_end_wipe_barrier(QuantapFanout* fan);
void quantap_fanout_destroy(QuantapFanout* _Nullable fan);

/// 1 removes the ~1.5 ms splice declick and decay. 0 keeps the current fade.
void quantap_pcm_splice_fade_remove_set(int remove);
#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_pcm_splice_fade_remove_get(void);
#endif
void quantap_pcm_output_fade_in_ms_set(int ms);
int quantap_pcm_output_fade_in_ms_get(void);
void quantap_pcm_output_fade_out_ms_set(int ms);
int quantap_pcm_output_fade_out_ms_get(void);
#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_pcm_output_fade_frames_for_ms(int ms, double sampleRate);
#endif

QUANTAP_C_BRIDGE_END
