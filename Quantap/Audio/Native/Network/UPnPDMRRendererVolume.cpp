#include "UPnPDMRRendererInternal.hpp"
#include "QuantapPCMWord.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace quantap_dmr {

int pcmBytesPerSample(int bits, int bytesPerFrame, int channels) {
    if (bits == 16) {
        return 2;
    }
    if (bits == 24) {
        return 3;
    }
    if (bits == 32) {
        return 4;
    }
    if (channels > 0 && bytesPerFrame > 0 && bytesPerFrame % channels == 0) {
        const int bps = bytesPerFrame / channels;
        if (bps >= 2 && bps <= 4) {
            return bps;
        }
    }
    return 0;
}

void applyVolume(
    uint8_t* data,
    size_t len,
    int bytesPerSample,
    int channels,
    int32_t volume,
    int32_t muted,
    quantap::HPTPDF* dither) {
    if (data == nullptr || len == 0 || bytesPerSample < 2 || bytesPerSample > 4) {
        return;
    }
    if (muted != 0 || volume <= 0) {
        std::memset(data, 0, len);
        return;
    }
    if (volume >= 100) {
        return;
    }
    const double gain = static_cast<double>(volume) / 100.0;
    quantap::pcm::scalePackedPCMDithered(data, len, bytesPerSample, channels, gain, dither);
}

void applyVolume(uint8_t* data, size_t len, int bytesPerSample, int32_t volume, int32_t muted) {
    applyVolume(data, len, bytesPerSample, 2, volume, muted, nullptr);
}

void preparePCMEmit(
    const uint8_t* src,
    size_t len,
    int bigEndianBps,
    int bits,
    int bytesPerFrame,
    int channels,
    int32_t volume,
    int32_t muted,
    quantap::HPTPDF* dither,
    std::vector<uint8_t>* owned,
    const uint8_t** outPtr) {
    if (outPtr == nullptr) {
        return;
    }
    *outPtr = src;
    if (src == nullptr || len == 0 || owned == nullptr) {
        return;
    }
    const int unity = muted == 0 && volume >= 100;
    if (bigEndianBps == 0 && unity) {
        return;
    }
    owned->resize(len);
    std::memcpy(owned->data(), src, len);
    if (bigEndianBps != 0) {
        quantap::pcm::swapSampleEndianness(owned->data(), len, bigEndianBps);
    }
    const int bps = bigEndianBps != 0 ? bigEndianBps : pcmBytesPerSample(bits, bytesPerFrame, channels);
    applyVolume(owned->data(), owned->size(), bps, channels, volume, muted, dither);
    *outPtr = owned->data();
}

} // namespace quantap_dmr
