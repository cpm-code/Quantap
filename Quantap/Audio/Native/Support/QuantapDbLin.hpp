#pragma once

#include "QuantapAtomic.h"

#include <cmath>

namespace quantap {

/// Amplitude from decibels: `10^(db/20)`. Power (`10^(db/10)`) and
/// channel-exponent volume (`10^(db * n / 20)`) stay at their call sites.
inline double dbToLin(double db) QUANTAP_RT { return std::pow(10.0, db / 20.0); }

inline float dbToLin(float db) QUANTAP_RT { return std::pow(10.0f, db / 20.0f); }

inline double linToDb(double lin) QUANTAP_RT { return 20.0 * std::log10(lin); }

} // namespace quantap
