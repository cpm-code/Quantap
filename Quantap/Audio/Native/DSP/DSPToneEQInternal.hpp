#pragma once

#include "DSPToneEQ.h"
#include "QuantapDbLin.hpp"
#include "AudioDeadlineShared.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

extern "C" void quantap_dsp_make_minimum_phase(double* taps, long count);

inline constexpr double kPi = 3.14159265358979323846264338327950288;
inline constexpr double kGainEps = 0.05;
/// GraphicEQ FIR length at 44.1 / 48 kHz. Higher Source rates double it per
/// 48 kHz octave so bin spacing stays about 21–23 Hz.
inline constexpr int kGraphicTaps = 2048;
/// 705.6 / 768 kHz length; also the cap for any rate above.
inline constexpr int kGraphicMaxTaps = 32768;
inline constexpr double kGraphicReferenceHz = kPCMRate48000;

enum ToneKind {
    kPeak = 0,
    kLowShelf = 1,
    kHighShelf = 2,
    kLowCut = 3,
    kHighCut = 4,
    kNotch = 5,
    kBandPass = 6,
    kBandStop = 7
};

struct SOS {
    double b0 = 0, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    bool ok = false;
    static SOS yes(double b0, double b1, double b2, double a1, double a2) {
        SOS s;
        s.b0 = b0;
        s.b1 = b1;
        s.b2 = b2;
        s.a1 = a1;
        s.a2 = a2;
        s.ok = true;
        return s;
    }
};

struct Poles {
    double a1, a2;
    bool ok;
};

struct Phi {
    double phi0, phi1, phi2, A0, A1, A2;
    bool ok;
};

struct AnalogCtx {
    int kind;
    double w0;
    double q;
    double gain;
};

struct ToneInterp {
    std::vector<double> hz;
    std::vector<double> db;
    std::vector<double> logHz;
    bool ascending = true;

    ToneInterp(const double* nodeHz, const double* nodeDb, int count);
    int segmentEnd(double query) const;
    double dbAt(double query) const;
};

inline double maxOf(double a, double b) { return b > a ? b : a; }
inline double minOf(double a, double b) { return b < a ? b : a; }
inline double fromDb(double db) { return quantap::dbToLin(db); }
inline bool usesGain(int kind) {
    return kind == kPeak || kind == kLowShelf || kind == kHighShelf;
}
inline bool shapes(int kind, int enabled, double gainDb) {
    if (!enabled) return false;
    if (usesGain(kind)) return std::fabs(gainDb) >= kGainEps;
    return true;
}

double sosMagnitude(const SOS& sos, double frequency, double sampleRate);
double analogLowpass(double omega, double omega0, double q);
double analogHighpass(double omega, double omega0, double q);
double analogPeak(double omega, double omega0, double q, double gainLinear);
double analogLowShelf(double omega, double omega0, double q, double gainLinear);
double analogHighShelf(double omega, double omega0, double q, double gainLinear);
SOS stableOf(const SOS& sos);
double analogFitError(const SOS& sos, double (*analog)(double, void*), void* ctx, double fs, double f0);
double nyquistErrorDb(const SOS& sos, double analogNy, double fs);
SOS bestAnalog(double (*analog)(double, void*), void* ctx, double fs, double f0, const SOS* cands, int n);
SOS makeCookbook(int kind, double f0, double q, double gainDb, double fs);
SOS makeMassbergLowpass(double f0, double q, double fs, bool resonant);
Poles impulseInvariantPoles(double w0, double q);
Phi matchedMagnitudeTerms(double w0, double a1, double a2);
SOS makeMatchedLowpass(double f0, double q, double fs);
SOS makeMatchedHighpass(double f0, double q, double fs);
SOS makeMatchedPeak(double f0, double q, double gainDb, double fs);
SOS orfanidis(double w0, double dw, double g0, double g1, double g, double gb);
SOS makeOrfanidisPeak(double f0, double q, double gainDb, double fs);
SOS makeOrfanidisShelf(int kind, double f0, double q, double gainDb, double fs, int matchPlateau);
SOS shelfFromHighpass(int kind, double f0, double q, double gainLinear, double fs);
double analogDispatch(double omega, void* ctx);
int graphicTapsForRate(double sampleRate);
void unitImpulse(double* ir, int taps);
