#pragma once

#include "QuantapCBridge.h"

QUANTAP_EXTERN_C_BEGIN

enum {
    quantapDACQuitStepMute = 1,
    quantapDACQuitStepStop = 2,
    quantapDACQuitStepRestore = 4
};

typedef struct QuantapDACQuitCloseState {
    int muted;
    int stopped;
    int restored;
} QuantapDACQuitCloseState;

#if defined(__cplusplus) || !defined(__OBJC__)
/// 1 if `step` is legal given `state`; updates state on success.
int quantap_dac_quit_close_apply_step(QuantapDACQuitCloseState* state, int step);
#endif

typedef void (*QuantapDACQuitCloseFn)(void);

/// Mute and hold, stop the live DAC path, then restore System Default. Idempotent.
void quantap_dac_quit_close(void);

#if defined(__cplusplus) || !defined(__OBJC__)
/// Install atexit + SIGTERM dispatch source. `close == NULL` uses `quantap_dac_quit_close`.
void quantap_dac_quit_hooks_install(QuantapDACQuitCloseFn close);

/// Run the installed close (tests, and the SIGTERM source).
void quantap_dac_quit_hooks_fire(void);
#endif

QUANTAP_EXTERN_C_END
