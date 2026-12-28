#pragma once

#include <CoreAudio/AudioHardware.h>
#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

enum {
    quantapUSBAudioClassUnknown = 0,
    quantapUSBAudioClass1 = 1,
    quantapUSBAudioClass2 = 2,
    quantapUSBAudioClass3 = 3
};

enum {
    quantapUSBAudioSyncUnknown = 0,
    quantapUSBAudioSyncNone = 1,
    quantapUSBAudioSyncAsynchronous = 2,
    quantapUSBAudioSyncAdaptive = 3,
    quantapUSBAudioSyncSynchronous = 4
};

enum { quantapDACCardLineCap = 96,
       quantapDACCardHistoryCap = 32 };

typedef struct QuantapUSBAudioInterface {
    int interfaceClass;
    int interfaceSubclass;
    int interfaceProtocol;
    int endpointAddress;
    int bmAttributes;
    int hasEndpoint;
} QuantapUSBAudioInterface;

typedef struct QuantapDACCardHistory {
    float samples[32];
    int count;
    int next;
} QuantapDACCardHistory;

typedef struct QuantapDACCardLines {
    char mode[96];
    char drift[96];
    char buffer[96];
    int warnSync;
} QuantapDACCardLines;

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_usb_audio_inspect(
    const QuantapUSBAudioInterface* rows,
    int count,
    int* outClass,
    int* outSync);

int quantap_usb_config_parse(
    const unsigned char* _Nullable bytes,
    int length,
    QuantapUSBAudioInterface* rows,
    int cap);

double quantap_dac_card_drift_ppm(double nominalHz, double actualHz);
#endif

enum { quantapDACCardRateRefreshNs = 2000000000ULL };
enum { quantapDACCardHistoryPushNs = 400000000ULL };

#if defined(__cplusplus) || !defined(__OBJC__)
static inline int quantap_dac_card_interval_due(
    uint64_t nowNs, uint64_t lastNs, uint64_t intervalNs) {
    if (lastNs == 0) {
        return 1;
    }
    return nowNs - lastNs >= intervalNs ? 1 : 0;
}

static inline int quantap_dac_card_copy_may_refresh_rates(
    uint64_t nowNs, uint64_t lastNs, uint32_t device, uint32_t lastDevice) {
    if (device != lastDevice) {
        return 1;
    }
    return quantap_dac_card_interval_due(nowNs, lastNs, (uint64_t)quantapDACCardRateRefreshNs);
}

static inline int quantap_dac_card_history_may_push(uint64_t nowNs, uint64_t lastPushNs) {
    return quantap_dac_card_interval_due(nowNs, lastPushNs, (uint64_t)quantapDACCardHistoryPushNs);
}

void quantap_dac_card_history_clear(QuantapDACCardHistory* history);
void quantap_dac_card_history_push(QuantapDACCardHistory* history, double seconds);
void quantap_dac_card_history_range(
    const QuantapDACCardHistory* history, double* outMin, double* outMax);
void quantap_dac_card_history_spark(
    const QuantapDACCardHistory* history, char* out, int cap);

void quantap_dac_card_format(
    int audioClass,
    int syncMode,
    int haveRates,
    double nominalHz,
    double actualHz,
    int haveBuffer,
    double availSeconds,
    double leadSeconds,
    const QuantapDACCardHistory* _Nullable history,
    QuantapDACCardLines* out);
#endif

int quantap_dac_card_copy(
    AudioObjectID device,
    const char* _Nullable uid,
    QuantapDACCardLines* out);

QUANTAP_C_BRIDGE_END
