#include "NativeTestAssert.hpp"
#include "FileDecodeEncodeBridge.h"
#include "QuantapPCMWord.hpp"

#include <CoreAudio/AudioHardware.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>
#include <vector>

namespace {

using quantap::pcm::storeFourCC;
using quantap::pcm::storeU16;
using quantap::pcm::storeU32;

std::vector<uint8_t> makeWAV(
    int rate,
    int depth,
    const std::vector<uint8_t>& pcm,
    int fmtSize = 16,
    int audioFormat = 1,
    int channels = 2) {
    const int dataSize = static_cast<int>(pcm.size());
    const int bpf = channels * ((depth + 7) / 8);
    std::vector<uint8_t> d(12 + 8 + fmtSize + 8 + dataSize, 0);
    storeFourCC(d.data() + 0, "RIFF");
    storeU32(d.data() + 4, static_cast<uint32_t>(36 + dataSize));
    storeFourCC(d.data() + 8, "WAVE");
    storeFourCC(d.data() + 12, "fmt ");
    storeU32(d.data() + 16, static_cast<uint32_t>(fmtSize));
    storeU16(d.data() + 20, static_cast<uint16_t>(audioFormat));
    storeU16(d.data() + 22, static_cast<uint16_t>(channels));
    storeU32(d.data() + 24, static_cast<uint32_t>(rate));
    storeU32(d.data() + 28, static_cast<uint32_t>(rate * bpf));
    storeU16(d.data() + 32, static_cast<uint16_t>(bpf));
    storeU16(d.data() + 34, static_cast<uint16_t>(depth));
    const int dataOff = 20 + fmtSize;
    storeFourCC(d.data() + dataOff, "data");
    storeU32(d.data() + dataOff + 4, static_cast<uint32_t>(dataSize));
    if (dataSize > 0) {
        std::memcpy(d.data() + dataOff + 8, pcm.data(), pcm.size());
    }
    return d;
}

void testParseRejects() {
    QuantapBitExactWAVFmt fmt{};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_bitexact_wav_parse(nullptr, 0, &fmt), quantapBitExactWAVNotWAV);

    std::vector<uint8_t> tiny(12, 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_bitexact_wav_parse(tiny.data(), 12, &fmt), quantapBitExactWAVNotWAV);

    auto avi = makeWAV(kPCMIntRate44100, 16, {0, 0, 0, 0});
    storeFourCC(avi.data() + 8, "AVI ");
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_bitexact_wav_parse(avi.data(), static_cast<int>(avi.size()), &fmt),
        quantapBitExactWAVNotWAV);

    auto mono = makeWAV(kPCMIntRate44100, 16, {0, 0}, 16, 1, 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_bitexact_wav_parse(mono.data(), static_cast<int>(mono.size()), &fmt),
        quantapBitExactWAVNotStereo);
    QUANTAP_NATIVE_EXPECT_EQ(fmt.detail, 1);

    auto floatWAV = makeWAV(kPCMIntRate44100, 32, std::vector<uint8_t>(8, 0), 16, 3, 2);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_bitexact_wav_parse(
            floatWAV.data(), static_cast<int>(floatWAV.size()), &fmt),
        quantapBitExactWAVNotIntegerPCM);

    auto depth32 = makeWAV(kPCMIntRate44100, 32, std::vector<uint8_t>(8, 0));
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_bitexact_wav_parse(
            depth32.data(), static_cast<int>(depth32.size()), &fmt),
        quantapBitExactWAVUnsupportedDepth);
    QUANTAP_NATIVE_EXPECT_EQ(fmt.detail, 32);

    auto empty = makeWAV(kPCMIntRate44100, 16, {});
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_bitexact_wav_parse(empty.data(), static_cast<int>(empty.size()), &fmt),
        quantapBitExactWAVEmpty);
}

void testParseOkAndEncode() {
    std::vector<uint8_t> pcm = {0x01, 0x02, 0x03, 0x04};
    auto wav = makeWAV(kPCMIntRate48000, 16, pcm);
    QuantapBitExactWAVFmt fmt{};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_bitexact_wav_parse(wav.data(), static_cast<int>(wav.size()), &fmt),
        quantapBitExactWAVOk);
    QUANTAP_NATIVE_EXPECT_EQ(fmt.channels, 2);
    QUANTAP_NATIVE_EXPECT_EQ(fmt.validBits, 16);
    QUANTAP_NATIVE_EXPECT_EQ(fmt.dataByteCount, 4);
    QUANTAP_NATIVE_EXPECT_DBL9(fmt.sampleRate, kPCMRate48000);

    uint8_t header[44];
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_bitexact_wav_encode_header(header, 44, 2, kPCMIntRate48000, 4, 16, 4), 44);
    QUANTAP_NATIVE_EXPECT_EQ(header[0], static_cast<uint8_t>('R'));
    // data size at offset 40
    QUANTAP_NATIVE_EXPECT_EQ(header[40], 4);
    QUANTAP_NATIVE_EXPECT_EQ(header[41], 0);
    // riff size = 36 + 4 = 40
    QUANTAP_NATIVE_EXPECT_EQ(header[4], 40);
}

void testPackHighAligned() {
    // 16-in-32 high-aligned: LSBytes zero, payload in bytes 2..3
    std::vector<uint8_t> high(8, 0);
    high[2] = 0xAB;
    high[3] = 0xCD;
    high[6] = 0x12;
    high[7] = 0x34;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_bitexact_wav_is_high_aligned(high.data(), 2, 4), 1);

    std::vector<uint8_t> out(4, 0);
    int outCount = 0;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_bitexact_wav_pack_integer_pcm(
            high.data(), 8, 2, 4, 16, out.data(), 4, &outCount),
        quantapBitExactWAVOk);
    QUANTAP_NATIVE_EXPECT_EQ(outCount, 4);
    QUANTAP_NATIVE_EXPECT_EQ(out[0], 0xAB);
    QUANTAP_NATIVE_EXPECT_EQ(out[1], 0xCD);
    QUANTAP_NATIVE_EXPECT_EQ(out[2], 0x12);
    QUANTAP_NATIVE_EXPECT_EQ(out[3], 0x34);

    // Already packed: pass-through
    std::vector<uint8_t> packed = {0x11, 0x22, 0x33, 0x44};
    outCount = 0;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_bitexact_wav_pack_integer_pcm(
            packed.data(), 4, 2, 2, 16, out.data(), 4, &outCount),
        quantapBitExactWAVOk);
    QUANTAP_NATIVE_EXPECT_EQ(outCount, 4);

    // 3-byte container with 16-bit valid → unsupportedDepth (Swift: container*8).
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_bitexact_wav_pack_integer_pcm(
            packed.data(), 4, 2, 3, 16, out.data(), 4, &outCount),
        quantapBitExactWAVUnsupportedDepth);
}

void testPatternDecide() {
    QuantapBitExactPatternDecide d{};
    quantap_bitexact_pattern_decide(32, kPCMRate44100, 2.0, 8.0, &d);
    QUANTAP_NATIVE_EXPECT_EQ(d.depthBits, 24);
    QUANTAP_NATIVE_EXPECT_DBL9(d.sampleRate, kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_DBL9(d.seconds, 2.0);
    QUANTAP_NATIVE_EXPECT_EQ(d.frames, 88200);

    quantap_bitexact_pattern_decide(16, kPCMRate48000, -1.0, 8.0, &d);
    QUANTAP_NATIVE_EXPECT_EQ(d.depthBits, 16);
    QUANTAP_NATIVE_EXPECT_DBL9(d.seconds, 8.0);
    QUANTAP_NATIVE_EXPECT_EQ(d.frames, 384000);

    quantap_bitexact_pattern_decide(24, kPCMRate44100, 100.0, 8.0, &d);
    QUANTAP_NATIVE_EXPECT_DBL9(d.seconds, 30.0);
}

void testFileIORejects() {
    int64_t n = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_bitexact_file_load(nullptr, nullptr, 0, &n), -1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_bitexact_file_load("", nullptr, 0, &n), -1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_bitexact_file_load("/no/such/quantap/peel6", nullptr, 0, &n), -1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_bitexact_file_load("/etc/hosts", nullptr, 0, nullptr), -1);
    uint8_t buf[4] = {};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_bitexact_file_load("/tmp", buf, 4, &n), -1);
}

void testFileIORoundTrip() {
    char path[] = "/tmp/quantap-bitexact-peel6-XXXXXX";
    const int fd = mkstemp(path);
    QUANTAP_NATIVE_EXPECT(fd >= 0);
    if (fd < 0) {
        return;
    }
    const uint8_t payload[] = {1, 2, 3, 4, 5, 6, 7};
    QUANTAP_NATIVE_EXPECT_EQ(write(fd, payload, sizeof(payload)), static_cast<ssize_t>(sizeof(payload)));
    close(fd);

    int64_t n = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_bitexact_file_load(path, nullptr, 0, &n), 0);
    QUANTAP_NATIVE_EXPECT_EQ(n, static_cast<int64_t>(sizeof(payload)));
    uint8_t out[16] = {};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_bitexact_file_load(path, out, 16, &n), 0);
    QUANTAP_NATIVE_EXPECT_EQ(n, static_cast<int64_t>(sizeof(payload)));
    QUANTAP_NATIVE_EXPECT(std::memcmp(out, payload, sizeof(payload)) == 0);
    unlink(path);
}

void testAudioConverterNullRejects() {
    const OSStatus illegal =
        static_cast<OSStatus>(kAudioHardwareIllegalOperationError);
    AudioConverterRef conv = nullptr;
    int32_t packed = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_converter_new_integer_to_float(kPCMRate44100, 2, 16, nullptr, &packed), illegal);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_converter_new_integer_to_float(kPCMRate44100, 2, 16, &conv, nullptr), illegal);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_converter_new_integer_to_float(0, 2, 16, &conv, &packed), illegal);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_converter_dispose(nullptr), illegal);
    float outF = 0;
    int16_t inS = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_converter_convert_pcm(nullptr, 1, &inS, 2, 1, &outF, 1), illegal);
}

void testAudioConverterNewDispose16() {
    AudioConverterRef conv = nullptr;
    int32_t packed = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_converter_new_integer_to_float(kPCMRate44100, 2, 16, &conv, &packed), noErr);
    QUANTAP_NATIVE_EXPECT(conv != nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(packed, 1);
    // Silence → float via combined convert.
    const int16_t stereo[4] = {0, 0, 0, 0};
    float out[4] = {1, 1, 1, 1};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_converter_convert_pcm(conv, 2, stereo, sizeof(stereo), 2, out, 4), noErr);
    QUANTAP_NATIVE_EXPECT(std::fabs(out[0]) < 1e-6f);
    QUANTAP_NATIVE_EXPECT(std::fabs(out[1]) < 1e-6f);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_converter_dispose(conv), noErr);
}

void testConvertPackedToPlanarNullRejects() {
    const OSStatus illegal =
        static_cast<OSStatus>(kAudioHardwareIllegalOperationError);
    float left = 0;
    float right = 0;
    float scratch[2] = {};
    int16_t src[2] = {};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_audio_converter_convert_packed_to_planar(
            nullptr, 1, 16, 2, src, 1, &left, &right, scratch, 2, nullptr, 0),
        illegal);
}

void testConvertPackedToPlanar16() {
    AudioConverterRef conv = nullptr;
    int32_t packed = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_converter_new_integer_to_float(kPCMRate44100, 2, 16, &conv, &packed), noErr);
    QUANTAP_NATIVE_EXPECT(conv != nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(packed, 1);

    const int16_t stereo[4] = {0, 0, 16384, -16384}; // 0.5 / -0.5 approx
    float left[2] = {};
    float right[2] = {};
    float scratch[4] = {};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_audio_converter_convert_packed_to_planar(
            conv,
            1,
            16,
            2,
            stereo,
            2,
            left,
            right,
            scratch,
            4,
            nullptr,
            0),
        noErr);
    QUANTAP_NATIVE_EXPECT(std::fabs(left[0]) < 1e-5f);
    QUANTAP_NATIVE_EXPECT(std::fabs(right[0]) < 1e-5f);
    QUANTAP_NATIVE_EXPECT(std::fabs(left[1] - 0.5f) < 1e-3f);
    QUANTAP_NATIVE_EXPECT(std::fabs(right[1] + 0.5f) < 1e-3f);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_converter_dispose(conv), noErr);
}

void testParseOverflowAndPackNegativeCountRejects() {
    // WAV chunk with INT32_MAX size (0x7FFFFFFF) must not overflow cursor + size.
    const uint8_t badWAV[20] = {
        'R', 'I', 'F', 'F', 12, 0, 0, 0, 'W', 'A', 'V', 'E',
        'f', 'm', 't', ' ', 0xFF, 0xFF, 0xFF, 0x7F};
    QuantapBitExactWAVFmt parsed{};
    QUANTAP_NATIVE_EXPECT(quantap_bitexact_wav_parse(badWAV, sizeof(badWAV), &parsed) != quantapBitExactWAVOk);

    const uint8_t pcm[4] = {};
    uint8_t out[8] = {};
    int32_t outCount = 123;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_bitexact_wav_pack_integer_pcm(pcm, -4, 2, 2, 16, out, sizeof(out), &outCount),
        quantapBitExactWAVEmpty);
    QUANTAP_NATIVE_EXPECT_EQ(outCount, 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_bitexact_wav_pack_integer_pcm(pcm, 4, 2, 2, 16, out, sizeof(out), nullptr),
        quantapBitExactWAVEmpty);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(FileDecodeEncodeBridgePolicyTests) {
    testParseRejects();
    testParseOkAndEncode();
    testPackHighAligned();
    testPatternDecide();
    testFileIORejects();
    testFileIORoundTrip();
    testAudioConverterNullRejects();
    testAudioConverterNewDispose16();
    testConvertPackedToPlanarNullRejects();
    testConvertPackedToPlanar16();
    testParseOverflowAndPackNegativeCountRejects();
}
