#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

enum {
    quantapLogAmountQuiet = 0,
    quantapLogAmountGeneral = 1,
    quantapLogAmountDebug = 2
};

/// Verbose (Debug) component mask; Quiet/General lines bypass it.
enum {
    quantapLogComponentNone = 0,
    quantapLogComponentSource = 1u << 0,
    quantapLogComponentDAC = 1u << 1,
    quantapLogComponentDSP = 1u << 2,
    quantapLogComponentHunt = 1u << 3,
    quantapLogComponentHTTP = 1u << 4,
    quantapLogComponentMixClock = 1u << 5,
    quantapLogComponentMusic = 1u << 6,
    quantapLogComponentSettings = 1u << 7,
    quantapLogComponentCPU = 1u << 8,
    quantapLogComponentFile = 1u << 9
};

enum {
    quantapRTLogKindOffGrid = 1,
    quantapRTLogKindWindow = 2,
    quantapRTLogKindGridConfirm = 3,
    quantapRTLogKindGridSkip = 4,
    quantapRTLogKindGridResume = 5,
    quantapRTLogKindCadenceLost = 6,
    quantapRTLogKindCadence = 7,
    quantapRTLogKindNote = 8,
    quantapRTLogKindHealthHighLoad = 9,
    quantapRTLogKindHealthDroppedIngest = 10,
    quantapRTLogKindHealthOverload = 11,
    quantapRTLogKindHealthAbnormalStop = 12,
    quantapRTLogKindDSPHighLoad = 13
};

enum {
    quantapRTLogWindowNone = 0,
    quantapRTLogWindowModified24 = 1,
    quantapRTLogWindowPerfect16 = 2,
    quantapRTLogWindowPerfect24 = 3
};

enum {
    quantapRTLogFlagLost = 1 << 0,
    quantapRTLogFlagIsTap = 1 << 1,
    quantapRTLogFlagDeferredText = 1 << 2
};

enum {
    quantapRTLogPushEnqueued = 0,
    quantapRTLogPushFiltered = 1,
    quantapRTLogPushFull = 2
};

typedef struct {
    int32_t frame;
    int32_t channel;
    float flt;
    int32_t i24;
    double err;
    int32_t lsb;
} QuantapRTLogSample;

typedef struct {
    uint8_t amount;
    uint8_t kind;
    uint8_t windowKind;
    uint8_t flags;
    uint32_t component;
    uint64_t pushedUptimeNs;
    int32_t i0;
    int32_t i1;
    int32_t i2;
    int32_t i3;
    float f0;
    float f1;
    float f2;
    float f3;
    float f4;
    float f5;
    double d0;
    double d1;
    uint8_t sampleCount;
    QuantapRTLogSample s0;
    QuantapRTLogSample s1;
    QuantapRTLogSample s2;
    QuantapRTLogSample s3;
    QuantapRTLogSample s4;
    /// Sized for full play-health + ring-drain tails (416 clipped).
    char text[448];
} QuantapRTLogRecord;

static inline QuantapRTLogRecord quantap_rt_log_record_zero(void) {
    QuantapRTLogRecord record;
    memset(&record, 0, sizeof(record));
    return record;
}

static inline void quantap_rt_log_record_set_text(QuantapRTLogRecord* _Nullable record, const char* _Nullable text) {
    // NOLINTBEGIN(modernize-use-nullptr): C header shared with.c TUs; NULL is the C null pointer.
    if (record == NULL) {
        return;
    }
    if (text == NULL) {
        record->text[0] = '\0';
        return;
    }
    size_t i = 0;
    for (; i + 1 < sizeof(record->text) && text[i] != '\0'; ++i) {
        record->text[i] = text[i];
    }
    record->text[i] = '\0';
}
// NOLINTEND(modernize-use-nullptr)

int quantap_rt_log_get_amount(void);
void quantap_rt_log_set_amount(int amount);
int quantap_rt_log_allows(int requiredAmount);
#if defined(__cplusplus) || !defined(__OBJC__)
uint32_t quantap_rt_log_get_components(void);
#endif
void quantap_rt_log_set_components(uint32_t mask);
int quantap_rt_log_allows_at(int requiredAmount, uint32_t component);

int quantap_rt_log_get_pcm_trace(void);
void quantap_rt_log_set_pcm_trace(bool enabled);
int quantap_rt_log_get_pack_trace(void);
void quantap_rt_log_set_pack_trace(bool enabled);
#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_rt_log_pack_allows(int requiredAmount);
#endif

int quantap_rt_log_dig_should_demote(
    int logAmount,
    int packTraceArmed,
    int pcmTraceArmed,
    int tapPackPathLive,
    int keepDigWhileLive);

int quantap_rt_log_apply_dig_effective(bool packTrace, bool pcmTrace);

#if defined(__cplusplus) || !defined(__OBJC__)
/// Integer-only rounded Hz (no `%f`; non-finite -> 0).
int quantap_round_hz(double hz);
/// Locale-free, heap-free `whole.mmm` into `dst`.
int quantap_fmt_milli(char* _Nullable dst, int cap, double value);
#endif

/// RT-safe deferred printf: packs literal `fmt` and args (copying `%s`) into `record->text` for `quantap_rt_log_pop`.
#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_rt_log_defer(QuantapRTLogRecord* _Nullable record, const char* fmt, ...)
    __attribute__((format(printf, 2, 3)));
#endif
#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_rt_log_notef(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
#endif
#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_rt_log_notef_at(int amount, uint32_t component, const char* fmt, ...)
    __attribute__((format(printf, 3, 4)));
#endif
#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_rt_log_render_deferred(QuantapRTLogRecord* _Nullable record);
#endif

int quantap_rt_log_push(const QuantapRTLogRecord* _Nullable record);

#if defined(__cplusplus) || !defined(__OBJC__)
static inline void quantap_rt_log_push_note(int amount, uint32_t component, const char* _Nullable text) {
    // NOLINTBEGIN(modernize-use-nullptr): C header shared with .c TUs; NULL is the C null pointer.
    if (text == NULL || text[0] == '\0') {
        return;
    }
    if (!quantap_rt_log_allows_at(amount, component)) {
        return;
    }
    QuantapRTLogRecord record = quantap_rt_log_record_zero();
    record.amount = (uint8_t)amount;
    record.kind = (uint8_t)quantapRTLogKindNote;
    record.component = component;
    quantap_rt_log_record_set_text(&record, text);
    (void)quantap_rt_log_push(&record);
    // NOLINTEND(modernize-use-nullptr)
}
#endif
int quantap_rt_log_pop(QuantapRTLogRecord* _Nullable out);
void quantap_rt_log_reset_for_tests(void);
uint64_t quantap_rt_log_dropped_count(void);
size_t quantap_rt_log_capacity(void);
size_t quantap_rt_log_pending(void);

QUANTAP_C_BRIDGE_END
