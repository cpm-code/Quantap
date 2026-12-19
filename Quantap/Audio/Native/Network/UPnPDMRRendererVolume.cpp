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

void applyVolume(uint8_t* data, size_t len, int bytesPerSample, int32_t volume, int32_t muted) {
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
    const int32_t lo = bytesPerSample == 2   ? quantap::pcm::kInt16Min
                       : bytesPerSample == 3 ? quantap::pcm::kInt24Min
                                             : INT32_MIN;
    const int32_t hi = bytesPerSample == 2   ? quantap::pcm::kInt16Max
                       : bytesPerSample == 3 ? quantap::pcm::kInt24Max
                                             : INT32_MAX;
    for (size_t off = 0; off + static_cast<size_t>(bytesPerSample) <= len;
         off += static_cast<size_t>(bytesPerSample)) {
        const int32_t word = quantap::pcm::loadNative(data + off, bytesPerSample);
        const double scaled = std::llround(static_cast<double>(word) * gain);
        const int32_t next = static_cast<int32_t>(std::clamp(scaled, static_cast<double>(lo), static_cast<double>(hi)));
        quantap::pcm::storeBytes(data + off, next, bytesPerSample);
    }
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
    owned->assign(src, src + len);
    if (bigEndianBps != 0) {
        if (bigEndianBps == 2) {
            for (size_t off = 0; off + 1 < len; off += 2) {
                std::swap((*owned)[off], (*owned)[off + 1]);
            }
        } else if (bigEndianBps == 3) {
            for (size_t off = 0; off + 2 < len; off += 3) {
                std::swap((*owned)[off], (*owned)[off + 2]);
            }
        } else if (bigEndianBps == 4) {
            for (size_t off = 0; off + 3 < len; off += 4) {
                std::swap((*owned)[off], (*owned)[off + 3]);
                std::swap((*owned)[off + 1], (*owned)[off + 2]);
            }
        }
    }
    const int bps = bigEndianBps != 0 ? bigEndianBps : pcmBytesPerSample(bits, bytesPerFrame, channels);
    applyVolume(owned->data(), owned->size(), bps, volume, muted);
    *outPtr = owned->data();
}

} // namespace quantap_dmr
