#include "SourceToSinkInternal.hpp"
#include "MusicPostLockBridge.h"
#include "SourceToSinkChrome.hpp"
#include "SourceToSinkClockTest.h"
#include <atomic>
#include "SourceToSinkSettingsLog.hpp"
#include "AudioDeadlinePolicy.h"
#include "AudioHALProperty.hpp"
#include "DACAUHALBridge.h"
#include "LocalDACProgramInternal.hpp"
#include "DACDeadline.h"
#include "DACControl.h"
#include "DSPBlock.h"
#include "DSPKernelBridge.h"
#include "DSPQuantizer.h"
#include "LivePipelineBridge.h"
#include "MixClockPlan.hpp"
#include "PolicyTables.h"
#include "MixPlaybackBridge.h"
#include "TapHALBridge.h"
#include "MixHALBridge.h"
#include "LocalDACProgram.h"
#include "GridHuntListen.h"
#include "TapPath.h"
#include "TapPathHandoff.h"
#include "AudioTimingAcc.hpp"
#include "PCMRingBridge.h"
#include "QuantapRTLog.h"
#include <CoreFoundation/CoreFoundation.h>
#include "FixedText.hpp"
#include "TapInstallDescription.h"
#include <cmath>
#include <time.h>
#include <cstdio>
#include <cstring>
#include <libproc.h>

#if QUANTAP_TEST_HOOKS

namespace {

std::atomic<int32_t> gTestDSPSet{0};
std::atomic<int32_t> gTestSourceSet{0};
QuantapSourceToSinkDSPChrome gTestDSP{};
QuantapSourceToSinkSourceChrome gTestSource{};

} // namespace

#endif

namespace quantap {
namespace sourcesink {

bool copyTestDSPChrome(QuantapSourceToSinkDSPChrome* out) {
#if QUANTAP_TEST_HOOKS
    if (out == nullptr || gTestDSPSet.load(std::memory_order_acquire) == 0) {
        return false;
    }
    *out = gTestDSP;
    return true;
#else
    (void)out;
    return false;
#endif
}

bool copyTestSourceChrome(QuantapSourceToSinkSourceChrome* out) {
#if QUANTAP_TEST_HOOKS
    if (out == nullptr || gTestSourceSet.load(std::memory_order_acquire) == 0) {
        return false;
    }
    *out = gTestSource;
    return true;
#else
    (void)out;
    return false;
#endif
}

} // namespace sourcesink
} // namespace quantap

extern "C" void quantap_source_to_sink_test_clear_slots(void) {
    quantap::sourcesink::testClearSlots();
}

extern "C" void quantap_source_to_sink_test_set_chrome(
    const QuantapSourceToSinkDSPChrome* dsp,
    const QuantapSourceToSinkSourceChrome* source) {
#if QUANTAP_TEST_HOOKS
    gTestDSPSet.store(0, std::memory_order_release);
    gTestSourceSet.store(0, std::memory_order_release);
    if (dsp != nullptr) {
        gTestDSP = *dsp;
        gTestDSPSet.store(1, std::memory_order_release);
    }
    if (source != nullptr) {
        gTestSource = *source;
        gTestSourceSet.store(1, std::memory_order_release);
    }
#else
    (void)dsp;
    (void)source;
#endif
}

#if QUANTAP_TEST_HOOKS

namespace {

int gClockOn = 0;
int gClockCount = 0;
double gClockRates[16] = {};
int gMusicRestartOn = 0;
int gMusicRestartAccess = 0;
int gMusicRestartHasPos = 0;
double gMusicRestartPos = 0;
int gMusicRestartPlayOK = 1;
int gMusicRestartSeeks = 0;
int gMusicRestartStickAfter = 1;
int gMusicRestartScriptResult = 2;
int gMusicPlayZeroCount = 0;
int gMusicRestartPlays = 0;
int gMusicRestartLastRetries = 0;
int gMusicRestartLastOutcome = 0;
[[maybe_unused]] int gMusicRestartLastHasPos = 0;
int gMusicRestartLastSuccess = 0;
double gMusicRestartLastPos = 0;
QuantapSourceToSinkTestInterleave gInterleave = nullptr;
void* gInterleaveCtx = nullptr;
int gMusicRunningHook = -1;
int gNativeRunner = 0;

} // namespace

namespace quantap {
namespace sourcesink {

void testInterleave(int point) {
    if (gInterleave != nullptr) {
        gInterleave(gInterleaveCtx, point);
    }
}

void testNoteOutputClock(double rate) {
    if (gClockOn == 0) {
        return;
    }
    if (gClockCount < 16) {
        gClockRates[gClockCount] = rate;
    }
    gClockCount += 1;
}

int testMusicRunning() { return gMusicRunningHook; }

int testHasMusicRestartHook() { return gMusicRestartOn; }

int testIsNativeRunner() { return gNativeRunner; }

void testProbeMusicRestart(int* accessOut, int* hasPosOut, double* posOut) {
    if (accessOut != nullptr) *accessOut = gMusicRestartAccess;
    if (hasPosOut != nullptr) *hasPosOut = gMusicRestartHasPos;
    if (posOut != nullptr) *posOut = gMusicRestartPos;
}

void testRunMusicRestart(int* accessOut, int* hasPosOut, double* posOut, int* playOKOut) {
    testProbeMusicRestart(accessOut, hasPosOut, posOut);
    if (playOKOut != nullptr) *playOKOut = gMusicRestartPlayOK;
    if (gMusicRestartAccess == 0 && (!gMusicRestartHasPos || gMusicRestartPos > 0.25)) {
        gMusicPlayZeroCount += 1;
        gMusicRestartSeeks += 1;
        if (gMusicRestartStickAfter > 0 && gMusicRestartSeeks >= gMusicRestartStickAfter) {
            gMusicRestartHasPos = 1;
            gMusicRestartPos = 0;
        }
    }
}

int testRunMusicPlayAfterRestart() {
    gMusicRestartPlays += 1;
    return gMusicRestartPlayOK;
}

int testMusicRestartScriptResult() { return gMusicRestartScriptResult; }

void testNotePlayFromZeroResult(int hasPos, double pos, int retries, int outcome) {
    gMusicRestartLastHasPos = hasPos != 0 ? 1 : 0;
    gMusicRestartLastPos = pos;
    gMusicRestartLastRetries = retries;
    gMusicRestartLastOutcome = outcome;
    gMusicRestartLastSuccess =
        (outcome == quantapMusicPostLockOutcomeRestarted ||
         outcome == quantapMusicPostLockOutcomeSkippedAlreadyAtZero)
            ? 1
            : 0;
}

} // namespace sourcesink
} // namespace quantap

extern "C" void quantap_sourcesink_test_clock_reset(void) {
    gClockCount = 0;
    for (int i = 0; i < 16; ++i) {
        gClockRates[i] = 0;
    }
    gMusicPlayZeroCount = 0;
    gMusicRestartPlays = 0;
    gMusicRestartSeeks = 0;
    gMusicRestartLastRetries = 0;
    gMusicRestartLastOutcome = 0;
    gMusicRestartLastHasPos = 0;
    gMusicRestartLastSuccess = 0;
    gMusicRestartLastPos = 0;
}

extern "C" void quantap_sourcesink_test_clock_enable(int on) {
    gClockOn = on ? 1 : 0;
    if (on == 0) {
        quantap_sourcesink_test_clock_reset();
        gMusicRestartOn = 0;
    }
}

extern "C" int quantap_sourcesink_test_clock_count(void) { return gClockCount; }

extern "C" int quantap_sourcesink_test_clock_copy_rates(double* out, int cap) {
    const int n = gClockCount < 16 ? gClockCount : 16;
    const int use = n < cap ? n : cap;
    if (out != nullptr) {
        for (int i = 0; i < use; ++i) {
            out[i] = gClockRates[i];
        }
    }
    return n;
}

extern "C" void quantap_sourcesink_test_music_restart_enable(
    int on,
    int accessCode,
    int hasPos,
    double posSeconds,
    int playOK) {
    gMusicRestartOn = on ? 1 : 0;
    gMusicRestartAccess = accessCode;
    gMusicRestartHasPos = hasPos ? 1 : 0;
    gMusicRestartPos = posSeconds;
    gMusicRestartPlayOK = playOK ? 1 : 0;
    gMusicPlayZeroCount = 0;
    gMusicRestartPlays = 0;
    gMusicRestartSeeks = 0;
    gMusicRestartStickAfter = 1;
    gMusicRestartScriptResult = 2;
    gMusicRestartLastRetries = 0;
    gMusicRestartLastOutcome = 0;
    gMusicRestartLastHasPos = 0;
    gMusicRestartLastSuccess = 0;
    gMusicRestartLastPos = 0;
}

extern "C" void quantap_sourcesink_test_music_restart_set_stick_after(int seeks) {
    gMusicRestartStickAfter = seeks;
}

extern "C" void quantap_sourcesink_test_music_restart_set_script_result(int result) {
    gMusicRestartScriptResult = result;
}

extern "C" int quantap_sourcesink_test_play_from_zero_count(void) { return gMusicPlayZeroCount; }
extern "C" int quantap_sourcesink_test_play_after_restart_count(void) { return gMusicRestartPlays; }

extern "C" int quantap_sourcesink_test_play_from_zero_retries(void) { return gMusicRestartLastRetries; }

extern "C" int quantap_sourcesink_test_play_from_zero_outcome(void) { return gMusicRestartLastOutcome; }

extern "C" int quantap_sourcesink_test_play_from_zero_succeeded(void) { return gMusicRestartLastSuccess; }

extern "C" double quantap_sourcesink_test_play_from_zero_position(void) { return gMusicRestartLastPos; }

extern "C" void quantap_sourcesink_test_set_interleave(QuantapSourceToSinkTestInterleave fn, void* ctx) {
    gInterleave = fn;
    gInterleaveCtx = fn != nullptr ? ctx : nullptr;
}

extern "C" void quantap_sourcesink_test_set_music_running(int running) {
    gMusicRunningHook = running;
}

extern "C" void quantap_sourcesink_test_set_native_runner(int on) { gNativeRunner = on != 0 ? 1 : 0; }

#endif
