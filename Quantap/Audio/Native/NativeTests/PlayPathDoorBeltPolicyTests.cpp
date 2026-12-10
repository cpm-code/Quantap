#include "TapPathTestSupport.hpp"
#include "PlayPathDoor.h"

#include "SourceToSink.h"
#include "Control.h"
#include "DACDeadline.h"
#include "AudioDeadlinePolicy.h"
#include "HostPipeCommitCallbacks.h"
#include "HostPipeCommitTestSupport.hpp"
#include "PipeMuteSwitchSession.h"
#include "PipeReadyHandoffSession.h"
#include "ReclockState.h"
#include "PlayPathFacts.h"
#include "MixClockControl.h"
#include "SessionExecutionPlayPath.h"
#include "TrackRateNotify.h"
#include "NativeTestAssert.hpp"

#include <AudioToolbox/AudioToolbox.h>

namespace {

void primeDeadlineGainForSnapshot(QuantapDACDeadline* deadline) {
    if (deadline == nullptr) {
        return;
    }
    quantap_dac_deadline_snap_gain(deadline, 1.f);
    float samples[2] = {0.f, 0.f};
    auto abl = quantap::native_test::makeStereoABL(samples, (UInt32)(sizeof(float) * 2));
    (void)quantapLocalDACAURender(deadline, nullptr, nullptr, 0, 1, &abl);
}

void renderDeadlineTransport(QuantapDACDeadline* deadline) {
    if (deadline == nullptr) {
        return;
    }
    float samples[2] = {0.f, 0.f};
    auto abl = quantap::native_test::makeStereoABL(samples, (UInt32)(sizeof(float) * 2));
    (void)quantapLocalDACAURender(deadline, nullptr, nullptr, 0, 1, &abl);
}

} // namespace

int runPlayPathDoorBeltPolicyTests() {
    const int start = quantap::native_test::failureCount();
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_follow_play_path_rebuild_packed_pipe(nullptr, ""), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_follow_play_path_run_rebuild_downstream(nullptr), 0);
    {
        QuantapMixFollowFormat native{};
        native.sampleRate = kPCMRate44100;
        native.bits = 16;
        native.channels = 2;
        QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_follow_play_path_dsp_multiplier(nullptr, &native, 0), 0);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_follow_play_path_dsp_tap_adopt(nullptr), 0);
    }
    {
        auto* sentinel = reinterpret_cast<void*>(1);
        QuantapSessionExecutionPlayBindings bindings{};
        bindings.engineCtx = sentinel;
        quantap_play_path_publish(&bindings);
        QUANTAP_NATIVE_EXPECT(quantap_play_path_host_ctx() == sentinel);
        quantap_play_path_clear();
    }
    {
        quantap_play_path_clear();
        QuantapReclockBox* gate = quantap_reclock_box_create(nullptr, nullptr);
        QuantapSessionExecutionPlayBindings bindings{};
        bindings.reclockBox = gate;
        quantap_play_path_publish(&bindings);
        const uint64_t gen = quantap_mix_follow_play_path_reclock_bump();
        QUANTAP_NATIVE_EXPECT(gen != 0);
        QUANTAP_NATIVE_EXPECT(quantap_mix_follow_play_path_reclock_begin(kPCMRate48000, gen) != 0);
        QuantapMixFollowFacts facts{};
        facts.gatePhase = -1;
        facts.gateGeneration = 0;
        quantap_mix_follow_facts_overlay_play_path(&facts);
        QUANTAP_NATIVE_EXPECT(facts.gateGeneration == gen);
        QUANTAP_NATIVE_EXPECT(facts.gatePhase == quantapReclockReclocking);
        QUANTAP_NATIVE_EXPECT(facts.publishedReclockPhase == quantapReclockReclocking);
        QUANTAP_NATIVE_EXPECT(facts.gateTarget == kPCMRate48000);
        QUANTAP_NATIVE_EXPECT(quantap_mix_follow_play_path_reclock_matches(kPCMRate48000) != 0);
        QUANTAP_NATIVE_EXPECT(quantap_mix_follow_play_path_reclock_chrome_matches(quantapReclockReclocking) != 0);
        QUANTAP_NATIVE_EXPECT(quantap_mix_follow_play_path_reclock_chrome_matches(quantapReclockReady) == 0);
        quantap_play_path_clear();
        quantap_reclock_box_destroy(gate);
    }
    {
        QuantapDACDeadline* deadline = quantap_dac_deadline_create();
        QuantapSessionExecutionPlayBindings bindings{};
        bindings.deadline = deadline;
        bindings.egressAccepting = 1;
        primeDeadlineGainForSnapshot(deadline);
        quantap_play_path_publish(&bindings);
        quantap_mix_follow_play_path_set_egress_accepting(0);
        renderDeadlineTransport(deadline);
        QuantapMixFollowFacts facts{};
        quantap_mix_follow_facts_overlay_dac_transport(&facts);
        QUANTAP_NATIVE_EXPECT(facts.digitallySilent != 0);
        quantap_mix_follow_play_path_set_egress_accepting(1);
        primeDeadlineGainForSnapshot(deadline);
        quantap_mix_follow_facts_overlay_dac_transport(&facts);
        QUANTAP_NATIVE_EXPECT(facts.digitallySilent == 0);
        quantap_play_path_clear();
        quantap_dac_deadline_destroy(deadline);
    }
    {
        QuantapDACDeadline* deadline = quantap_dac_deadline_create();
        QuantapSessionExecutionPlayBindings bindings{};
        bindings.deadline = deadline;
        quantap_play_path_publish(&bindings);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_follow_play_path_set_egress_accepting(1), 1);
        int32_t egress = 0;
        quantap_dac_deadline_gain_snapshot(deadline, nullptr, nullptr, &egress, nullptr, nullptr);
        QUANTAP_NATIVE_EXPECT_EQ(egress, 1);
        quantap_play_path_clear();
        quantap_dac_deadline_destroy(deadline);
    }
    return quantap::native_test::failureCount() - start;
}
