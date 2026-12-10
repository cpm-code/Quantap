#pragma once

#include "LocalDACProgram.h"
#include "QuantapTestHooks.h"

#if QUANTAP_TEST_HOOKS

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_EXTERN_C_BEGIN

void quantap_local_dac_program_test_reset(void);
void quantap_local_dac_program_test_enable(int on);
void quantap_local_dac_program_test_set_nominal(int has, double hz);
void quantap_local_dac_program_test_set_physical(int has, double hz, int bits);
void quantap_local_dac_program_test_set_rates(const double* _Nullable rates, int count);
void quantap_local_dac_program_test_set_loopback(int on);
void quantap_local_dac_program_test_copy_ops(char* _Nullable out, int cap);
void quantap_local_dac_program_test_set_physical_follows_nominal(int on);
void quantap_local_dac_program_test_set_physical_accepts_set(int on);
void quantap_local_dac_program_test_reset_skip(void);
void quantap_local_dac_program_test_copy_skip(QuantapOutputClockSkipView* _Nullable out);
void quantap_local_dac_program_test_copy_buffer_frames(uint32_t* _Nullable frames);

QUANTAP_EXTERN_C_END

#endif
