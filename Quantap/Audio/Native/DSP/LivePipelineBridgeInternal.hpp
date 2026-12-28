#pragma once

#include "LivePipelineBridge.h"

#include <atomic>

struct QuantapDSPLiveGraph {
    QuantapDSPBlock* block = nullptr;
    QuantapInterpolator* upL = nullptr;
    QuantapInterpolator* upR = nullptr;
    QuantapDSPQuantizerState* quantizer = nullptr;
    QuantapDSPTruePeakLimiterState* limiter = nullptr;
    QuantapToneEQ* tone = nullptr;
    QuantapLivePipelineKernelSnap snap{};
    std::atomic<double> sampleRate{0};
    std::atomic<double> limitCeilingDb{0};
    int truePeak = 0;
    std::atomic<int> ditherMode{0};
    std::atomic<int> outputBits{24};
    std::atomic<int> solo{0};
    int peakIndex = 0;
};
