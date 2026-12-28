#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

enum {
    quantapRemoteHTTPIdleNone = 0,
    quantapRemoteHTTPIdleRateNotAdvertised = 1
};

enum {
    quantapChainDepthAlways24 = 0,
    quantapChainDepthHandoff = 1,
    quantapChainDepthWire = 2,
    quantapChainDepthVolume = 3
};

typedef struct QuantapOutputRouterPlan {
    int32_t localMode;
    int32_t remoteSelected;
} QuantapOutputRouterPlan;

int quantap_output_policy_hog_exclusive(int localMode);
int quantap_output_policy_may_combine_local_dac_and_local_renderer(void);
int quantap_output_policy_can_start_tap(
    int rendererReady,
    int selectedMonitor,
    int serverReady,
    int rendererConnected,
    int usesLocalRenderer,
    int usesRemoteHTTP,
    int selectedIsRemoteRenderer,
    int isLocalDACMode,
    int outputIsUnsafe);
int quantap_output_policy_needs_fanout(int localMode, int remoteSelected);
int quantap_output_policy_hog_released(int fromMode, int toMode);
int quantap_output_policy_fanout_starts(
    int fromLocalMode, int fromRemote, int toLocalMode, int toRemote);
int quantap_output_policy_fanout_stops(
    int fromLocalMode, int fromRemote, int toLocalMode, int toRemote);
int quantap_output_policy_default_volume_is_software(void);
QuantapOutputRouterPlan quantap_output_policy_router(
    int outputMode, int lanMonitorEnabled, int remoteSelected);

int quantap_remote_http_idle_cause(
    int usesRemoteHTTP, int remoteCapsUnknown, int acceptsPacked);
void quantap_remote_http_idle_chrome(
    int cause, const char* _Nullable packedLabel, char* _Nullable out, int cap);

void quantap_chain_depth_story_line(int role, char* _Nullable out, int cap);
void quantap_chain_depth_story_help(
    int role, const char* _Nullable detail, char* _Nullable out, int cap);

enum {
    quantapEgressHonestyUnknown = 0,
    quantapEgressHonestyLogical = 1,
    quantapEgressHonestyFallback = 2,
    quantapEgressHonestyPhysical = 3
};

typedef struct QuantapEgressHonestyPlan {
    int32_t programInFlight;
    int32_t detailKind;
    int32_t hasHeroHz;
    double heroHz;
} QuantapEgressHonestyPlan;

typedef enum QuantapOutputMode : int32_t {
    quantapOutputModeLocalDAC __attribute__((swift_name("localDAC"))) = 0,
    quantapOutputModeLocalRenderer __attribute__((swift_name("localRenderer"))) = 1,
    quantapOutputModeRemoteRenderer __attribute__((swift_name("remoteRenderer"))) = 2
} __attribute__((enum_extensibility(open))) QuantapOutputMode;

typedef enum QuantapLocalMonitorMode : int32_t {
    quantapLocalMonitorOff __attribute__((swift_name("off"))) = 0,
    quantapLocalMonitorLocalDAC __attribute__((swift_name("localDAC"))) = 1,
    quantapLocalMonitorLocalRenderer __attribute__((swift_name("localRenderer"))) = 2
} __attribute__((enum_extensibility(open))) QuantapLocalMonitorMode;

typedef struct QuantapOutputRouter {
    int32_t localModeCode;
    int32_t remoteSelectedFlag;
} QuantapOutputRouter;

typedef struct QuantapOutputModePresentation {
    char persistBuf[32];
    char titleBuf[40];
    char systemImageBuf[48];
    char captionBuf[160];
} QuantapOutputModePresentation;

void quantap_output_mode_presentation(int32_t code, QuantapOutputModePresentation* _Nullable out);
int32_t quantap_output_mode_parse(const char* _Nullable raw);
void quantap_local_monitor_mode_presentation(int32_t code, QuantapOutputModePresentation* _Nullable out);
int32_t quantap_local_monitor_mode_parse(const char* _Nullable raw);

void quantap_egress_honesty_plan(
    int hunting,
    double logicalHz,
    int hasPhysical,
    double physicalHz,
    int phase,
    double targetHz,
    double fallbackFormatHz,
    QuantapEgressHonestyPlan* _Nullable out);

QUANTAP_C_BRIDGE_END
