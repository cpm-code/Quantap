#pragma once

#include <arm_neon.h>
#include <cstdint>
#include <cstring>

// 32-bit WAV containers down to 24 or 16, four samples at a time.
// Same bytes as the one-sample extract. High or low alignment is one
// choice for the whole buffer, made by the caller.
namespace file_decode_pack {

inline void storeOne(const uint8_t* s, int packedBytes, int high, uint8_t* d) {
    if (packedBytes == 3) {
        if (high != 0) {
            d[0] = s[1];
            d[1] = s[2];
            d[2] = s[3];
        } else {
            d[0] = s[0];
            d[1] = s[1];
            d[2] = s[2];
        }
        return;
    }
    if (high != 0) {
        d[0] = s[2];
        d[1] = s[3];
    } else {
        d[0] = s[0];
        d[1] = s[1];
    }
}

inline void indexFor(int packedBytes, int high, uint8_t idx[16]) {
    if (packedBytes == 3 && high != 0) {
        const uint8_t row[16] = {
            1, 2, 3, 5, 6, 7, 9, 10, 11, 13, 14, 15, 0xFF, 0xFF, 0xFF, 0xFF};
        std::memcpy(idx, row, 16);
        return;
    }
    if (packedBytes == 3) {
        const uint8_t row[16] = {
            0, 1, 2, 4, 5, 6, 8, 9, 10, 12, 13, 14, 0xFF, 0xFF, 0xFF, 0xFF};
        std::memcpy(idx, row, 16);
        return;
    }
    if (high != 0) {
        const uint8_t row[16] = {
            2, 3, 6, 7, 10, 11, 14, 15, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
        std::memcpy(idx, row, 16);
        return;
    }
    const uint8_t row[16] = {
        0, 1, 4, 5, 8, 9, 12, 13, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    std::memcpy(idx, row, 16);
}

inline void packContainer32(
    const uint8_t* pcm, int samples, int packedBytes, int high, uint8_t* out) {
    if (pcm == nullptr || out == nullptr || samples <= 0) return;
    if (packedBytes != 2 && packedBytes != 3) return;
    const int aligned = high != 0 ? 1 : 0;
    alignas(16) uint8_t idx[16];
    indexFor(packedBytes, aligned, idx);
    const uint8x16_t table = vld1q_u8(idx);
    const size_t stride = static_cast<size_t>(packedBytes);
    const size_t group = stride * 4u;
    size_t i = 0;
    const size_t total = static_cast<size_t>(samples);
    const size_t n4 = total & ~size_t{3};
    for (; i < n4; i += 4) {
        const uint8x16_t words = vld1q_u8(pcm + i * 4u);
        const uint8x16_t packed = vqtbl1q_u8(words, table);
        alignas(16) uint8_t tmp[16];
        vst1q_u8(tmp, packed);
        std::memcpy(out + i * stride, tmp, group);
    }
    for (; i < total; ++i)
        storeOne(pcm + i * 4u, packedBytes, aligned, out + i * stride);
}

} // namespace file_decode_pack
