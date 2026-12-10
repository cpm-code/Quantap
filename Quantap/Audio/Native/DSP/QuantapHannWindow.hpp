#pragma once

#include <cmath>

namespace quantap {
namespace dsp {

/// 0.5 * (1 - cos(2 * pi * index / denom)), or 1 when denom is not > 0.
/// Callers pass the pi constant they already use; do not substitute M_PI for kDSPPi.
inline double hannWeight(double index, double denom, double pi) {
    return denom > 0.0 ? 0.5 * (1.0 - std::cos(2.0 * pi * index / denom)) : 1.0;
}

} // namespace dsp
} // namespace quantap
