#pragma once

#include "HostHuntPackCallbacks.h"

const QuantapHostHuntPack* huntPackHostTable();

inline void huntPackLog(void* ctx, int amount, const char* message) {
    const QuantapHostHuntPack* host = huntPackHostTable();
    if (host != nullptr && host->logMixClock != nullptr && message != nullptr) {
        host->logMixClock(ctx, amount, message);
    }
}

void huntPackRunPark(void* ctx, QuantapHuntPackParkArgs* args);
void huntPackRunArm(void* ctx);
void huntPackRunRebuild(void* ctx, QuantapHuntPackRebuildArgs* args);
void huntPackRunStamp(void* ctx, const QuantapHuntPackStampArgs* args);
void huntPackRunApplyNative(void* ctx, const QuantapHuntPackNativeArgs* args);
void huntPackRunRefreshTap(void* ctx, const QuantapHuntPackRefreshTapArgs* args);
void huntPackRunRefreshMusic(void* ctx, const QuantapHuntPackRefreshMusicArgs* args);
