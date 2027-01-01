#include "CrossoverOverlap.hpp"
#include "DSPBlockXInternal.h"
#include "DSPBlockInternal.hpp"
#include "HPSSOverlap.hpp"
#include "MixPlaybackBridge.h"
#include "QuantapHannWindow.hpp"
#include "UpsamplerDSP.h"
#include "UpsamplerDSPDesignInternal.hpp"

#pragma clang fp contract(off)

static double designMax(double a, double b) {
    if (b > a) return b;
    return a;
}

static double designMin(double a, double b) {
    if (b < a) return b;
    return a;
}

static double passbandFraction(int code) {
    switch (code) {
    case 1:
        return 0.99;
    case 2:
        return 0.95;
    case 3:
        return 0.90;
    default:
        return 1.00;
    }
}

double quantap_design_interpolator_cutoff(int multiplier, int passbandCode, int allowImaging) {
    const double L = static_cast<double>(std::max(multiplier, 1));
    const double pb = passbandFraction(passbandCode);
    if (!allowImaging) return pb / L;
    if (pb >= 1.0 - 1e-15) return (1.0 + 0.05) / L;
    return ((pb + 1.0) / 2.0) / L;
}

// Full-index Hann sum using `M_PI` (distinct from symmetric `kPi` in `quantap_dsp_hann_interpolator_dc`).
static double hannDCReference(int length, int multiplier) {
    const double cutoff = 1.0 / static_cast<double>(std::max(multiplier, 1));
    const double center = static_cast<double>(length - 1) / 2.0;
    const double denom = static_cast<double>(length - 1);
    const double gain = static_cast<double>(std::max(multiplier, 1));
    double sum = 0.0;
    for (int i = 0; i < length; i++) {
        double val;
        if (static_cast<double>(i) == center) {
            val = cutoff;
        } else {
            const double x = M_PI * (static_cast<double>(i) - center);
            val = std::sin(cutoff * x) / x;
        }
        const double w = quantap::dsp::hannWeight(static_cast<double>(i), denom, M_PI);
        sum += val * w * gain;
    }
    return sum;
}

static void dcMatchTo(std::vector<double>& kernel, double toSum) {
    if (!kernel.empty()) {
        quantap_dspdc_match_to_sum(kernel.data(), static_cast<long>(kernel.size()), toSum);
    }
}

static int peakIndexOf(const std::vector<double>& taps) {
    return taps.empty() ? 0 : static_cast<int>(quantap_dsp_peak_index(taps.data(), static_cast<long>(taps.size())));
}

static void fillPrototype(double* taps, int count, int multiplier, double cutoff, int prototype) {
    if (taps == nullptr || count <= 0) return;
    if (prototype == 1)
        quantap_dsp_make_kaiser_sinc(taps, count, multiplier, cutoff);
    else if (prototype == 2)
        quantap_dsp_fill_remez_or_wls(taps, count, multiplier, cutoff);
    else
        quantap_dsp_make_hann_sinc(taps, count, multiplier, cutoff);
}

namespace quantap::dsp {

void designLinearKernel(double* dst, int count, int multiplier, int passband, int allowImaging, int prototype) {
    if (dst == nullptr || count < 3) return;
    const int L = std::max(multiplier, 1);
    const double brick = 1.0 / static_cast<double>(L);
    const double cutoff = quantap_design_interpolator_cutoff(L, passband, allowImaging);
    if (prototype == 0 && std::fabs(cutoff - brick) < 1e-18) {
        quantap_dsp_make_hann_sinc(dst, count, L, brick);
        return;
    }
    fillPrototype(dst, count, L, cutoff, prototype);
    quantap_dspdc_match_to_sum(dst, count, quantap_dsp_hann_interpolator_dc(count, L));
}

void designApodizingKernel(double* dst, int count, int multiplier) {
    if (dst == nullptr || count < 3) return;
    const int L = std::max(multiplier, 1);
    const double cutoff = kApodizingNyquistFraction / static_cast<double>(L);
    quantap_dsp_make_kaiser_sinc(dst, count, L, cutoff);
    quantap_dspdc_match_to_sum(dst, count, quantap_dsp_hann_interpolator_dc(count, L));
}

} // namespace quantap::dsp

static std::vector<double> designLinear(int length, int multiplier, int passbandCode, int allowImaging, int prototype) {
    const int n = std::max(length, 0);
    std::vector<double> kernel(static_cast<size_t>(n), 0.0);
    quantap::dsp::designLinearKernel(kernel.data(), n, multiplier, passbandCode, allowImaging, prototype);
    return kernel;
}

static std::vector<double> designLive(int length, int multiplier, int passbandCode, int allowImaging, int prototype) {
    std::vector<double> kernel = designLinear(length, multiplier, passbandCode, allowImaging, prototype);
    if (static_cast<int>(kernel.size()) >= 3) quantap_dsp_make_minimum_phase(kernel.data(), static_cast<long>(kernel.size()));
    return kernel;
}

static std::vector<double> designHalfband(int length, int prototype) {
    const int odd = std::max(length, 3) | 1;
    std::vector<double> h(static_cast<size_t>(odd), 0.0);
    fillPrototype(h.data(), odd, 2, 0.5, prototype);
    quantap_dsp_apply_halfband(h.data(), odd);
    dcMatchTo(h, hannDCReference(odd, 2));
    return h;
}

void quantap_crossover_design(double* taps, int tapCount, double sampleRate, double frequency) {
    if (taps == nullptr) return;
    const int odd = std::max(tapCount, 3) | 1;
    const double nyquist = designMax(sampleRate, 1.0) / 2.0;
    const double ratio = frequency / nyquist;
    const double cutoff = designMin(0.95, designMax(0.02, ratio));
    std::fill(taps, taps + odd, 0.0);
    quantap_dsp_make_hann_sinc(taps, odd, 1, cutoff);
    double sum = 0.0;
    for (int i = 0; i < odd; i++) sum += taps[i];
    if (std::fabs(sum) > 1e-18) {
        const double inv = 1.0 / sum;
        for (int i = 0; i < odd; i++) taps[i] *= inv;
    }
}

void quantap_halfband_design(double* taps, int length, int prototype) {
    if (taps == nullptr) return;
    const std::vector<double> h = designHalfband(length, prototype);
    memcpy(taps, h.data(), h.size() * sizeof(double));
}

QuantapHybrid* quantap_hybrid_assemble(
    int phaseTransient, int blockFrames, int multiplier, double sampleRate,
    int filterLength, int passbandCode, int allowImaging, int prototype,
    int spectralMix, int hpssSplit, QuantapHybridInfo* info) {
    const int L = std::max(multiplier, 1);
    const int frames = std::max(blockFrames, 1);
    const int taps = filterLength;
    if (taps < 3) return nullptr;
    try {
        const std::vector<double> linK = designLinear(taps, L, passbandCode, allowImaging, prototype);
        std::vector<double> minK = linK;
        if (static_cast<int>(minK.size()) >= 3) {
            quantap_dsp_make_minimum_phase(minK.data(), static_cast<long>(minK.size()));
        }
        const int linPeak = peakIndexOf(linK);
        const int minPeak = peakIndexOf(minK);
        const int align = std::max(0, linPeak - minPeak);
        const int mixDelay = std::max(0, linPeak);
        auto linL = std::make_unique<InterpolatorDSP>(taps, frames, L);
        auto linR = std::make_unique<InterpolatorDSP>(taps, frames, L);
        if (!linL->loadKernel(linK.data(), taps)) return nullptr;
        if (!linR->adoptPrimaryKernel(*linL) && !linR->loadKernel(linK.data(), taps)) return nullptr;
        std::unique_ptr<InterpolatorDSP> minL;
        std::unique_ptr<InterpolatorDSP> minR;
        if (spectralMix) {
            if (!linL->loadSecondKernel(minK.data(), taps)) return nullptr;
            if (!linR->adoptSecondKernel(*linL) && !linR->loadSecondKernel(minK.data(), taps)) {
                return nullptr;
            }
        } else {
            minL = std::make_unique<InterpolatorDSP>(taps, frames, L);
            minR = std::make_unique<InterpolatorDSP>(taps, frames, L);
            if (!minL->loadKernel(minK.data(), taps)) return nullptr;
            if (!minR->adoptPrimaryKernel(*minL) && !minR->loadKernel(minK.data(), taps)) {
                return nullptr;
            }
        }
        // Fixed 255-tap 5 kHz crossover avoids adding full-interpolator group delay before band split.
        std::vector<double> xo(255, 0.0);
        quantap_crossover_design(xo.data(), 255, sampleRate, 5000.0);
        auto h = std::make_unique<QuantapHybrid>(frames, L, sampleRate);
        h->transient = phaseTransient ? 1 : 0;
        h->sampleRate = sampleRate > 1 ? sampleRate : 1;
        h->spectral = spectralMix ? 1 : 0;
        h->hpss = hpssSplit ? 1 : 0;
        h->unitLinL = linL.get();
        h->unitLinR = linR.get();
        h->unitMinL = minL.get();
        h->unitMinR = minR.get();
        h->ownedLinL = std::move(linL);
        h->ownedLinR = std::move(linR);
        h->ownedMinL = std::move(minL);
        h->ownedMinR = std::move(minR);
        h->delayL.reset(align);
        h->delayR.reset(align);
        h->mixDelay.reset(mixDelay);
        h->xoL.set(xo.data(), static_cast<int>(xo.size()), h->blockFrames);
        h->xoR.set(xo.data(), static_cast<int>(xo.size()), h->blockFrames);
        sizeHybrid(h.get());
        if (hpssSplit != 0 && (!h->hpssL.primaryReady() || !h->hpssR.primaryReady())) {
            return nullptr;
        }
        if (hpssSplit != 0)
            quantap_hpss_overlap_prepare();
        else if (phaseTransient == 0)
            quantap_crossover_overlap_prepare();
        if (info != nullptr) {
            info->alignmentDelay = align;
            info->mixDelay = mixDelay;
        }
        return h.release();
    } catch (...) {
        return nullptr;
    }
}

QuantapBandwidth* quantap_bandwidth_assemble(
    int blockFrames, int multiplier, double sampleRate,
    int filterLength, int passbandCode, int allowImaging, int prototype,
    int hpssSplit, QuantapHybridInfo* info) {
    const int L = std::max(multiplier, 1);
    if (L <= 1 || filterLength < 3) return nullptr;
    const int frames = std::max(blockFrames, 1);
    try {
        const std::vector<double> brick = designLive(filterLength, L, passbandCode, allowImaging, prototype);
        const std::vector<double> wide = designLive(filterLength, L, 3, 0, prototype);
        const int brickPeak = peakIndexOf(brick);
        const int widePeak = peakIndexOf(wide);
        const int align = std::abs(brickPeak - widePeak);
        const int mixDelay = std::max(brickPeak, widePeak);
        auto left = std::make_unique<InterpolatorDSP>(filterLength, frames, L);
        auto right = std::make_unique<InterpolatorDSP>(filterLength, frames, L);
        if (!left->loadKernel(brick.data(), filterLength)) return nullptr;
        if (!right->adoptPrimaryKernel(*left) && !right->loadKernel(brick.data(), filterLength)) {
            return nullptr;
        }
        if (!left->loadSecondKernel(wide.data(), filterLength)) return nullptr;
        if (!right->adoptSecondKernel(*left) && !right->loadSecondKernel(wide.data(), filterLength)) {
            return nullptr;
        }
        auto m = std::make_unique<QuantapBandwidth>(frames, L, sampleRate);
        m->sampleRate = sampleRate > 1 ? sampleRate : 1;
        m->hpss = hpssSplit ? 1 : 0;
        m->brickL = left.get();
        m->brickR = right.get();
        m->ownedBrickL = std::move(left);
        m->ownedBrickR = std::move(right);
        m->delayBrick = widePeak > brickPeak ? 1 : 0;
        m->delayL.reset(align);
        m->delayR.reset(align);
        m->mixDelay.reset(mixDelay);
        const int n = m->blockFrames;
        const int o = m->outFrames;
        m->brickLbuf.assign(static_cast<size_t>(o), 0);
        m->brickRbuf.assign(static_cast<size_t>(o), 0);
        m->wideL.assign(static_cast<size_t>(o), 0);
        m->wideR.assign(static_cast<size_t>(o), 0);
        m->alignedL.assign(static_cast<size_t>(o), 0);
        m->alignedR.assign(static_cast<size_t>(o), 0);
        m->harmL.assign(static_cast<size_t>(n), 0);
        m->harmR.assign(static_cast<size_t>(n), 0);
        m->percL.assign(static_cast<size_t>(n), 0);
        m->percR.assign(static_cast<size_t>(n), 0);
        m->scratch.assign(static_cast<size_t>(o), 0);
        m->mix.assign(static_cast<size_t>(n), 0);
        m->mixHR.assign(static_cast<size_t>(o), 0);
        m->mixDelayed.assign(static_cast<size_t>(o), 0);
        if (hpssSplit != 0 && (!m->hpssL.primaryReady() || !m->hpssR.primaryReady())) {
            return nullptr;
        }
        if (hpssSplit != 0) quantap_hpss_overlap_prepare();
        if (info != nullptr) {
            info->alignmentDelay = align;
            info->mixDelay = mixDelay;
        }
        return m.release();
    } catch (...) {
        return nullptr;
    }
}

QuantapCascade* quantap_cascade_assemble(
    int filterLength, int blockFrames, int multiplier, int prototype, int* stagesOut) {
    const int L = std::max(multiplier, 1);
    if (L <= 1 || (L & (L - 1)) != 0) return nullptr;
    int stages = 0;
    for (int t = L; t > 1; t >>= 1) stages += 1;
    const int frames0 = std::max(blockFrames, 1);
    try {
        auto c = std::make_unique<QuantapCascade>();
        c->stages = stages;
        c->left.reserve(static_cast<size_t>(stages));
        c->right.reserve(static_cast<size_t>(stages));
        c->owned.reserve(static_cast<size_t>(stages) * 2);
        c->frames.resize(static_cast<size_t>(stages));
        c->bufOffset.resize(static_cast<size_t>(stages));
        const int taps = std::max(filterLength, 3);
        const std::vector<double> k = designHalfband(taps, prototype);
        const int nTaps = static_cast<int>(k.size());
        size_t totalBufFrames = 0;
        int frames = frames0;
        for (int stage = 0; stage < stages; stage++) {
            auto lo = std::make_unique<InterpolatorDSP>(nTaps, frames, 2);
            auto ro = std::make_unique<InterpolatorDSP>(nTaps, frames, 2);
            if (!lo->loadKernel(k.data(), nTaps)) return nullptr;
            if (!ro->adoptPrimaryKernel(*lo) && !ro->loadKernel(k.data(), nTaps)) return nullptr;
            c->left.push_back(lo.get());
            c->right.push_back(ro.get());
            c->owned.push_back(std::move(lo));
            c->owned.push_back(std::move(ro));
            c->frames[static_cast<size_t>(stage)] = frames;
            c->bufOffset[static_cast<size_t>(stage)] = totalBufFrames;
            frames *= 2;
            totalBufFrames += static_cast<size_t>(frames);
        }
        c->bufL.assign(totalBufFrames, 0.0);
        c->bufR.assign(totalBufFrames, 0.0);
        if (stagesOut != nullptr) *stagesOut = stages;
        return c.release();
    } catch (...) {
        return nullptr;
    }
}

void quantap_crossover_open(
    double* taps,
    int tapCount,
    double sampleRate,
    double frequency,
    int blockFrames,
    QuantapCrossoverOpen* out) {
    if (out == nullptr) return;
    *out = QuantapCrossoverOpen{};
    if (taps == nullptr) return;
    const int odd = std::max(tapCount, 3) | 1;
    quantap_crossover_design(taps, tapCount, sampleRate, frequency);
    const int frames = blockFrames < 1 ? 1 : blockFrames;
    out->crossover = quantap_crossover_create(taps, odd, frames);
    out->tapCount = odd;
    out->delay = (odd - 1) / 2;
}

#pragma clang fp contract(on)
