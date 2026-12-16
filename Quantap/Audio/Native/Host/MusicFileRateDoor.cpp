#include "MusicFileRateDoor.h"

#include "CaptureChromePaintDoor.h"
#include "FixedText.hpp"
#include "MusicAutomationDoor.h"
#include "MusicRateSeedDoor.h"

#include <AudioToolbox/AudioFile.h>
#include <CoreFoundation/CoreFoundation.h>
#include <sys/mount.h>

#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string_view>

extern "C" int quantap_grid_hunt_rate_mask_bit(double hz);
extern "C" int quantap_hal_rate_matches(double a, double b);
extern "C" int32_t quantap_source_to_sink_note_music_playing_at(double confirmedHz);

namespace {

constexpr char kFieldSep = '\x1e';

const char* kindOrEmpty(const char* kind) { return kind != nullptr ? kind : ""; }

int parseNumber(std::string_view text, double* out) {
    if (out == nullptr) return 0;
    if (text.empty()) return 0;
    char tmp[64];
    const size_t n = text.size() < sizeof(tmp) - 1 ? text.size() : sizeof(tmp) - 1;
    std::memcpy(tmp, text.data(), n);
    tmp[n] = 0;
    char* end = nullptr;
    const double value = std::strtod(tmp, &end);
    if (end == tmp || !std::isfinite(value)) return 0;
    *out = value;
    return 1;
}

std::atomic<int32_t> gOrigin{quantapCaptureRateOriginDiscovered};
std::atomic<int> gHasOriginHz{0};
std::atomic<double> gOriginHz{0};

} // namespace

extern "C" int quantap_music_file_rate_parse_script(
    const char* raw, QuantapMusicFileRate* out) {
    if (out == nullptr) return 0;
    std::memset(out, 0, sizeof(*out));
    if (raw == nullptr || raw[0] == 0) return 0;
    const char* p = raw;
    std::string_view fields[4]{};
    int n = 0;
    while (n < 4) {
        const char* start = p;
        while (*p != 0 && *p != kFieldSep) ++p;
        fields[n++] = std::string_view(start, static_cast<size_t>(p - start));
        if (*p == kFieldSep)
            ++p;
        else
            break;
    }
    if (n == 0) return 0;
    if (!fields[0].empty()) {
        out->hasLocation = 1;
        copyCStrView(out->locationBuf, sizeof(out->locationBuf), fields[0]);
    }
    double script = 0;
    if (n > 1 && parseNumber(fields[1], &script) != 0 && script > 0) {
        out->hasScriptRate = 1;
        out->scriptHz = script;
    }
    if (n > 2 && !fields[2].empty()) {
        out->hasKind = 1;
        copyCStrView(out->kindBuf, sizeof(out->kindBuf), fields[2]);
    }
    double bitRate = 0;
    if (n > 3 && parseNumber(fields[3], &bitRate) != 0 && bitRate > 0) {
        out->hasBitRate = 1;
        out->bitRate = static_cast<int32_t>(bitRate);
    }
    return 1;
}

namespace {

const char* canonicalKindForFormat(AudioFormatID fmt) {
    switch (fmt) {
    case kAudioFormatMPEG4AAC:
    case kAudioFormatMPEG4AAC_HE:
    case kAudioFormatMPEG4AAC_HE_V2:
    case kAudioFormatMPEG4AAC_LD:
    case kAudioFormatMPEG4AAC_ELD:
        return "AAC audio file";
    case kAudioFormatMPEGLayer3:
    case kAudioFormatMPEGLayer2:
    case kAudioFormatMPEGLayer1:
        return "MPEG audio file";
    case kAudioFormatAppleLossless:
        return "Apple Lossless audio file";
    case kAudioFormatFLAC:
        return "FLAC audio file";
    case kAudioFormatLinearPCM:
        return "PCM audio file";
    default:
        return nullptr;
    }
}

int32_t alacDepthFromFlags(AudioFormatFlags flags) {
    switch (flags) {
    case kAppleLosslessFormatFlag_16BitSourceData:
        return 16;
    case kAppleLosslessFormatFlag_20BitSourceData:
        return 20;
    case kAppleLosslessFormatFlag_24BitSourceData:
        return 24;
    case kAppleLosslessFormatFlag_32BitSourceData:
        return 32;
    default:
        return 0;
    }
}

int probeLocalAudioFile(
    const char* path,
    double* outHz,
    int32_t* outDepth,
    char* outKind,
    size_t kindCap) {
    if (outHz != nullptr) *outHz = 0;
    if (outDepth != nullptr) *outDepth = 0;
    if (outKind != nullptr && kindCap > 0) outKind[0] = '\0';
    if (path == nullptr || path[0] == 0) return 0;
    CFStringRef s = CFStringCreateWithCString(kCFAllocatorDefault, path, kCFStringEncodingUTF8);
    if (s == nullptr) return 0;
    CFURLRef url = CFURLCreateWithFileSystemPath(kCFAllocatorDefault, s, kCFURLPOSIXPathStyle, false);
    CFRelease(s);
    if (url == nullptr) return 0;
    AudioFileID file = nullptr;
    const OSStatus openStatus = AudioFileOpenURL(url, kAudioFileReadPermission, 0, &file);
    CFRelease(url);
    if (openStatus != noErr || file == nullptr) return 0;
    AudioStreamBasicDescription asbd{};
    UInt32 size = sizeof(asbd);
    const OSStatus propStatus =
        AudioFileGetProperty(file, kAudioFilePropertyDataFormat, &size, &asbd);
    AudioStreamBasicDescription chosen = asbd;
    UInt32 listBytes = 0;
    if (AudioFileGetPropertyInfo(file, kAudioFilePropertyFormatList, &listBytes, nullptr) == noErr &&
        listBytes >= sizeof(AudioFormatListItem)) {
        AudioFormatListItem items[16]{};
        UInt32 readBytes = std::min<UInt32>(listBytes, sizeof(items));
        if (AudioFileGetProperty(file, kAudioFilePropertyFormatList, &readBytes, items) == noErr) {
            const UInt32 count = readBytes / sizeof(AudioFormatListItem);
            for (UInt32 i = 0; i < count; ++i) {
                const AudioStreamBasicDescription& cand = items[i].mASBD;
                if (cand.mSampleRate > 0 && std::isfinite(cand.mSampleRate) &&
                    cand.mSampleRate > chosen.mSampleRate) {
                    chosen = cand;
                }
            }
        }
    }
    AudioFileClose(file);
    if (propStatus != noErr || !(chosen.mSampleRate > 0) || !std::isfinite(chosen.mSampleRate)) {
        return 0;
    }
    if (outHz != nullptr) *outHz = chosen.mSampleRate;
    int32_t depth = chosen.mBitsPerChannel > 0 ? static_cast<int32_t>(chosen.mBitsPerChannel)
                                               : static_cast<int32_t>(asbd.mBitsPerChannel);
    if (depth <= 0 &&
        (chosen.mFormatID == kAudioFormatAppleLossless || asbd.mFormatID == kAudioFormatAppleLossless)) {
        depth = alacDepthFromFlags(chosen.mFormatFlags != 0 ? chosen.mFormatFlags : asbd.mFormatFlags);
    }
    if (outDepth != nullptr && depth > 0) {
        *outDepth = depth;
    }
    if (outKind != nullptr && kindCap > 0) {
        const char* kind = canonicalKindForFormat(chosen.mFormatID);
        if (kind == nullptr) kind = canonicalKindForFormat(asbd.mFormatID);
        if (kind != nullptr) copyCStrView(outKind, kindCap, kind);
    }
    return 1;
}

} // namespace

extern "C" int quantap_music_file_rate_probe_path(
    const char* path, double* outHz, int32_t* outDepth) {
    return probeLocalAudioFile(path, outHz, outDepth, nullptr, 0);
}

extern "C" int quantap_music_file_rate_is_file(const QuantapMusicFileRate* in) {
    if (in == nullptr) return 0;
    return in->hasLocation != 0 && in->locationBuf[0] != 0 ? 1 : 0;
}

extern "C" int quantap_music_file_rate_resolve_seed(QuantapMusicFileRate* io) {
    if (io == nullptr) return 0;
    io->hasSeed = 0;
    io->seedHz = 0;
    if (quantap_music_file_rate_is_file(io) == 0) return 0;
    double seed = 0;
    const int ok = quantap_music_file_seed_hz(
        kindOrEmpty(io->hasKind ? io->kindBuf : nullptr),
        io->hasScriptRate, io->scriptHz,
        io->hasBitRate, io->bitRate,
        io->hasProbedDepth, io->probedDepth,
        io->hasProbedRate, io->probedHz,
        &seed);
    if (ok == 0) return 0;
    io->hasSeed = 1;
    io->seedHz = seed;
    return 1;
}

extern "C" int quantap_music_file_rate_query_current(QuantapMusicFileRate* out) {
    if (out == nullptr) return 0;
    std::memset(out, 0, sizeof(*out));
    // location, sample rate, kind, bit rate — empty location means a stream.
    static const char* kSource =
        "tell application \"Music\"\n"
        "  try\n"
        "    set t to current track\n"
        "    set loc to \"\"\n"
        "    try\n"
        "      set loc to POSIX path of (location of t as alias)\n"
        "    end try\n"
        "    set sr to 0\n"
        "    try\n"
        "      set sr to sample rate of t\n"
        "    end try\n"
        "    set k to \"\"\n"
        "    try\n"
        "      set k to kind of t\n"
        "    end try\n"
        "    set br to 0\n"
        "    try\n"
        "      set br to bit rate of t\n"
        "    end try\n"
        "    return loc & (ASCII character 30) & (sr as text) & (ASCII character 30) "
        "& k & (ASCII character 30) & (br as text)\n"
        "  on error\n"
        "    return \"\"\n"
        "  end try\n"
        "end tell\n";
    char raw[1536];
    raw[0] = 0;
    const QuantapMusicAutomationScriptRun ran =
        quantap_music_automation_run(kSource, raw, sizeof(raw));
    if (ran.ok == 0 || raw[0] == 0) return 0;
    if (quantap_music_file_rate_parse_script(raw, out) == 0) return 0;
    if (quantap_music_file_rate_is_file(out) != 0) {
        double probed = 0;
        int32_t depth = 0;
        if (quantap_music_file_rate_probe_path(out->locationBuf, &probed, &depth) != 0) {
            out->hasProbedRate = 1;
            out->probedHz = probed;
            if (depth > 0) {
                out->hasProbedDepth = 1;
                out->probedDepth = depth;
            }
        }
        (void)quantap_music_file_rate_resolve_seed(out);
    }
    return 1;
}

extern "C" int quantap_music_file_rate_query_on_player_info(int playing) {
    return playing == 0 ? 1 : 0;
}

namespace {

void clearFileRateInfo(QuantapMusicPlayerInfo* info) {
    info->hasFilePath = 0;
    info->filePathBuf[0] = 0;
    info->hasKind = 0;
    info->kindBuf[0] = 0;
    info->hasSampleRate = 0;
    info->sampleRate = 0;
    info->hasBitRate = 0;
    info->bitRate = 0;
    info->hasProbedRate = 0;
    info->probedRate = 0;
    info->hasProbedDepth = 0;
    info->probedDepth = 0;
    info->hasFileSeed = 0;
    info->fileSeedHz = 0;
}

void applyFileRateToInfo(const QuantapMusicFileRate& rate, QuantapMusicPlayerInfo* info) {
    if (rate.hasLocation != 0) {
        info->hasFilePath = 1;
        copyCStrView(info->filePathBuf, sizeof(info->filePathBuf), rate.locationBuf);
    }
    if (rate.hasKind != 0) {
        info->hasKind = 1;
        copyCStrView(info->kindBuf, sizeof(info->kindBuf), rate.kindBuf);
    }
    if (rate.hasScriptRate != 0) {
        info->hasSampleRate = 1;
        info->sampleRate = rate.scriptHz;
    }
    if (rate.hasBitRate != 0) {
        info->hasBitRate = 1;
        info->bitRate = rate.bitRate;
    }
    if (rate.hasProbedRate != 0) {
        info->hasProbedRate = 1;
        info->probedRate = rate.probedHz;
    }
    if (rate.hasProbedDepth != 0) {
        info->hasProbedDepth = 1;
        info->probedDepth = rate.probedDepth;
    }
    if (rate.hasSeed != 0) {
        info->hasFileSeed = 1;
        info->fileSeedHz = rate.seedHz;
    }
}

} // namespace

extern "C" void quantap_music_player_info_attach_file_rate(QuantapMusicPlayerInfo* info) {
    if (info == nullptr) return;
    clearFileRateInfo(info);
    QuantapMusicFileRate rate{};
    if (quantap_music_file_rate_query_current(&rate) == 0) return;
    applyFileRateToInfo(rate, info);
}

extern "C" int quantap_music_player_info_attach_file_rate_from_location(
    QuantapMusicPlayerInfo* info, const char* path) {
    if (info == nullptr || path == nullptr || path[0] == '\0') return 0;
    struct statfs fs{};
    if (statfs(path, &fs) != 0 || (fs.f_flags & MNT_LOCAL) == 0) return 0;
    double probed = 0;
    int32_t depth = 0;
    char kindBuf[sizeof(QuantapMusicFileRate{}.kindBuf)]{};
    if (probeLocalAudioFile(path, &probed, &depth, kindBuf, sizeof(kindBuf)) == 0) return 0;
    QuantapMusicFileRate rate{};
    rate.hasLocation = 1;
    copyCStrView(rate.locationBuf, sizeof(rate.locationBuf), path);
    rate.hasProbedRate = 1;
    rate.probedHz = probed;
    if (depth > 0) {
        rate.hasProbedDepth = 1;
        rate.probedDepth = depth;
    }
    if (kindBuf[0] != '\0') {
        rate.hasKind = 1;
        copyCStrView(rate.kindBuf, sizeof(rate.kindBuf), kindBuf);
    }
    if (quantap_music_file_rate_resolve_seed(&rate) == 0) return 0;
    clearFileRateInfo(info);
    applyFileRateToInfo(rate, info);
    return 1;
}

extern "C" int quantap_music_park_origin_is_file(void) {
    return gOrigin.load(std::memory_order_relaxed) == quantapCaptureRateOriginFile ? 1 : 0;
}

extern "C" void quantap_music_note_park_seed_origin(int32_t origin, double hz) {
    gOrigin.store(origin, std::memory_order_relaxed);
    const double fileHz = origin == quantapCaptureRateOriginFile ? quantap_file_play_rate_hz(hz) : 0;
    const int hunt = std::isfinite(hz) && quantap_grid_hunt_rate_mask_bit(hz) >= 0;
    if (fileHz > 0 || hunt) {
        gHasOriginHz.store(1, std::memory_order_relaxed);
        gOriginHz.store(fileHz > 0 ? fileHz : hz, std::memory_order_relaxed);
    } else {
        gHasOriginHz.store(0, std::memory_order_relaxed);
        gOriginHz.store(0, std::memory_order_relaxed);
    }
}

extern "C" int32_t quantap_music_lock_rate_origin(double lockedHz) {
    const int hunt = std::isfinite(lockedHz) && quantap_grid_hunt_rate_mask_bit(lockedHz) >= 0;
    const int file = quantap_file_play_rate_hz(lockedHz) > 0;
    if (!hunt && !file) {
        return quantapCaptureRateOriginDiscovered;
    }
    const int32_t origin = gOrigin.load(std::memory_order_relaxed);
    if (origin != quantapCaptureRateOriginFile && origin != quantapCaptureRateOriginDB) {
        return quantapCaptureRateOriginDiscovered;
    }
    if (gHasOriginHz.load(std::memory_order_relaxed) == 0) {
        return quantapCaptureRateOriginDiscovered;
    }
    const double seed = gOriginHz.load(std::memory_order_relaxed);
    if (quantap_hal_rate_matches(seed, lockedHz) == 0) {
        return quantapCaptureRateOriginDiscovered;
    }
    return origin;
}

extern "C" void quantap_music_apply_play_kick(
    int hasFile, double fileHz, int historyEnabled, double storedHz) {
    double confirmed = 0;
    int32_t origin = quantapCaptureRateOriginDiscovered;
    const double filePlay = hasFile != 0 ? quantap_file_play_rate_hz(fileHz) : 0;
    if (filePlay > 0) {
        confirmed = filePlay;
        origin = quantapCaptureRateOriginFile;
    } else if (
        historyEnabled != 0 && std::isfinite(storedHz) && quantap_grid_hunt_rate_mask_bit(storedHz) >= 0) {
        confirmed = storedHz;
        origin = quantapCaptureRateOriginDB;
    }
    (void)quantap_source_to_sink_note_music_playing_at(confirmed);
    quantap_music_note_park_seed_origin(origin, confirmed);
}

extern "C" int32_t quantap_music_locked_source_origin(
    double lockedHz, int hasCurrent, int32_t current) {
    const int hunt = std::isfinite(lockedHz) && quantap_grid_hunt_rate_mask_bit(lockedHz) >= 0;
    const int file = quantap_file_play_rate_hz(lockedHz) > 0;
    if (!hunt && !file) {
        return -1;
    }
    const int32_t decided = quantap_music_lock_rate_origin(lockedHz);
    if (hasCurrent != 0 && (current == quantapCaptureRateOriginFile || current == quantapCaptureRateOriginDB)) {
        return current;
    }
    return decided;
}

extern "C" int32_t quantap_music_origin_after_history_enabled(
    int32_t current, int hasCurrent, int historyEnabled) {
    if (hasCurrent == 0) {
        return -1;
    }
    if (historyEnabled == 0 && current == quantapCaptureRateOriginDB) {
        return quantapCaptureRateOriginDiscovered;
    }
    return current;
}
