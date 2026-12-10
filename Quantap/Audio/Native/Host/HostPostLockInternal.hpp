#pragma once

#include "HostPostLockCallbacks.h"

const QuantapHostPostLock* hostPostLockCallbacks();
int hostPostLockReady();

void hostPostLockSleep(void* session, uint64_t ns);
uint64_t hostPostLockRoundNs(double seconds);
int hostPostLockAttempts(double timeoutSeconds, double pollSeconds);
int hostPostLockCancelled(void* session);

void hostPostLockLog(void* session, const char* line);

int hostPostLockWaitDAC(void* session, const QuantapHostPostLockPipe* pipe, int* localMode);
