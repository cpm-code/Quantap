#pragma once

#include <cmath>

namespace quantap::tap_pack {

inline double inputRate(
    double mix,
    double tap,
    int armed,
    double minRate,
    bool ratesMatch) {
    if (armed != 0 && mix >= minRate) return mix;
    if (mix >= minRate && tap >= minRate && !ratesMatch) return tap;
    if (mix >= minRate) return mix;
    if (tap >= minRate) return tap;
    return 0.0;
}

inline bool cadenceAllows(
    double measuredHz,
    double packHz,
    int lost,
    double minRate,
    double tol) {
    if (!(packHz >= minRate)) return false;
    if (lost != 0) return false;
    if (!std::isfinite(measuredHz) || measuredHz <= 0.0) return true;
    return std::fabs(measuredHz - packHz) <= packHz * tol;
}

inline int mayGaplessKeep(double packHz, double trustedHz, double minRate, bool ratesMatch) {
    if (!(trustedHz >= minRate) || !(packHz >= minRate)) return 0;
    return ratesMatch ? 1 : 0;
}

} // namespace quantap::tap_pack
