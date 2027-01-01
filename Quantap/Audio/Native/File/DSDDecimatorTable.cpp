#include "DSDDecimatorTable.hpp"
#include "DSDFormatMath.hpp"

#include <Accelerate/Accelerate.h>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <mutex>
#include <vector>

namespace quantap::file {
namespace {

bool transformToMinimumPhase(std::vector<double>& coeffs) {
    const size_t count = coeffs.size();
    if (count < 4u) {
        return false;
    }
    size_t n = 1u;
    int log2n = 0;
    const size_t target = std::min<size_t>(65536u, count * 8u);
    while (n < target) {
        n <<= 1u;
        ++log2n;
    }
    FFTSetupD setup = vDSP_create_fftsetupD(static_cast<vDSP_Length>(log2n), kFFTRadix2);
    if (setup == nullptr) {
        return false;
    }
    std::vector<double> re(n, 0.0);
    std::vector<double> im(n, 0.0);
    std::copy(coeffs.begin(), coeffs.end(), re.begin());

    DSPDoubleSplitComplex split{re.data(), im.data()};
    const auto len = static_cast<vDSP_Length>(n);
    const auto l2 = static_cast<vDSP_Length>(log2n);
    const double invN = 1.0 / static_cast<double>(n);

    vDSP_fft_zipD(setup, &split, 1, l2, FFT_FORWARD);
    vDSP_zvabsD(&split, 1, re.data(), 1, len);
    double maxMag = 1e-20;
    vDSP_maxvD(re.data(), 1, &maxMag, len);
    maxMag = std::max(maxMag, 1e-20);
    double floorMag = maxMag * 1e-12;
    std::vector<double> work(n, 0.0);
    vDSP_vthrD(re.data(), 1, &floorMag, work.data(), 1, len);
    const int nCount = static_cast<int>(n);
    vvlog(re.data(), work.data(), &nCount);
    vDSP_vclrD(im.data(), 1, len);

    vDSP_fft_zipD(setup, &split, 1, l2, FFT_INVERSE);
    vDSP_vsmulD(re.data(), 1, &invN, re.data(), 1, len);
    vDSP_vsmulD(im.data(), 1, &invN, im.data(), 1, len);

    const size_t nyquist = n / 2u;
    for (size_t i = 1u; i < nyquist; ++i) {
        re[i] *= 2.0;
        im[i] = 0.0;
    }
    im[0] = 0.0;
    im[nyquist] = 0.0;
    for (size_t i = nyquist + 1u; i < n; ++i) {
        re[i] = 0.0;
        im[i] = 0.0;
    }

    vDSP_fft_zipD(setup, &split, 1, l2, FFT_FORWARD);
    std::vector<double> sinPh(n, 0.0);
    std::vector<double> cosPh(n, 0.0);
    vvexp(work.data(), re.data(), &nCount);
    vvsincos(sinPh.data(), cosPh.data(), im.data(), &nCount);
    vDSP_vmulD(work.data(), 1, cosPh.data(), 1, re.data(), 1, len);
    vDSP_vmulD(work.data(), 1, sinPh.data(), 1, im.data(), 1, len);

    vDSP_fft_zipD(setup, &split, 1, l2, FFT_INVERSE);
    vDSP_vsmulD(re.data(), 1, &invN, re.data(), 1, len);
    vDSP_destroy_fftsetupD(setup);

    std::copy_n(re.data(), count, coeffs.begin());
    return true;
}

std::shared_ptr<const DSDDecimatorTable> buildTableShared(
    uint32_t dsdRate,
    uint32_t ratio,
    int32_t lowPassHz,
    int32_t gainDb) {
    auto out = std::make_shared<DSDDecimatorTable>();
    const uint32_t byteTaps = ratio * 8u;
    const uint32_t halfTaps = ratio * 4u;
    const size_t totalBitTaps = static_cast<size_t>(byteTaps) * 8u;
    if (totalBitTaps == 0u || dsdRate == 0u || ratio == 0u) {
        return out;
    }
    bool wantMinPhase = false;
    const int32_t effectiveLP = decodeDSDLowPassHz(lowPassHz, wantMinPhase);
    const double pcmRate = static_cast<double>(dsdRate) / static_cast<double>(ratio);
    out->cutoffHz = resolveDSDCutoffHz(pcmRate, effectiveLP);
    const double fc = out->cutoffHz / static_cast<double>(dsdRate);
    const double center = static_cast<double>(totalBitTaps - 1u) * 0.5;
    const double invI0Beta = 1.0 / besselI0(kDSDDecimatorKaiserBeta);
    constexpr double kPi = 3.14159265358979323846;

    std::vector<double> coeffs(totalBitTaps, 0.0);
    for (size_t n = 0; n < totalBitTaps / 2u; ++n) {
        const double x = static_cast<double>(n) - center;
        const double sinc = (std::abs(x) < 1e-12) ? (2.0 * fc) : (std::sin(2.0 * kPi * fc * x) / (kPi * x));
        const double u = (2.0 * static_cast<double>(n) / static_cast<double>(totalBitTaps - 1u)) - 1.0;
        const double arg = std::max(0.0, 1.0 - u * u);
        const double w = besselI0(kDSDDecimatorKaiserBeta * std::sqrt(arg)) * invI0Beta;
        const double c = sinc * w;
        coeffs[n] = c;
        coeffs[totalBitTaps - 1u - n] = c;
    }
    if (wantMinPhase && transformToMinimumPhase(coeffs)) {
        out->minimumPhase = true;
        // Reverse impulse response so newest DSD bytes (index byteTaps - 1) hit the minimum-phase peak.
        std::reverse(coeffs.begin(), coeffs.end());
    } else {
        out->minimumPhase = false;
    }
    double gainSum = 0.0;
    for (double c : coeffs) {
        gainSum += c;
    }
    // Fold DSD gain into the byte LUT so the NEON convolution loop stays zero-overhead.
    const double linearGain = resolveDSDLinearGain(gainDb);
    const double scale = gainSum != 0.0 ? (linearGain / gainSum) : 0.0;
    for (double& c : coeffs) {
        c *= scale;
    }

    if (out->minimumPhase) {
        out->fullTable.resize(static_cast<size_t>(byteTaps) * 256u, 0.0);
        for (uint32_t tap = 0u; tap < byteTaps; ++tap) {
            const size_t baseBit = static_cast<size_t>(tap) * 8u;
            double* row = out->fullTable.data() + static_cast<size_t>(tap) * 256u;
            for (uint32_t byteVal = 0u; byteVal < 256u; ++byteVal) {
                double sum = 0.0;
                for (uint32_t bit = 0u; bit < 8u; ++bit) {
                    const bool one = ((byteVal >> (7u - bit)) & 1u) != 0u;
                    sum += coeffs[baseBit + bit] * (one ? 1.0 : -1.0);
                }
                row[byteVal] = sum;
            }
        }
        return out;
    }

    // Only the first half is stored; mirrored taps reuse the reversed-byte index.
    out->halfTable.resize(static_cast<size_t>(halfTaps) * 256u, 0.0);
    for (uint32_t tap = 0u; tap < halfTaps; ++tap) {
        const size_t baseBit = static_cast<size_t>(tap) * 8u;
        double* row = out->halfTable.data() + static_cast<size_t>(tap) * 256u;
        for (uint32_t byteVal = 0u; byteVal < 256u; ++byteVal) {
            double sum = 0.0;
            for (uint32_t bit = 0u; bit < 8u; ++bit) {
                const bool one = ((byteVal >> (7u - bit)) & 1u) != 0u;
                sum += coeffs[baseBit + bit] * (one ? 1.0 : -1.0);
            }
            row[byteVal] = sum;
        }
    }
    return out;
}

} // namespace

std::shared_ptr<const DSDDecimatorTable> getOrBuildDSDDecimatorTable(
    uint32_t dsdRate,
    uint32_t ratio,
    int32_t lowPassHz,
    int32_t gainDb) {
    struct CacheEntry {
        DSDDecimatorTableKey key;
        std::shared_ptr<const DSDDecimatorTable> table;
    };
    struct Cache {
        std::mutex mu;
        std::vector<CacheEntry> entries;
    };
    static Cache& cache = *new Cache();
    const DSDDecimatorTableKey key{dsdRate, ratio, lowPassHz, gainDb};
    {
        std::lock_guard<std::mutex> lock(cache.mu);
        for (auto it = cache.entries.begin(); it != cache.entries.end(); ++it) {
            if (it->key == key) {
                auto hit = it->table;
                if (it != cache.entries.begin()) {
                    CacheEntry moved = std::move(*it);
                    cache.entries.erase(it);
                    cache.entries.insert(cache.entries.begin(), std::move(moved));
                }
                return hit;
            }
        }
    }
    auto built = buildTableShared(dsdRate, ratio, lowPassHz, gainDb);
    {
        std::lock_guard<std::mutex> lock(cache.mu);
        for (const auto& e : cache.entries) {
            if (e.key == key) {
                return e.table;
            }
        }
        constexpr size_t kMaxCacheEntries = 8u;
        cache.entries.insert(cache.entries.begin(), CacheEntry{key, built});
        if (cache.entries.size() > kMaxCacheEntries) {
            cache.entries.resize(kMaxCacheEntries);
        }
    }
    return built;
}

} // namespace quantap::file
