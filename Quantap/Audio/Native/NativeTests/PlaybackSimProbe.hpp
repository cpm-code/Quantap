#pragma once

// Playback simulator oracle: 997 Hz tone pitch detects old-plan stale audio.

#include "PolicyTables.h"

#include <AudioToolbox/AudioToolbox.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace quantap::playback_sim {

constexpr double kToneHz = 997.0;
constexpr double kToneAmp = 0.5;
constexpr double kSchmitt = 0.1;
constexpr double kHalfPeak = 0.25; // a half-period counts only near full level
constexpr double kPitchTol = 0.05;
constexpr int kOffPitchRun = 3;
constexpr size_t kOffPitchSample = 16; // off half-periods sampled for the reported pitch
constexpr double kSilent = 0.01;

struct Digest {
    uint64_t hash = 0xcbf29ce484222325ULL;
    void add(const void* bytes, size_t count) {
        const auto* p = static_cast<const uint8_t*>(bytes);
        for (size_t i = 0; i < count; ++i) {
            hash ^= p[i];
            hash *= 0x100000001b3ULL;
        }
    }
    void addText(const std::string& s) { add(s.data(), s.size()); }
};

inline double decodeSample(const AudioStreamBasicDescription& f, const AudioBufferList* abl, int frame, int ch) {
    const bool planar = (f.mFormatFlags & kAudioFormatFlagIsNonInterleaved) != 0;
    const int channels = f.mChannelsPerFrame > 0 ? static_cast<int>(f.mChannelsPerFrame) : 2;
    const int bpf = static_cast<int>(f.mBytesPerFrame);
    const int container = planar ? bpf : bpf / channels;
    const int buf = planar ? ch : 0;
    if (buf >= static_cast<int>(abl->mNumberBuffers) || abl->mBuffers[buf].mData == nullptr || container <= 0) return 0;
    const auto* base = static_cast<const uint8_t*>(abl->mBuffers[buf].mData);
    const uint8_t* p = base + (static_cast<size_t>(frame) * bpf) + (planar ? 0 : static_cast<size_t>(ch) * container);
    if ((f.mFormatFlags & kAudioFormatFlagIsFloat) != 0) {
        float v = 0;
        std::memcpy(&v, p, sizeof(v));
        return v;
    }
    uint64_t uword = 0;
    std::memcpy(&uword, p, static_cast<size_t>(std::min(container, 8)));
    const int containerBits = container * 8;
    int64_t word = (static_cast<int64_t>(uword) << (64 - containerBits)) >> (64 - containerBits);
    const int bits = f.mBitsPerChannel > 0 ? static_cast<int>(f.mBitsPerChannel) : containerBits;
    if ((f.mFormatFlags & kAudioFormatFlagIsAlignedHigh) != 0 && bits < containerBits) word >>= (containerBits - bits);
    return static_cast<double>(word) / std::ldexp(1.0, bits - 1);
}

struct Violation {
    bool hit = false;
    uint64_t tNs = 0;
    std::string what;
    /// I1: measured pitch / 997 Hz and implied source byte rate.
    double ratio = 0;
    double impliedHz = 0;
};

class Probe {
  public:
    void noteAction(uint64_t tNs, const std::string& label) {
        mActions.push_back({tNs, label, 0, false});
        mPending = true;
        log(tNs, "act " + label);
    }

    void onRender(uint64_t tNs, double rate, const double* left, const double* right, int frames) {
        const double dtNs = 1e9 / rate;
        for (int i = 0; i < frames; ++i) {
            const double t = static_cast<double>(tNs) + i * dtNs;
            const double x = left[i];
            const bool quiet = std::fabs(x) < kSilent && std::fabs(right[i]) < kSilent;
            mSilentFrames = quiet ? mSilentFrames + 1 : 0;
            if (mSourceSilent && mSilentFrames > mMaxSilentRunFrames) mQuietSeen = true;
            if (!quiet && mSourceBack && (mQuietSeen || ++mBackFrames > 2 * rate)) {
                mSourceSilent = mSourceBack = mQuietSeen = false;
            }
            if (mSilentFrames > mMaxSilentRunFrames) noteSilence(static_cast<uint64_t>(t));
            mPeak = std::max(mPeak, std::fabs(x));
            const int next = x > kSchmitt ? 1 : (x < -kSchmitt ? -1 : mState);
            if (next != mState && next != 0) {
                if (mState != 0 && mLastEdgeNs > 0) onHalfPeriod(static_cast<uint64_t>(t), (t - mLastEdgeNs) * 1e-9, rate);
                mLastEdgeNs = t;
                mPeak = 0;
            }
            mState = next;
        }
    }

    /// Suppresses I5 during intentional source silence until silence reaches DAC (or 2 s).
    void setSourceSilent(bool on) {
        if (on) {
            if (!mSourceSilent) mQuietSeen = false;
            mSourceSilent = true;
            mSourceBack = false;
            mBackFrames = 0;
        } else {
            mSourceBack = mSourceSilent;
        }
    }

    /// I5 window: silence longer than this many frames (one DAC period) fails.
    void setSilenceLimit(int frames) { mMaxSilentRunFrames = frames; }

    const Violation& offPitch() const { return mOffPitch; }
    const Violation& silence() const { return mSilence; }
    double ttfaSeconds(size_t i) const {
        if (i >= mActions.size() || !mActions[i].done) return -1;
        return static_cast<double>(mActions[i].firstGoodNs - mActions[i].tNs) * 1e-9;
    }
    size_t actionCount() const { return mActions.size(); }
    int goodHalfPeriods() const { return mGood; }
    int offHalfPeriods() const { return mOff; }
    uint64_t digest() const { return mDigest.hash; }
    void addToDigest(const void* bytes, size_t n) { mDigest.add(bytes, n); }

    void log(uint64_t tNs, const std::string& line) {
        char head[32];
        std::snprintf(head, sizeof(head), "%9.3fms ", static_cast<double>(tNs) * 1e-6);
        mEvents.push_back(head + line);
        mDigest.addText(mEvents.back());
    }
    void dumpTail(FILE* out, size_t n = 20) const {
        const size_t from = mEvents.size() > n ? mEvents.size() - n : 0;
        for (size_t i = from; i < mEvents.size(); ++i) std::fprintf(out, "  | %s\n", mEvents[i].c_str());
    }

  private:
    struct Action {
        uint64_t tNs;
        std::string label;
        uint64_t firstGoodNs;
        bool done;
    };

    void onHalfPeriod(uint64_t endNs, double seconds, double rate) {
        if (mPeak < kHalfPeak || seconds <= 0) return;
        const double hz = 0.5 / seconds;
        if (std::fabs(hz - kToneHz) <= kPitchTol * kToneHz) {
            mGood += 1;
            mOffRun = 0;
            mOffLive = false;
            if (mPending && !mActions.empty()) {
                mActions.back().firstGoodNs = endNs;
                mActions.back().done = true;
                mPending = false;
            }
            return;
        }
        mOff += 1;
        mOffRun += 1;
        // The first off interval straddles the seam; average the next few.
        if (mOffRun == 1) mRunHz.clear();
        if (mOffRun > 1 && mRunHz.size() < kOffPitchSample) mRunHz.push_back(hz);
        if (mOffRun == kOffPitchRun && !mOffPitch.hit) {
            mOffPitch.hit = true;
            mOffPitch.tNs = endNs;
            mOffLive = true;
        }
        if (mOffLive && mRunHz.size() <= kOffPitchSample) {
            double periods = 0;
            for (double h : mRunHz) periods += 1.0 / h;
            const double meanHz = static_cast<double>(mRunHz.size()) / periods;
            mOffPitch.ratio = meanHz / kToneHz;
            mOffPitch.impliedHz = rate / mOffPitch.ratio;
            char buf[192];
            std::snprintf(buf, sizeof(buf),
                          "I1 old-plan audio: %d half-periods at %.1f Hz (x%.2f) on a %.0f Hz DAC = %.0f Hz bytes",
                          static_cast<int>(mRunHz.size()), meanHz, mOffPitch.ratio, rate, mOffPitch.impliedHz);
            mOffPitch.what = buf;
            if (mOffRun == kOffPitchRun) log(endNs, buf);
            if (mRunHz.size() == kOffPitchSample) mOffLive = false;
        }
    }

    void noteSilence(uint64_t tNs) {
        if (mPending || mSourceSilent || mSilence.hit || mGood == 0) return;
        char buf[128];
        std::snprintf(buf, sizeof(buf), "I5 silent %d frames while TAP feeds tone", mSilentFrames);
        mSilence = {true, tNs, buf};
        log(tNs, buf);
    }

    std::vector<Action> mActions;
    std::vector<std::string> mEvents;
    Digest mDigest;
    Violation mOffPitch;
    Violation mSilence;
    bool mPending = false;
    bool mSourceSilent = false;
    bool mSourceBack = false;
    bool mQuietSeen = false;
    double mBackFrames = 0;
    int mState = 0;
    double mLastEdgeNs = 0;
    double mPeak = 0;
    int mOffRun = 0;
    bool mOffLive = false;
    std::vector<double> mRunHz;
    int mGood = 0;
    int mOff = 0;
    int mSilentFrames = 0;
    int mMaxSilentRunFrames = 512;
};

} // namespace quantap::playback_sim
