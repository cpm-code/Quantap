#pragma once

#include "LivePipelineDoor.h"

struct QuantapDSPLiveGraph {
    QuantapDSPBlock* block = nullptr;
    QuantapInterpolator* upL = nullptr;
    QuantapInterpolator* upR = nullptr;
    QuantapDSPQuantizerState* quantizer = nullptr;
    QuantapDSPTruePeakLimiterState* limiter = nullptr;
    QuantapToneEQ* tone = nullptr;
    QuantapLivePipelineKernelSnap snap{};
    double sampleRate = 0;
    double limitCeilingDb = 0;
    int truePeak = 0;
    int ditherMode = 0;
    int outputBits = 24;
    int solo = 0;
    int peakIndex = 0;
};
