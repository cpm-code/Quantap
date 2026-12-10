#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifdef __clang__
#pragma clang assume_nonnull begin
#endif

typedef enum QuantapHTTPPumpPhase : int32_t {
    quantapHTTPPumpPhaseWait = 0,
    quantapHTTPPumpPhaseDropWait = 1,
    quantapHTTPPumpPhaseRead = 2,
} __attribute__((enum_extensibility(open))) QuantapHTTPPumpPhase;

typedef struct QuantapHTTPPumpDecision {
    QuantapHTTPPumpPhase phase;
    double delaySeconds;
    int wantBytes;
} QuantapHTTPPumpDecision;

/// Matches `PCMRingBuffer.minLiveSeconds`.
double quantap_http_pump_min_live_seconds(void);

double quantap_http_pump_poll_delay_seconds(void);

/// No-bytes backoff; past dry threshold uses the longer delay.
double quantap_http_pump_idle_delay_seconds(double drySeconds);

/// Next pump step; hunt egress gate matches DAC render and fan-out.
void quantap_http_pump_decide(
    QuantapHTTPPumpDecision* out,
    double elapsedSeconds,
    int bytesPerFrame,
    int framesPerSecond,
    int64_t alreadySentBytes,
    double prerollSeconds,
    double bufferedSeconds,
    double liveTargetSeconds);

double quantap_http_pump_loopback_lead_slack_seconds(void);

/// Timer-based rearm check (budget/sending/pump thresholds: 1.0/0.55/0.45 s).
int quantap_http_pump_stream_needs_rearm(
    int hasLiveConnection,
    double sinceBudgetSeconds,
    double sinceLastChunkSeconds,
    double sinceLastPumpSeconds,
    int pcmWaiting);

typedef void (*QuantapPCMFrameCarryWriteFn)(void* ctx, const void* bytes, int length);

/// Frame-align TCP body into whole-frame `writeFn` calls; returns -1 if `carryCap < max(*carryLen, bpf)`.
int quantap_http_pcm_frame_carry_write(
    const uint8_t* _Nullable data,
    int dataLen,
    int bytesPerFrame,
    uint8_t* _Nonnull carry,
    int* _Nonnull carryLen,
    int carryCap,
    QuantapPCMFrameCarryWriteFn writeFn,
    void* _Nullable ctx);

/// Reused GET scratch grows in place without per-chunk allocation; pre-size it at stream arm (LAN chunk × bpf).
int quantap_http_pump_scratch_arm_bytes(int bytesPerFrame);
int quantap_http_pump_scratch_cap(int currentCount, int want);

/// Bytes to pass to TCP send after a ring read copied `copied` bytes.
int quantap_http_pump_scratch_send_bytes(int scratchCount, int copied);

#ifdef __clang__
#pragma clang assume_nonnull end
#endif

#ifdef __cplusplus
}
#endif
