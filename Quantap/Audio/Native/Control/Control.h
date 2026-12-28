#pragma once

#include <stdint.h>

#include "SessionExecutionRunHandle.h"
#include "MixClockControl.h"

/// Single-threaded command queue + lock-free published snapshot; manual mode never spawns a thread.

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

enum {
    quantapControlModeManual = 0,
    quantapControlModeThreaded = 1,
};

enum {
    quantapControlClockSteady = 0,
    quantapControlClockVirtual = 1,
};

enum {
    quantapControlThreadSoftRT = 0,
    quantapControlThreadUserInteractive = 1,
};

enum {
    quantapControlCommandNop = 0,
    quantapControlCommandPing = 1,
    quantapControlCommandProbeNominalRate = 2,
    quantapControlCommandSessionExecutionStep = 3,
    quantapControlCommandRun = 5,
    quantapControlCommandWait = 6,
    quantapControlCommandCancelWait = 7,
    quantapControlCommandSignalWait = 9,
    quantapControlCommandRunDetached = 8,
    quantapControlCommandMixClockRequest = 10,
    quantapControlCommandMixClockBindTap = 11,
    quantapControlCommandMixClockTapNativeHz = 12,
    quantapControlCommandMixClockResetLedger = 13,
    quantapControlCommandDACBind = 14,
    quantapControlCommandDACSetVolume = 15,
    quantapControlCommandDACHandoff = 16,
    quantapControlCommandDACSnapGain = 17,
    quantapControlCommandDACFade = 18,
    quantapControlCommandDACEnterSilent = 19,
    quantapControlCommandDACResume = 20,
    quantapControlCommandDACResetPreroll = 21,
    quantapControlCommandDACRefreshAnalog = 22,
    quantapControlCommandSystemOutputRoute = 23,
    quantapControlCommandSystemOutputRestore = 24,
    quantapControlCommandSystemOutputRecordPath = 25,
    quantapControlCommandSession = 26,
};

enum {
    quantapControlSessionStart = 1,
    quantapControlSessionStop = 2,
    quantapControlSessionSettings = 3,
};

enum {
    quantapControlWaitTimedOut = 0,
    quantapControlWaitReady = 1,
    quantapControlWaitCancelled = 2,
    quantapControlWaitRefused = 3,
};

enum { quantapControlWaitSlots = 256 };

enum {
    quantapControlCommandPayloadBytes = 80,
};

typedef int32_t (*QuantapControlRunFn)(void* _Nullable ctx);
typedef void (*QuantapControlReleaseFn)(void* _Nullable ctx);

typedef struct QuantapControlRunPayload {
    QuantapControlRunFn _Nullable fn;
    void* _Nullable ctx;
    QuantapControlReleaseFn _Nullable release;
} QuantapControlRunPayload;

typedef struct QuantapControlWaitPayload {
    QuantapControlRunFn _Nullable poll;
    QuantapControlReleaseFn _Nullable release;
    void* _Nullable ctx;
    uint64_t periodNs;
    uint64_t timeoutNs;
} QuantapControlWaitPayload;

typedef struct QuantapControlCommand {
    int32_t kind;
    uint32_t device;
    uint64_t token;
    uint8_t payload[quantapControlCommandPayloadBytes];
} QuantapControlCommand;

typedef struct QuantapControlSnapshot {
    uint64_t sequence;
    uint64_t commandsApplied;
    uint64_t pings;
    uint64_t lastToken;
    uint64_t nowNs;
    uint64_t sessionExecutionSteps;
    uint64_t completionsDropped;
    uint64_t waitsPending;
    double lastNominalRate;
    double mixDumpRate;
    int32_t lastCommandKind;
    int32_t lastHALStatus;
    uint32_t lastDevice;
    int32_t lastSessionExecutionStatus;
    int32_t mixClockDidSet;
    int32_t sessionStreaming;
    int32_t sessionDSPOn;
    int32_t sessionRevision;
} QuantapControlSnapshot;

typedef struct QuantapControlSessionPayload {
    int32_t op;
    int32_t dspOn;
    int32_t pipeMode;
    int32_t multiplier;
    double endpointRate;
    int32_t endpointBits;
    int32_t followsMusic;
    uint32_t outputDevice;
    uint32_t loopbackDevice;
    uint32_t dacMaxRateHz;
    int32_t dspOutputBits;
    int32_t dspOutputCeilingBits;
} QuantapControlSessionPayload;

typedef struct QuantapControlCompletion {
    uint64_t token;
    int32_t kind;
    int32_t status;
    double rate;
    int32_t didSet;
} QuantapControlCompletion;

typedef void (*QuantapControlNotify)(void* _Nullable ctx);

typedef struct QuantapControl QuantapControl;

#if defined(__cplusplus) || !defined(__OBJC__)
QuantapControl* _Nullable quantap_control_create(int32_t mode, int32_t clock);
#endif

QuantapControl* _Nullable quantap_control_create_with_thread(
    int32_t mode, int32_t clock, int32_t threadPolicy);

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_control_stop(QuantapControl* _Nullable control);
#endif
void quantap_control_destroy(QuantapControl* _Nullable control);

#if defined(__cplusplus) || !defined(__OBJC__)
int32_t quantap_control_post(
    QuantapControl* _Nullable control, const QuantapControlCommand* _Nullable command);
#endif

int32_t quantap_control_post_session_execution_step(
    QuantapControl* _Nullable control, QuantapSessionExecutionRunHandle* _Nullable handle, uint64_t token);

#if defined(__cplusplus) || !defined(__OBJC__)
int32_t quantap_control_post_run_detached(
    QuantapControl* _Nullable control, QuantapControlRunFn _Nullable fn, void* _Nullable ctx);
#endif

int32_t quantap_control_post_run_detached_owned(
    QuantapControl* _Nullable control,
    QuantapControlRunFn _Nullable fn,
    QuantapControlReleaseFn _Nullable release,
    void* _Nullable ctx);

int32_t quantap_control_is_loop_thread(const QuantapControl* _Nullable control);

int32_t quantap_control_post_wait(
    QuantapControl* _Nullable control,
    QuantapControlRunFn _Nullable poll,
    QuantapControlReleaseFn _Nullable release,
    void* _Nullable ctx,
    uint64_t period_ns,
    uint64_t timeout_ns,
    uint64_t token);

int32_t quantap_control_post_pipe_mode_source_wait(
    QuantapControl* _Nullable control, uint64_t token);

int32_t quantap_control_cancel_wait(QuantapControl* _Nullable control, uint64_t token);

int32_t quantap_control_signal_wait(QuantapControl* _Nullable control, uint64_t token);

int32_t quantap_control_take_completion(
    QuantapControl* _Nullable control, QuantapControlCompletion* out);

void quantap_control_set_main_notify(
    QuantapControl* _Nullable control, QuantapControlNotify _Nullable notify, void* _Nullable ctx);

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_control_nudge_main(QuantapControl* _Nullable control);

void quantap_control_set_loop_notify(
    QuantapControl* _Nullable control, QuantapControlNotify _Nullable notify, void* _Nullable ctx);
#endif

uint32_t quantap_control_pump(QuantapControl* _Nullable control, uint32_t max_steps);

int32_t quantap_control_advance(QuantapControl* _Nullable control, uint64_t ns);

uint64_t quantap_control_manual_advance_ns(void);
uint64_t quantap_control_manual_idle_sleep_ns(void);
uint64_t quantap_control_manual_sleep_ns(uint64_t stepNs);

void quantap_control_read_snapshot(
    const QuantapControl* _Nullable control, QuantapControlSnapshot* out);

int32_t quantap_control_post_session(
    QuantapControl* _Nullable control,
    const QuantapControlSessionPayload* _Nullable payload);

void quantap_control_bind_session_execution(QuantapControl* _Nullable control);

void quantap_capture_hal_worker_prepare_job(void);

QUANTAP_C_BRIDGE_END
