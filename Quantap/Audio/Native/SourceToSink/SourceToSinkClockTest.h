#pragma once

#include "QuantapTestHooks.h"

#ifdef __cplusplus
namespace quantap {
namespace sourcesink {
enum : int {
    kConfigureOnAssembled = 1,
    kConfigureOffWiped = 2,
};
} // namespace sourcesink
} // namespace quantap
#endif

#if QUANTAP_TEST_HOOKS

#ifdef __cplusplus
namespace quantap {
namespace sourcesink {
void testInterleave(int point);
void testNoteOutputClock(double rate);
int testHasMusicRestartHook();
int testIsNativeRunner();
void testProbeMusicRestart(int* accessOut, int* hasPosOut, double* posOut);
void testRunMusicRestart(int* accessOut, int* hasPosOut, double* posOut, int* playOKOut);
int testRunMusicPlayAfterRestart();
int testMusicRestartScriptResult();
void testNotePlayFromZeroResult(int hasPos, double pos, int retries, int outcome);
int testMusicRunning();
} // namespace sourcesink
} // namespace quantap

extern "C" {
#endif

void quantap_sourcesink_test_set_music_running(int running);
void quantap_sourcesink_test_set_native_runner(int on);
void quantap_sourcesink_test_clock_reset(void);
void quantap_sourcesink_test_clock_enable(int on);
int quantap_sourcesink_test_clock_count(void);
int quantap_sourcesink_test_clock_copy_rates(double* out, int cap);
void quantap_sourcesink_test_music_restart_enable(int on, int accessCode, int hasPos, double posSeconds, int playOK);
void quantap_sourcesink_test_music_restart_set_stick_after(int seeks);
void quantap_sourcesink_test_music_restart_set_script_result(int result);
int quantap_sourcesink_test_play_from_zero_count(void);
int quantap_sourcesink_test_play_after_restart_count(void);
int quantap_sourcesink_test_play_from_zero_retries(void);
int quantap_sourcesink_test_play_from_zero_outcome(void);
int quantap_sourcesink_test_play_from_zero_succeeded(void);
double quantap_sourcesink_test_play_from_zero_position(void);
typedef void (*QuantapSourceToSinkTestInterleave)(void* ctx, int point);
void quantap_sourcesink_test_set_interleave(QuantapSourceToSinkTestInterleave fn, void* ctx);
void quantap_sourcesink_test_power_notify_reset(void);
void quantap_sourcesink_test_power_notify_force_fail(int fail);
int quantap_sourcesink_test_power_notify_installed(void);
int quantap_sourcesink_test_power_notify_attempts(void);

#ifdef __cplusplus
}
#endif

#else

#ifdef __cplusplus
namespace quantap {
namespace sourcesink {
inline void testInterleave(int) {}
inline int testMusicRunning() { return -1; }
} // namespace sourcesink
} // namespace quantap
inline void quantap_sourcesink_test_set_music_running(int) {}
#endif

#endif
