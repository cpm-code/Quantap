#include "HPSSDSP.hpp"
#include "HPSSDSP.h"

#include <cstring>
#include <memory>
#include <new>

extern "C" {

QuantapHPSS* quantap_hpss_create(intptr_t blockFrames) {
    auto hpss = std::unique_ptr<HPSSDSP>(
        new (std::nothrow) HPSSDSP(static_cast<int>(blockFrames > 0 ? blockFrames : 0)));
    if (hpss == nullptr || !hpss->primaryReady()) {
        return nullptr;
    }
    return reinterpret_cast<QuantapHPSS*>(hpss.release());
}

void quantap_hpss_open(intptr_t blockFrames, QuantapHPSSOpen* out) {
    if (out == nullptr) return;
    *out = QuantapHPSSOpen{};
    out->hpss = quantap_hpss_create(blockFrames);
    out->fftN = quantap_hpss_fft_n(out->hpss);
    out->hop = quantap_hpss_hop(out->hpss);
    out->bins = quantap_hpss_bins(out->hpss);
}

void quantap_hpss_destroy(QuantapHPSS* hpss) {
    auto owned = std::unique_ptr<HPSSDSP>(reinterpret_cast<HPSSDSP*>(hpss));
}

static HPSSDSP* asCpp(QuantapHPSS* hpss) {
    return reinterpret_cast<HPSSDSP*>(hpss);
}

static const HPSSDSP* asCppC(const QuantapHPSS* hpss) {
    return reinterpret_cast<const HPSSDSP*>(hpss);
}

void quantap_hpss_reset(QuantapHPSS* hpss) {
    if (hpss) asCpp(hpss)->reset();
}

int quantap_hpss_fft_n(const QuantapHPSS* hpss) {
    return hpss ? asCppC(hpss)->fftN() : 0;
}

int quantap_hpss_hop(const QuantapHPSS* hpss) {
    return hpss ? asCppC(hpss)->hop() : 0;
}

int quantap_hpss_bins(const QuantapHPSS* hpss) {
    return hpss ? asCppC(hpss)->bins() : 0;
}

void quantap_hpss_split(
    QuantapHPSS* hpss,
    const double* input,
    intptr_t frames,
    double* harmonic,
    double* percussive,
    double* mixOut) {
    if (!hpss || !input || !harmonic || !percussive || frames <= 0) return;
    asCpp(hpss)->split(input, static_cast<int>(frames), harmonic, percussive, mixOut);
}

void quantap_hpss_copy_last_medians(
    const QuantapHPSS* hpss,
    double* harmonic,
    double* percussive) {
    if (!hpss || !harmonic || !percussive) return;
    const HPSSDSP* cpp = asCppC(hpss);
    const size_t bytes = static_cast<size_t>(cpp->bins()) * sizeof(double);
    std::memcpy(harmonic, cpp->lastHarmonicMedians(), bytes);
    std::memcpy(percussive, cpp->lastPercussiveMedians(), bytes);
}

void quantap_hpss_sorted_insert(double* sorted, intptr_t* count, double value) {
    if (!sorted || !count) return;
    int n = static_cast<int>(*count);
    HPSSDSP::sortedInsert(sorted, n, value);
    *count = n;
}

void quantap_hpss_sorted_remove(double* sorted, intptr_t* count, double value) {
    if (!sorted || !count) return;
    int n = static_cast<int>(*count);
    HPSSDSP::sortedRemove(sorted, n, value);
    *count = n;
}

double quantap_hpss_sorted_median(const double* sorted, intptr_t count) {
    return sorted ? HPSSDSP::medianSorted(sorted, static_cast<int>(count)) : 0.0;
}

int quantap_hpss_history_hops(void) {
    return HPSSDSP::kHistory;
}

int quantap_hpss_median_bins(void) {
    return HPSSDSP::kMedianBins;
}

} // extern "C"
