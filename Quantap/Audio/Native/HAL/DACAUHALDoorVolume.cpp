#include "DACAUHALDoor.h"
#include "SpectrumPolicyDoor.h"
#include "TapHALDoor.h"
#include <cmath>
#include <cstdint>

extern "C" {

int quantap_dac_volume_chip_muted(double scalar, int muted, double threshold) {
    return ((muted != 0 || scalar < threshold) ? 1 : 0);
}

int quantap_dac_volume_write_plan(int chipMuted, int wasMuted) {
    if (chipMuted != 0) return quantapDACVolumeWritePlanVolumeMute;
    if (wasMuted != 0) return quantapDACVolumeWritePlanVolumeUnmute;
    return quantapDACVolumeWritePlanVolume;
}

int quantap_dac_volume_mute_needs_write(int hasCurrent, uint32_t current, int wantMuted) {
    const uint32_t flag = wantMuted != 0 ? 1u : 0u;
    if (hasCurrent == 0) return 1;
    return ((current != flag) ? 1 : 0);
}

int quantap_dac_volume_needs_write(int hasCurrent, float current, float want) {
    if (hasCurrent == 0) return 1;
    if (!std::isfinite(current) || !std::isfinite(want)) return 1;
    return ((std::fabs(current - want) >= 0.05f) ? 1 : 0);
}

float quantap_dac_volume_element_db(uint32_t element, int hasMaster, float volumeDb) {
    if (hasMaster != 0 && element != 0) return 0.0f;
    return volumeDb;
}

float quantap_dac_volume_bit_perfect_pcm_gain(void) {
    return 1.0f;
}

int quantap_dac_volume_request_mutes_output(int mutesDigitalGain, int egressAccepting) {
    return mutesDigitalGain != 0 && egressAccepting == 0 ? 1 : 0;
}

int quantap_dac_volume_is_safe_to_release_pcm(
    int hasLoudest, float loudest, float target, float tolerance) {
    if (hasLoudest == 0) return 0;
    if (!std::isfinite(loudest) || !std::isfinite(target)) return 0;
    return ((std::fabs(loudest - target) <= tolerance) ? 1 : 0);
}

int quantap_dac_hardware_volume_kind(
    int canSetVolume, int isWireless, int isUSB, int isBuiltIn) {
    if (canSetVolume == 0 || isWireless != 0) return quantapDACHardwareVolumeKindNone;
    if (isUSB != 0) return quantapDACHardwareVolumeKindUSBDAC;
    if (isBuiltIn != 0) return quantapDACHardwareVolumeKindBuiltin;
    return quantapDACHardwareVolumeKindDevice;
}

int quantap_dac_volume_profile_resolve(
    int looksLikeBuiltin, int hasHardwareVolumeMap, int* out_stages) {
    if (looksLikeBuiltin != 0) {
        if (out_stages) *out_stages = 1;
        return quantapDACVolumeProfileBuiltin;
    }
    if (hasHardwareVolumeMap != 0) {
        if (out_stages) *out_stages = 1;
        return quantapDACVolumeProfileMeasured;
    }
    if (out_stages) *out_stages = 1;
    return quantapDACVolumeProfileUnknown;
}

int quantap_dac_volume_profile_analog_stages(int profileCode, int measuredStages) {
    if (profileCode == quantapDACVolumeProfileMeasured) {
        return measuredStages > 1 ? measuredStages : 1;
    }
    return 1;
}

double quantap_dac_volume_bump_epsilon_db(void) { return 0.05; }

double quantap_dac_volume_bump_level_db(const double* db, int count) {
    if (db == nullptr || count <= 0) return 0;
    double power = 0;
    int n = 0;
    for (int i = 0; i < count; ++i) {
        if (!std::isfinite(db[i])) continue;
        const double sample = std::pow(10.0, db[i] / 10.0);
        if (!std::isfinite(sample) || sample < 0.0) continue;
        power += sample;
        ++n;
    }
    if (n == 0 || !(power > 0.0) || !std::isfinite(power)) return 0;
    return 10.0 * std::log10(power / static_cast<double>(n));
}

double quantap_dac_volume_bump_peq_lowers_db(double levelDb) {
    if (!std::isfinite(levelDb)) return 0;
    const double eps = quantap_dac_volume_bump_epsilon_db();
    const double cut = -levelDb;
    return cut > eps ? cut : 0;
}

double quantap_dac_volume_bump_headroom_db(
    double currentDb, double ceilingDb) {
    if (!std::isfinite(currentDb) || !std::isfinite(ceilingDb)) return 0;
    const double eps = quantap_dac_volume_bump_epsilon_db();
    const double room = ceilingDb - currentDb;
    return room > eps ? room : 0;
}

double quantap_dac_volume_bump_decibels(
    int enabled, double peqLowersDb, double headroomDb) {
    const double eps = quantap_dac_volume_bump_epsilon_db();
    if (enabled == 0) return 0;
    if (!std::isfinite(peqLowersDb) || !std::isfinite(headroomDb)) return 0;
    if (peqLowersDb <= eps || headroomDb <= eps) return 0;
    return peqLowersDb < headroomDb ? peqLowersDb : headroomDb;
}

int quantap_dac_volume_bump_decision(
    int enabled,
    int dspOn,
    int hearing,
    double levelDb,
    double currentDb,
    double ceilingDb,
    double* out_bump_db) {
    if (out_bump_db) *out_bump_db = 0;
    if (enabled == 0) return quantapDACVolumeBumpOff;
    if (dspOn == 0 || hearing == 0) return quantapDACVolumeBumpPEQNotLower;
    const double eps = quantap_dac_volume_bump_epsilon_db();
    const double lowers = quantap_dac_volume_bump_peq_lowers_db(levelDb);
    const double room =
        quantap_dac_volume_bump_headroom_db(currentDb, ceilingDb);
    const double bump =
        quantap_dac_volume_bump_decibels(1, lowers, room);
    if (bump > eps) {
        if (out_bump_db) *out_bump_db = bump;
        return quantapDACVolumeBumpBumped;
    }
    if (lowers <= eps) return quantapDACVolumeBumpPEQNotLower;
    return quantapDACVolumeBumpDACFull;
}

int quantap_dac_volume_store_raw_source(
    int hasUID,
    int hasStoredNonEmpty,
    int byUIDEmpty,
    int hasLegacyNonEmpty) {
    if (hasUID == 0) return quantapDACVolumeStoreRawNone;
    if (hasStoredNonEmpty != 0) return quantapDACVolumeStoreRawUID;
    if (byUIDEmpty != 0 && hasLegacyNonEmpty != 0) return quantapDACVolumeStoreRawLegacy;
    return quantapDACVolumeStoreRawNone;
}

int quantap_dac_volume_store_may_mutate(int hasUID) {
    return ((hasUID != 0) ? 1 : 0);
}

int quantap_dac_volume_bump_align_frames(int alignToFIR, int holdDelay, int ioBufferFrames) {
    if (alignToFIR == 0) return 0;
    const long long hold = holdDelay > 0 ? static_cast<long long>(holdDelay) : 0;
    const long long io = ioBufferFrames > 0 ? static_cast<long long>(ioBufferFrames) : 0;
    const long long sum = hold + io;
    if (sum <= 0) return 0;
    if (sum > INT32_MAX) return INT32_MAX;
    return static_cast<int>(sum);
}

int quantap_dac_volume_bump_selected_io_frames(double sampleRateHz) {
    if (!(sampleRateHz > 0.0) || !std::isfinite(sampleRateHz)) return 0;
    const uint32_t frames = quantap_tap_hal_buffer_frames(sampleRateHz);
    if (frames > static_cast<uint32_t>(INT32_MAX)) return INT32_MAX;
    return static_cast<int>(frames);
}

int quantap_dac_volume_bump_hold_delay_frames(
    int peakIndex, int multiplier, int limiterTapFrames) {
    return quantap_spectrum_lrebin_tap_delay_frames(
        peakIndex, quantap_spectrum_lrebin_stride(multiplier), limiterTapFrames);
}

uint64_t quantap_dac_volume_bump_align_delay_ns(
    int alignToFIR, int holdDelay, int ioBufferFrames, double sampleRateHz) {
    const int frames = quantap_dac_volume_bump_align_frames(alignToFIR, holdDelay, ioBufferFrames);
    if (frames <= 0 || !(sampleRateHz > 0.0) || !std::isfinite(sampleRateHz)) {
        return 0;
    }
    const double ns = static_cast<double>(frames) / sampleRateHz * 1e9;
    if (!std::isfinite(ns) || ns <= 0.0) return 0;
    if (ns >= static_cast<double>(UINT64_MAX)) return UINT64_MAX;
    return static_cast<uint64_t>(std::llround(ns));
}

uint64_t quantap_dac_volume_bump_ring_delay_ns(int availFrames, double sampleRateHz) {
    if (availFrames <= 0 || !(sampleRateHz > 0.0) || !std::isfinite(sampleRateHz)) {
        return 0;
    }
    const double ns = static_cast<double>(availFrames) / sampleRateHz * 1e9;
    if (!std::isfinite(ns) || ns <= 0.0) return 0;
    if (ns >= static_cast<double>(UINT64_MAX)) return UINT64_MAX;
    return static_cast<uint64_t>(std::llround(ns));
}

int quantap_dac_balance_clamp(int percent) {
    if (percent < -50) return -50;
    if (percent > 50) return 50;
    return percent;
}

float quantap_dac_balance_pan_scalar(int balance) {
    return static_cast<float>(quantap_dac_balance_clamp(balance) + 50) / 100.0f;
}

double quantap_dac_balance_coalesce_seconds(void) {
    return (double)quantap_dac_balance_coalesce_ns() / 1000000000.0;
}

uint64_t quantap_dac_balance_coalesce_ns(void) { return 80000000ull; }

int quantap_dac_balance_needs_commit(int current, int next) {
    return ((quantap_dac_balance_clamp(next) != current) ? 1 : 0);
}

} // extern "C"
