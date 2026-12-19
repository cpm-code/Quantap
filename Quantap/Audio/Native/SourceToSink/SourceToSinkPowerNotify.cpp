#include "SourceToSinkClockTest.h"
#include "PolicyTablesSourceToSink.h"
#include "QuantapRTLog.h"
#include "SourceToSinkInternal.hpp"
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/IOMessage.h>
#include <IOKit/pwr_mgt/IOPMLib.h>
#include <atomic>
#include <mutex>

#if !defined(QUANTAP_NATIVE_CPP_TEST)
namespace quantap {
namespace sourcesink {
namespace power {

io_connect_t gPowerRoot = 0;

void systemPowerCallback(void*, io_service_t, natural_t messageType, void* argument) {
    const intptr_t note = (intptr_t)argument;
    if (messageType == kIOMessageCanSystemSleep) {
        IOAllowPowerChange(gPowerRoot, note);
        return;
    }
    if (messageType == kIOMessageSystemWillSleep) {
        quantap_sourcesink_note_system_power(1);
        IOAllowPowerChange(gPowerRoot, note);
        return;
    }
    if (messageType == kIOMessageSystemHasPoweredOn) {
        quantap_sourcesink_note_system_power(0);
    }
}

} // namespace power
} // namespace sourcesink
} // namespace quantap
#endif

extern "C" int quantap_sourcesink_power_notify_keep(int rootConnected, int portReady) {
    return (rootConnected != 0 && portReady != 0) ? 1 : 0;
}

extern "C" void quantap_sourcesink_note_system_power(int asleep) {
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMusic, "play power asleep=%d", asleep != 0 ? 1 : 0);
    quantap::sourcesink::noteSystemPower(quantap::sourcesink::live(), asleep);
}

namespace {
std::atomic<int> gPowerNotifyInstalled{0};
std::mutex gPowerNotifyLock;
#if defined(QUANTAP_NATIVE_CPP_TEST)
int gPowerNotifyAttempts = 0;
int gPowerNotifyForceFail = 0;
#endif
} // namespace

extern "C" void quantap_sourcesink_install_system_power_notify(void) {
    if (gPowerNotifyInstalled.load(std::memory_order_acquire) != 0) {
        return;
    }
    std::lock_guard<std::mutex> guard(gPowerNotifyLock);
    if (gPowerNotifyInstalled.load(std::memory_order_relaxed) != 0) {
        return;
    }
#if defined(QUANTAP_NATIVE_CPP_TEST)
    gPowerNotifyAttempts += 1;
    if (gPowerNotifyForceFail != 0) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMusic, "play power register-fail");
        return;
    }
    gPowerNotifyInstalled.store(1, std::memory_order_release);
#else
    IONotificationPortRef port = nullptr;
    io_object_t notifier = 0;
    using quantap::sourcesink::power::gPowerRoot;
    using quantap::sourcesink::power::systemPowerCallback;
    gPowerRoot = IORegisterForSystemPower(nullptr, &port, systemPowerCallback, &notifier);
    if (quantap_sourcesink_power_notify_keep(gPowerRoot != 0 ? 1 : 0, port != nullptr ? 1 : 0) == 0) {
        if (notifier != 0) {
            IOObjectRelease(notifier);
        }
        if (port != nullptr) {
            IONotificationPortDestroy(port);
        }
        if (gPowerRoot != 0) {
            IOServiceClose(gPowerRoot);
            gPowerRoot = 0;
        }
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMusic, "play power register-fail");
        return;
    }
    CFRunLoopAddSource(CFRunLoopGetMain(), IONotificationPortGetRunLoopSource(port), kCFRunLoopCommonModes);
    gPowerNotifyInstalled.store(1, std::memory_order_release);
#endif
}

#if defined(QUANTAP_NATIVE_CPP_TEST)
extern "C" void quantap_sourcesink_test_power_notify_reset(void) {
    std::lock_guard<std::mutex> guard(gPowerNotifyLock);
    gPowerNotifyInstalled.store(0, std::memory_order_release);
    gPowerNotifyAttempts = 0;
    gPowerNotifyForceFail = 0;
}

extern "C" void quantap_sourcesink_test_power_notify_force_fail(int fail) {
    std::lock_guard<std::mutex> guard(gPowerNotifyLock);
    gPowerNotifyForceFail = fail != 0 ? 1 : 0;
}

extern "C" int quantap_sourcesink_test_power_notify_installed(void) {
    std::lock_guard<std::mutex> guard(gPowerNotifyLock);
    return gPowerNotifyInstalled.load(std::memory_order_acquire);
}

extern "C" int quantap_sourcesink_test_power_notify_attempts(void) {
    std::lock_guard<std::mutex> guard(gPowerNotifyLock);
    return gPowerNotifyAttempts;
}
#endif
