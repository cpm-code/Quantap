#pragma once

#include <stdint.h>

#include "Control.h"

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

enum {
    quantapDACVolumeSoftware = 0,
    quantapDACVolumeHardware = 1
};

enum {
    quantapDACVolumeTargetCap = 32
};

typedef struct QuantapVolumeTarget {
    uint32_t object;
    uint32_t scope;
    uint32_t element;
    uint32_t scalarSel;
    uint32_t dbSel;
} QuantapVolumeTarget;

typedef struct QuantapVolumeMuteTarget {
    uint32_t object;
    uint32_t selector;
    uint32_t scope;
    uint32_t element;
} QuantapVolumeMuteTarget;

typedef struct QuantapVolumeTargets {
    QuantapVolumeTarget volume[quantapDACVolumeTargetCap];
    int32_t volumeCount;
    QuantapVolumeMuteTarget mute[quantapDACVolumeTargetCap];
    int32_t muteCount;
    uint32_t panObject;
    int32_t hasDevicePan;
} QuantapVolumeTargets;

typedef struct QuantapDACVolumeRequest {
    int32_t mode;
    float pcmGain;
    float scalar;
    int32_t muted;
    int32_t balance;
    int32_t hasPan;
    float rangeLoDb;
    float rangeHiDb;
    int32_t stages;
    int32_t matchPipeBitDepth;
    int32_t deviceBitDepth;
    int32_t clientIsInteger;
    int32_t allowClientRestart;
    int32_t mutesDigitalGain;
    int32_t alignHoldDelay;
    int32_t holdDelayFrames;
    float sampleRateHz;
} QuantapDACVolumeRequest;

typedef struct QuantapDACControlSnapshot {
    uint64_t doneTicket;
    int32_t egressAccepting;
    float gainTarget;
    int32_t analogOwned;
    float analogScalar;
    float analogQueuedScalar;
    int32_t analogMuted;
    int32_t analogParkedAtUnity;
    int32_t handoffPhase;
    float chipDb;
    int32_t chipDbValid;
    int32_t pcmReleaseAttempts;
    int32_t effects;
    uint32_t device;
    float volumeGain;
    int32_t volumeGainValid;
    uint64_t externalVolumeSeq;
    float externalVolumeScalar;
    int32_t externalVolumeValid;
} QuantapDACControlSnapshot;

enum {
    quantapDACFxRestartClient = 1,
    quantapDACFxRestamp = 2
};

enum {
    quantapDACHandoffPhaseIdle = 0,
    quantapDACHandoffPhaseRunning = 1
};

typedef struct QuantapDACDeadline QuantapDACDeadline;

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_control_dac_bind(
    QuantapControl* loop, QuantapDACDeadline* _Nullable deadline, uint32_t device);
#endif
uint64_t quantap_control_dac_set_volume(QuantapControl* loop, const QuantapDACVolumeRequest* req);
#if defined(__cplusplus) || !defined(__OBJC__)
uint64_t quantap_control_dac_handoff(QuantapControl* loop, const QuantapDACVolumeRequest* req);
#endif
uint64_t quantap_control_dac_volume_mode_switch(
    QuantapControl* loop, const QuantapDACVolumeRequest* req, void* _Nullable ctx);
#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_control_dac_copy_last_volume(QuantapControl* loop, QuantapDACVolumeRequest* _Nullable out);
uint64_t quantap_control_dac_snap_gain(QuantapControl* loop, float gain);
uint64_t quantap_control_dac_fade(QuantapControl* loop, float gain, double seconds);
uint64_t quantap_control_dac_fade_frames(QuantapControl* loop, float gain, int frames);
#endif
uint64_t quantap_control_dac_enter_silent(QuantapControl* loop, double fadeSeconds);
uint64_t quantap_control_dac_enter_silent_frames(QuantapControl* loop, int frames);
uint64_t quantap_control_dac_resume(QuantapControl* loop, float softwareGain);
void quantap_control_dac_snapshot(QuantapControl* loop, QuantapDACControlSnapshot* out);

#if defined(__cplusplus) || !defined(__OBJC__)
uint64_t quantap_control_system_output_route(QuantapControl* loop, uint32_t device);
uint64_t quantap_control_system_output_restore(QuantapControl* loop);
void quantap_control_system_output_restore_now(QuantapControl* loop);
#endif
void quantap_control_system_output_set_record_path(QuantapControl* loop, const char* path);

QUANTAP_C_BRIDGE_END
