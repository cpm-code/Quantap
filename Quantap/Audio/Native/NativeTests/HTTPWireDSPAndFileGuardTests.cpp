#include "AudioDecoder.hpp"
#include "AudioDecoderPCM.hpp"
#include "DSPToneCurveBridge.h"
#include "DSPToneEQ.h"
#include "FilePlaybackFeeder.hpp"
#include "HTTPServeBridge.h"
#include "HTTPWireInternal.hpp"
#include "HTTPWireRead.hpp"
#include "LockFreePCMRingBuffer.hpp"
#include "NativeTestAssert.hpp"

#include <dispatch/dispatch.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <limits>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace {

using quantap::file::AudioDecoder;
using quantap::file::AudioDecoderBackend;
using quantap::file::AudioDecoderRegistry;
using quantap::file::AudioFileInfo;
using quantap::file::AudioFileMetadata;
using quantap::file::FileFeederStatus;
using quantap::file::FileFeederTarget;
using quantap::file::FilePlaybackFeeder;

void testHTTPWireMonotonicConnIDIgnoresStaleDeadline() {
    dispatch_queue_t q = dispatch_queue_create("com.quantap.test.audit3", DISPATCH_QUEUE_SERIAL);
    auto* srv = quantap::httpWire::server::serverCreate(q);
    QUANTAP_NATIVE_EXPECT(srv != nullptr);

    struct RejectLog {
        int count = 0;
        int32_t lastReason = -1;
    } log;
    quantap::httpWire::server::serverSetRejectCallbackForTesting(
        srv,
        [](int32_t reason, void* ctx) {
            auto* l = static_cast<RejectLog*>(ctx);
            l->count += 1;
            l->lastReason = reason;
        },
        &log);

    int fds[2]{-1, -1};
    QUANTAP_NATIVE_EXPECT_EQ(socketpair(AF_UNIX, SOCK_STREAM, 0, fds), 0);
    close(fds[1]);
    auto* conn = quantap::httpWire::connectionFromAccepted(fds[0], q);
    QUANTAP_NATIVE_EXPECT(conn != nullptr);

    const uint64_t id1 = quantap::httpWire::server::testRegisterPending(srv, conn);
    QUANTAP_NATIVE_EXPECT(id1 > 0);
    quantap::httpWire::server::testFireDeadline(srv, id1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::httpWire::server::testPendingCount(srv), static_cast<size_t>(0));
    QUANTAP_NATIVE_EXPECT_EQ(log.count, 1);

    // Re-register the exact same Connection* pointer; monotonic connID must differ.
    const uint64_t id2 = quantap::httpWire::server::testRegisterPending(srv, conn);
    QUANTAP_NATIVE_EXPECT(id2 > id1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::httpWire::server::testPendingCount(srv), static_cast<size_t>(1));

    // Stale deadline for id1 must not evict id2 or emit another reject.
    quantap::httpWire::server::testFireDeadline(srv, id1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::httpWire::server::testPendingCount(srv), static_cast<size_t>(1));
    QUANTAP_NATIVE_EXPECT_EQ(log.count, 1);

    quantap::httpWire::server::testFireDeadline(srv, id2);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::httpWire::server::testPendingCount(srv), static_cast<size_t>(0));
    QUANTAP_NATIVE_EXPECT_EQ(log.count, 2);
    QUANTAP_NATIVE_EXPECT_EQ(log.lastReason, static_cast<int32_t>(quantap::httpWire::read::RejectReason::kDeadline));

    conn->release();
    quantap::httpWire::server::serverDestroy(srv);
    dispatch_release(q);
}

void testHTTPWireRejectsEmbeddedNulAndControls() {
    auto checkReject = [](const char* raw, size_t len) {
        quantap::httpWire::read::Cursor cursor{};
        quantap::httpWire::read::cursorInit(&cursor);
        const auto v = quantap::httpWire::read::verdict(
            reinterpret_cast<const uint8_t*>(raw), static_cast<int32_t>(len), &cursor);
        QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(v.mKind), static_cast<int>(quantap::httpWire::read::VerdictKind::kReject));
        QUANTAP_NATIVE_EXPECT_EQ(
            static_cast<int>(v.mReject), static_cast<int>(quantap::httpWire::read::RejectReason::kMalformedHead));
    };

    const char targetNul[] = "GET /stream\0evil HTTP/1.1\r\nHost: x\r\n\r\n";
    checkReject(targetNul, sizeof(targetNul) - 1);

    const char headerNameNul[] = "GET / HTTP/1.1\r\nx-a\0b: val\r\n\r\n";
    checkReject(headerNameNul, sizeof(headerNameNul) - 1);

    const char headerValNul[] = "GET / HTTP/1.1\r\nx-a: val\0ue\r\n\r\n";
    checkReject(headerValNul, sizeof(headerValNul) - 1);

    const char ctrlByte[] = "GET / HTTP/1.1\r\nx-a: val\x01ue\r\n\r\n";
    checkReject(ctrlByte, sizeof(ctrlByte) - 1);

    const char delByte[] = "GET / HTTP/1.1\r\nx-a: val\x7Fue\r\n\r\n";
    checkReject(delByte, sizeof(delByte) - 1);

    const char validTab[] = "GET /stream.wav HTTP/1.1\r\nHost: 127.0.0.1\r\nX-Note:\t\xC3\xA9\r\n\r\n";
    quantap::httpWire::read::Cursor cursor{};
    quantap::httpWire::read::cursorInit(&cursor);
    const auto ok = quantap::httpWire::read::verdict(
        reinterpret_cast<const uint8_t*>(validTab), static_cast<int32_t>(sizeof(validTab) - 1), &cursor);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(ok.mKind), static_cast<int>(quantap::httpWire::read::VerdictKind::kRequest));
}

void testPCMHTTPServerConcurrentSettersAndReaders() {
    dispatch_queue_t q = dispatch_queue_create("com.quantap.test.pcmhttp", DISPATCH_QUEUE_SERIAL);
    QuantapPCMHTTPServer* srv = quantap_pcmhttp_server_create(q);
    QUANTAP_NATIVE_EXPECT(srv != nullptr);

    std::atomic<bool> stop{false};
    std::atomic<int> urlOk{0};
    constexpr int kIters = 200;

    std::thread setterA([&]() {
        for (int i = 0; i < kIters; ++i) {
            const uint16_t port = static_cast<uint16_t>(9000 + (i & 31));
            quantap_pcmhttp_server_push_state(
                srv,
                (i & 1) ? 96000.0 : 48000.0,
                (i & 1) ? 24 : 16,
                2,
                (i & 1) ? 6 : 4,
                8,
                0,
                i & 1,
                i & 1,
                0.25,
                (i & 1) ? "Title A" : "Title B",
                (i & 1) ? "Artist A" : "Artist B",
                (i & 1) ? "http-get:*:audio/wav:*" : "http-get:*:audio/L16:*",
                "uuid:pcmhttp-guard",
                (i & 1) ? "Quantap A" : "Quantap B",
                "CPM",
                port);
        }
    });

    std::thread setterB([&]() {
        for (int i = 0; i < kIters; ++i) {
            quantap_pcmhttp_server_set_format(srv, 44100.0, 16, 2, 4, 8, 0);
            quantap_pcmhttp_server_set_stream_body(srv, i & 1);
            quantap_pcmhttp_server_set_wav_unknown(srv, i & 1);
            quantap_pcmhttp_server_set_chunked(srv, i & 1);
            quantap_pcmhttp_server_set_preroll(srv, 0.1 * (i & 3));
            quantap_pcmhttp_server_set_port(srv, static_cast<uint16_t>(9100 + (i & 31)));
            quantap_pcmhttp_server_set_didl(srv, "Track", "Performer");
            quantap_pcmhttp_server_set_source_protocol(srv, "http-get:*:audio/wav:*");
            quantap_pcmhttp_server_set_identity(srv, "uuid:b", "Friendly B", "Maker B");
        }
    });

    std::thread reader([&]() {
        char url[128]{};
        for (int i = 0; !stop.load(std::memory_order_acquire) || i < 50; ++i) {
            if (quantap_pcmhttp_server_url(srv, "127.0.0.1", i % 3, url, sizeof(url)) == 0) {
                urlOk.fetch_add(1, std::memory_order_relaxed);
            }
        }
    });

    setterA.join();
    setterB.join();
    stop.store(true, std::memory_order_release);
    reader.join();

    // Verify reentrant push_state from inside server->queue does not deadlock.
    dispatch_sync_f(q, srv, [](void* raw) {
        quantap_pcmhttp_server_push_state(
            static_cast<QuantapPCMHTTPServer*>(raw),
            48000.0,
            24,
            2,
            6,
            8,
            0,
            0,
            0,
            0.2,
            "Reentrant",
            "Artist",
            "http-get:*:audio/wav:*",
            "uuid:r",
            "Quantap R",
            "CPM",
            9234);
    });
    char finalURL[128]{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_pcmhttp_server_url(srv, "127.0.0.1", 0, finalURL, sizeof(finalURL)), 0);
    QUANTAP_NATIVE_EXPECT(std::string(finalURL).find(":9234/") != std::string::npos);
    QUANTAP_NATIVE_EXPECT(urlOk.load(std::memory_order_relaxed) > 0);

    quantap_pcmhttp_server_destroy(srv);
    dispatch_release(q);
}

void testDSPToneGraphicPairSameEngineAndCurveBridgeGuards() {
    constexpr int kTaps = 33;
    constexpr int kBlock = 64;
    constexpr int kFrames = 128;
    std::vector<double> ir(kTaps, 0.0);
    ir[0] = 0.75;
    ir[1] = 0.25;

    auto* shared = quantap_dsp_tone_graphic_fft_create(ir.data(), kTaps, kBlock);
    auto* ref = quantap_dsp_tone_graphic_fft_create(ir.data(), kTaps, kBlock);
    QUANTAP_NATIVE_EXPECT(shared != nullptr && ref != nullptr);

    std::vector<double> left(kFrames), right(kFrames), refLeft(kFrames), refRight(kFrames);
    for (int i = 0; i < kFrames; ++i) {
        left[static_cast<size_t>(i)] = std::sin(0.11 * i);
        right[static_cast<size_t>(i)] = std::cos(0.07 * i);
    }
    refLeft = left;
    refRight = right;

    quantap_dsp_tone_graphic_fft_process_pair(shared, shared, left.data(), right.data(), kFrames);
    quantap_dsp_tone_graphic_fft_process_mono(ref, refLeft.data(), kFrames);
    quantap_dsp_tone_graphic_fft_process_mono(ref, refRight.data(), kFrames);
    for (int i = 0; i < kFrames; ++i) {
        QUANTAP_NATIVE_EXPECT(std::fabs(left[static_cast<size_t>(i)] - refLeft[static_cast<size_t>(i)]) < 1e-12);
        QUANTAP_NATIVE_EXPECT(std::fabs(right[static_cast<size_t>(i)] - refRight[static_cast<size_t>(i)]) < 1e-12);
    }
    quantap_dsp_tone_graphic_fft_destroy(shared);
    quantap_dsp_tone_graphic_fft_destroy(ref);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_tone_curve_clamp_trim_db(std::numeric_limits<double>::quiet_NaN()), 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_tone_curve_clamp_trim_db(std::numeric_limits<double>::infinity()), 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_tone_curve_clamp_trim_db(-std::numeric_limits<double>::infinity()), 0.0);

    QuantapDSPToneCurvePresentation in{};
    in.on = 1;
    in.bandCount = 4;
    in.trimDb = std::numeric_limits<double>::quiet_NaN();
    QuantapDSPToneCurvePresentation outPaint{};
    quantap_dsp_tone_curve_clamp(in, 48000.0, nullptr, nullptr, &outPaint, nullptr, 16, nullptr, 0);
    QUANTAP_NATIVE_EXPECT_EQ(outPaint.bandCount, 0);
    QUANTAP_NATIVE_EXPECT_EQ(outPaint.trimDb, 0.0);

    in.hasConvolution = 1;
    quantap_dsp_tone_curve_clamp(in, 48000.0, nullptr, nullptr, &outPaint, nullptr, 16, nullptr, 0);
    QUANTAP_NATIVE_EXPECT_EQ(outPaint.bandCount, 0);

    in.hasConvolution = 0;
    in.bandCount = 2;
    QuantapDSPToneBand outBands[10]{};
    quantap_dsp_tone_curve_clamp(in, 48000.0, nullptr, nullptr, &outPaint, outBands, 10, nullptr, 0);
    QUANTAP_NATIVE_EXPECT_EQ(outPaint.bandCount, 10);

    quantap_dsp_tone_curve_flattened(in, nullptr, &outPaint, outBands, 10);
    QUANTAP_NATIVE_EXPECT_EQ(outPaint.bandCount, 0);
    quantap_dsp_tone_curve_flattened(in, outBands, &outPaint, nullptr, 0);
    QUANTAP_NATIVE_EXPECT_EQ(outPaint.bandCount, 0);
}

std::atomic<bool> gFailSeek{false};

class FailSeekDecoder final : public AudioDecoder {
  public:
    FailSeekDecoder() {
        mInfo.sampleRate = 48000;
        mInfo.bitsPerSample = 24;
        mInfo.channels = 2;
        mInfo.totalFrames = 64;
        std::strncpy(mInfo.codec, "MOCK", sizeof(mInfo.codec) - 1);
    }

    const AudioFileInfo& info() const override { return mInfo; }
    const AudioFileMetadata& metadata() const override { return mMeta; }

    uint64_t readFramesS32(int32_t* outInterleaved, uint64_t frames) override {
        if (mFrame >= mInfo.totalFrames) {
            return 0;
        }
        const uint64_t n = std::min(frames, mInfo.totalFrames - mFrame);
        for (uint64_t f = 0; f < n; ++f) {
            outInterleaved[f * 2 + 0] = 0x11110000;
            outInterleaved[f * 2 + 1] = 0x22220000;
        }
        mFrame += n;
        return n;
    }

    bool seekToFrame(uint64_t frame) override {
        if (gFailSeek.load(std::memory_order_acquire) || frame > mInfo.totalFrames) {
            return false;
        }
        mFrame = frame;
        return true;
    }

    uint64_t currentFrame() const override { return mFrame; }

  private:
    AudioFileInfo mInfo{};
    AudioFileMetadata mMeta{};
    uint64_t mFrame = 0;
};

void ensureFailSeekBackendRegistered() {
    static const bool registered = []() {
        static const AudioDecoderBackend kBackend{
            "audit13-failseek",
            [](const char* ext) { return ext != nullptr && std::strcmp(ext, "qaudit13") == 0; },
            [](const char*, bool, bool) -> std::unique_ptr<AudioDecoder> {
                return std::make_unique<FailSeekDecoder>();
            },
        };
        AudioDecoderRegistry::registerBackend(kBackend);
        return true;
    }();
    (void)registered;
}

bool waitForStatus(const FilePlaybackFeeder& feeder, const std::function<bool(const FileFeederStatus&)>& pred) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    FileFeederStatus st{};
    while (std::chrono::steady_clock::now() < deadline) {
        feeder.copyStatus(&st);
        if (pred(st)) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return false;
}

void writeU16LE(std::vector<uint8_t>& b, uint16_t v) {
    b.push_back(static_cast<uint8_t>(v & 0xFF));
    b.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
}
void writeU32LE(std::vector<uint8_t>& b, uint32_t v) {
    b.push_back(static_cast<uint8_t>(v & 0xFF));
    b.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    b.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    b.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
}
void writeU16BE(std::vector<uint8_t>& b, uint16_t v) {
    b.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    b.push_back(static_cast<uint8_t>(v & 0xFF));
}
void writeU32BE(std::vector<uint8_t>& b, uint32_t v) {
    b.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
    b.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    b.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    b.push_back(static_cast<uint8_t>(v & 0xFF));
}

void writeTempFile(const std::filesystem::path& p, const std::vector<uint8_t>& data) {
    FILE* fp = std::fopen(p.c_str(), "wb");
    QUANTAP_NATIVE_EXPECT(fp != nullptr);
    if (fp != nullptr) {
        QUANTAP_NATIVE_EXPECT_EQ(std::fwrite(data.data(), 1, data.size(), fp), data.size());
        std::fclose(fp);
    }
}

void testFileFeederReconfigureFailAndSecondaryPacingAndBitDepth() {
    ensureFailSeekBackendRegistered();

    // #13a: reconfigure() with failing seek returns false and preserves mReachedEOF / mCurrentFrame.
    {
        gFailSeek.store(false, std::memory_order_release);
        LockFreePCMRingBuffer egress(4096);
        FileFeederTarget target{};
        target.egressRing = &egress;
        target.outBytesPerSample = 4;

        FilePlaybackFeeder feeder;
        QUANTAP_NATIVE_EXPECT(feeder.start("/tmp/track.qaudit13", nullptr, target));
        QUANTAP_NATIVE_EXPECT(waitForStatus(feeder, [](const FileFeederStatus& s) { return s.reachedEOF; }));

        FileFeederStatus before{};
        feeder.copyStatus(&before);
        QUANTAP_NATIVE_EXPECT(before.reachedEOF);
        QUANTAP_NATIVE_EXPECT(before.currentFrame < before.totalFrames);

        gFailSeek.store(true, std::memory_order_release);
        const bool reconfOk = feeder.reconfigure([&](const AudioFileInfo&, FileFeederTarget* next) {
            next->egressRing = &egress;
            next->outBytesPerSample = 3;
            return true;
        });
        FileFeederStatus after{};
        feeder.copyStatus(&after);
        QUANTAP_NATIVE_EXPECT(!reconfOk);
        QUANTAP_NATIVE_EXPECT(after.reachedEOF);
        QUANTAP_NATIVE_EXPECT_EQ(after.currentFrame, before.currentFrame);
        gFailSeek.store(false, std::memory_order_release);
        feeder.stop();
    }

    // #13b: secondaryPacingRing free-space clamping prevents overrun.
    {
        gFailSeek.store(false, std::memory_order_release);
        LockFreePCMRingBuffer egress(4096);
        LockFreePCMRingBuffer primary(4096);
        LockFreePCMRingBuffer secondary(64);
        const std::vector<uint8_t> fillFull(64, 0x55);
        const size_t wroteFull = secondary.write(fillFull.data(), fillFull.size());
        QUANTAP_NATIVE_EXPECT_EQ(secondary.freeSpace(), static_cast<size_t>(0));
        QUANTAP_NATIVE_EXPECT(wroteFull > 0);

        FileFeederTarget fullTarget{};
        fullTarget.egressRing = &egress;
        fullTarget.pacingRing = &primary;
        fullTarget.secondaryPacingRing = &secondary;
        fullTarget.outBytesPerSample = 4;

        FilePlaybackFeeder fullFeeder;
        QUANTAP_NATIVE_EXPECT(fullFeeder.start("/tmp/track.qaudit13", nullptr, fullTarget));
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        QUANTAP_NATIVE_EXPECT_EQ(egress.availableBytes(), static_cast<size_t>(0));
        fullFeeder.stop();

        // Now leave exactly 16 bytes free (2 stereo 4-byte frames) in secondary and verify the chunk is clamped.
        uint8_t drain[16]{};
        QUANTAP_NATIVE_EXPECT_EQ(secondary.read(drain, sizeof(drain)), sizeof(drain));
        QUANTAP_NATIVE_EXPECT_EQ(secondary.freeSpace(), static_cast<size_t>(16));
        std::atomic<int> firstChunkBytes{0};
        FileFeederTarget clampedTarget{};
        clampedTarget.egressRing = &egress;
        clampedTarget.pacingRing = &primary;
        clampedTarget.secondaryPacingRing = &secondary;
        clampedTarget.outBytesPerSample = 4;
        clampedTarget.onEgressWrite = [&](void*, const void*, int length, int, int) {
            int expected = 0;
            firstChunkBytes.compare_exchange_strong(expected, length, std::memory_order_acq_rel);
            const uint8_t refill[16]{};
            (void)secondary.write(refill, sizeof(refill));
        };

        FilePlaybackFeeder clampedFeeder;
        QUANTAP_NATIVE_EXPECT(clampedFeeder.start("/tmp/track.qaudit13", nullptr, clampedTarget));
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (firstChunkBytes.load(std::memory_order_acquire) == 0 && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        clampedFeeder.stop();
        QUANTAP_NATIVE_EXPECT_EQ(firstChunkBytes.load(std::memory_order_acquire), 16);
        QUANTAP_NATIVE_EXPECT_EQ(egress.availableBytes(), static_cast<size_t>(16));
    }

    // #13c: WAV and AIFF openers reject 20-bit PCM (bitsPerSample % 8 != 0).
    const auto dir = std::filesystem::temp_directory_path() / ("quantap_audit13_" + std::to_string(getpid()));
    std::filesystem::create_directories(dir);
    {
        std::vector<uint8_t> wav;
        wav.insert(wav.end(), {'R', 'I', 'F', 'F'});
        writeU32LE(wav, 36 + 16);
        wav.insert(wav.end(), {'W', 'A', 'V', 'E', 'f', 'm', 't', ' '});
        writeU32LE(wav, 16);
        writeU16LE(wav, 1);     // PCM
        writeU16LE(wav, 2);     // channels
        writeU32LE(wav, 48000); // sampleRate
        writeU32LE(wav, 48000 * 4);
        writeU16LE(wav, 4);  // blockAlign
        writeU16LE(wav, 20); // illegal non-byte-multiple bitsPerSample
        wav.insert(wav.end(), {'d', 'a', 't', 'a'});
        writeU32LE(wav, 16);
        wav.resize(wav.size() + 16, 0);
        const auto wavPath = dir / "bad20.wav";
        writeTempFile(wavPath, wav);
        QUANTAP_NATIVE_EXPECT(AudioDecoderRegistry::openFile(wavPath.c_str()) == nullptr);
    }
    {
        std::vector<uint8_t> aiff;
        aiff.insert(aiff.end(), {'F', 'O', 'R', 'M'});
        writeU32BE(aiff, 4 + 26 + 24);
        aiff.insert(aiff.end(), {'A', 'I', 'F', 'F', 'C', 'O', 'M', 'M'});
        writeU32BE(aiff, 18);
        writeU16BE(aiff, 2);  // channels
        writeU32BE(aiff, 2);  // frames
        writeU16BE(aiff, 20); // illegal non-byte-multiple bitsPerSample
        // 48000.0 as IEEE 80-bit extended: exp=0x400E, mant=0xBB80000000000000
        aiff.insert(aiff.end(), {0x40, 0x0E, 0xBB, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00});
        aiff.insert(aiff.end(), {'S', 'S', 'N', 'D'});
        writeU32BE(aiff, 16);
        writeU32BE(aiff, 0);
        writeU32BE(aiff, 0);
        aiff.resize(aiff.size() + 8, 0);
        const auto aiffPath = dir / "bad20.aiff";
        writeTempFile(aiffPath, aiff);
        QUANTAP_NATIVE_EXPECT(AudioDecoderRegistry::openFile(aiffPath.c_str()) == nullptr);
    }
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);

    // #13d: parseLeadingUint clamps overflow to UINT32_MAX, parseSlashPair handles track/total.
    QUANTAP_NATIVE_EXPECT_EQ(quantap::file::parseLeadingUint("99999999999999999999999"), UINT32_MAX);
    uint32_t trk = 0;
    uint32_t tot = 0;
    quantap::file::parseSlashPair("7/12", trk, tot);
    QUANTAP_NATIVE_EXPECT_EQ(trk, 7u);
    QUANTAP_NATIVE_EXPECT_EQ(tot, 12u);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(HTTPWireDSPAndFileGuardTests) {
    testHTTPWireMonotonicConnIDIgnoresStaleDeadline();
    testHTTPWireRejectsEmbeddedNulAndControls();
    testPCMHTTPServerConcurrentSettersAndReaders();
    testDSPToneGraphicPairSameEngineAndCurveBridgeGuards();
    testFileFeederReconfigureFailAndSecondaryPacingAndBitDepth();
}
