#include "DSPEngineControlSession.h"
#include "DSPHearingPaintInternal.hpp"
#include "DSPKernelDoor.h"
#include "HostPipeDSPChromeDoor.h"
#include "FixedText.hpp"
#include "QuantapRTLog.h"
#include "DSPEndpointReconcileSession.h"
#include "AudioDeadlinePolicy.h"
#include "HostPipeSamplePolicyDoor.h"
#include "MixPlaybackDoor.h"
#include "PipeModeDoor.h"
#include "QuantapFieldTrace.h"
#include "DSPLoopPressureDoor.h"
#include <algorithm>
#include "DSPAttachCatalogDoor.h"
#include <cstdint>
#include <cstring>
#include "PolicyTables.h"
#include "PolicyTablesInternal.hpp"
#include "DSPQuantizer.h"
#include "DSPTapClockAdoptSession.h"
#include "DSPBlock.h"
#include "UpsamplerDSP.h"
#include <cmath>
#include <vector>

extern "C" int32_t quantap_dsp_remembered_chain_shows_waiting(
    int32_t isStreaming, int32_t tapIOStartArmed) {
    return (isStreaming == 0 && tapIOStartArmed == 0) ? 1 : 0;
}

extern "C" int32_t quantap_dsp_remembered_chain_log_format(
    const char* musicLabel,
    const char* coreLabel,
    const char* dacSummary,
    char* buf,
    int32_t cap) {
    char music[48] = {};
    char core[48] = {};
    char dac[64] = {};
    copyCStr(music, musicLabel);
    copyCStr(core, coreLabel);
    copyCStr(dac, dacSummary);
    return quantap_dsp_engine_control_chain_armed_log_format(music, core, dac, buf, cap);
}

extern "C" void quantap_dsp_limit_ceiling_decide(
    double pendingDb,
    double liveDb,
    int32_t isPreview,
    QuantapDSPLimitCeilingPlanOut* out) {
    if (out == nullptr) {
        return;
    }
    *out = {};
    const int32_t nextCode = quantap_dsp_limit_ceiling_clamp(pendingDb);
    const int32_t liveCode = quantap_dsp_limit_ceiling_clamp(liveDb);
    out->nextCeilingCode = nextCode;
    out->nextCeilingDb = quantap_dsp_limit_ceiling_db(nextCode);
    if (nextCode == liveCode) {
        out->unchanged = 1;
        return;
    }
    out->writePrefs = isPreview == 0 ? 1 : 0;
    const char* label = dspHearingLimitPicker(out->nextCeilingDb);
    (void)quantap_dsp_engine_control_ceiling_log_format(
        label, out->logLine, static_cast<int32_t>(sizeof(out->logLine)));
}

extern "C" void quantap_dsp_remote_menu_decide(
    int32_t isRemote,
    int32_t menuOff,
    int32_t selectionModeCode,
    int32_t isDSPAllowed,
    QuantapDSPRemoteMenuPlanOut* out) {
    if (out == nullptr) {
        return;
    }
    *out = {};
    if (isRemote == 0) {
        out->noop = 1;
        return;
    }
    if (menuOff != 0) {
        out->menuOff = 1;
        return;
    }
    out->clampedMode = selectionModeCode;
    out->applyPipeOn = isDSPAllowed != 0 ? 1 : 0;
}

extern "C" void quantap_dsp_clamp_decide(
    int32_t sessionOn,
    int32_t blocked,
    const char* toggleHelp,
    QuantapDSPClampPlanOut* out) {
    if (out == nullptr) {
        return;
    }
    *out = {};
    if (sessionOn == 0 || blocked == 0) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDSP, "dsp-clamp keep sessionOn=%d blocked=%d", sessionOn, blocked);
        return;
    }
    out->didClamp = 1;
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDSP, "dsp-clamp off sessionOn=%d blocked=%d", sessionOn, blocked);
    // Same 96-byte help cap the clamp log has always used.
    char help[96] = {};
    copyCStr(help, toggleHelp);
    if (help[0] == '\0') {
        return;
    }
    (void)quantap_dsp_clamp_off_log_format(help, out->logLine, static_cast<int32_t>(sizeof(out->logLine)));
}

namespace {

int32_t clampStoredMode(int32_t mode) {
    switch (mode) {
    case 0:
    case 2:
    case 4:
    case 8:
    case 16:
        return mode;
    default:
        return 0;
    }
}

void logReconcileSkip(int32_t storedMode, int32_t preview) {
    char fields[128];
    if (quantap_source_to_sink_reconcile_skip_log_format(
            storedMode, preview, fields, static_cast<int32_t>(sizeof(fields))) == 0) {
        return;
    }
    QUANTAP_FIELD_TRACE_NOTEF("play settings where=reconcile-skip %s", fields);
}

void fillLog(int32_t kind, QuantapDSPEndpointReconcilePlanOut* out) {
    out->logKind = kind;
    const char* line = quantap_dsp_endpoint_reconcile_log_line(kind);
    if (line != nullptr && line[0] != '\0') {
        copyCStr(out->logLine, line);
    }
}

} // namespace

extern "C" void quantap_dsp_endpoint_reconcile_decide(
    const QuantapDSPEndpointReconcileSamplePolicyIn* in,
    QuantapDSPEndpointReconcilePlanOut* out) {
    if (out == nullptr) {
        return;
    }
    *out = {};
    if (in == nullptr) {
        out->noop = 1;
        return;
    }
    const int32_t globalOff = in->hasGlobal != 0 && in->global == 0 ? 1 : 0;
    int32_t storedOn = 0;
    if (in->usesLocalDAC != 0) {
        storedOn = quantap_dsp_intent_persisted_want_on(
            0, in->hasGlobal, in->global, in->hasRowDSPEnabled, in->rowDSPEnabled);
    } else if (in->hasGlobal != 0) {
        storedOn = in->global != 0 ? 1 : 0;
    }
    int32_t hunting = 0;
    int32_t gridPlaying = 0;
    int32_t handingOff = 0;
    quantap_host_pipe_grid_hunt_session_fill(in->huntPhase, &hunting, &gridPlaying, &handingOff);
    const int rendererMax = in->rendererMaxBits > 0 ? in->rendererMaxBits : 32;
    const int ceiling = rendererMax >= 32 ? rendererMax : 32;
    out->rendererMaxBits = ceiling;

    const int action = quantap_dsp_endpoint_reconcile_action(
        in->sessionOn,
        storedOn,
        in->blocked,
        in->userChoseOff,
        globalOff,
        hunting,
        gridPlaying,
        handingOff);
    switch (action) {
    case quantapDSPEndpointSessionOffPreserveStore:
        out->clampOff = 1;
        return;
    case quantapDSPEndpointRestoreOnFromStore: {
        if (in->userChoseOff != 0 || globalOff != 0) {
            fillLog(quantapDSPEndpointReconcileLogAbort, out);
            return;
        }
        if (in->rowHasMode != 0) {
            const int32_t storedMode = clampStoredMode(in->rowMode);
            if (storedMode != in->currentMode) {
                logReconcileSkip(storedMode, in->isPreview);
            }
        }
        if (in->rowHasBits != 0) {
            const int32_t storedBits = quantap_dsp_output_clamp(in->rowBits, ceiling);
            if (storedBits != in->currentBits) {
                out->applyStoredBits = 1;
                out->storedBits = storedBits;
                out->writeBitsPrefs = in->isPreview == 0 ? 1 : 0;
            }
        }
        out->restore = 1;
        fillLog(quantapDSPEndpointReconcileLogRestored, out);
        return;
    }
    default:
        break;
    }
    if (quantap_dsp_intent_uid_needs_heal(
            in->userChoseOff, globalOff, in->hasRowDSPEnabled, in->rowDSPEnabled) != 0) {
        fillLog(quantapDSPEndpointReconcileLogHeal, out);
        out->healPersist = in->usesLocalDAC != 0 ? 1 : 0;
        return;
    }
    out->noop = 1;
}

namespace {

constexpr double kUsageFloor = 0.85;
constexpr uint64_t kSettleBlocks = 8;
constexpr double kOverflowWindow = 2.0;

constexpr double kFireAt = 0.85;
constexpr double kClearAt = 0.55;
constexpr uint64_t kMinBlocks = 8;

} // namespace

extern "C" {

double quantap_dsp_loop_pressure_usage_floor(void) { return kUsageFloor; }

uint64_t quantap_dsp_loop_pressure_settle_blocks(void) { return kSettleBlocks; }

double quantap_dsp_loop_pressure_overflow_window(void) { return kOverflowWindow; }

int quantap_dsp_loop_pressure_load_pressed(double usage, uint64_t blocks) {
    return (blocks >= kSettleBlocks && usage >= kUsageFloor) ? 1 : 0;
}

int quantap_dsp_loop_pressure_tap_in_pressed(
    uint64_t blocks,
    uint64_t overflowDrops,
    int hasLastOverflowAge,
    double lastOverflowAge,
    double inputSeconds,
    double inputCapSeconds) {
    if (blocks < kSettleBlocks) return 0;
    if (inputCapSeconds >= 0.4 && inputSeconds >= inputCapSeconds * 0.60) return 1;
    if (overflowDrops == 0 || hasLastOverflowAge == 0) return 0;
    return lastOverflowAge < kOverflowWindow ? 1 : 0;
}

int quantap_dsp_loop_pressure_is_pressed(
    double usage,
    uint64_t blocks,
    uint64_t overflowDrops,
    int hasLastOverflowAge,
    double lastOverflowAge,
    double inputSeconds,
    double inputCapSeconds) {
    if (quantap_dsp_loop_pressure_load_pressed(usage, blocks)) return 1;
    return quantap_dsp_loop_pressure_tap_in_pressed(
        blocks,
        overflowDrops,
        hasLastOverflowAge,
        lastOverflowAge,
        inputSeconds,
        inputCapSeconds);
}

double quantap_dsp_loop_load_warn_fire_at(void) { return kFireAt; }

double quantap_dsp_loop_load_warn_clear_at(void) { return kClearAt; }

uint64_t quantap_dsp_loop_load_warn_min_blocks(void) { return kMinBlocks; }

double quantap_dsp_loop_load_warn_live_usage(
    uint64_t totalNs,
    uint64_t holdNs,
    double budgetNs) {
    const uint64_t live = totalNs > holdNs ? totalNs - holdNs : totalNs;
    const double denom = budgetNs > 1.0 ? budgetNs : 1.0;
    return std::min(static_cast<double>(live) / denom, 16.0);
}

void quantap_dsp_loop_load_warn_next_state(
    double usageEMA,
    uint64_t blocks,
    int warned,
    int* out_fire,
    int* out_warned) {
    int w = warned != 0 ? 1 : 0;
    if (usageEMA < kClearAt) w = 0;
    const int fire = (usageEMA >= kFireAt && w == 0 && blocks >= kMinBlocks) ? 1 : 0;
    if (fire) w = 1;
    if (out_fire) *out_fire = fire;
    if (out_warned) *out_warned = w;
}

double quantap_dsp_loop_starve_budget_slack(void) { return 1.5; }

int quantap_dsp_loop_starve_is_gap(uint64_t waitedNs, double budgetNs, int hadBlock) {
    if (hadBlock == 0 || !(budgetNs > 0.0)) return 0;
    return static_cast<double>(waitedNs) > budgetNs * quantap_dsp_loop_starve_budget_slack()
               ? 1
               : 0;
}

int quantap_dsp_loop_starve_note(
    uint64_t nowNs,
    uint64_t fedNs,
    uint64_t notedNs,
    double budgetNs,
    uint64_t* outNotedNs) {
    const uint64_t waited = (fedNs != 0 && nowNs > fedNs) ? nowNs - fedNs : 0;
    const int gap = quantap_dsp_loop_starve_is_gap(waited, budgetNs, fedNs != 0 ? 1 : 0);
    if (gap == 0) {
        if (outNotedNs) *outNotedNs = 0;
        return 0;
    }
    const uint64_t period = static_cast<uint64_t>(budgetNs);
    if (notedNs != 0 && period > 0 && nowNs >= notedNs && nowNs - notedNs < period) {
        if (outNotedNs) *outNotedNs = notedNs;
        return 0;
    }
    if (outNotedNs) *outNotedNs = nowNs;
    return 1;
}

} // extern "C"

namespace {

int32_t on(bool v) { return v ? 1 : 0; }

bool eqLit(const char* a, const char* b) {
    if (a == nullptr || b == nullptr) return false;
    return std::strcmp(a, b) == 0;
}

bool emptyLit(const char* s) { return s == nullptr || s[0] == '\0'; }

void setLit(char* dest, int32_t cap, const char* src) {
    if (dest == nullptr || cap <= 0) return;
    copyCStr(dest, static_cast<size_t>(cap), src ? src : "");
}

} // namespace

extern "C" {

int32_t quantap_dsp_loop_attach_wait_poll(int32_t kernelsMatch, int32_t threadActive, int32_t designInFlight) {
    if (kernelsMatch != 0) {
        return threadActive != 0 ? quantapLoopAttachLive : quantapLoopAttachKeep;
    }
    return designInFlight != 0 ? quantapLoopAttachKeep : quantapLoopAttachAbandoned;
}

int32_t quantap_dsp_loop_attach_wait_deadline(void) {
    return quantapLoopAttachTimeout;
}

int32_t quantap_dsp_loop_attach_may_reuse(int32_t threadActive, int32_t designInFlight) {
    return on(threadActive != 0 || designInFlight != 0);
}

int32_t quantap_dsp_loop_attach_live_satisfies(int32_t threadActive, int32_t kernelsMatch) {
    return on(threadActive != 0 && kernelsMatch != 0);
}

int32_t quantap_dsp_loop_attach_must_build_after_wait(
    int32_t threadActive,
    int32_t dspEnabled,
    int32_t kernelsMatch) {
    return on(
        dspEnabled != 0 && quantap_dsp_loop_attach_live_satisfies(threadActive, kernelsMatch) == 0);
}

int32_t quantap_dsp_loop_attach_must_adopt_tap_clock(
    int32_t dspEnabled,
    double tapHz,
    double ringHz,
    int32_t liveMultiplier,
    int32_t wantMultiplier) {
    const double minRate = quantap_pcm_min_rate();
    if (dspEnabled == 0 || !(tapHz >= minRate)) return 0;
    if (liveMultiplier <= 0) return 1;
    const int32_t want = std::max(wantMultiplier, static_cast<int32_t>(1));
    if (liveMultiplier != want) return 1;
    if (!(ringHz >= minRate)) return 1;
    return on(quantap_hal_rate_matches(ringHz, tapHz) == 0);
}

double quantap_dsp_loop_attach_design_join_seconds(void) {
    return 180.0;
}

uint64_t quantap_dsp_loop_attach_design_join_poll_ns(void) {
    return 40000000ull;
}

int32_t quantap_dsp_loop_attach_join_retains_pipeline(void) {
    return 1;
}

int32_t quantap_opra_refresh_interval_seconds(void) {
    return 24 * 60 * 60;
}

int32_t quantap_opra_stale_after_seconds(void) {
    return 7 * 24 * 60 * 60;
}

int32_t quantap_opra_row_kind(const char* type) {
    if (eqLit(type, "vendor")) return quantapOPRARowVendor;
    if (eqLit(type, "product")) return quantapOPRARowProduct;
    if (eqLit(type, "eq")) return quantapOPRARowEQ;
    return quantapOPRARowSkip;
}

int32_t quantap_opra_accepts_product_type(const char* productType) {
    if (emptyLit(productType)) return 1;
    return on(eqLit(productType, "headphones"));
}

int32_t quantap_opra_product_subtype(const char* raw, char* dest, int32_t cap) {
    if (emptyLit(raw)) {
        setLit(dest, cap, "over_the_ear");
        return 1;
    }
    setLit(dest, cap, raw);
    return 0;
}

int32_t quantap_opra_is_headphone_subtype(const char* subtype) {
    return on(
        eqLit(subtype, "over_the_ear") || eqLit(subtype, "on_ear") || eqLit(subtype, "in_ear") || eqLit(subtype, "earbuds"));
}

int32_t quantap_opra_band_accepts(const char* type, int32_t hasFrequency) {
    return on(!emptyLit(type) && hasFrequency != 0);
}

int32_t quantap_opra_eq_accepts(const char* author, int32_t bandCount) {
    return on(!emptyLit(author) && bandCount > 0);
}

int32_t quantap_opra_snapshot_ok(int32_t vendorCount, int32_t productCount, int32_t eqCount) {
    return on(vendorCount > 0 || productCount > 0 || eqCount > 0);
}

int32_t quantap_opra_search_keep(
    const char* query,
    const char* productName,
    const char* vendorName,
    const char* productID,
    const char* subtype,
    const char* blurb,
    int32_t index) {
    if (index < 0) return 0;
    const char* q = query ? query : "";
    if (q[0] == '\0') return 1;
    char hay[2048];
    size_t n = 0;
    auto add = [&](const char* s) {
        if (s == nullptr || s[0] == '\0') return;
        if (n > 0 && n + 1 < sizeof(hay)) hay[n++] = ' ';
        while (*s != '\0' && n + 1 < sizeof(hay)) hay[n++] = *s++;
    };
    add(productName);
    add(vendorName);
    add(productID);
    add(subtype);
    add(blurb);
    hay[n] = '\0';
    return on(std::strstr(hay, q) != nullptr);
}

} // extern "C"

extern "C" {

int quantap_dsp_enable_block(int pointless, int capsUnresolved) {
    if (capsUnresolved) return -1;
    if (pointless) return 0;
    return -1;
}

int quantap_dsp_caps_unresolved(int isUnknown, int ratesEmpty, int noSharedModes) {
    return (isUnknown != 0 || (ratesEmpty != 0 && noSharedModes == 0)) ? 1 : 0;
}

int quantap_dsp_last_stage_dither(int multiplier) {
    if (multiplier >= 4) return quantapDitherModeHPTPDFShaped;
    return quantapDitherModeHPTPDF;
}

int quantap_dsp_diagnostic_hold_stride(void) { return 8; }

int quantap_dsp_load_may_change_l(void) {
    return 0;
}

int quantap_dsp_load_may_shorten_taps(void) {
    return 0;
}

int quantap_dsp_load_may_degrade_last_stage(void) {
    return 0;
}

int quantap_dsp_load_may_demote_qos(void) {
    return 0;
}

int quantap_dsp_load_may_use_time_constraint(void) {
    return 0;
}

int quantap_dsp_load_may_pack_diagnostic_hold(
    int hearingHold,
    int leavingHold,
    int compareActive,
    int tapInOverflowing,
    uint64_t block) {
    if (leavingHold) return 1;
    if (compareActive) return 0;
    if (hearingHold) return 1;
    if (tapInOverflowing) return 0;
    int stride = quantap_dsp_diagnostic_hold_stride();
    if (stride < 1) stride = 1;
    return on((block % (uint64_t)stride) == 0);
}

int quantap_dsp_load_dither(int multiplier) {
    return quantap_dsp_last_stage_dither(multiplier);
}

int quantap_dsp_load_tap_length(int filterLength) {
    return filterLength;
}

int quantap_dsp_silence_reset_action(void) {
    return 0;
}

} // extern "C"

extern "C" {

int quantap_dsp_live_pipeline_access_requires_snapshot(void) {
    return 1;
}

const char* quantap_dsp_live_pipeline_access_check_script(void) {
    return "scripts/check-dsp-pipeline-access.py";
}

} // extern "C"

extern "C" {

void quantap_dsp_tap_clock_adopt_sample_host(
    const QuantapDSPTapClockAdoptSampleLiveIn* in,
    QuantapDSPTapClockAdoptSession* out,
    QuantapDSPTapClockAdoptSampleHostOut* scratch) {
    if (in == nullptr || out == nullptr || scratch == nullptr) {
        return;
    }
    scratch->tapHz = in->tapHz;
    scratch->hasRequest = 0;
    scratch->requestHz = 0;
    scratch->requestHas = 0;
    if (quantap_dsp_tap_clock_take_request(&scratch->requestHz, &scratch->requestHas) != 0) {
        scratch->hasRequest = 1;
        if (scratch->requestHas == 0) {
            scratch->tapHz = in->tapHz;
        }
    }
    switch (in->op) {
    case quantapDSPTapClockAdoptHostWait:
        out->cancelled = in->cancelled;
        break;
    case quantapDSPTapClockAdoptHostSample:
        out->sessionOn = in->sessionOn;
        out->inFlight = in->inFlight != 0 ? 1 : quantap_dsp_tap_clock_is_in_flight();
        out->tapHz = scratch->tapHz;
        out->musicBits = in->musicBits;
        out->musicChannels = in->musicChannels;
        out->liveMultiplier = in->liveMultiplier;
        break;
    case quantapDSPTapClockAdoptHostSampleAdopt:
        out->sessionOn = in->sessionOn;
        out->liveMultiplier = in->liveMultiplier;
        out->mustAdopt = quantap_dsp_loop_attach_must_adopt_tap_clock(
            1,
            scratch->tapHz,
            in->ringHz,
            in->liveMultiplier,
            in->wantMultiplier);
        break;
    default:
        break;
    }
}

} // extern "C"

extern "C" int32_t quantap_hybrid_delayed_click_mix(
    int32_t length,
    int32_t peakIndex,
    double* out,
    int32_t outCap) {
    if (out == nullptr || outCap <= 0) return 0;
    const int n = length > 0 ? static_cast<int>(length) : 0;
    if (n == 0) return 0;
    const int written = std::min(n, static_cast<int>(outCap));
    const int peak = std::min(std::max(static_cast<int>(peakIndex), 0), n - 1);
    const int holdN = std::max(4, std::max(n - peak, 1) / 3);
    constexpr double holdSeconds = 0.040;
    constexpr double attackSeconds = 0.002;
    constexpr double warmupSeconds = 0.25;
    const double sr = static_cast<double>(holdN) / holdSeconds;
    const int attackN = std::max(1, static_cast<int>(std::ceil(attackSeconds * sr)));
    const int warmupN = static_cast<int>(warmupSeconds * sr) + 2;
    const int total = warmupN + n;
    std::vector<double> input(static_cast<size_t>(total), 0.0);
    input[static_cast<size_t>(warmupN)] = 8.0;
    std::vector<double> mixTap(static_cast<size_t>(total), 0.0);
    QuantapTransientDetector* det = quantap_transient_detector_create();
    quantap_transient_detector_process(
        det, input.data(), input.data(), total, sr, mixTap.data());
    quantap_transient_detector_destroy(det);
    const int delay = std::max(0, peak - attackN);
    for (int i = 0; i < written; ++i) {
        const int src = warmupN + i - delay;
        out[i] = (src >= 0 && src < total) ? mixTap[static_cast<size_t>(src)] : 0.0;
    }
    return written;
}

extern "C" int32_t quantap_hybrid_click_combined(
    const double* linear,
    const double* alignedMin,
    int32_t count,
    double* out) {
    if (linear == nullptr || alignedMin == nullptr || out == nullptr) return 0;
    const int n = count > 0 ? static_cast<int>(count) : 0;
    if (n == 0) return 0;
    const int peak = static_cast<int>(quantap_dsp_peak_index(linear, n));
    std::vector<double> mix(static_cast<size_t>(n), 0.0);
    quantap_hybrid_delayed_click_mix(n, peak, mix.data(), n);
    quantap_hybrid_mix_per_sample(linear, alignedMin, mix.data(), n, out);
    return n;
}
