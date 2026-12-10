#pragma once

#include "QuantapTestHooks.h"

#include <stdint.h>

#if QUANTAP_TEST_HOOKS

#include "QuantapCBridge.h"

QUANTAP_EXTERN_C_BEGIN

int quantap_mix_hal_test_try_set(uint32_t device, double rate, int32_t* status);
int quantap_mix_hal_test_try_get(uint32_t device, double* out_rate, int32_t* status);

QUANTAP_EXTERN_C_END

#endif /* QUANTAP_TEST_HOOKS */
