#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct QuantapFilePlaybackStatus {
    int32_t active;
    int32_t paused;
    int32_t formatSwitchPending;
    int32_t reachedEOF;
    uint32_t sampleRate;
    uint16_t bitsPerSample;
    uint16_t channels;
    uint64_t currentFrame;
    uint64_t totalFrames;
    uint64_t transitionGen;
    float peakL;
    float peakR;
    uint8_t isDoP;
} QuantapFilePlaybackStatus;

typedef enum QuantapUpstreamSource {
    quantapUpstreamSourceMusicTap = 0,
    quantapUpstreamSourceFile = 1,
    quantapUpstreamSourceSyntheticTest = 2,
} QuantapUpstreamSource;

struct QuantapControl;

void quantap_source_to_sink_set_upstream_source(int32_t source);
int32_t quantap_source_to_sink_upstream_source(void);
int32_t quantap_source_to_sink_file_start(
    struct QuantapControl* _Nullable control,
    const char* _Nullable path,
    const char* _Nullable nextPath,
    uint32_t outputDevice,
    int32_t endpointBits,
    int32_t dspOn,
    int32_t multiplier,
    uint64_t startFrame,
    int32_t startPaused,
    int32_t dopEnabled,
    int32_t nextDopEnabled,
    int32_t dsdLowPassHz,
    int32_t dsdGainDb);

int32_t quantap_source_to_sink_file_set_next(
    const char* _Nullable nextPath,
    int32_t nextDopEnabled,
    int32_t dsdLowPassHz,
    int32_t dsdGainDb);
void quantap_source_to_sink_file_set_paused(int32_t paused);
int32_t quantap_source_to_sink_file_seek(uint64_t frame);
int32_t quantap_source_to_sink_file_reconfigure(
    uint32_t outputDevice,
    int32_t endpointBits,
    int32_t dspOn,
    int32_t multiplier,
    int32_t dopEnabled);
int32_t quantap_source_to_sink_file_advance_format_switch(
    int32_t endpointBits,
    int32_t multiplier,
    int32_t dopEnabled);
void quantap_source_to_sink_file_stop(void);
int32_t quantap_source_to_sink_file_status(QuantapFilePlaybackStatus* _Nullable out);

#ifdef __cplusplus
}
#endif
