#include "DSPKernelDoor.h"
#include "DSPKnobPaintDoor.h"
#include "DSPToneEQ.h"
#include <cmath>
#include <cstdlib>
#include "DSPBlock.h"
#include "DSPPolicyDoor.h"
#include "InterpolatorDSP.h"
#include "LivePipelineDoor.h"
#include "UpsamplerDSP.h"
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <map>
#include <mutex>
#include <vector>

namespace {

constexpr double kTieEpsilon = 1e-12;
constexpr double kLimitDbTight = -0.05;
constexpr double kLimitDbStandard = -0.1;
constexpr double kLimitDbDACMargin = -0.3;
constexpr double kCascadeQ = 0.707;
constexpr double kGainEps = 0.05;

constexpr int kTap16 = 16384;
constexpr int kTap32 = 32768;
constexpr int kTap64 = 65536;
constexpr int kTap128 = 131072;
constexpr int kTap256 = 262144;
constexpr int kTap1M = 1048576;
constexpr int kTapAllowed[] = {kTap16, kTap32, kTap64, kTap128, kTap256, kTap1M};

bool usesGain(int kind) {
    QuantapDSPKnobPaint paint{};
    quantap_dsp_tone_kind_paint(kind, &paint);
    return paint.usesGain != 0;
}

bool usesSlope(int kind) {
    QuantapDSPKnobPaint paint{};
    quantap_dsp_tone_kind_paint(kind, &paint);
    return paint.usesSlope != 0;
}

bool shapes(int kind, int enabled, double gainDb) {
    if (enabled == 0) return false;
    if (usesGain(kind)) return std::fabs(gainDb) >= kGainEps;
    return true;
}

double limitDb(int code) {
    switch (code) {
    case quantapDSPLimitCeilingTight:
        return kLimitDbTight;
    case quantapDSPLimitCeilingDACMargin:
        return kLimitDbDACMargin;
    case quantapDSPLimitCeilingStandard:
    default:
        return kLimitDbStandard;
    }
}

} // namespace

extern "C" {

int quantap_dsp_limit_ceiling_clamp(double rawDb) {
    if (!std::isfinite(rawDb)) return quantapDSPLimitCeilingStandard;
    int best = quantapDSPLimitCeilingStandard;
    double bestDistance = std::fabs(limitDb(best) - rawDb);
    static const int kAll[] = {
        quantapDSPLimitCeilingTight,
        quantapDSPLimitCeilingStandard,
        quantapDSPLimitCeilingDACMargin};
    for (int code : kAll) {
        const double distance = std::fabs(limitDb(code) - rawDb);
        if (distance + kTieEpsilon < bestDistance) {
            best = code;
            bestDistance = distance;
        }
    }
    return best;
}

double quantap_dsp_limit_ceiling_db(int code) { return limitDb(code); }

int quantap_dsp_sinc_tap_length_default(void) { return kTap1M; }

int quantap_dsp_sinc_tap_length_clamp(int length) {
    for (int v : kTapAllowed) {
        if (v == length) return length;
    }
    if (length <= 0) return kTap1M;
    int best = kTap1M;
    int bestDistance = std::abs(best - length);
    for (int v : kTapAllowed) {
        const int distance = std::abs(v - length);
        if (distance < bestDistance) {
            best = v;
            bestDistance = distance;
        }
    }
    return best;
}

int quantap_tone_sos_make_all(
    int kind,
    int topology,
    int enabled,
    double frequency,
    double gainDb,
    double q,
    int slope,
    double sampleRate,
    QuantapToneSOSCoeff* out,
    int outCap) {
    if (out == nullptr || outCap <= 0) return 0;
    if (!shapes(kind, enabled, gainDb)) return 0;
    if (!usesSlope(kind) || slope == 12) {
        return quantap_tone_sos_make(
            kind, topology, enabled, frequency, gainDb, q, sampleRate, out);
    }
    const int stages2 = slope / 12;
    const int needFirst = (((slope % 12) == 6) ? 1 : 0);
    int n = 0;
    if (needFirst != 0 && n < outCap) {
        if (quantap_tone_sos_make_first_order(
                kind, enabled, frequency, sampleRate, &out[n]) != 0) {
            ++n;
        }
    }
    for (int i = 0; i < stages2 && n < outCap; ++i) {
        if (quantap_tone_sos_make(
                kind,
                /*cookbook*/ 0,
                enabled,
                frequency,
                gainDb,
                kCascadeQ,
                sampleRate,
                &out[n]) != 0) {
            ++n;
        }
    }
    return n;
}

} // extern "C"

namespace {

struct KernelKey {
    int length;
    int multiplier;
    int phase;
    int passband;
    int imaging;
    int prototype;
    int phaseMath;

    bool operator<(const KernelKey& other) const {
        if (length != other.length) return length < other.length;
        if (multiplier != other.multiplier) return multiplier < other.multiplier;
        if (phase != other.phase) return phase < other.phase;
        if (passband != other.passband) return passband < other.passband;
        if (imaging != other.imaging) return imaging < other.imaging;
        if (prototype != other.prototype) return prototype < other.prototype;
        return phaseMath < other.phaseMath;
    }
};

std::mutex gKernelMu;
std::map<KernelKey, std::vector<double>> gKernelTable;
std::vector<KernelKey> gKernelOrder;

void touchKernel(const KernelKey& key) {
    for (size_t i = 0; i < gKernelOrder.size(); ++i) {
        if (!(gKernelOrder[i] < key) && !(key < gKernelOrder[i])) {
            gKernelOrder.erase(gKernelOrder.begin() + static_cast<std::ptrdiff_t>(i));
            gKernelOrder.push_back(key);
            return;
        }
    }
}

void storeKernel(const KernelKey& key, const double* src, int count) {
    while (quantap_dsp_kernel_cache_put_evict(static_cast<int>(gKernelOrder.size()), 0) != 0) {
        if (gKernelOrder.empty()) break;
        gKernelTable.erase(gKernelOrder.front());
        gKernelOrder.erase(gKernelOrder.begin());
    }
    gKernelTable[key].assign(src, src + count);
    gKernelOrder.push_back(key);
}

void linearDesign(double* dst, int count, int multiplier, int passband, int imaging, int prototype) {
    const double brick = 1.0 / static_cast<double>(multiplier);
    const double cutoff = quantap_design_interpolator_cutoff(multiplier, passband, imaging);
    if (prototype == 0 && std::fabs(cutoff - brick) < 1e-18) {
        quantap_dsp_make_hann_sinc(dst, count, multiplier, brick);
        return;
    }
    if (prototype == 1) {
        quantap_dsp_make_kaiser_sinc(dst, count, multiplier, cutoff);
    } else if (prototype == 0) {
        quantap_dsp_make_hann_sinc(dst, count, multiplier, cutoff);
    } else {
        quantap_dsp_fill_remez_or_wls(dst, count, multiplier, cutoff);
    }
    quantap_dspdc_match_to_sum(dst, count, quantap_dsp_hann_interpolator_dc(count, multiplier));
}

void designKernel(const KernelKey& key, double* dst) {
    const int n = key.length;
    const int multiplier = key.multiplier;
    switch (key.phase) {
    case quantapDSPPhasePassbandLinear:
        linearDesign(dst, n, multiplier, key.passband, key.imaging, key.prototype);
        quantap_dsp_make_passband_linear_phase(dst, n, multiplier);
        break;
    case quantapDSPPhaseIntermediate:
        linearDesign(dst, n, multiplier, key.passband, key.imaging, key.prototype);
        if (key.phaseMath == quantapDSPPhaseMathCepstral) {
            quantap_dsp_make_liftered_phase(dst, n, 0.5);
        } else {
            quantap_dsp_make_intermediate_phase(dst, n);
        }
        break;
    case quantapDSPPhaseMinimum:
        linearDesign(dst, n, multiplier, key.passband, key.imaging, key.prototype);
        quantap_dsp_make_minimum_phase(dst, n);
        break;
    case quantapDSPPhaseMaximum:
        linearDesign(dst, n, multiplier, key.passband, key.imaging, key.prototype);
        quantap_dsp_make_minimum_phase(dst, n);
        std::reverse(dst, dst + n);
        break;
    case quantapDSPPhaseApodizing:
        // Apodizing ignores caller passband/prototype and uses relaxed Hann (code 3, no imaging).
        linearDesign(dst, n, multiplier, 3, 0, 0);
        break;
    case quantapDSPPhaseMainLobe:
        quantap_dsp_make_main_lobe_sinc(dst, n, multiplier);
        break;
    case quantapDSPPhaseGaussian:
        quantap_dsp_make_gaussian_kernel(dst, n, multiplier);
        break;
    default:
        linearDesign(dst, n, multiplier, key.passband, key.imaging, key.prototype);
        break;
    }
}

KernelKey normalizedKey(
    int count, int multiplier, int phase, int passband, int imaging, int prototype, int phaseMath) {
    const int usesBand = quantap_dsp_uses_passband(phase);
    KernelKey key;
    key.length = count;
    key.multiplier = multiplier;
    key.phase = phase;
    key.passband = usesBand ? passband : 0;
    key.imaging = usesBand && imaging ? 1 : 0;
    key.prototype = usesBand ? prototype : 0;
    key.phaseMath = phase == quantapDSPPhaseIntermediate ? phaseMath : 0;
    return key;
}

int fillKey(const KernelKey& key, double* dst) {
    std::lock_guard<std::mutex> lock(gKernelMu);
    const auto found = gKernelTable.find(key);
    if (found != gKernelTable.end() && static_cast<int>(found->second.size()) == key.length) {
        touchKernel(key);
        std::memcpy(dst, found->second.data(), static_cast<size_t>(key.length) * sizeof(double));
        return key.length;
    }
    designKernel(key, dst);
    storeKernel(key, dst, key.length);
    return key.length;
}

} // namespace

extern "C" int quantap_dsp_kernel_fill(
    double* dst,
    int count,
    int multiplier,
    int phase,
    int passband,
    int allowImaging,
    int prototype,
    int phaseMath) {
    if (dst == nullptr || count < 3 || multiplier < 1) return 0;
    const KernelKey key = normalizedKey(
        count, multiplier, phase, passband, allowImaging, prototype, phaseMath);
    return fillKey(key, dst);
}

extern "C" void quantap_dsp_kernel_warm(
    int length,
    int multiplier,
    int phase,
    int passband,
    int allowImaging,
    int prototype,
    int phaseMath) {
    if (length < 3 || multiplier < 1) return;
    std::vector<double> taps(static_cast<size_t>(length));
    quantap_dsp_kernel_fill(
        taps.data(), length, multiplier, phase, passband, allowImaging, prototype, phaseMath);
}

extern "C" void quantap_interpolator_load_designed(
    QuantapInterpolator* dsp,
    int length,
    int multiplier,
    int phase,
    int passband,
    int allowImaging,
    int prototype,
    int phaseMath) {
    if (dsp == nullptr || length < 3 || multiplier < 1) return;
    std::vector<double> taps(static_cast<size_t>(length));
    if (quantap_dsp_kernel_fill(
            taps.data(), length, multiplier, phase, passband, allowImaging, prototype, phaseMath) != length) {
        return;
    }
    quantap_interpolator_load_kernel(dsp, taps.data(), length);
}
