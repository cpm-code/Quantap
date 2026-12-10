#include "UpsamplerDSP.h"
#include "UpsamplerDSPDesignInternal.hpp"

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
    std::vector<double> mat(static_cast<size_t>(k * k), 0.0);
    std::vector<double> rhs(static_cast<size_t>(k), 0.0);
    for (int i = 0; i < k; ++i) {
        const double f = ext[static_cast<size_t>(i)];
        mat[static_cast<size_t>(i * k)] = 1.0;
        for (int j = 1; j <= m; ++j) {
            mat[static_cast<size_t>(i * k + j)] = std::cos(2.0 * kDSPPi * f * static_cast<double>(j));
        }
        const double sign = (i % 2 == 0) ? 1.0 : -1.0;
        mat[static_cast<size_t>(i * k + (m + 1))] = sign;
        rhs[static_cast<size_t>(i)] = f <= fp ? 1.0 : 0.0;
    }
    std::vector<double> b = rhs;
    for (int col = 0; col < k; ++col) {
        int pivot = col;
        double best = std::fabs(mat[static_cast<size_t>(col * k + col)]);
        for (int r = col + 1; r < k; ++r) {
            const double v = std::fabs(mat[static_cast<size_t>(r * k + col)]);
            if (v > best) {
                best = v;
                pivot = r;
            }
        }
        if (best < 1e-18) {
            return false;
        }
        if (pivot != col) {
            for (int j = 0; j < k; ++j) {
                std::swap(mat[static_cast<size_t>(col * k + j)], mat[static_cast<size_t>(pivot * k + j)]);
            }
            std::swap(b[static_cast<size_t>(col)], b[static_cast<size_t>(pivot)]);
        }
        const double diag = mat[static_cast<size_t>(col * k + col)];
        for (int r = col + 1; r < k; ++r) {
            const double f = mat[static_cast<size_t>(r * k + col)] / diag;
            for (int j = col; j < k; ++j) {
                mat[static_cast<size_t>(r * k + j)] -= f * mat[static_cast<size_t>(col * k + j)];
            }
            b[static_cast<size_t>(r)] -= f * b[static_cast<size_t>(col)];
        }
    }
    std::vector<double> x(static_cast<size_t>(k), 0.0);
    for (int i = k - 1; i >= 0; --i) {
        double s = b[static_cast<size_t>(i)];
        for (int j = i + 1; j < k; ++j) {
            s -= mat[static_cast<size_t>(i * k + j)] * x[static_cast<size_t>(j)];
        }
        const double d = mat[static_cast<size_t>(i * k + i)];
        if (std::fabs(d) < 1e-18) {
            return false;
        }
        x[static_cast<size_t>(i)] = s / d;
    }
    a.assign(static_cast<size_t>(m + 1), 0.0);
    for (int j = 0; j <= m; ++j) {
        a[static_cast<size_t>(j)] = x[static_cast<size_t>(j)];
    }
    delta = x[static_cast<size_t>(m + 1)];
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
    std::vector<double> a(static_cast<size_t>(m + 1), 0.0);
    double delta = 0.0;
    for (int iter = 0; iter < 40; ++iter) {
        if (!remezSolve(ext, m, fp, a, delta)) {
            return false;
        }
        std::vector<double> errGrid;
        std::vector<double> fGrid;
        const int g = 16 * n;
        for (int i = 0; i <= g; ++i) {
            const double f = static_cast<double>(i) / static_cast<double>(g) * 0.5;
            if (f > fp && f < fs) {
                continue;
            }
            const double d = f <= fp ? 1.0 : 0.0;
            double acc = a[0];
            for (int k = 1; k <= m; ++k) {
                acc += a[static_cast<size_t>(k)] * std::cos(2.0 * kDSPPi * f * static_cast<double>(k));
            }
            errGrid.push_back(acc - d);
            fGrid.push_back(f);
        }
        if (!remezPeaks(fGrid, errGrid, kExt, ext)) {
            return false;
        }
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

void weightedLeastSquares(double* taps, long length, long multiplier, double cutoff) {
    const double need = std::max(static_cast<double>(length * 2), 64.0);
    const int log2n = static_cast<int>(std::ceil(std::log2(need)));
    const int n = 1 << log2n;
    std::vector<double> re(static_cast<size_t>(n), 0.0);
    std::vector<double> im(static_cast<size_t>(n), 0.0);
    const double fc = cutoff * 0.5;
    const double tw = 2.0 / static_cast<double>(n);
    const double gain = static_cast<double>(multiplier);
    for (int k = 0; k <= n / 2; ++k) {
        re[static_cast<size_t>(k)] =
            idealLowpassMag(static_cast<double>(k) / static_cast<double>(n), fc, tw) * gain;
    }
    for (int k = 1; k < n / 2; ++k) {
        re[static_cast<size_t>(n - k)] = re[static_cast<size_t>(k)];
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
    const int center = (static_cast<int>(length) - 1) / 2;
    for (int i = 0; i < length; ++i) {
        int src = i - center;
        if (src < 0) {
            src += n;
        }
        if (src >= n) {
            src -= n;
        }
        taps[static_cast<size_t>(i)] = re[static_cast<size_t>(src)] * inv;
    }
}

} // namespace quantap_dsp_design
