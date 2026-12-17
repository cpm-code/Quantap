#include "UpsamplerDSP.h"
#include "UpsamplerDSPDesignInternal.hpp"

#include <Accelerate/Accelerate.h>
#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace quantap_dsp_design {

static bool remezSolve(const std::vector<double>& ext, int m, double fp, std::vector<double>& a, double& delta) {
    const int k = m + 2;
    if (static_cast<int>(ext.size()) != k) {
        return false;
    }
    // Column-major matrix for LAPACK dgesv_; Chebyshev recurrence avoids O(m) cos() calls per row.
    std::vector<double> mat(static_cast<size_t>(k * k), 0.0);
    std::vector<double> b(static_cast<size_t>(k), 0.0);
    for (int i = 0; i < k; ++i) {
        const double f = ext[static_cast<size_t>(i)];
        mat[static_cast<size_t>(i)] = 1.0;
        if (m >= 1) {
            const double c1 = std::cos(2.0 * kDSPPi * f);
            const double twoC = 2.0 * c1;
            mat[static_cast<size_t>(k + i)] = c1;
            double prev2 = 1.0;
            double prev1 = c1;
            for (int j = 2; j <= m; ++j) {
                const double cj = twoC * prev1 - prev2;
                mat[static_cast<size_t>(j * k + i)] = cj;
                prev2 = prev1;
                prev1 = cj;
            }
        }
        mat[static_cast<size_t>((m + 1) * k + i)] = (i % 2 == 0) ? 1.0 : -1.0;
        b[static_cast<size_t>(i)] = f <= fp ? 1.0 : 0.0;
    }
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    __CLPK_integer nLap = static_cast<__CLPK_integer>(k);
    __CLPK_integer nrhs = 1;
    __CLPK_integer lda = nLap;
    __CLPK_integer ldb = nLap;
    __CLPK_integer info = 0;
    std::vector<__CLPK_integer> ipiv(static_cast<size_t>(k), 0);
    dgesv_(&nLap, &nrhs, mat.data(), &lda, ipiv.data(), b.data(), &ldb, &info);
#pragma clang diagnostic pop
    if (info != 0) {
        return false;
    }
    a.assign(static_cast<size_t>(m + 1), 0.0);
    for (int j = 0; j <= m; ++j) {
        a[static_cast<size_t>(j)] = b[static_cast<size_t>(j)];
    }
    delta = b[static_cast<size_t>(m + 1)];
    return std::isfinite(delta);
}

static bool remezPeaks(const std::vector<double>& f, const std::vector<double>& e, int want, std::vector<double>& out) {
    if (f.size() != e.size() || static_cast<int>(f.size()) < want) {
        return false;
    }
    std::vector<std::pair<double, double>> peaks;
    if (f.size() >= 2) {
        peaks.push_back({f[0], e[0]});
    }
    for (size_t i = 1; i + 1 < e.size(); ++i) {
        if ((e[i] >= e[i - 1] && e[i] >= e[i + 1]) || (e[i] <= e[i - 1] && e[i] <= e[i + 1])) {
            peaks.push_back({f[i], e[i]});
        }
    }
    if (f.size() >= 2) {
        peaks.push_back({f.back(), e.back()});
    }
    if (static_cast<int>(peaks.size()) < want) {
        peaks.clear();
        const int step = std::max(1, static_cast<int>(f.size()) / want);
        for (int i = 0; i < want; ++i) {
            const int idx = std::min(static_cast<int>(f.size()) - 1, i * step);
            peaks.push_back({f[static_cast<size_t>(idx)], e[static_cast<size_t>(idx)]});
        }
    }
    if (static_cast<int>(peaks.size()) > want) {
        std::stable_sort(peaks.begin(), peaks.end(), [](const auto& lhs, const auto& rhs) {
            return std::fabs(lhs.second) > std::fabs(rhs.second);
        });
        peaks.resize(static_cast<size_t>(want));
        std::stable_sort(peaks.begin(), peaks.end(), [](const auto& lhs, const auto& rhs) {
            return lhs.first < rhs.first;
        });
    }
    out.resize(peaks.size());
    for (size_t i = 0; i < peaks.size(); ++i) {
        out[i] = peaks[i].first;
    }
    return true;
}

bool remezTypeI(double* taps, long length, double cutoff, long multiplier) {
    const int n = static_cast<int>(length);
    if (n < 7 || (n % 2) != 1) {
        return false;
    }
    const int m = (n - 1) / 2;
    const int kExt = m + 2;
    const double fc = cutoff * 0.5;
    const double tw = std::max(0.5 / static_cast<double>(n), 0.02 * fc);
    const double fp = std::max(1e-6, fc - tw);
    const double fs = std::min(0.499, fc + tw);
    std::vector<double> ext(static_cast<size_t>(kExt), 0.0);
    for (int i = 0; i < kExt; ++i) {
        ext[static_cast<size_t>(i)] = static_cast<double>(i) / static_cast<double>(kExt - 1) * 0.5;
        if (ext[static_cast<size_t>(i)] > fp && ext[static_cast<size_t>(i)] < fs) {
            ext[static_cast<size_t>(i)] = i < kExt / 2 ? fp : fs;
        }
    }
    const int g = 16 * n;
    std::vector<double> fGrid;
    std::vector<double> dGrid;
    std::vector<double> twoCosW;
    fGrid.reserve(static_cast<size_t>(g + 1));
    dGrid.reserve(static_cast<size_t>(g + 1));
    twoCosW.reserve(static_cast<size_t>(g + 1));
    for (int i = 0; i <= g; ++i) {
        const double f = static_cast<double>(i) / static_cast<double>(g) * 0.5;
        if (f > fp && f < fs) {
            continue;
        }
        fGrid.push_back(f);
        dGrid.push_back(f <= fp ? 1.0 : 0.0);
        twoCosW.push_back(2.0 * std::cos(2.0 * kDSPPi * f));
    }
    std::vector<double> errGrid(fGrid.size(), 0.0);
    std::vector<double> nextExt;
    std::vector<double> a(static_cast<size_t>(m + 1), 0.0);
    double delta = 0.0;
    for (int iter = 0; iter < 40; ++iter) {
        if (!remezSolve(ext, m, fp, a, delta)) {
            return false;
        }
        const size_t nGrid = fGrid.size();
        for (size_t idx = 0; idx < nGrid; ++idx) {
            const double twoC = twoCosW[idx];
            double b1 = 0.0;
            double b2 = 0.0;
            for (int k = m; k >= 1; --k) {
                const double b0 = twoC * b1 - b2 + a[static_cast<size_t>(k)];
                b2 = b1;
                b1 = b0;
            }
            const double acc = a[0] + 0.5 * twoC * b1 - b2;
            errGrid[idx] = acc - dGrid[idx];
        }
        if (!remezPeaks(fGrid, errGrid, kExt, nextExt)) {
            return false;
        }
        if (nextExt == ext) {
            break;
        }
        ext.swap(nextExt);
    }
    const int center = m;
    taps[static_cast<size_t>(center)] = a[0];
    for (int k = 1; k <= m; ++k) {
        taps[static_cast<size_t>(center + k)] = 0.5 * a[static_cast<size_t>(k)];
        taps[static_cast<size_t>(center - k)] = 0.5 * a[static_cast<size_t>(k)];
    }
    const double scale = static_cast<double>(multiplier);
    for (int i = 0; i < n; ++i) {
        taps[static_cast<size_t>(i)] *= scale;
    }
    return true;
}

double kaiserI0(double x) {
    double sum = 1.0;
    double term = 1.0;
    const double halfX2 = 0.25 * x * x;
    for (int k = 1; k <= 32; ++k) {
        term *= halfX2 / (static_cast<double>(k) * static_cast<double>(k));
        sum += term;
        if (term < 1e-15 * sum) break;
    }
    return sum;
}

void weightedLeastSquares(double* taps, long length, long multiplier, double cutoff) {
    const double need = std::max(static_cast<double>(length * 2), 64.0);
    const int log2n = static_cast<int>(std::ceil(std::log2(need)));
    const int n = 1 << log2n;
    std::vector<double> re(static_cast<size_t>(n), 0.0);
    std::vector<double> im(static_cast<size_t>(n), 0.0);
    const double fc = cutoff * 0.5;
    const double tw = 2.0 / static_cast<double>(n);
    const double gain = static_cast<double>(multiplier);
    const bool even = (length & 1) == 0;
    if (even) {
        re[0] = idealLowpassMag(0.0, fc, tw) * gain;
        im[0] = 0.0;
        for (int k = 1; k < n / 2; ++k) {
            const double mag =
                idealLowpassMag(static_cast<double>(k) / static_cast<double>(n), fc, tw) * gain;
            const double ph = kDSPPi * static_cast<double>(k) / static_cast<double>(n);
            re[static_cast<size_t>(k)] = mag * std::cos(ph);
            im[static_cast<size_t>(k)] = mag * std::sin(ph);
            re[static_cast<size_t>(n - k)] = re[static_cast<size_t>(k)];
            im[static_cast<size_t>(n - k)] = -im[static_cast<size_t>(k)];
        }
        re[static_cast<size_t>(n / 2)] = 0.0;
        im[static_cast<size_t>(n / 2)] = 0.0;
    } else {
        for (int k = 0; k <= n / 2; ++k) {
            re[static_cast<size_t>(k)] =
                idealLowpassMag(static_cast<double>(k) / static_cast<double>(n), fc, tw) * gain;
        }
        for (int k = 1; k < n / 2; ++k) {
            re[static_cast<size_t>(n - k)] = re[static_cast<size_t>(k)];
        }
    }
    FFTSetupD setup = vDSP_create_fftsetupD(static_cast<vDSP_Length>(log2n), kFFTRadix2);
    if (!setup) {
        quantap_dsp_make_hann_sinc(taps, length, multiplier, cutoff);
        return;
    }
    DSPDoubleSplitComplex split{re.data(), im.data()};
    vDSP_fft_zipD(setup, &split, 1, static_cast<vDSP_Length>(log2n), kFFTDirection_Inverse);
    vDSP_destroy_fftsetupD(setup);
    const double inv = 1.0 / static_cast<double>(n);
    const int center = even ? static_cast<int>(length / 2) : (static_cast<int>(length) - 1) / 2;
    constexpr double kBeta = 12.0;
    const double invI0 = 1.0 / kaiserI0(kBeta);
    const double halfSpan = length > 1 ? 0.5 * static_cast<double>(length - 1) : 1.0;
    double tapSum = 0.0;
    for (int i = 0; i < length; ++i) {
        int src = i - center;
        if (src < 0) {
            src += n;
        }
        if (src >= n) {
            src -= n;
        }
        const double u = length > 1 ? (static_cast<double>(i) - halfSpan) / halfSpan : 0.0;
        const double arg = std::max(0.0, 1.0 - u * u);
        const double win = kaiserI0(kBeta * std::sqrt(arg)) * invI0;
        const double v = re[static_cast<size_t>(src)] * inv * win;
        taps[static_cast<size_t>(i)] = v;
        tapSum += v;
    }
    if (std::abs(tapSum) > 1e-12) {
        const double norm = gain / tapSum;
        for (int i = 0; i < length; ++i) {
            taps[static_cast<size_t>(i)] *= norm;
        }
    }
}

} // namespace quantap_dsp_design
