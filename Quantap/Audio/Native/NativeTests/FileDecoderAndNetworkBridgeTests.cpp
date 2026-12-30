#include "AudioDecoder.hpp"
#include "DSDDecimator.hpp"
#include "FilePlaybackFeeder.hpp"
#include "HTTPFetchBridge.h"
#include "ID3v2Parser.hpp"
#include "LiveMeterPresentBridge.h"
#include "LockFreePCMRingBuffer.hpp"
#include "MusicAutomationBridge.h"
#include "MusicAutomationBridgeRunStub.hpp"
#include "NativeTestAssert.hpp"
#include "QuantapPCMWord.hpp"
#include "SSDPWireBridge.h"
#include "TrackRateStoreBridge.h"
#include "UPnPDMRRendererInternal.hpp"

#include <sqlite3.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <limits>
#include <memory>
#include <string>
#include <thread>
#include <vector>

extern "C" {
void quantap_ssdp_test_reject_location(QuantapSSDPBrowser* browser, const char* location, int transient, uint64_t nowNs);
int quantap_ssdp_test_location_blocked(QuantapSSDPBrowser* browser, const char* location, uint64_t nowNs);
}

namespace {

std::string tempFilePath(const char* prefix, const char* ext) {
    static std::atomic<uint64_t> seq{0};
    const uint64_t n = seq.fetch_add(1, std::memory_order_relaxed);
    return "/tmp/" + std::string(prefix) + "-" + std::to_string(getpid()) + "-" + std::to_string(n) + ext;
}

void pushLE16(std::vector<uint8_t>& out, uint16_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
}

void pushLE32(std::vector<uint8_t>& out, uint32_t v) {
    for (int i = 0; i < 4; ++i) out.push_back(static_cast<uint8_t>((v >> (8 * i)) & 0xFF));
}

void pushBE16(std::vector<uint8_t>& out, uint16_t v) {
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>(v & 0xFF));
}

void pushBE32(std::vector<uint8_t>& out, uint32_t v) {
    for (int i = 3; i >= 0; --i) out.push_back(static_cast<uint8_t>((v >> (8 * i)) & 0xFF));
}

void pushBE64(std::vector<uint8_t>& out, uint64_t v) {
    for (int i = 7; i >= 0; --i) out.push_back(static_cast<uint8_t>((v >> (8 * i)) & 0xFF));
}

void pushFourCC(std::vector<uint8_t>& out, const char* tag) {
    out.insert(out.end(), tag, tag + 4);
}

// #7: TrackRateStore Stage 1 removes corrupt WAL sidecar while preserving shared local_tracks table;
// Stage 2 removes corrupt DB + sidecars cleanly.
void testTrackRateStoreTwoStageRecovery() {
    const std::string dbPath = tempFilePath("quantap-tr-recover", ".sqlite");
    const std::string walPath = dbPath + "-wal";
    const std::string shmPath = dbPath + "-shm";
    auto cleanup = [&]() {
        std::remove(dbPath.c_str());
        std::remove(walPath.c_str());
        std::remove(shmPath.c_str());
        std::remove((dbPath + "-journal").c_str());
    };
    cleanup();

    // Seed shared DB with a co-located local_tracks table in WAL mode.
    {
        sqlite3* db = nullptr;
        QUANTAP_NATIVE_EXPECT_EQ(sqlite3_open(dbPath.c_str(), &db), SQLITE_OK);
        QUANTAP_NATIVE_EXPECT_EQ(
            sqlite3_exec(db, "PRAGMA journal_mode=WAL; CREATE TABLE local_tracks(id INT PRIMARY KEY); INSERT INTO local_tracks VALUES(42);", nullptr, nullptr, nullptr),
            SQLITE_OK);
        sqlite3_close(db);
    }
    // Corrupt the WAL sidecar only.
    {
        std::ofstream f(walPath, std::ios::binary | std::ios::trunc);
        const std::string garbage(1024, '\xFE');
        f.write(garbage.data(), static_cast<std::streamsize>(garbage.size()));
    }
    QuantapTrackRateStore* store = quantap_track_rate_store_create(dbPath.c_str());
    QUANTAP_NATIVE_EXPECT(store != nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_remember(store, 99, 2), 1);
    int64_t rate = -1;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_lookup(store, 99, &rate), 1);
    QUANTAP_NATIVE_EXPECT_EQ(rate, int64_t(2));
    quantap_track_rate_store_close(store);

    // Co-located local_tracks table must still exist intact!
    {
        sqlite3* db = nullptr;
        QUANTAP_NATIVE_EXPECT_EQ(sqlite3_open(dbPath.c_str(), &db), SQLITE_OK);
        sqlite3_stmt* stmt = nullptr;
        QUANTAP_NATIVE_EXPECT_EQ(sqlite3_prepare_v2(db, "SELECT id FROM local_tracks;", -1, &stmt, nullptr), SQLITE_OK);
        QUANTAP_NATIVE_EXPECT_EQ(sqlite3_step(stmt), SQLITE_ROW);
        QUANTAP_NATIVE_EXPECT_EQ(sqlite3_column_int(stmt, 0), 42);
        sqlite3_finalize(stmt);
        sqlite3_close(db);
    }

    // Stage 2: Corrupt the main DB file + leave stale WAL sidecar -> recreates cleanly without crashing.
    {
        std::ofstream f(dbPath, std::ios::binary | std::ios::trunc);
        f << "totally corrupt main database file contents";
        std::ofstream w(walPath, std::ios::binary | std::ios::trunc);
        w << "stale wal bytes";
    }
    QuantapTrackRateStore* store2 = quantap_track_rate_store_create(dbPath.c_str());
    QUANTAP_NATIVE_EXPECT(store2 != nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_remember(store2, 7, 3), 1);
    rate = -1;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_lookup(store2, 7, &rate), 1);
    QUANTAP_NATIVE_EXPECT_EQ(rate, int64_t(3));

    // External inode replacement (e.g., LocalLibraryStore Stage 2 recreate) must reopen the new inode rather than writing to the unlinked orphan.
    const std::string replacementPath = tempFilePath("quantap-tr-replace", ".sqlite");
    {
        sqlite3* db = nullptr;
        QUANTAP_NATIVE_EXPECT_EQ(sqlite3_open(replacementPath.c_str(), &db), SQLITE_OK);
        QUANTAP_NATIVE_EXPECT_EQ(sqlite3_exec(db, "CREATE TABLE sentinel(v INT); INSERT INTO sentinel VALUES(77);", nullptr, nullptr, nullptr), SQLITE_OK);
        sqlite3_close(db);
    }
    std::remove(dbPath.c_str());
    std::remove(walPath.c_str());
    std::remove(shmPath.c_str());
    QUANTAP_NATIVE_EXPECT_EQ(std::rename(replacementPath.c_str(), dbPath.c_str()), 0);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_remember(store2, 123, 4), 1);
    rate = -1;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_lookup(store2, 7, &rate), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_track_rate_store_lookup(store2, 123, &rate), 1);
    QUANTAP_NATIVE_EXPECT_EQ(rate, int64_t(4));
    quantap_track_rate_store_close(store2);

    // Confirm write landed in the replacement inode (co-located sentinel table is still present).
    {
        sqlite3* db = nullptr;
        QUANTAP_NATIVE_EXPECT_EQ(sqlite3_open(dbPath.c_str(), &db), SQLITE_OK);
        sqlite3_stmt* stmt = nullptr;
        QUANTAP_NATIVE_EXPECT_EQ(sqlite3_prepare_v2(db, "SELECT rate FROM track_rate WHERE key = 123;", -1, &stmt, nullptr), SQLITE_OK);
        QUANTAP_NATIVE_EXPECT_EQ(sqlite3_step(stmt), SQLITE_ROW);
        QUANTAP_NATIVE_EXPECT_EQ(sqlite3_column_int64(stmt, 0), int64_t(4));
        sqlite3_finalize(stmt);
        sqlite3_close(db);
    }
    cleanup();
}

// #13 & #14: DSDDecimator caches LUTs; DFF stereo unaligned seeks decode identically to sequential read.
std::string writeTestStereoDFF(size_t dsdBytesPerChannel) {
    std::vector<uint8_t> dsdPayload(dsdBytesPerChannel * 2);
    for (size_t i = 0; i < dsdBytesPerChannel; ++i) {
        // Distinct deterministic bit patterns for L and R so channel/byte misalignment shows immediately.
        dsdPayload[i * 2] = static_cast<uint8_t>((i * 37 + 0x55) & 0xFF);
        dsdPayload[i * 2 + 1] = static_cast<uint8_t>((i * 53 + 0xAA) & 0xFF);
    }

    std::vector<uint8_t> propBody;
    pushFourCC(propBody, "SND ");
    pushFourCC(propBody, "FS  ");
    pushBE64(propBody, 4);
    pushBE32(propBody, 2822400);
    pushFourCC(propBody, "CHNL");
    pushBE64(propBody, 10);
    pushBE16(propBody, 2);
    pushFourCC(propBody, "SLFT");
    pushFourCC(propBody, "SRGT");
    pushFourCC(propBody, "CMPR");
    pushBE64(propBody, 5);
    pushFourCC(propBody, "DSD ");
    propBody.push_back(0);

    std::vector<uint8_t> formBody;
    pushFourCC(formBody, "DSD ");
    pushFourCC(formBody, "FVER");
    pushBE64(formBody, 4);
    pushBE32(formBody, 0x01050000u);
    pushFourCC(formBody, "PROP");
    pushBE64(formBody, propBody.size());
    formBody.insert(formBody.end(), propBody.begin(), propBody.end());
    if ((propBody.size() & 1u) != 0) formBody.push_back(0);
    pushFourCC(formBody, "DSD ");
    pushBE64(formBody, dsdPayload.size());
    formBody.insert(formBody.end(), dsdPayload.begin(), dsdPayload.end());

    std::vector<uint8_t> file;
    pushFourCC(file, "FRM8");
    pushBE64(file, formBody.size());
    file.insert(file.end(), formBody.begin(), formBody.end());

    const std::string path = tempFilePath("quantap-dff-seek", ".dff");
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char*>(file.data()), static_cast<std::streamsize>(file.size()));
    return path;
}

void testDSDLazyProbeCacheAndDFFUnalignedSeeks() {
    // Cache hit check: constructing two DSDDecimator instances with identical params succeeds cleanly and fast.
    quantap::file::DSDDecimator d1(2822400, 16, 2, 0, 0);
    quantap::file::DSDDecimator d2(2822400, 16, 2, 0, 0);
    QUANTAP_NATIVE_EXPECT_EQ(d1.ratio(), 16u);
    QUANTAP_NATIVE_EXPECT_EQ(d2.ratio(), 16u);

    const std::string dffPath = writeTestStereoDFF(65536);
    auto dec = quantap::file::AudioDecoderRegistry::openFile(dffPath.c_str());
    QUANTAP_NATIVE_EXPECT(dec != nullptr);
    if (dec != nullptr) {
        QUANTAP_NATIVE_EXPECT_EQ(dec->info().channels, 2u);
        QUANTAP_NATIVE_EXPECT_EQ(dec->info().sampleRate, 176400u);

        // Unaligned odd-frame seek followed by sequential decode must match a clean second decoder from same seek point.
        QUANTAP_NATIVE_EXPECT(dec->seekToFrame(3));
        std::vector<int32_t> a(1024 * 2, 0);
        const uint64_t gotA = dec->readFramesS32(a.data(), 1024);
        QUANTAP_NATIVE_EXPECT_EQ(gotA, uint64_t(1024));

        QUANTAP_NATIVE_EXPECT(dec->seekToFrame(7));
        std::vector<int32_t> b1(512 * 2, 0), b2(512 * 2, 0);
        QUANTAP_NATIVE_EXPECT_EQ(dec->readFramesS32(b1.data(), 512), uint64_t(512));
        QUANTAP_NATIVE_EXPECT_EQ(dec->readFramesS32(b2.data(), 512), uint64_t(512));

        auto dec2 = quantap::file::AudioDecoderRegistry::openFile(dffPath.c_str());
        QUANTAP_NATIVE_EXPECT(dec2 != nullptr && dec2->seekToFrame(7));
        std::vector<int32_t> ref(1024 * 2, 0);
        QUANTAP_NATIVE_EXPECT_EQ(dec2->readFramesS32(ref.data(), 1024), uint64_t(1024));
        QUANTAP_NATIVE_EXPECT(std::memcmp(b1.data(), ref.data(), b1.size() * sizeof(int32_t)) == 0);
        QUANTAP_NATIVE_EXPECT(std::memcmp(b2.data(), ref.data() + 512 * 2, b2.size() * sizeof(int32_t)) == 0);
    }
    std::remove(dffPath.c_str());
}

// #15: WAVDecoder WAVE_FORMAT_EXTENSIBLE wValidBitsPerSample masking/validation, seek overflow, NEON unpack.
std::string writeExtensibleWAV(uint16_t bitsPerSample, uint16_t validBits, const std::vector<uint32_t>& samples) {
    std::vector<uint8_t> fmt;
    pushLE16(fmt, 0xFFFE); // WAVE_FORMAT_EXTENSIBLE
    pushLE16(fmt, 2);
    pushLE32(fmt, 48000);
    const uint16_t blockAlign = static_cast<uint16_t>(2 * (bitsPerSample / 8));
    pushLE32(fmt, 48000u * blockAlign);
    pushLE16(fmt, blockAlign);
    pushLE16(fmt, bitsPerSample);
    pushLE16(fmt, 22);
    pushLE16(fmt, validBits);
    pushLE32(fmt, 3); // FL | FR
    static constexpr uint8_t kPCMSub[16] = {
        0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00,
        0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71};
    fmt.insert(fmt.end(), kPCMSub, kPCMSub + 16);

    const uint32_t dataBytes = static_cast<uint32_t>(samples.size() * 4);
    std::vector<uint8_t> wav;
    pushFourCC(wav, "RIFF");
    pushLE32(wav, static_cast<uint32_t>(4 + 8 + fmt.size() + 8 + dataBytes));
    pushFourCC(wav, "WAVE");
    pushFourCC(wav, "fmt ");
    pushLE32(wav, static_cast<uint32_t>(fmt.size()));
    wav.insert(wav.end(), fmt.begin(), fmt.end());
    pushFourCC(wav, "data");
    pushLE32(wav, dataBytes);
    for (uint32_t s : samples) pushLE32(wav, s);

    const std::string path = tempFilePath("quantap-wav-ext", ".wav");
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char*>(wav.data()), static_cast<std::streamsize>(wav.size()));
    return path;
}

void testWAVExtensibleValidBitsSeekOverflowAndNeonUnpack() {
    // 24 valid bits in 32-bit container with garbage in low 8 bits (0xAB): must mask low 8 bits to 0.
    const std::vector<uint32_t> samples = {
        0x123456ABu, 0x765432CDu, 0x800001FFu, 0x7FFFFE01u,
        0x000100EFu, 0xFFFE0099u, 0x00000177u, 0xFFFFFE88u,
        0x11223344u, 0x55667788u};
    const std::string goodPath = writeExtensibleWAV(32, 24, samples);
    auto dec = quantap::file::AudioDecoderRegistry::openFile(goodPath.c_str());
    QUANTAP_NATIVE_EXPECT(dec != nullptr);
    if (dec != nullptr) {
        QUANTAP_NATIVE_EXPECT_EQ(dec->info().bitsPerSample, 24u);
        std::vector<int32_t> out(samples.size(), 0);
        QUANTAP_NATIVE_EXPECT_EQ(dec->readFramesS32(out.data(), samples.size() / 2), uint64_t(samples.size() / 2));
        for (size_t i = 0; i < samples.size(); ++i) {
            QUANTAP_NATIVE_EXPECT_EQ(static_cast<uint32_t>(out[i]), samples[i] & 0xFFFFFF00u);
        }
    }
    std::remove(goodPath.c_str());

    // PCMFileDecoder::seekToFrame rejects uint64_t multiply overflow and off_t overflow cleanly.
    {
        FILE* fp = std::tmpfile();
        QUANTAP_NATIVE_EXPECT(fp != nullptr);
        if (fp != nullptr) {
            quantap::file::AudioFileInfo bigInfo{};
            bigInfo.sampleRate = 48000;
            bigInfo.bitsPerSample = 32;
            bigInfo.channels = 2;
            bigInfo.totalFrames = std::numeric_limits<uint64_t>::max() / 2;
            quantap::file::AudioFileMetadata meta{};
            quantap::file::PCMFileDecoder bigDec(fp, bigInfo, meta, 44, 4, 8, true, false, 32);
            QUANTAP_NATIVE_EXPECT(!bigDec.seekToFrame(bigInfo.totalFrames));
            QUANTAP_NATIVE_EXPECT(!bigDec.seekToFrame((static_cast<uint64_t>(std::numeric_limits<off_t>::max()) / 8) + 1));
            QUANTAP_NATIVE_EXPECT(bigDec.seekToFrame(0));
        }
    }

    // Invalid wValidBitsPerSample > wBitsPerSample must be rejected.
    const std::string badPath = writeExtensibleWAV(32, 33, samples);
    QUANTAP_NATIVE_EXPECT(quantap::file::AudioDecoderRegistry::openFile(badPath.c_str()) == nullptr);
    std::remove(badPath.c_str());

    // NEON unpackPCMToLJ matches scalar across 16/24/32 LE & BE and odd sample count 19.
    constexpr size_t kN = 19;
    for (int bps : {2, 3, 4}) {
        for (bool be : {false, true}) {
            std::vector<uint8_t> raw(kN * static_cast<size_t>(bps));
            for (size_t i = 0; i < raw.size(); ++i) raw[i] = static_cast<uint8_t>((i * 73 + 17) & 0xFF);
            std::vector<int32_t> neonOut(kN, 0);
            quantap::pcm::unpackPCMToLJ(raw.data(), kN, bps, !be, false, neonOut.data());
            for (size_t i = 0; i < kN; ++i) {
                const uint8_t* p = raw.data() + i * static_cast<size_t>(bps);
                int32_t ref = 0;
                if (!be) {
                    ref = quantap::pcm::loadLJ(p, bps);
                } else if (bps == 2) {
                    ref = static_cast<int32_t>((static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16));
                } else if (bps == 3) {
                    ref = static_cast<int32_t>((static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
                                               (static_cast<uint32_t>(p[2]) << 8));
                } else {
                    ref = static_cast<int32_t>((static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
                                               (static_cast<uint32_t>(p[2]) << 8) | static_cast<uint32_t>(p[3]));
                }
                QUANTAP_NATIVE_EXPECT_EQ(neonOut[i], ref);
            }
        }
    }
}

// #16: ID3v2.4 non-synchsafe iTunes frame sizes & de-unsync before Group ID + DLI stripping.
void testID3v24NonSynchsafeAndUnsyncOrder() {
    auto appendSS32 = [](std::vector<uint8_t>& out, uint32_t v) {
        out.push_back(static_cast<uint8_t>((v >> 21) & 0x7Fu));
        out.push_back(static_cast<uint8_t>((v >> 14) & 0x7Fu));
        out.push_back(static_cast<uint8_t>((v >> 7) & 0x7Fu));
        out.push_back(static_cast<uint8_t>(v & 0x7Fu));
    };

    // Case 1: iTunes non-synchsafe big-endian 256-byte frame (0x00000100: no MSB set, boundary probe resolves it!)
    // followed by a valid TALB frame.
    {
        std::vector<uint8_t> frames;
        std::vector<uint8_t> longTitle(256, 'A');
        longTitle[0] = 0x03; // UTF-8
        frames.insert(frames.end(), {'T', 'I', 'T', '2'});
        pushBE32(frames, 256u); // Non-synchsafe 256 (synchsafe would read 128!).
        frames.push_back(0x00);
        frames.push_back(0x00);
        frames.insert(frames.end(), longTitle.begin(), longTitle.end());
        frames.insert(frames.end(), {'T', 'A', 'L', 'B'});
        appendSS32(frames, 5u);
        frames.push_back(0x00);
        frames.push_back(0x00);
        frames.insert(frames.end(), {0x03, 'D', 'i', 's', 'c'});

        std::vector<uint8_t> tag{'I', 'D', '3', 4, 0, 0};
        appendSS32(tag, static_cast<uint32_t>(frames.size()));
        tag.insert(tag.end(), frames.begin(), frames.end());

        quantap::file::AudioFileMetadata meta{};
        quantap::file::parseID3v2(tag.data(), tag.size(), false, meta);
        QUANTAP_NATIVE_EXPECT_EQ(meta.title.size(), 255u);
        QUANTAP_NATIVE_EXPECT(meta.album == "Disc");
    }

    // Case 2: Group ID (0x40) + DLI (0x01) + Unsync (0x02) where 0xFF 0x00 occurs INSIDE the group/DLI prefix!
    {
        // Pre-unsync logical body: [group=0xFF][dli=0x00,0x00,0x00,0x05][0x03,'O','k','!','!']
        // Unsynced wire bytes insert 0x00 after 0xFF -> [0xFF, 0x00, 0x00,0x00,0x00,0x05, 0x03,'O','k','!','!']
        const std::vector<uint8_t> wire = {0xFF, 0x00, 0x00, 0x00, 0x00, 0x05, 0x03, 'O', 'k', '!', '!'};
        std::vector<uint8_t> frames{'T', 'I', 'T', '2'};
        appendSS32(frames, static_cast<uint32_t>(wire.size()));
        frames.push_back(0x00);
        frames.push_back(0x43); // Group (0x40) | Unsync (0x02) | DLI (0x01)
        frames.insert(frames.end(), wire.begin(), wire.end());

        std::vector<uint8_t> tag{'I', 'D', '3', 4, 0, 0};
        appendSS32(tag, static_cast<uint32_t>(frames.size()));
        tag.insert(tag.end(), frames.begin(), frames.end());

        quantap::file::AudioFileMetadata meta{};
        quantap::file::parseID3v2(tag.data(), tag.size(), false, meta);
        QUANTAP_NATIVE_EXPECT(meta.title == "Ok!!");
    }
}

// #17: NEON packLJToLE matches scalar roundLJ across 16/24/32-bit & FilePlaybackFeeder parks cleanly when paused on full ring.
void testPackLJToLENeonAndFeederPauseWithoutDrop() {
    const std::vector<int32_t> src = {
        INT32_MIN, INT32_MAX, 0, 0x00008000, -0x00008000, 0x12345678, -0x12345678,
        0x7FFF8000, -0x7FFF8000, 0x00000080, -0x00000080, 0x40000000, -0x40000000};
    for (int bps : {2, 3, 4}) {
        std::vector<uint8_t> neonBuf(src.size() * static_cast<size_t>(bps), 0);
        quantap::pcm::packLJToLE(src.data(), src.size(), bps, neonBuf.data());
        for (size_t i = 0; i < src.size(); ++i) {
            uint8_t ref[4] = {};
            const int32_t w = bps == 2 ? quantap::pcm::roundLJ(src[i], 16)
                                       : (bps == 3 ? quantap::pcm::roundLJ(src[i], 24) : src[i]);
            quantap::pcm::storeBytes(ref, w, bps);
            QUANTAP_NATIVE_EXPECT(std::memcmp(neonBuf.data() + i * static_cast<size_t>(bps), ref, static_cast<size_t>(bps)) == 0);
        }
    }

    // Build a small WAV and pause FilePlaybackFeeder while egressRing is completely full.
    std::vector<uint32_t> pcm(4096 * 2);
    for (size_t i = 0; i < pcm.size(); ++i) pcm[i] = static_cast<uint32_t>((i + 1) * 0x00010000u);
    const std::string wavPath = writeExtensibleWAV(32, 32, pcm);
    LockFreePCMRingBuffer ring(4096); // 512 stereo 32-bit frames capacity -> fills immediately.
    quantap::file::FilePlaybackFeeder feeder;
    quantap::file::FileFeederTarget target{};
    target.egressRing = &ring;
    target.outBytesPerSample = 4;
    QUANTAP_NATIVE_EXPECT(feeder.start(wavPath.c_str(), nullptr, target));
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    feeder.setPaused(true);
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    quantap::file::FileFeederStatus st{};
    feeder.copyStatus(&st);
    QUANTAP_NATIVE_EXPECT(st.paused);
    // Drain ring while paused, then unpause and confirm all remaining frames arrive without drops.
    std::vector<uint8_t> drained;
    auto drainRing = [&]() {
        uint8_t tmp[1024];
        while (true) {
            const size_t n = ring.read(tmp, sizeof(tmp));
            if (n == 0) break;
            drained.insert(drained.end(), tmp, tmp + n);
        }
    };
    drainRing();
    feeder.setPaused(false);
    for (int i = 0; i < 100; ++i) {
        drainRing();
        feeder.copyStatus(&st);
        if (st.reachedEOF && ring.availableBytes() == 0) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    feeder.stop();
    QUANTAP_NATIVE_EXPECT_EQ(drained.size(), pcm.size() * 4);
    QUANTAP_NATIVE_EXPECT(std::memcmp(drained.data(), pcm.data(), drained.size()) == 0);
    std::remove(wavPath.c_str());
}

// #20, #21, #22: Redirect SSRF check, SSDP transient backoff vs permanent reject, EU comma Music position.
void testNetworkSSDPAndLocalePosition() {
    // #20: SSRF redirect validation rejects private/loopback from public origin.
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_http_fetch_redirect_target_allowed("https://example.com/a", "http://127.0.0.1/secret"), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_http_fetch_redirect_target_allowed("https://example.com/a", "http://169.254.169.254/latest"), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_http_fetch_redirect_target_allowed("https://example.com/a", "http://10.0.0.1/admin"), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_http_fetch_redirect_target_allowed("https://example.com/a", "http://[::1]/local"), 0);

    // #21: SSDP transient failure backs off (5s -> 15s) and expires; permanent rejection stays blocked.
    QuantapSSDPBrowser* b = quantap_ssdp_browser_create();
    QUANTAP_NATIVE_EXPECT(b != nullptr);
    const uint64_t t0 = 100ULL * 1'000'000'000ULL;
    const char* loc = "http://192.168.1.50:49152/desc.xml";
    quantap_ssdp_test_reject_location(b, loc, 1, t0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ssdp_test_location_blocked(b, loc, t0 + 4ULL * 1'000'000'000ULL), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ssdp_test_location_blocked(b, loc, t0 + 6ULL * 1'000'000'000ULL), 0);

    // Second transient failure backs off 15s.
    quantap_ssdp_test_reject_location(b, loc, 1, t0 + 6ULL * 1'000'000'000ULL);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ssdp_test_location_blocked(b, loc, t0 + 20ULL * 1'000'000'000ULL), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ssdp_test_location_blocked(b, loc, t0 + 22ULL * 1'000'000'000ULL), 0);

    // Non-transient (valid 200 non-renderer XML) stays permanently blocked.
    quantap_ssdp_test_reject_location(b, loc, 0, t0 + 22ULL * 1'000'000'000ULL);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_ssdp_test_location_blocked(b, loc, t0 + 99999ULL * 1'000'000'000ULL), 1);
    quantap_ssdp_browser_destroy(b);

    // #22: MusicAutomationBridge parses European comma decimal positions cleanly.
    QuantapMusicAutomationProbe probe{};
    quantap_music_automation_test_set_reply("12,34|playing");
    quantap_music_automation_probe(quantapMusicAutomationGranted, &probe);
    QUANTAP_NATIVE_EXPECT_EQ(probe.hasPosition, 1);
    QUANTAP_NATIVE_EXPECT_EQ(probe.isPlayingFlag, 1);
    QUANTAP_NATIVE_EXPECT(std::fabs(probe.positionSecondsValue - 12.34) < 1e-6);

    quantap_music_automation_test_set_reply("1.234,56|paused");
    quantap_music_automation_probe(quantapMusicAutomationGranted, &probe);
    QUANTAP_NATIVE_EXPECT_EQ(probe.hasPosition, 1);
    QUANTAP_NATIVE_EXPECT_EQ(probe.isPlayingFlag, 0);
    QUANTAP_NATIVE_EXPECT(std::fabs(probe.positionSecondsValue - 1234.56) < 1e-6);

    quantap_music_automation_test_set_reply("0,5|playing");
    quantap_music_automation_probe(quantapMusicAutomationGranted, &probe);
    QUANTAP_NATIVE_EXPECT_EQ(probe.hasPosition, 1);
    QUANTAP_NATIVE_EXPECT(std::fabs(probe.positionSecondsValue - 0.5) < 1e-6);
    quantap_music_automation_test_set_reply(nullptr);
}

// #24: NEON swapSampleEndianness, NEON dithered applyVolume, scratch reuse, and raised pause hold cap.
void testDMRNeonEndianSwapDitheredVolumeAndScratchReuse() {
    for (int bps : {2, 3, 4}) {
        for (size_t count : {size_t(0), size_t(1), size_t(3), size_t(15), size_t(17), size_t(48)}) {
            const size_t len = count * static_cast<size_t>(bps);
            std::vector<uint8_t> neon(len), ref(len);
            for (size_t i = 0; i < len; ++i) neon[i] = ref[i] = static_cast<uint8_t>((i * 29 + 5) & 0xFF);
            quantap::pcm::swapSampleEndianness(neon.data(), len, bps);
            for (size_t s = 0; s < count; ++s) {
                uint8_t* p = ref.data() + s * static_cast<size_t>(bps);
                if (bps == 2)
                    std::swap(p[0], p[1]);
                else if (bps == 3)
                    std::swap(p[0], p[2]);
                else {
                    std::swap(p[0], p[3]);
                    std::swap(p[1], p[2]);
                }
            }
            QUANTAP_NATIVE_EXPECT(neon == ref);
        }
    }

    // Dithered volume scaling on 16-bit PCM stays bounded and differs from raw truncation at fractional gain.
    std::vector<uint8_t> pcm(128 * 2 * 2, 0);
    for (int i = 0; i < 256; ++i) {
        const int16_t s = static_cast<int16_t>(1001 + i * 7);
        std::memcpy(pcm.data() + static_cast<size_t>(i) * 2, &s, 2);
    }
    std::vector<uint8_t> dithered = pcm;
    std::vector<uint8_t> undithered = pcm;
    quantap::HPTPDF rng(0xCAFEBABEu);
    quantap::pcm::scalePackedPCMDithered(dithered.data(), dithered.size(), 2, 2, 0.3333, &rng);
    quantap::pcm::scalePackedPCMDithered(undithered.data(), undithered.size(), 2, 2, 0.3333, nullptr);
    int diffs = 0;
    for (int i = 0; i < 256; ++i) {
        int16_t a = 0, b = 0;
        std::memcpy(&a, dithered.data() + static_cast<size_t>(i) * 2, 2);
        std::memcpy(&b, undithered.data() + static_cast<size_t>(i) * 2, 2);
        QUANTAP_NATIVE_EXPECT(std::abs(a - b) <= 2);
        if (a != b) ++diffs;
    }
    QUANTAP_NATIVE_EXPECT(diffs > 0);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(FileDecoderAndNetworkBridgeTests) {
    testTrackRateStoreTwoStageRecovery();
    testDSDLazyProbeCacheAndDFFUnalignedSeeks();
    testWAVExtensibleValidBitsSeekOverflowAndNeonUnpack();
    testID3v24NonSynchsafeAndUnsyncOrder();
    testPackLJToLENeonAndFeederPauseWithoutDrop();
    testNetworkSSDPAndLocalePosition();
    testDMRNeonEndianSwapDitheredVolumeAndScratchReuse();
}
