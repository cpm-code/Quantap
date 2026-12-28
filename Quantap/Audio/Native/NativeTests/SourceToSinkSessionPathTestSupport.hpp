#pragma once

#include "Control.h"
#include "DACAUHALBridgeTest.h"
#include "DACDeadline.h"
#include "DACDeadlineInternal.hpp"
#include "DSPBlock.h"
#include "LocalDACProgramTest.h"
#include "NativeTestAssert.hpp"
#include "MixHALBridge.h"
#include "TapHALBridge.h"
#include "SourceToSink.h"
#include "SourceToSinkClockTest.h"
#include "QuantapNow.h"
#include "SourceToSinkInternal.hpp"
#include "PCMFanoutRT.h"
#include "PCMRingBridge.h"
#include "PolicyTables.h"
#include "SessionExecutionPlayPath.h"

#include <cmath>
#include <cstring>
#include <vector>

namespace quantap::sourcesink::session_path_test {

constexpr uint32_t kOut = 77;
constexpr uint32_t kMix = 41;
constexpr double kLock44 = kPCMRate44100;
constexpr double kLock48 = kPCMRate48000;
constexpr int kL = 16;
constexpr char kHuntMark = 'H';
constexpr char kOldMark = 'A';
constexpr char kNewMark = 'B';

inline QuantapControl*& harnessControl() {
    static QuantapControl* control = nullptr;
    return control;
}

inline void bindHarnessLoop(Slot& slot) {
    if (slot.loop != nullptr) {
        return;
    }
    QuantapControl* control = harnessControl();
    if (control == nullptr) {
        return;
    }
    slot.control = control;
    slot.loop = &control->loop;
}

inline void enableHarness() {
    quantap_local_dac_program_test_reset();
    quantap_local_dac_program_test_enable(1);
    quantap_local_dac_program_test_set_physical_follows_nominal(1);
    quantap_local_dac_program_test_set_nominal(1, kPCMRate48000);
    quantap_local_dac_program_test_set_physical(1, kPCMRate48000, 24);
    const double rates[] = {
        kPCMRate44100, kPCMRate48000, kPCMRate88200, kPCMRate96000, kPCMRate176400,
        192000.0, 352800.0, 384000.0, 705600.0, 768000.0};
    quantap_local_dac_program_test_set_rates(rates, 10);
    quantap_dac_auhal_test_enable(1);
    quantap_mix_hal_test_enable(1);
    (void)quantap_mix_hal_test_set(kMix, kPCMRate48000);
    quantap_mix_hal_test_set_name(kMix, "BlackHole 2ch");
    if (harnessControl() == nullptr) {
        harnessControl() = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    }
    quantap_sourcesink_test_clock_enable(1);
    quantap_sourcesink_test_clock_reset();
}

inline void disableHarness() {
    if (harnessControl() != nullptr) {
        quantap_control_destroy(harnessControl());
        harnessControl() = nullptr;
    }
    quantap_mix_hal_test_enable(0);
    quantap_now_test_enable(0);
    quantap_sourcesink_test_set_music_running(-1);
    quantap_sourcesink_test_clock_enable(0);
    quantap_dac_auhal_test_set_stop_fails(0);
    quantap_dac_auhal_test_set_uninitialize_fails(0);
    quantap_dac_auhal_test_set_dispose_fails(0);
    quantap_dac_auhal_test_set_start_fails(0);
    quantap_tap_hal_test_enable(0);
    quantap_dac_auhal_test_enable(0);
    quantap_local_dac_program_test_reset();
}

inline std::vector<double> clockRates() {
    double buf[16] = {};
    const int n = quantap_sourcesink_test_clock_copy_rates(buf, 16);
    const int use = n < 16 ? n : 16;
    return {buf, buf + use};
}

inline void expectClockCount(int n) {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_test_clock_count(), n);
}

inline void expectSingleClock(double hz) {
    expectClockCount(1);
    const auto rates = clockRates();
    if (!rates.empty()) {
        QUANTAP_NATIVE_EXPECT_NEAR(rates[0], hz);
    }
}

inline void expectNoClockAt(double hz) {
    for (double rate : clockRates()) {
        QUANTAP_NATIVE_EXPECT(quantap_hal_rate_matches(rate, hz) == 0);
    }
}

inline double lockedEgress(int dspOn, double locked = kLock44, int L = kL) {
    return quantap_sourcesink_locked_egress_hz(locked, dspOn, L);
}

inline int accepting(Slot& slot) {
    if (slot.hal.deadline == nullptr) {
        return -1;
    }
    // Last value Listen set; render transport copy races with callback thread.
    return quantap_dac_deadline_egress_accepting(slot.hal.deadline);
}

inline size_t ringAvail(void* ring) {
    if (ring == nullptr) {
        return 0;
    }
    return quantap_pcm_ring_storage_available(static_cast<QuantapPCMRing*>(ring));
}

inline void fillMarker(void* ring, char mark, int bytes) {
    if (ring == nullptr || bytes <= 0) {
        return;
    }
    std::vector<char> buf(static_cast<size_t>(bytes), mark);
    (void)quantap_pcm_ring_storage_write(
        static_cast<QuantapPCMRing*>(ring), buf.data(), bytes);
}

inline int playBpf(const Slot& slot) {
    return slot.hal.dspRingBpf > 0 ? slot.hal.dspRingBpf : 8;
}

inline int primeNeed(const Slot& slot) {
    const int dsp = slot.settings.dspOn != 0 && slot.hal.dspRun != nullptr ? 1 : 0;
    const int packed = quantap_source_to_sink_dsp_deadline_packed_egress(
        dsp, slot.hal.dspRun != nullptr ? 1 : 0, slot.hal.egressRing != nullptr ? 1 : 0);
    const int mult = quantap_sourcesink_listen_egress_multiplier(packed, appliedMultiplier(&slot));
    return quantap_sourcesink_listen_min_egress_bytes(mult, playBpf(slot));
}

inline void primeEgress(Slot& slot, char mark = kNewMark) {
    const int need = primeNeed(slot);
    const int have = static_cast<int>(ringAvail(slot.hal.egressRing));
    if (have < need) {
        fillMarker(slot.hal.egressRing, mark, need - have);
    }
}

inline void initLockedSlot(Slot& slot, int dspOn, double locked = kLock44, int L = kL, uint32_t dacMaxHz = 768000) {
    slot.settings.dspOn = dspOn;
    slot.settings.multiplier = L;
    slot.settings.outputDevice = kOut;
    slot.settings.endpointBits = 24;
    slot.settings.dspOutputCeilingBits = 32;
    slot.settings.dacMaxRateHz = dacMaxHz;
    slot.facts.lockedHz = locked;
    slot.facts.confirmBits = 24;
    slot.facts.cadenceMatches = 1;
    slot.facts.measuredHz = locked;
    slot.facts.cadenceLost = 0;
    quantap::sourcesink::slotLoopState(&slot).parkHz = locked;
    slot.hal.output = kOut;
    slot.hal.mixDevice = kMix;
    bindHarnessLoop(slot);
    slot.hal.egressRing = halEnsureRing(nullptr);
    quantap::sourcesink::slotLoopState(&slot).job = Job::kStart;
    quantap::sourcesink::slotLoopState(&slot).playing = 1;
}

inline void shutdownSlot(Slot& slot) {
    if (quantap::sourcesink::musicState(&slot).liveRateHandoff != 0) {
        halCancelLiveRateHandoff(&slot);
    }
    if (slot.control == harnessControl()) {
        slot.control = nullptr;
        slot.loop = nullptr;
    }
    if (slot.hal.dspRun != nullptr || slot.hal.dspGraph != nullptr) {
        halTeardownDSP(&slot, false);
    }
    if (slot.hal.unit != nullptr) {
        (void)halFailOpenDAC(&slot);
    } else if (slot.hal.deadline != nullptr) {
        quantap_dac_deadline_destroy(slot.hal.deadline);
        slot.hal.deadline = nullptr;
    }
    if (slot.hal.egressRing != nullptr) {
        quantap_pcm_ring_storage_destroy(slot.hal.egressRing);
        slot.hal.egressRing = nullptr;
    }
    if (slot.hal.ingressRing != nullptr) {
        quantap_pcm_ring_storage_destroy(slot.hal.ingressRing);
        slot.hal.ingressRing = nullptr;
    }
}

inline int mixMultiplier(double locked) {
    if (locked >= 176399.0) {
        return 4;
    }
    if (locked >= 88199.0) {
        return 8;
    }
    return 16;
}

inline int startLocked(Slot& slot) { return halStartRenderer(&slot) == Yield::kOpDone ? 0 : 1; }

inline uint64_t cadenceWordFor(double hz, int lost = 0) {
    const uint64_t milli = static_cast<uint64_t>(std::llround(hz * 1000.0)) & kCadenceMilliMask;
    return milli | (lost != 0 ? kCadenceLostBit : 0);
}

// halListen reads cadence from the hardware word, not from slot facts.
inline void publishCadence(Slot& slot, double hz, int lost = 0) {
    __atomic_store_n(&slot.hal.cadenceWord, cadenceWordFor(hz, lost), __ATOMIC_RELEASE);
}

// Production publishes deadline + fanout only; slot rings/DSP/hunt go via live slot.
inline QuantapSessionExecutionPlayBindings productionBindings(const Slot& slot, QuantapFanout* fan) {
    QuantapSessionExecutionPlayBindings b{};
    b.deadline = slot.hal.deadline;
    b.fanout = fan;
    return b;
}

// A slot claimed by a control, so the play-path wipe finds it as the live slot.
struct LiveSessionSlot {
    QuantapControl* control = nullptr;
    Slot* slot = nullptr;

    bool claimLive() {
        quantap_play_path_clear();
        quantap_source_to_sink_test_clear_slots();
        control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
        slot = control != nullptr ? claim(control) : nullptr;
        QUANTAP_NATIVE_EXPECT(slot != nullptr);
        return slot != nullptr;
    }

    // After shutdownSlot, before disableHarness.
    void release() {
        quantap_source_to_sink_test_clear_slots();
        slot = nullptr;
        if (control != nullptr) {
            quantap_control_destroy(control);
            control = nullptr;
        }
        quantap_play_path_clear();
    }
};

inline void holdAndWipe(Slot& slot) {
    QuantapFanout* fan = quantap_fanout_create(slot.hal.ingressRing, slot.hal.egressRing);
    QUANTAP_NATIVE_EXPECT(fan != nullptr);
    const auto bindings = productionBindings(slot, fan);
    quantap_session_execution_hold_downstream_play_path(&bindings);
    quantap_fanout_destroy(fan);
}

} // namespace quantap::sourcesink::session_path_test
