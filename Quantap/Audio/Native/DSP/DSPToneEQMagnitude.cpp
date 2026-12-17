#include "DSPToneEQInternal.hpp"

double sosMagnitude(const SOS& sos, double frequency, double sampleRate) {
    const double fs = std::max(sampleRate, 1.0);
    const double w = 2.0 * kPi * frequency / fs;
    const double c1 = std::cos(w);
    const double s1 = std::sin(w);
    const double c2 = std::cos(2.0 * w);
    const double s2 = std::sin(2.0 * w);
    const double nRe = sos.b0 + sos.b1 * c1 + sos.b2 * c2;
    const double nIm = -(sos.b1 * s1 + sos.b2 * s2);
    const double dRe = 1.0 + sos.a1 * c1 + sos.a2 * c2;
    const double dIm = -(sos.a1 * s1 + sos.a2 * s2);
    const double den = std::hypot(dRe, dIm);
    if (den < 1e-18) return 0;
    return std::hypot(nRe, nIm) / den;
}

double analogLowpass(double omega, double omega0, double q) {
    const double r = omega / std::max(omega0, 1e-18);
    return 1.0 / std::hypot(1.0 - r * r, r / q);
}

double analogHighpass(double omega, double omega0, double q) {
    const double r = omega / std::max(omega0, 1e-18);
    return (r * r) / std::hypot(1.0 - r * r, r / q);
}

double analogPeak(double omega, double omega0, double q, double gainLinear) {
    const double g = std::max(gainLinear, 1e-12);
    const double r = omega / std::max(omega0, 1e-18);
    const double num = std::hypot(1.0 - r * r, r * std::sqrt(g) / q);
    const double den = std::hypot(1.0 - r * r, r / (std::sqrt(g) * q));
    return num / den;
}

double analogLowShelf(double omega, double omega0, double q, double gainLinear) {
    const double v0 = std::max(gainLinear, 1e-12);
    const double r = omega / std::max(omega0, 1e-18);
    const double num = std::hypot(v0 - r * r, r * std::sqrt(v0) / q);
    const double den = std::hypot(1.0 - r * r, r / q);
    return num / den;
}

double analogHighShelf(double omega, double omega0, double q, double gainLinear) {
    const double v0 = std::max(gainLinear, 1e-12);
    const double r = omega / std::max(omega0, 1e-18);
    const double num = std::hypot(1.0 - v0 * r * r, r * std::sqrt(v0) / q);
    const double den = std::hypot(1.0 - r * r, r / q);
    return num / den;
}

SOS stableOf(const SOS& sos) {
    if (!sos.ok) return {};
    if (!std::isfinite(sos.b0) || !std::isfinite(sos.b1) || !std::isfinite(sos.b2) || !std::isfinite(sos.a1) || !std::isfinite(sos.a2)) {
        return {};
    }
    if (!(std::fabs(sos.a2) < 1.0)) return {};
    if (!(std::fabs(sos.a1) < 1.0 + sos.a2)) return {};
    if (!(std::fabs(sos.b0) + 1e-12 >= std::fabs(sos.b2))) return {};
    if (!(sos.b0 + sos.b2 + 1e-12 >= std::fabs(sos.b1))) return {};
    return sos;
}

double analogFitError(const SOS& sos, double (*analog)(double, void*), void* ctx, double fs, double f0) {
    const double nyquist = fs / 2.0;
    const double lo = std::log(std::max(quantap_dsp_tone_band_min_hz(), quantap_tone_audible_min_hz()));
    const double hi = std::log(std::max(nyquist * 0.995, quantap_dsp_tone_band_min_hz() + 1.0));
    double acc = 0;
    int count = 0;
    auto accumulate = [&](double hz) {
        const double w = 2.0 * kPi * hz / fs;
        const double aDb = quantap::linToDb(std::max(analog(w, ctx), 1e-12));
        const double dDb = quantap::linToDb(std::max(sosMagnitude(sos, hz, fs), 1e-12));
        const double e = dDb - aDb;
        acc += e * e;
        count += 1;
    };
    const int n = 64;
    for (int i = 0; i < n; i++) {
        const double t = static_cast<double>(i) / static_cast<double>(n - 1);
        accumulate(std::exp(lo + t * (hi - lo)));
    }
    accumulate(f0);
    accumulate(nyquist);
    return acc / static_cast<double>(count > 0 ? count : 1);
}

double nyquistErrorDb(const SOS& sos, double analogNy, double fs) {
    const double digital = sosMagnitude(sos, fs / 2.0, fs);
    return std::fabs(quantap::linToDb(std::max(digital, 1e-12)) - quantap::linToDb(std::max(analogNy, 1e-12)));
}

SOS bestAnalog(double (*analog)(double, void*), void* ctx, double fs, double f0, const SOS* cands, int n) {
    SOS best{};
    double bestErr = HUGE_VAL;
    bool any = false;
    for (int i = 0; i < n; i++) {
        SOS sos = stableOf(cands[i]);
        if (!sos.ok) continue;
        const double err = analogFitError(sos, analog, ctx, fs, f0);
        if (!any || err + 1e-6 < bestErr) {
            best = sos;
            bestErr = err;
            any = true;
        }
    }
    return best;
}

SOS makeCookbook(int kind, double f0, double q, double gainDb, double fs) {
    const double w0 = 2.0 * kPi * f0 / fs;
    const double cosw = std::cos(w0);
    const double sinw = std::sin(w0);
    const double alpha = sinw / (2.0 * q);
    const double A = fromDb(gainDb / 2.0);
    double b0 = 0, b1 = 0, b2 = 0, a0 = 1, a1 = 0, a2 = 0;
    switch (kind) {
    case kLowCut:
        b0 = (1.0 + cosw) / 2.0;
        b1 = -(1.0 + cosw);
        b2 = (1.0 + cosw) / 2.0;
        a0 = 1.0 + alpha;
        a1 = -2.0 * cosw;
        a2 = 1.0 - alpha;
        break;
    case kHighCut:
        b0 = (1.0 - cosw) / 2.0;
        b1 = 1.0 - cosw;
        b2 = (1.0 - cosw) / 2.0;
        a0 = 1.0 + alpha;
        a1 = -2.0 * cosw;
        a2 = 1.0 - alpha;
        break;
    case kNotch:
    case kBandStop:
        b0 = 1.0;
        b1 = -2.0 * cosw;
        b2 = 1.0;
        a0 = 1.0 + alpha;
        a1 = -2.0 * cosw;
        a2 = 1.0 - alpha;
        break;
    case kBandPass:
        b0 = alpha;
        b1 = 0.0;
        b2 = -alpha;
        a0 = 1.0 + alpha;
        a1 = -2.0 * cosw;
        a2 = 1.0 - alpha;
        break;
    case kPeak:
        b0 = 1.0 + alpha * A;
        b1 = -2.0 * cosw;
        b2 = 1.0 - alpha * A;
        a0 = 1.0 + alpha / A;
        a1 = -2.0 * cosw;
        a2 = 1.0 - alpha / A;
        break;
    case kLowShelf: {
        const double twoSqrtA = 2.0 * std::sqrt(A) * alpha;
        b0 = A * ((A + 1.0) - (A - 1.0) * cosw + twoSqrtA);
        b1 = 2.0 * A * ((A - 1.0) - (A + 1.0) * cosw);
        b2 = A * ((A + 1.0) - (A - 1.0) * cosw - twoSqrtA);
        a0 = (A + 1.0) + (A - 1.0) * cosw + twoSqrtA;
        a1 = -2.0 * ((A - 1.0) + (A + 1.0) * cosw);
        a2 = (A + 1.0) + (A - 1.0) * cosw - twoSqrtA;
        break;
    }
    case kHighShelf: {
        const double twoSqrtA = 2.0 * std::sqrt(A) * alpha;
        b0 = A * ((A + 1.0) + (A - 1.0) * cosw + twoSqrtA);
        b1 = -2.0 * A * ((A - 1.0) + (A + 1.0) * cosw);
        b2 = A * ((A + 1.0) + (A - 1.0) * cosw - twoSqrtA);
        a0 = (A + 1.0) - (A - 1.0) * cosw + twoSqrtA;
        a1 = 2.0 * ((A - 1.0) - (A + 1.0) * cosw);
        a2 = (A + 1.0) - (A - 1.0) * cosw - twoSqrtA;
        break;
    }
    default:
        return {};
    }
    if (!(std::fabs(a0) > 1e-18)) return {};
    return SOS::yes(b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0);
}

SOS makeMassbergLowpass(double f0, double q, double fs, bool resonant) {
    const double w0 = 2.0 * kPi * f0 / fs;
    const double g1 = analogLowpass(kPi, w0, q);
    if (!(g1 > 1e-9) || !(g1 < 0.999) || !(std::fabs(g1 - 1.0) > 1e-9)) return {};
    double oms = 0;
    if (resonant) {
        if (!(q > std::sqrt(0.5))) return {};
        const double gr = (2.0 * q * q) / std::sqrt(4.0 * q * q - 1.0);
        const double wr = w0 * std::sqrt(std::max(1.0 - 1.0 / (2.0 * q * q), 0.0));
        if (!(wr > 1e-18)) return {};
        const double omr = std::tan(wr / 2.0);
        const double ratio = std::max((gr * gr - g1 * g1) / (gr * gr - 1.0), 0.0);
        oms = omr * std::pow(ratio, 0.25);
    } else {
        const double inner = (1.0 - 4.0 * q * q) / (q * q * q * q) + 4.0 / g1;
        const double omm = w0 * std::sqrt(std::max((2.0 - 1.0 / (2.0 * q * q) + std::sqrt(std::max(inner, 0.0))) / 2.0, 0.0));
        const double cap = std::tan(omm / 2.0);
        const double raw = w0 * std::pow(std::max(1.0 - g1 * g1, 0.0), 0.25) / 2.0;
        oms = std::min(raw, cap);
    }
    if (!(oms > 0.0) || !std::isfinite(oms)) return {};
    const double wp = 2.0 * std::atan(oms);
    const double wz = 2.0 * std::atan(oms / std::sqrt(g1));
    const double gp = analogLowpass(wp, w0, q);
    const double gz = analogLowpass(wz, w0, q);
    const double gp2 = gp * gp;
    const double gz2 = gz * gz;
    const double g12 = g1 * g1;
    const double qpNum = g1 * (gp2 - gz2);
    const double qpDen = (g1 + gz2) * (g1 - 1.0) * (g1 - 1.0);
    const double qzNum = g12 * (gp2 - gz2);
    const double qzDen = gz2 * (g1 + gp2) * (g1 - 1.0) * (g1 - 1.0);
    if (!(qpDen > 1e-18) || !(qzDen > 1e-18) || !(qpNum > 0.0) || !(qzNum > 0.0)) return {};
    const double qp = std::sqrt(qpNum / qpDen);
    const double qz = std::sqrt(qzNum / qzDen);
    const double oms2 = oms * oms;
    const double gamma0 = oms2 + oms / qp + 1.0;
    if (!(std::fabs(gamma0) > 1e-18)) return {};
    const double b0 = (oms2 + std::sqrt(g1) * oms / qz + g1) / gamma0;
    const double b1 = 2.0 * (oms2 - g1) / gamma0;
    const double b2 = (oms2 - std::sqrt(g1) * oms / qz + g1) / gamma0;
    const double a1 = 2.0 * (oms2 - 1.0) / gamma0;
    const double a2 = (oms2 - oms / qp + 1.0) / gamma0;
    return SOS::yes(b0, b1, b2, a1, a2);
}

Poles impulseInvariantPoles(double w0, double q) {
    const double damp = 1.0 / (2.0 * q);
    const double a2 = std::exp(-2.0 * damp * w0);
    double a1;
    if (damp <= 1.0) {
        a1 = -2.0 * std::exp(-damp * w0) * std::cos(std::sqrt(std::max(1.0 - damp * damp, 0.0)) * w0);
    } else {
        a1 = -2.0 * std::exp(-damp * w0) * std::cosh(std::sqrt(damp * damp - 1.0) * w0);
    }
    if (!std::isfinite(a1) || !std::isfinite(a2)) return {};
    return Poles{a1, a2, true};
}

Phi matchedMagnitudeTerms(double w0, double a1, double a2) {
    const double phi0 = 1.0 - std::pow(std::sin(w0 / 2.0), 2.0);
    const double phi1 = std::pow(std::sin(w0 / 2.0), 2.0);
    const double phi2 = 4.0 * phi0 * phi1;
    const double A0 = std::pow(1.0 + a1 + a2, 2.0);
    const double A1 = std::pow(1.0 - a1 + a2, 2.0);
    const double A2 = -4.0 * a2;
    if (!(phi1 > 1e-18)) return {};
    return Phi{phi0, phi1, phi2, A0, A1, A2, true};
}

SOS makeMatchedLowpass(double f0, double q, double fs) {
    const double w0 = 2.0 * kPi * f0 / fs;
    const Poles poles = impulseInvariantPoles(w0, q);
    if (!poles.ok) return {};
    const Phi phi = matchedMagnitudeTerms(w0, poles.a1, poles.a2);
    if (!phi.ok) return {};
    const double sqrtB0 = 1.0 + poles.a1 + poles.a2;
    const double mag2 = phi.A0 * phi.phi0 + phi.A1 * phi.phi1 + phi.A2 * phi.phi2;
    const double b1term = (q * q * mag2 - phi.A0 * phi.phi0) / phi.phi1;
    if (!(mag2 > 0.0) || !std::isfinite(sqrtB0) || !(b1term >= -1e-18)) return {};
    const double b0 = 0.5 * (sqrtB0 + std::sqrt(std::max(b1term, 0.0)));
    const double b1 = sqrtB0 - b0;
    return SOS::yes(b0, b1, 0.0, poles.a1, poles.a2);
}

SOS makeMatchedHighpass(double f0, double q, double fs) {
    const double w0 = 2.0 * kPi * f0 / fs;
    const Poles poles = impulseInvariantPoles(w0, q);
    if (!poles.ok) return {};
    const Phi phi = matchedMagnitudeTerms(w0, poles.a1, poles.a2);
    if (!phi.ok) return {};
    const double mag2 = phi.A0 * phi.phi0 + phi.A1 * phi.phi1 + phi.A2 * phi.phi2;
    if (!(mag2 > 0.0)) return {};
    const double b0 = q * std::sqrt(mag2) / (4.0 * phi.phi1);
    return SOS::yes(b0, -2.0 * b0, b0, poles.a1, poles.a2);
}

SOS makeMatchedPeak(double f0, double q, double gainDb, double fs) {
    const double w0 = 2.0 * kPi * f0 / fs;
    const double g = fromDb(gainDb);
    const Poles poles = impulseInvariantPoles(w0, q * std::sqrt(g));
    if (!poles.ok) return {};
    const Phi phi = matchedMagnitudeTerms(w0, poles.a1, poles.a2);
    if (!phi.ok) return {};
    const double mag2 = phi.A0 * phi.phi0 + phi.A1 * phi.phi1 + phi.A2 * phi.phi2;
    const double r1 = g * g * mag2;
    const double r2 = g * g * (-phi.A0 + phi.A1 + 4.0 * (phi.phi0 - phi.phi1) * phi.A2);
    const double b0term = phi.A0;
    const double phi1sq = 4.0 * phi.phi1 * phi.phi1;
    if (!(phi1sq > 1e-18) || !(mag2 > 0.0)) return {};
    const double b2term = (r1 - r2 * phi.phi1 - b0term) / phi1sq;
    const double b1term = r2 + b0term - 4.0 * (phi.phi0 - phi.phi1) * b2term;
    if (!(b1term >= -1e-18)) return {};
    const double sqrtB0 = 1.0 + poles.a1 + poles.a2;
    if (!(sqrtB0 > 0.0)) return {};
    const double sqrtB1 = std::sqrt(std::max(b1term, 0.0));
    const double w = 0.5 * (sqrtB0 + sqrtB1);
    const double rad = w * w + b2term;
    if (!(rad >= -1e-18) || !(std::fabs(w) > 1e-18)) return {};
    const double b0 = 0.5 * (w + std::sqrt(std::max(rad, 0.0)));
    if (!(std::fabs(b0) > 1e-18)) return {};
    const double b1 = 0.5 * (sqrtB0 - sqrtB1);
    const double b2 = -b2term / (4.0 * b0);
    return SOS::yes(b0, b1, b2, poles.a1, poles.a2);
}

SOS orfanidis(double w0, double dw, double g0, double g1, double g, double gb) {
    const double g02 = g0 * g0;
    const double g12 = g1 * g1;
    const double g2 = g * g;
    const double gb2 = gb * gb;
    const bool boost = g2 > g02;
    const bool ordered = boost
                             ? (g02 < g12 && g12 < gb2 && gb2 < g2)
                             : (g02 > g12 && g12 > gb2 && gb2 > g2);
    if (!ordered || !(dw > 0.0) || !(dw < kPi) || !(std::fabs(g2 - g02) > 1e-18) || !(std::fabs(g2 - gb2) > 1e-18)) return {};
    const double omega0 = std::tan(w0 / 2.0);
    const double radicand = ((gb2 - g02) / (gb2 - g12)) * ((g2 - g12) / (g2 - g02));
    if (!(radicand > 0.0)) return {};
    const double dOmega = (1.0 + std::sqrt(radicand) * omega0 * omega0) * std::tan(dw / 2.0);
    const double w2 = std::sqrt(std::fabs((g2 - g12) / (g2 - g02))) * omega0 * omega0;
    const double c = dOmega * dOmega * std::fabs(gb2 - g12) -
                     2.0 * w2 * (std::fabs(gb2 - g0 * g1) - std::sqrt(std::fabs((gb2 - g02) * (gb2 - g12))));
    const double d = 2.0 * w2 * (std::fabs(g2 - g0 * g1) - std::sqrt(std::fabs((g2 - g02) * (g2 - g12))));
    const double aDen = std::fabs(g2 - gb2);
    if (!(aDen > 1e-18) || !((c + d) / aDen >= 0.0) || !((g2 * c + gb2 * d) / aDen >= 0.0)) return {};
    const double a = std::sqrt((c + d) / aDen);
    const double b = std::sqrt((g2 * c + gb2 * d) / aDen);
    const double den = 1.0 + w2 + a;
    if (!(std::fabs(den) > 1e-18)) return {};
    return SOS::yes(
        (g1 + g0 * w2 + b) / den,
        -2.0 * (g1 - g0 * w2) / den,
        (g1 + g0 * w2 - b) / den,
        -2.0 * (1.0 - w2) / den,
        (1.0 + w2 - a) / den);
}
