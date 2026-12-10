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
#include "AudioTiming.h"
#include "AudioTimingAcc.hpp"
#include "FormatCoordinatorDoor.h"
#include "HuntPackEngineLive.h"
#include "MixClockControl.h"
#include "SessionExecutionPlayPath.h"
#include "TrackRateNotify.h"
#include "UniqueHostTableDoor.h"
#include "NativeTestAssert.hpp"

#include <AudioToolbox/AudioToolbox.h>
#include <cstring>
#include <thread>
#include <vector>

namespace {

struct MuteHostEnv {
    HostPipeCommitTestLog log;
    QuantapPipeMuteSwitchSession facts = {};
};

void muteHostSample(void* ctx, int32_t kind, void* facts) {
    auto* env = static_cast<MuteHostEnv*>(ctx);
    env->log.samples.push_back(kind);
    if (kind == quantapHostSampleMuteSwitch && facts != nullptr) {
        *static_cast<QuantapPipeMuteSwitchSession*>(facts) = env->facts;
    }
}

void installMuteHostCallbacks() {
    static QuantapHostPipeCommitCallbacks table = {};
    table.sample = muteHostSample;
    table.sessionHostBound = 1;
    quantap_host_pipe_commit_callbacks_register(&table);
}

void clearMuteHostCallbacks() {
    quantap_host_pipe_commit_callbacks_register(nullptr);
}

} // namespace

int runPlayPathDoorBeltPolicyTests();

QUANTAP_NATIVE_BELT_VOID(PlayPathDoorPolicyTests) {
    {
        quantap_play_path_clear();
        QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
        QuantapSessionExecutionPlayBindings publish{};
        publish.control = control;
        quantap_play_path_publish(&publish);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_may_silence(), 0);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_follow_play_path_source_to_sink_silence_fallback(), 0);
        quantap_play_path_clear();
        quantap_control_destroy(control);
    }
    {
        QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_follow_play_path_source_to_sink_listen_after_set_mix(0), 0);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_follow_play_path_source_to_sink_listen_after_set_mix(1), 0);
        quantap_play_path_clear();
        QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockSteady);
        QuantapControlSessionPayload start{};
        start.op = quantapControlSessionStart;
        start.endpointRate = kPCMRate48000;
        quantap_control_post_session(control, &start);
        quantap_control_pump(control, 8);
        QuantapSessionExecutionPlayBindings bindings{};
        bindings.control = control;
        quantap_play_path_publish(&bindings);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_follow_play_path_source_to_sink_listen_after_set_mix(1), 1);
        quantap_play_path_clear();
        QuantapControlSessionPayload stop{};
        stop.op = quantapControlSessionStop;
        quantap_control_post_session(control, &stop);
        quantap_control_pump(control, 8);
        quantap_control_destroy(control);
    }
    {
        QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_follow_play_path_mute_fade_wipe(nullptr), 0);
        QuantapDACDeadline* deadline = quantap_dac_deadline_create();
        QuantapSessionExecutionPlayBindings bindings{};
        bindings.deadline = deadline;
        quantap_play_path_publish(&bindings);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_follow_play_path_mute_fade_wipe(nullptr), 1);
        quantap_play_path_clear();
        quantap_dac_deadline_destroy(deadline);
        installMuteHostCallbacks();
        MuteHostEnv muteEnv{};
        muteEnv.facts.dacEngaged = 1;
        muteEnv.facts.isStreaming = 1;
        muteEnv.facts.fadeThenWipe = 1;
        QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_follow_may_mute_fade_wipe_via_host(&muteEnv), 1);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_follow_play_path_mute_fade_wipe(&muteEnv), 1);
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_pipe_mute_switch_kind(), quantapPipeMuteSwitchHostFadeThenWipe);
        clearMuteHostCallbacks();
        QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_follow_may_mute_fade_wipe_via_host(&muteEnv), 0);
    }
    {
        QuantapMixFollowFormat pipe{};
        pipe.sampleRate = kPCMRate44100;
        pipe.bits = 24;
        pipe.channels = 2;
        QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_follow_play_path_note_http(&pipe), 1);
        QuantapMixFollowFormat container32{};
        container32.sampleRate = kPCMRate48000;
        container32.bits = 32;
        container32.channels = 2;
        QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_follow_play_path_needs_http_adopt(&container32), 1);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_follow_play_path_needs_http_adopt(&pipe), 0);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_follow_play_path_http_wire_peel(&container32), 0);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_follow_play_path_http_wire_peel(&pipe), 1);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_follow_play_path_http_peel_host(nullptr, &container32), 1);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_follow_play_path_http_peel_host(nullptr, &pipe), 0);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_follow_play_path_needs_swift_http_adopt(&container32), 1);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_follow_play_path_needs_swift_http_adopt(&pipe), 0);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_follow_play_path_run_rebuild_downstream_pipe(nullptr, &pipe), 0);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_follow_play_path_ready_output_flow(nullptr), 0);
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_mix_follow_should_hold_after_abort(
                quantapTrackRatePhasePlaying, quantapReclockReady),
            0);
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_mix_follow_should_hold_after_abort(
                quantapTrackRatePhaseHunting, quantapReclockReady),
            1);
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_mix_follow_should_hold_after_abort(
                quantapTrackRatePhasePlaying, quantapReclockReclocking),
            1);
        QuantapDACDeadline* holdProbeDeadline = quantap_dac_deadline_create();
        QuantapSessionExecutionPlayBindings holdProbeBindings{};
        holdProbeBindings.deadline = holdProbeDeadline;
        quantap_play_path_publish(&holdProbeBindings);
        quantap_play_path_hold_count_reset();
        quantap_mix_follow_play_path_hold_after_abort_for_phase(
            quantapTrackRatePhasePlaying, quantapReclockReady);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_play_path_hold_count(), 0);
        quantap_mix_follow_play_path_hold_after_abort_for_phase(
            quantapTrackRatePhaseHunting, quantapReclockReady);
        QUANTAP_NATIVE_EXPECT(quantap_play_path_hold_count() >= 1);
        quantap_play_path_hold_count_reset();
        quantap_mix_follow_play_path_hold_after_abort(0, 0);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_play_path_hold_count(), 0);
        QuantapDACDeadline* deadline = quantap_dac_deadline_create();
        QuantapSessionExecutionPlayBindings bindings{};
        bindings.deadline = deadline;
        quantap_play_path_publish(&bindings);
        quantap_mix_follow_play_path_hold_after_abort(1, 0);
        QUANTAP_NATIVE_EXPECT(quantap_play_path_hold_count() >= 1);
        quantap_play_path_clear();
        quantap_dac_deadline_destroy(deadline);
        quantap_dac_deadline_destroy(holdProbeDeadline);
    }
    {
        QuantapMixFollowFacts facts{};
        facts.loopbackRate = kPCMRate48000;
        QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
        QuantapDACDeadline* deadline = quantap_dac_deadline_create();
        QuantapSessionExecutionPlayBindings bindings{};
        bindings.control = control;
        bindings.deadline = deadline;
        quantap_control_mix_clock_note_loopback_hz(control, 88200.0);
        quantap_play_path_publish(&bindings);
        QUANTAP_NATIVE_EXPECT(quantap_control_mix_clock_loopback_hz(control) == 88200.0);
        quantap_mix_follow_facts_overlay_play_path(&facts);
        QUANTAP_NATIVE_EXPECT(facts.loopbackRate == 88200.0);
        quantap_play_path_clear();
        quantap_dac_deadline_destroy(deadline);
        quantap_control_destroy(control);
    }
    {
        int dummyTap = 1, dummyEgress = 2, dummyIngress = 3, dummySession = 4;
        QuantapHuntPackEngineLive seeded{};
        seeded.tapPath = &dummyTap;
        seeded.egressRing = &dummyEgress;
        seeded.ingressRing = &dummyIngress;
        seeded.hostSession = &dummySession;
        quantap_hunt_pack_engine_live_note(&seeded);
        QuantapHuntPackEngineLive copied{};
        QUANTAP_NATIVE_EXPECT(quantap_hunt_pack_engine_live_copy(&copied) != 0);
        QUANTAP_NATIVE_EXPECT(copied.tapPath == &dummyTap);
        QUANTAP_NATIVE_EXPECT(copied.egressRing == &dummyEgress);
        QUANTAP_NATIVE_EXPECT(copied.ingressRing == &dummyIngress);
        QUANTAP_NATIVE_EXPECT(copied.hostSession == &dummySession);
        quantap_play_path_clear();
        QUANTAP_NATIVE_EXPECT(quantap_hunt_pack_engine_live_copy(&copied) != 0);
        QUANTAP_NATIVE_EXPECT(copied.tapPath == nullptr);
        QUANTAP_NATIVE_EXPECT(copied.egressRing == nullptr);
        QUANTAP_NATIVE_EXPECT(copied.ingressRing == nullptr);
        QUANTAP_NATIVE_EXPECT(copied.hostSession == nullptr);
    }
    {
        std::vector<std::thread> workers;
        workers.reserve(4);
        for (int t = 0; t < 4; ++t) {
            workers.emplace_back([]() {
                for (int i = 0; i < 6; ++i) {
                    QuantapControl* ctrl =
                        quantap_control_create(quantapControlModeThreaded, quantapControlClockSteady);
                    QUANTAP_NATIVE_EXPECT(ctrl != nullptr);
                    QuantapControlSessionPayload p{};
                    p.op = quantapControlSessionStart;
                    p.endpointRate = kPCMRate48000;
                    quantap_control_post_session(ctrl, &p);
                    quantap_control_destroy(ctrl);
                }
            });
        }
        for (auto& w : workers) {
            w.join();
        }
    }
    {
        quantap_play_path_clear();
        int outerHost = 11, innerHost = 22, unregistered = 33;
        int outerEng = 44, tapDummy = 55;
        QuantapHuntPackEngineLive live{};
        live.tapPath = &tapDummy;
        live.hostSession = &outerHost;
        quantap_hunt_pack_engine_live_note(&live);

        QuantapSessionExecutionPlayBindings outer{};
        outer.hostSession = &outerHost;
        outer.lockedHz = 96000.0;
        quantap_play_path_publish(&outer);
        outer.lockedHz = 192000.0;
        quantap_play_path_publish(&outer);

        QuantapSessionExecutionPlayBindings inner{};
        inner.hostSession = &innerHost;
        inner.lockedHz = kPCMRate44100;
        quantap_play_path_publish(&inner);

        QuantapSessionExecutionPlayBindings snap{};
        QUANTAP_NATIVE_EXPECT_EQ(quantap_play_path_copy(&snap), 1);
        QUANTAP_NATIVE_EXPECT(snap.hostSession == &innerHost);
        QUANTAP_NATIVE_EXPECT_EQ(snap.lockedHz, kPCMRate44100);

        quantap_play_path_clear_owner(nullptr);
        quantap_play_path_clear_owner(&unregistered);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_play_path_copy(&snap), 1);
        QUANTAP_NATIVE_EXPECT(snap.hostSession == &innerHost);

        quantap_play_path_clear_owner(&innerHost);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_play_path_copy(&snap), 1);
        QUANTAP_NATIVE_EXPECT(snap.hostSession == &outerHost);
        QUANTAP_NATIVE_EXPECT_EQ(snap.lockedHz, 192000.0);
        QuantapHuntPackEngineLive liveSnap{};
        QUANTAP_NATIVE_EXPECT(quantap_hunt_pack_engine_live_copy(&liveSnap) != 0);
        QUANTAP_NATIVE_EXPECT(liveSnap.tapPath == &tapDummy);

        quantap_play_path_clear_owner(&outerHost);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_play_path_is_published(), 0);
        QUANTAP_NATIVE_EXPECT(quantap_hunt_pack_engine_live_copy(&liveSnap) != 0);
        QUANTAP_NATIVE_EXPECT(liveSnap.tapPath == nullptr);

        QuantapSessionExecutionPlayBindings engOnly{};
        engOnly.engineCtx = &outerEng;
        engOnly.lockedHz = 88200.0;
        quantap_play_path_publish(&engOnly);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_play_path_is_published(), 1);
        quantap_play_path_clear_owner(&outerEng);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_play_path_is_published(), 0);
    }
    {
        char clipped[16] = {};
        quantap_track_note_clip("hello world wide web", 5, clipped, sizeof(clipped));
        QUANTAP_NATIVE_EXPECT(std::strcmp(clipped, "hello\xE2\x80\xA6") == 0);

        std::vector<std::thread> timingWorkers;
        timingWorkers.reserve(4);
        for (int t = 0; t < 4; ++t) {
            timingWorkers.emplace_back([t]() {
                for (int i = 0; i < 8; ++i) {
                    if ((i + t) % 3 == 0) {
                        quantap_timing_reset_composer();
                    }
                    quantap_timing_log_tick();
                }
            });
        }
        for (auto& w : timingWorkers) {
            w.join();
        }
        quantap_timing_reset_composer();

        for (int i = 0; i < 4; ++i) {
            QuantapFormatCoordinator* fc = quantap_format_coordinator_create();
            QUANTAP_NATIVE_EXPECT(fc != nullptr);
            quantap_format_coordinator_start(fc, nullptr);
            quantap_format_coordinator_destroy(fc);
        }
    }
    (void)runPlayPathDoorBeltPolicyTests();
}
