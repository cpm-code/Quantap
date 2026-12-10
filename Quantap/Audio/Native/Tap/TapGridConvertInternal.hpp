#pragma once

#include "TapGridConvert.hpp"
#include "AudioDeadlineShared.h"
#include "QuantapPCMWord.hpp"
#include "QuantapAtomic.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

enum PathGrid { kLat16 = 0,
                kLat24 = 1,
                kLatOff = 2 };

enum GridBlock : int { kBlock16 = 0,
                       kBlock24 = 1,
                       kBlock32 = 2,
                       kBlockOff = 3 };

inline void writeWord(int32_t word, int bytes, uint8_t* p) {
    quantap::pcm::storeBytes(p, word, bytes < 2 ? 2 : bytes);
}

int gridBlockBits(int block);
int gridJoin(int a, int b);
int gridOfValue(double x, bool allowInt32);
int classifyBlockFloat(const float* src, int stride, int count);
int classifyBlockStereo(
    const float* left,
    int leftStride,
    const float* right,
    int rightStride,
    int frames);

PathGrid classifyFloat(const float* src, int stride, int count);
PathGrid classifyStereo(
    const float* left,
    int leftStride,
    const float* right,
    int rightStride,
    int frames);

int32_t gridPackWord(
    double x,
    int block,
    int pipeBytes,
    uint32_t* ditherState,
    double* prevL,
    double* prevR,
    int channel);

void zipInt16(const int16_t* left, const int16_t* right, int frames, uint8_t* out) QUANTAP_RT;
void pack16in24(const int16_t* left, const int16_t* right, int frames, uint8_t* out) QUANTAP_RT;
void pack16in32(const int16_t* left, const int16_t* right, int frames, uint8_t* out) QUANTAP_RT;
void packInt24(const int32_t* left, const int32_t* right, int frames, bool mono, uint8_t* out) QUANTAP_RT;

int tapSourceBits(const QuantapTapSourceFormat* format);

/// Exact int16/int24/int32 TAP → pipe (no dither). True when handled.

/// Exact int24 TAP → pipe 24/32 (copy / <<8). No dither. False if outBPS < 3.
bool tryPackInt24Exact(
    const QuantapTapSourceFormat& f,
    const void* left,
    const void* right,
    const void* interleaved,
    int frames,
    int outBPS,
    int outChannels,
    uint8_t* out,
    QuantapDACFillPeaks* peaksOut) QUANTAP_RT;

bool tryPackIntegerExact(
    const QuantapTapSourceFormat& f,
    const void* left,
    const void* right,
    const void* interleaved,
    int frames,
    int outBPS,
    int outChannels,
    uint8_t* out,
    QuantapDACFillPeaks* peaksOut) QUANTAP_RT;
