#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

/// Host-stepped `applyReadyOutput` state; ingest is disabled before adopt, and DSP reconfigure (when upsampling) finishes before USB.
enum {
    quantapReadyOutputHostDone = 0,
    quantapReadyOutputHostDisableIngest = 711,
    quantapReadyOutputHostResolve = 712,
    quantapReadyOutputHostTapClock = 713,
    quantapReadyOutputHostMultiplier = 714,
    quantapReadyOutputHostAdopt = 715,
    quantapReadyOutputHostReconfigureDSP = 716,
    quantapReadyOutputHostPublishFormat = 717,
    quantapReadyOutputHostLiveBuffer = 718,
    quantapReadyOutputHostTapFormat = 719,
    quantapReadyOutputHostDLNA = 720,
    quantapReadyOutputHostRings = 721,
    quantapReadyOutputHostHTTP = 722,
    quantapReadyOutputHostLiveMode = 723,
    quantapReadyOutputHostRestamp = 724,
    quantapReadyOutputHostSampleHunt = 725,
    quantapReadyOutputHostHoldPlay = 726,
    quantapReadyOutputHostSetHoldCause = 727,
    quantapReadyOutputHostPhaseReclocking = 728,
    quantapReadyOutputHostSyncLive = 729,
    quantapReadyOutputHostSyncUI = 730,
    quantapReadyOutputHostLogHunt = 731,
    quantapReadyOutputHostEnsureMedia = 732,
    quantapReadyOutputHostRearmHTTP = 733,
    quantapReadyOutputHostRequestEgress = 734,
    quantapReadyOutputHostSampleMarkGate = 735,
    quantapReadyOutputHostSampleLock = 736,
    quantapReadyOutputHostTryMark = 737,
    quantapReadyOutputHostReadPhase = 738,
    quantapReadyOutputHostTryUnchecked = 739,
    quantapReadyOutputHostBeginReclock = 740,
    quantapReadyOutputHostPhaseReady = 741,
    quantapReadyOutputHostRestoreAborted = 742,
    quantapReadyOutputHostLogAbort = 743,
    quantapReadyOutputHostSamplePipe = 744,
    quantapReadyOutputHostHoldSilent = 745,
    quantapReadyOutputHostClearHold = 746,
    quantapReadyOutputHostLogPipeClock = 747,
    quantapReadyOutputHostLogPipeHold = 748,
    quantapReadyOutputHostSamplePlayback = 749,
    quantapReadyOutputHostRestoreSwitch = 750,
    quantapReadyOutputHostSampleOpenGate = 751,
    quantapReadyOutputHostAcceptEgress = 752,
    quantapReadyOutputHostLogFormat = 753
};

/// Zero-init before first step.
typedef struct QuantapReadyOutputSession {
    int32_t upsampling;       // cppcheck-suppress uninitMemberVarNoCtor
    int32_t huntHolds;        // cppcheck-suppress uninitMemberVarNoCtor
    int32_t gateOpen;         // cppcheck-suppress uninitMemberVarNoCtor
    int32_t holdsUntilLock;   // cppcheck-suppress uninitMemberVarNoCtor
    int32_t markOk;           // cppcheck-suppress uninitMemberVarNoCtor
    int32_t reclockPhaseCode; // cppcheck-suppress uninitMemberVarNoCtor
    int32_t uncheckedOk;      // cppcheck-suppress uninitMemberVarNoCtor
    int32_t beginOk;          // cppcheck-suppress uninitMemberVarNoCtor
    int32_t pipeReady;        // cppcheck-suppress uninitMemberVarNoCtor
    int32_t playbackLive;     // cppcheck-suppress uninitMemberVarNoCtor
    int32_t restored;         // cppcheck-suppress uninitMemberVarNoCtor
    int32_t openGate;         // cppcheck-suppress uninitMemberVarNoCtor
    int32_t op;               // cppcheck-suppress uninitMemberVarNoCtor
    int32_t phase;            // cppcheck-suppress uninitMemberVarNoCtor
    double readyHz;           // cppcheck-suppress uninitMemberVarNoCtor
    int32_t readyBits;        // cppcheck-suppress uninitMemberVarNoCtor
    int32_t readyChannels;    // cppcheck-suppress uninitMemberVarNoCtor
    double tapHz;             // cppcheck-suppress uninitMemberVarNoCtor
    int32_t tapBits;          // cppcheck-suppress uninitMemberVarNoCtor
    int32_t tapChannels;      // cppcheck-suppress uninitMemberVarNoCtor
    int32_t huntPhase;        // cppcheck-suppress uninitMemberVarNoCtor
    int32_t streaming;        // cppcheck-suppress uninitMemberVarNoCtor
} QuantapReadyOutputSession;

struct QuantapAVTransport;

enum {
    quantapPipelineHTTPRearmSkip = 0,
    quantapPipelineHTTPRearmHuntHold = 1,
    quantapPipelineHTTPRearmWaitDAC = 2,
    quantapPipelineHTTPRearmPost = 3,
};

#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_pipeline_http_rearm_action(
    int streaming, int httpOut, int sinkIdle, int needsRearm, int huntHolds, int localDAC);
#endif

struct QuantapHTTPTcpServer;

typedef struct QuantapPipelineHTTPFacts {
    int32_t port;                                      // cppcheck-suppress uninitMemberVarNoCtor
    int32_t matches;                                   // cppcheck-suppress uninitMemberVarNoCtor
    int32_t httpOut;                                   // cppcheck-suppress uninitMemberVarNoCtor
    int32_t sinkIdle;                                  // cppcheck-suppress uninitMemberVarNoCtor
    int32_t streaming;                                 // cppcheck-suppress uninitMemberVarNoCtor
    int32_t needsRearm;                                // cppcheck-suppress uninitMemberVarNoCtor
    int32_t localDAC;                                  // cppcheck-suppress uninitMemberVarNoCtor
    int32_t huntPhase;                                 // cppcheck-suppress uninitMemberVarNoCtor
    struct QuantapAVTransport* _Nullable av;           // cppcheck-suppress uninitMemberVarNoCtor
    struct QuantapHTTPTcpServer* _Nullable httpServer; // cppcheck-suppress uninitMemberVarNoCtor
} QuantapPipelineHTTPFacts;

void quantap_pipeline_ensure_media(void* _Nullable ctx);
#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_pipeline_rearm_http(void* _Nullable ctx, int32_t op);

void quantap_ready_output_flow(void* _Nullable ctx);
int quantap_ready_play_op(void* _Nullable ctx, QuantapReadyOutputSession* _Nullable session, int32_t op);
#endif

typedef struct QuantapReadyOutputFacts {
    double readyHz;        // cppcheck-suppress uninitMemberVarNoCtor
    int32_t readyBits;     // cppcheck-suppress uninitMemberVarNoCtor
    int32_t readyChannels; // cppcheck-suppress uninitMemberVarNoCtor
    double tapHz;          // cppcheck-suppress uninitMemberVarNoCtor
    int32_t tapBits;       // cppcheck-suppress uninitMemberVarNoCtor
    int32_t tapChannels;   // cppcheck-suppress uninitMemberVarNoCtor
    int32_t upsampling;    // cppcheck-suppress uninitMemberVarNoCtor
    int32_t pipeReady;     // cppcheck-suppress uninitMemberVarNoCtor
    int32_t playbackLive;  // cppcheck-suppress uninitMemberVarNoCtor
    int32_t huntPhase;     // cppcheck-suppress uninitMemberVarNoCtor
    int32_t streaming;     // cppcheck-suppress uninitMemberVarNoCtor
} QuantapReadyOutputFacts;

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_ready_output_facts_publish(const QuantapReadyOutputFacts* _Nullable facts);
int quantap_ready_output_facts_copy(QuantapReadyOutputFacts* _Nullable out);

void quantap_ready_output_bind(QuantapReadyOutputSession* _Nullable session);

void quantap_ready_output_bind_decide(
    QuantapReadyOutputSession* _Nullable session, int32_t huntPhase, int32_t streaming);
#endif

QUANTAP_C_BRIDGE_END
