#pragma once

#include <atomic>
#include <cstdint>

#include "MixClockControl.h"
#include "MixClockWriteExecutionBridge.h"
#include "RTHandoff.hpp"
#include "UnfairLock.hpp"

#include "ControlClock.hpp"
#include "ControlHALPort.hpp"
#include "SystemOutputRoute.hpp"

struct QuantapTapPath;

namespace quantap {
namespace control {

class MixClockPlan {
  public:
    MixClockPlan(HALPort& hal, Clock& clock);

    void setSystemOutputRoute(SystemOutputRoute* route) { mSystemOutput = route; }

    struct Result {
        double mix = 0;
        int32_t mDidSet = 0;
        int32_t mStatus = 0;
    };

    Result run(const QuantapControlMixClockRequestPayload& req);
    void bindTap(QuantapTapPath* path);
    void setTapNativeHz(double hz, double guardHz);
    void resetLedger();
    void setRoute(const QuantapMixClockRoute& r) {
        quantap::support::UnfairLockGuard lock(mRouteWriteMu);
        mRoute.write(r);
    }

    void noteLoopbackHz(double hz) { mLoopbackHz.store(hz, std::memory_order_relaxed); }
    double loopbackHz() const { return mLoopbackHz.load(std::memory_order_relaxed); }
    uint64_t mintHuntEpoch() {
        return mHuntEpoch.fetch_add(1, std::memory_order_acq_rel) + 1;
    }
    uint64_t huntEpoch() const { return mHuntEpoch.load(std::memory_order_acquire); }
    bool huntEpochMatches(uint64_t epoch) const {
        return epoch == 0 || huntEpoch() == epoch;
    }
    void publishSnapshot();
    QuantapMixClockSnapshot readSnapshot() const;

  private:
    struct Ledger {
        uint32_t hopsSinceStart = 0;
        int32_t visitedCount = 0;
        int32_t visitedHz[quantapMixClockLedgerSlots]{};
        int32_t mHasLastVisit = 0;
        QuantapMixHopVisit mLastVisit{};
    };

    bool deviceSupportsRate(const QuantapMixClockDeviceFacts& dev, double want) const;
    uint32_t pickMixDeviceWhenNoLoopback(const QuantapMixClockRoute& route, double want) const;
    void clearHopStamps();
    void recordVisit(double targetHz);
    int32_t configureTapBufferForHop(double mix, double want);
    bool collectAndApplyMixTargets(
        const QuantapControlMixClockRequestPayload& req,
        double want,
        double minRate,
        double mix,
        int maySet,
        int already,
        Result& out,
        int& didSet);
    void logMixClockDidSet(double want);
    void emitMixClockLog(
        int maySetAuthority,
        int didSet,
        double want,
        double mix,
        int authorityCode,
        int already);

    HALPort& mHAL;
    Clock& mClock;
    SystemOutputRoute* mSystemOutput = nullptr;
    int32_t mRouteRetry = 0;
    quantap::support::UnfairLock mRouteWriteMu;
    Seqlock<QuantapMixClockRoute> mRoute;
    QuantapMixClockRoute mLastRoute{};
    std::atomic<double> mLoopbackHz{0};
    std::atomic<uint64_t> mHuntEpoch{0};
    QuantapMixClockLogState mLog{};
    uint64_t mLastDisplayTimerNs = 0;
    QuantapTapPath* mTap = nullptr;
    Ledger mLedger{};
    Seqlock<QuantapMixClockSnapshot> mPublished;
    uint64_t mHopStamps[quantapMixHopStampSlots]{};
    QuantapTapSourceSnapshot mSourceAtMixSet{};
    uint64_t mMixSetHostNs = 0;
    uint32_t mIOBufferFrames = 0;
    int32_t mIOBufferStatus = 0;
};

} // namespace control
} // namespace quantap
