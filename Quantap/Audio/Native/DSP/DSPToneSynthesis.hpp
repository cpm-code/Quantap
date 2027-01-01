#pragma once

#include "DSPBlock.h"
#include "DSPToneCurveBridge.h"

#include <cstdint>
#include <string>
#include <vector>

namespace quantap::dsp {

struct OwnedToneSpec {
    int32_t on = 0;
    double trimDb = 0.0;
    int32_t linearPhase = 1;
    std::vector<QuantapDSPToneBand> bands;
    std::vector<QuantapDSPToneGraphicNode> nodes;
    int32_t hasConvolution = 0;
    double irSampleRate = 0.0;
    std::vector<double> irLeft;
    std::vector<double> irRight;
    double tiltDb = 0.0;
    double bassDb = 0.0;
    double trebleDb = 0.0;
};

struct SynthesizedToneBlob {
    std::vector<double> sos;
    std::vector<double> ir;
    std::vector<double> irR;
    std::string kind = "bypass";
    double trimGain = 1.0;
    int32_t bypass = 1;

    QuantapToneBlob blob() const {
        QuantapToneBlob b{};
        b.sos = sos.empty() ? nullptr : sos.data();
        b.nSections = static_cast<int>(sos.size() / 5);
        b.ir = ir.empty() ? nullptr : ir.data();
        b.nTaps = static_cast<int>(ir.size());
        b.trimGain = trimGain;
        b.bypass = bypass;
        b.kind = kind.c_str();
        b.irR = (irR.size() == ir.size() && !irR.empty()) ? irR.data() : nullptr;
        return b;
    }
};

OwnedToneSpec copyToneSpec(const QuantapToneSpec& spec);
OwnedToneSpec applyPreGainToSpec(const OwnedToneSpec& base, double preGainDb);
bool sameToneSpec(const OwnedToneSpec& a, const OwnedToneSpec& b);
SynthesizedToneBlob synthesizeToneBlob(const OwnedToneSpec& spec, double sampleRate);

} // namespace quantap::dsp
