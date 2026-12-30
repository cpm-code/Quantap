#include "Control.h"
#include "ControlClock.hpp"
#include "ControlLoop.hpp"
#include "ControlTestHelpers.hpp"
#include "DACAUHALBridgeTest.h"
#include "DACControl.h"
#include "DACDeadline.h"
#include "DACDeadlineInternal.hpp"
#include "File/AudioDecoder.hpp"
#include "File/DSDDecimator.hpp"
#include "File/GaplessFileStream.hpp"
#include "FilePlaybackBridge.h"
#include "HTTPIdleRearm.h"
#include "LocalDACProgramTest.h"
#include "NativeTestAssert.hpp"
#include "SourceToSinkInternal.hpp"
#include "SourceToSinkInternalHAL.hpp"
#include "SourceToSinkSessionPathTestSupport.hpp"
#include "TapPathTestSupport.hpp"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <string>
#include <unistd.h>
#include <vector>

namespace {

using namespace quantap::sourcesink;
using namespace quantap::sourcesink::session_path_test;
using quantap::native_test::FakeHALPort;

void appendBE16(std::vector<uint8_t>& out, uint16_t v) {
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
}

void appendBE32(std::vector<uint8_t>& out, uint32_t v) {
    for (int i = 3; i >= 0; --i) out.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFFu));
}

void appendBE64(std::vector<uint8_t>& out, uint64_t v) {
    for (int i = 7; i >= 0; --i) out.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFFu));
}

void appendFourCC(std::vector<uint8_t>& out, const char* id) {
    out.insert(out.end(), id, id + 4);
}

std::vector<uint8_t> makeDFF(uint32_t dsdRate, uint32_t bytesPerCh, uint8_t fillByte) {
    std::vector<uint8_t> snd;
    appendFourCC(snd, "SND ");
    appendFourCC(snd, "FS  ");
    appendBE64(snd, 4);
    appendBE32(snd, dsdRate);
    appendFourCC(snd, "CHNL");
    appendBE64(snd, 2);
    appendBE16(snd, 2);
    appendFourCC(snd, "CMPR");
    appendBE64(snd, 4);
    appendFourCC(snd, "DSD ");

    const uint64_t dataBytes = static_cast<uint64_t>(bytesPerCh) * 2u;
    std::vector<uint8_t> body;
    appendFourCC(body, "DSD ");
    appendFourCC(body, "PROP");
    appendBE64(body, snd.size());
    body.insert(body.end(), snd.begin(), snd.end());
    appendFourCC(body, "DSD ");
    appendBE64(body, dataBytes);
    body.insert(body.end(), static_cast<size_t>(dataBytes), fillByte);

    std::vector<uint8_t> out;
    appendFourCC(out, "FRM8");
    appendBE64(out, body.size());
    out.insert(out.end(), body.begin(), body.end());
    return out;
}

std::string writeTempFile(const std::vector<uint8_t>& bytes, const char* ext) {
    char tmpl[128]{};
    std::snprintf(tmpl, sizeof(tmpl), "/tmp/quantap_dop_hal_XXXXXX");
    const int fd = mkstemp(tmpl);
    QUANTAP_NATIVE_EXPECT(fd >= 0);
    close(fd);
    std::string path = std::string(tmpl) + ext;
    std::rename(tmpl, path.c_str());
    std::FILE* f = std::fopen(path.c_str(), "wb");
    QUANTAP_NATIVE_EXPECT(f != nullptr);
    if (f != nullptr) {
        std::fwrite(bytes.data(), 1, bytes.size(), f);
        std::fclose(f);
    }
    return path;
}

void renderDoPFrames(QuantapDACDeadline* deadline, UInt32 frames) {
    std::vector<uint8_t> buf(static_cast<size_t>(frames) * 6u, 0u);
    AudioBufferList abl{};
    abl.mNumberBuffers = 1;
    abl.mBuffers[0].mNumberChannels = 2;
    abl.mBuffers[0].mDataByteSize = static_cast<UInt32>(buf.size());
    abl.mBuffers[0].mData = buf.data();
    AudioUnitRenderActionFlags flags = 0;
    AudioTimeStamp ts{};
    (void)quantapLocalDACRenderCallback()(deadline, &flags, &ts, 0, frames, &abl);
}

void setVolumeAndPump(QuantapControl* control, const QuantapDACVolumeRequest& req) {
    quantap_control_dac_set_volume(control, &req);
    quantap_control_pump(control, UINT32_MAX);
}

struct DoPFileHarness {
    QuantapControl* control = nullptr;
    Slot* slot = nullptr;
    std::string path;

    void setUp() {
        enableHarness();
        quantap_http_idle_rearm_note_output(0, 0, 0);
        quantap_local_dac_program_test_set_nominal(1, 176400.0);
        quantap_local_dac_program_test_set_physical(1, 176400.0, 24);
        control = harnessControl();
        slot = claim(control);
        QUANTAP_NATIVE_EXPECT(slot != nullptr);
        path = writeTempFile(makeDFF(2822400u, 8192u, quantap::file::kDSDSilenceByte), ".dff");
    }

    void tearDown() {
        quantap_source_to_sink_file_stop();
        if (control != nullptr) {
            unbindSlot(control);
        }
        quantap_http_idle_rearm_reset_facts();
        disableHarness();
        if (!path.empty()) {
            std::remove(path.c_str());
        }
    }
};

void testDoPFileStartSeekPauseResumeHonorsBinaryGainAndMute() {
    DoPFileHarness h;
    h.setUp();

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_source_to_sink_file_start(h.control, h.path.c_str(), nullptr, kOut, 24, 0, 1, 0, 0, 1, 0, 0, 0),
        1);
    QuantapFilePlaybackStatus st{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_file_status(&st), 1);
    QUANTAP_NATIVE_EXPECT_EQ(st.isDoP, 1);
    QUANTAP_NATIVE_EXPECT_EQ(st.sampleRate, 176400u);
    QUANTAP_NATIVE_EXPECT_EQ(h.slot->hal.dopPassthrough, 1);
    QUANTAP_NATIVE_EXPECT(quantap::dac::isDoPPassthrough(h.slot->hal.deadline));

    renderDoPFrames(h.slot->hal.deadline, 4);
    float gain = -1.f;
    quantap_dac_deadline_gain_snapshot(h.slot->hal.deadline, &gain, nullptr, nullptr, nullptr, nullptr);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(gain, 1.0f);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_file_seek(64u), 1);
    renderDoPFrames(h.slot->hal.deadline, 4);
    quantap_dac_deadline_gain_snapshot(h.slot->hal.deadline, &gain, nullptr, nullptr, nullptr, nullptr);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(gain, 1.0f);

    quantap_source_to_sink_file_set_paused(1);
    renderDoPFrames(h.slot->hal.deadline, 4);
    int accepting = -1;
    float posted = -1.f;
    quantap_dac_deadline_posted_output(h.slot->hal.deadline, &accepting, &posted);
    QUANTAP_NATIVE_EXPECT_EQ(accepting, 0);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(posted, 0.0f);

    QuantapDACVolumeRequest vol{};
    vol.mode = quantapDACVolumeSoftware;
    vol.pcmGain = 0.35f;
    setVolumeAndPump(h.control, vol);
    quantap_source_to_sink_file_set_paused(0);
    quantap_dac_deadline_posted_output(h.slot->hal.deadline, &accepting, &posted);
    QUANTAP_NATIVE_EXPECT_EQ(accepting, 1);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(posted, 1.0f);

    quantap_source_to_sink_file_set_paused(1);
    vol.muted = 1;
    setVolumeAndPump(h.control, vol);
    quantap_source_to_sink_file_set_paused(0);
    quantap_dac_deadline_posted_output(h.slot->hal.deadline, &accepting, &posted);
    QUANTAP_NATIVE_EXPECT_EQ(accepting, 1);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(posted, 0.0f);

    quantap_source_to_sink_file_set_paused(1);
    vol.muted = 0;
    vol.pcmGain = 0.0f;
    setVolumeAndPump(h.control, vol);
    quantap_source_to_sink_file_set_paused(0);
    quantap_dac_deadline_posted_output(h.slot->hal.deadline, &accepting, &posted);
    QUANTAP_NATIVE_EXPECT_EQ(accepting, 1);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(posted, 0.0f);

    h.tearDown();
}

void testDoPStartUnderPanicMuteOrSleepKeepsEgressClosed() {
    DoPFileHarness h;
    h.setUp();

    QuantapDACVolumeRequest panicMute{};
    panicMute.mode = quantapDACVolumeSoftware;
    panicMute.pcmGain = 0.5f;
    panicMute.muted = 1;
    setVolumeAndPump(h.control, panicMute);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_source_to_sink_file_start(h.control, h.path.c_str(), nullptr, kOut, 24, 0, 1, 0, 0, 1, 0, 0, 0),
        1);
    QUANTAP_NATIVE_EXPECT(halDoPShouldMute(h.slot));
    int accepting = -1;
    float posted = -1.f;
    quantap_dac_deadline_posted_output(h.slot->hal.deadline, &accepting, &posted);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(posted, 0.0f);

    // Clear panic mute, then verify sleep-stop keeps halMayAcceptEgress == 0 and egress closed.
    panicMute.muted = 0;
    setVolumeAndPump(h.control, panicMute);
    h.slot->power.forceSleepStop();
    QUANTAP_NATIVE_EXPECT_EQ(halMayAcceptEgress(h.slot), 0);
    halOutputRestoreGain(h.slot, "test-dop-sleep");
    quantap_dac_deadline_posted_output(h.slot->hal.deadline, &accepting, &posted);
    QUANTAP_NATIVE_EXPECT_EQ(accepting, 0);

    h.slot->power.enterSleep();
    QUANTAP_NATIVE_EXPECT_EQ(halMayAcceptEgress(h.slot), 0);
    halOutputRestoreGain(h.slot, "test-dop-asleep");
    quantap_dac_deadline_posted_output(h.slot->hal.deadline, &accepting, &posted);
    QUANTAP_NATIVE_EXPECT_EQ(accepting, 0);
    h.slot->power.beginWake();
    h.slot->power.clearSleepStop();

    h.tearDown();
}

void testDoPBlockedWhenDSPOnOrLocalDACOff() {
    DoPFileHarness h;
    h.setUp();

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_source_to_sink_file_start(h.control, h.path.c_str(), nullptr, kOut, 24, 1, 1, 0, 0, 1, 0, 50000, 3),
        1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::file::dsdPCMLowPassHz(), 50000);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::file::dsdPCMGainDb(), 3);
    QuantapFilePlaybackStatus st{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_file_status(&st), 1);
    QUANTAP_NATIVE_EXPECT_EQ(st.isDoP, 0);
    QUANTAP_NATIVE_EXPECT_EQ(st.sampleRate, 176400u);
    QUANTAP_NATIVE_EXPECT_EQ(h.slot->hal.dopPassthrough, 0);
    QUANTAP_NATIVE_EXPECT(!quantap::dac::isDoPPassthrough(h.slot->hal.deadline));

    quantap_http_idle_rearm_note_output(2, 0, 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_source_to_sink_file_start(h.control, h.path.c_str(), nullptr, 0, 24, 0, 1, 0, 0, 1, 0, 0, 0),
        1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::file::dsdPCMLowPassHz(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::file::dsdPCMGainDb(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_file_status(&st), 1);
    QUANTAP_NATIVE_EXPECT_EQ(st.isDoP, 0);
    QUANTAP_NATIVE_EXPECT_EQ(h.slot->hal.dopPassthrough, 0);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_file_set_next(h.path.c_str(), 0, 70000, 6), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::file::dsdPCMLowPassHz(), 70000);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::file::dsdPCMGainDb(), 6);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_file_set_next(nullptr, 0, 0, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::file::dsdPCMLowPassHz(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::file::dsdPCMGainDb(), 0);

    h.tearDown();
}

void testKeepExistingUnitReopensWhenDoPAndExistingClientIsFloatOr16Bit() {
    for (int caseIdx = 0; caseIdx < 2; ++caseIdx) {
        enableHarness();
        quantap_local_dac_program_test_set_nominal(1, 176400.0);
        quantap_local_dac_program_test_set_physical(1, 176400.0, 24);
        Slot slot{};
        initLockedSlot(slot, 0, 176400.0, 1);
        QUANTAP_NATIVE_EXPECT_EQ(startLocked(slot), 0);
        QUANTAP_NATIVE_EXPECT(slot.hal.unit != nullptr);
        AudioUnit keptUnit = slot.hal.unit;

        // Flip to DoP with invalid existing client state (float or 16-bit integer).
        slot.hal.dopPassthrough = 1;
        slot.hal.clientHz = 176400.0;
        slot.hal.physicalHz = 176400.0;
        if (caseIdx == 0) {
            slot.hal.auClientIsFloat = 1;
            slot.hal.auClientBits = 32;
        } else {
            slot.hal.auClientIsFloat = 0;
            slot.hal.auClientBits = 16;
        }
        slot.hal.unitUninitialized = 0;
        slot.retargetClockWait = 0;
        const int prevStarts = quantap_dac_auhal_test_start_count(keptUnit);

        QUANTAP_NATIVE_EXPECT_EQ(halOpenDAC(&slot), 0);
        QUANTAP_NATIVE_EXPECT_EQ(slot.hal.auClientIsFloat, 0);
        QUANTAP_NATIVE_EXPECT(slot.hal.auClientBits >= 24);
        QUANTAP_NATIVE_EXPECT(quantap_dac_auhal_test_start_count(keptUnit) > prevStarts);

        shutdownSlot(slot);
        disableHarness();
    }
}

void testHALBringUpAURejectsFloatFallbackAndUnder24BitForDoP() {
    // No physical format forces float fallback in quantap_dac_auhal_apply_input_client.
    {
        enableHarness();
        quantap_local_dac_program_test_set_physical(0, 0.0, 0);
        AudioComponent comp = nullptr;
        AudioUnit unit = nullptr;
        QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_find_hal_output(&comp), noErr);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_instance_new(comp, &unit), noErr);
        Slot slot{};
        slot.hal.output = kOut;
        slot.hal.dopPassthrough = 1;
        slot.hal.unit = unit;
        QUANTAP_NATIVE_EXPECT_EQ(halBringUpAU(&slot, unit, 176400.0, 0), 1);
        QUANTAP_NATIVE_EXPECT_EQ(slot.hal.integerDeclined, 1);
        slot.hal.unit = nullptr;
        (void)quantap_dac_auhal_dispose(unit);
        shutdownSlot(slot);
        disableHarness();
    }

    // 16-bit integer physical format must fail closed with dop-bits-under-24.
    {
        enableHarness();
        quantap_local_dac_program_test_set_nominal(1, 176400.0);
        quantap_local_dac_program_test_set_physical(1, 176400.0, 16);
        AudioComponent comp = nullptr;
        AudioUnit unit = nullptr;
        QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_find_hal_output(&comp), noErr);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_instance_new(comp, &unit), noErr);
        Slot slot{};
        slot.hal.output = kOut;
        slot.hal.dopPassthrough = 1;
        slot.hal.unit = unit;
        QUANTAP_NATIVE_EXPECT_EQ(halBringUpAU(&slot, unit, 176400.0, 0), 1);
        QUANTAP_NATIVE_EXPECT_EQ(slot.hal.integerDeclined, 1);
        slot.hal.unit = nullptr;
        (void)quantap_dac_auhal_dispose(unit);
        shutdownSlot(slot);
        disableHarness();
    }
}

void testFileStopClearsDoPAndUSBPassthroughWithoutRevivingLive() {
    DoPFileHarness h;
    h.setUp();

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_source_to_sink_file_start(h.control, h.path.c_str(), nullptr, kOut, 24, 0, 1, 0, 0, 1, 0, 0, 0),
        1);
    QuantapDACDeadline* deadline = h.slot->hal.deadline;
    QUANTAP_NATIVE_EXPECT(deadline != nullptr);
    quantap_dac_deadline_retain(deadline);
    QUANTAP_NATIVE_EXPECT_EQ(h.slot->hal.dopPassthrough, 1);
    QUANTAP_NATIVE_EXPECT(quantap::dac::isDoPPassthrough(deadline));

    quantap_source_to_sink_file_stop();
    renderDoPFrames(deadline, 4);

    QUANTAP_NATIVE_EXPECT_EQ(h.slot->hal.dopPassthrough, 0);
    QUANTAP_NATIVE_EXPECT(!quantap::dac::isDoPPassthrough(deadline));
    QuantapDACStatus dst{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_deadline_status(deadline, &dst), 1);
    QUANTAP_NATIVE_EXPECT_EQ(dst.live, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_deadline_egress_accepting(deadline), 0);

    quantap_dac_deadline_release(deadline);
    h.tearDown();
}

void testSyncReopenedOutputAllowsMutedStartThenUnmuteForPCMAndDoP() {
    for (int isDoP = 0; isDoP <= 1; ++isDoP) {
        FakeHALPort hal;
        quantap::control::VirtualClock clock;
        quantap::control::ControlLoop loop(quantap::control::ControlLoop::Mode::kManual, hal, clock);

        QuantapDACDeadline* deadline = quantap_dac_deadline_create();
        if (isDoP != 0) {
            quantap_dac_deadline_set_transport(
                deadline, nullptr, 176400.0, 2, 6, 0, 3, 24, 0, 1, 1, quantapDACTransportPassDoP);
        } else {
            quantap_dac_deadline_set_transport(deadline, nullptr, 48000.0, 2, 8, 1, 4, 32, 0, 1, 1, 0);
        }
        QuantapControlCommand bind{};
        bind.kind = quantapControlCommandDACBind;
        bind.token = 1;
        bind.device = 90;
        quantap_dac_deadline_retain(deadline);
        std::memcpy(bind.payload, &deadline, sizeof(QuantapDACDeadline*));
        QUANTAP_NATIVE_EXPECT(loop.post(bind));
        loop.pump(UINT32_MAX);

        QuantapControlCommand silent{};
        silent.kind = quantapControlCommandDACEnterSilent;
        silent.token = 2;
        QUANTAP_NATIVE_EXPECT(loop.post(silent));
        loop.pump(UINT32_MAX);
        QUANTAP_NATIVE_EXPECT_EQ(loop.dac().readSnapshot().egressAccepting, 0);

        // Simulate external muted start/resume reopening egress with gain 0.
        quantap_dac_deadline_snap_gain(deadline, 0.f);
        quantap_dac_deadline_set_egress_accepting(deadline, 1);

        QuantapDACVolumeRequest vol{};
        vol.mode = quantapDACVolumeSoftware;
        vol.scalar = 0.5f;
        vol.pcmGain = 0.5f;
        vol.muted = 0;
        vol.rangeLoDb = -60.f;
        vol.rangeHiDb = 0.f;
        vol.stages = 1;
        QuantapControlCommand setVol{};
        setVol.kind = quantapControlCommandDACSetVolume;
        setVol.token = 3;
        std::memcpy(setVol.payload, &vol, sizeof(vol));
        QUANTAP_NATIVE_EXPECT(loop.post(setVol));
        loop.pump(UINT32_MAX);
        const uint64_t due = loop.dac().nextDueNs();
        if (due != UINT64_MAX && due > clock.nowNs()) {
            clock.advance(due - clock.nowNs());
            loop.pump(UINT32_MAX);
        }

        const QuantapDACControlSnapshot snap = loop.dac().readSnapshot();
        QUANTAP_NATIVE_EXPECT_EQ(snap.egressAccepting, 1);
        QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(snap.gainTarget, isDoP != 0 ? 1.0f : 0.5f);
        quantap_dac_deadline_release(deadline);
    }
}

void testDACControlEnterSilentSnapsImmediatelyInDoPMode() {
    FakeHALPort hal;
    quantap::control::VirtualClock clock;
    quantap::control::ControlLoop loop(quantap::control::ControlLoop::Mode::kManual, hal, clock);

    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    quantap_dac_deadline_set_transport(
        deadline, nullptr, 176400.0, 2, 6, 0, 3, 24, 0, 1, 1, quantapDACTransportPassDoP);
    QuantapControlCommand bind{};
    bind.kind = quantapControlCommandDACBind;
    bind.token = 1;
    bind.device = 90;
    quantap_dac_deadline_retain(deadline);
    std::memcpy(bind.payload, &deadline, sizeof(QuantapDACDeadline*));
    QUANTAP_NATIVE_EXPECT(loop.post(bind));

    QuantapControlCommand resume{};
    resume.kind = quantapControlCommandDACResume;
    resume.token = 2;
    const float resumeGain = 1.0f;
    std::memcpy(resume.payload, &resumeGain, sizeof(resumeGain));
    QUANTAP_NATIVE_EXPECT(loop.post(resume));
    loop.pump(UINT32_MAX);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(loop.dac().readSnapshot().gainTarget, 1.0f);

    QuantapControlCommand silent{};
    silent.kind = quantapControlCommandDACEnterSilent;
    silent.token = 3;
    QUANTAP_NATIVE_EXPECT(loop.post(silent));
    loop.pump(UINT32_MAX);

    const QuantapDACControlSnapshot snap = loop.dac().readSnapshot();
    QUANTAP_NATIVE_EXPECT_EQ(snap.egressAccepting, 0);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(snap.gainTarget, 0.0f);
    QUANTAP_NATIVE_EXPECT_EQ(snap.doneTicket, 3u);
    QUANTAP_NATIVE_EXPECT_EQ(loop.dac().nextDueNs(), UINT64_MAX);
    int accepting = -1;
    float posted = -1.f;
    quantap_dac_deadline_posted_output(deadline, &accepting, &posted);
    QUANTAP_NATIVE_EXPECT_EQ(accepting, 0);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(posted, 0.0f);
    quantap_dac_deadline_release(deadline);
}

void testServiceHandoffDoPEarlyExitAppliesPan() {
    FakeHALPort hal;
    hal.mVolumeTargets.volumeCount = 1;
    hal.mVolumeTargets.volume[0] = QuantapVolumeTarget{90, 2, 0, 3, 4};
    hal.mVolumeTargets.panObject = 91;
    hal.setFloat(90, 4, 2, 0, -12.f);
    quantap::control::VirtualClock clock;
    quantap::control::ControlLoop loop(quantap::control::ControlLoop::Mode::kManual, hal, clock);

    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    quantap_dac_deadline_set_transport(deadline, nullptr, 48000.0, 2, 8, 1, 4, 32, 0, 1, 1, 0);
    QuantapControlCommand bind{};
    bind.kind = quantapControlCommandDACBind;
    bind.token = 1;
    bind.device = 90;
    quantap_dac_deadline_retain(deadline);
    std::memcpy(bind.payload, &deadline, sizeof(QuantapDACDeadline*));
    QUANTAP_NATIVE_EXPECT(loop.post(bind));
    loop.pump(UINT32_MAX);

    auto renderPCMOnce = [&]() {
        float buf[2] = {};
        AudioBufferList abl{};
        abl.mNumberBuffers = 1;
        abl.mBuffers[0].mNumberChannels = 2;
        abl.mBuffers[0].mDataByteSize = sizeof(buf);
        abl.mBuffers[0].mData = buf;
        AudioUnitRenderActionFlags flags = 0;
        AudioTimeStamp ts{};
        (void)quantapLocalDACRenderCallback()(deadline, &flags, &ts, 0, 1, &abl);
    };
    renderPCMOnce();
    QuantapControlCommand resume{};
    resume.kind = quantapControlCommandDACResume;
    resume.token = 2;
    const float resumeGain = 1.0f;
    std::memcpy(resume.payload, &resumeGain, sizeof(resumeGain));
    QUANTAP_NATIVE_EXPECT(loop.post(resume));
    QuantapDACVolumeRequest hw{};
    hw.mode = quantapDACVolumeHardware;
    hw.scalar = 1.0f;
    hw.pcmGain = 0.25f;
    hw.rangeLoDb = -60.f;
    hw.rangeHiDb = 0.f;
    hw.stages = 1;
    QuantapControlCommand hwCmd{};
    hwCmd.kind = quantapControlCommandDACHandoff;
    hwCmd.token = 3;
    std::memcpy(hwCmd.payload, &hw, sizeof(hw));
    QUANTAP_NATIVE_EXPECT(loop.post(hwCmd));
    loop.pump(UINT32_MAX);
    renderPCMOnce();

    QuantapDACVolumeRequest sw{};
    sw.mode = quantapDACVolumeSoftware;
    sw.pcmGain = 0.3f;
    sw.rangeLoDb = -60.f;
    sw.rangeHiDb = 0.f;
    sw.stages = 1;
    sw.hasPan = 1;
    sw.balance = 50;
    QuantapControlCommand swCmd{};
    swCmd.kind = quantapControlCommandDACHandoff;
    swCmd.token = 4;
    std::memcpy(swCmd.payload, &sw, sizeof(sw));
    QUANTAP_NATIVE_EXPECT(loop.post(swCmd));
    loop.pump(UINT32_MAX);
    QUANTAP_NATIVE_EXPECT_EQ(loop.dac().readSnapshot().handoffPhase, quantapDACHandoffPhaseRunning);

    quantap::dac::setUSBPassthrough(deadline, quantapDACTransportPassDoP);
    renderDoPFrames(deadline, 1);
    const uint64_t due = loop.dac().nextDueNs();
    if (due != UINT64_MAX && due > clock.nowNs()) clock.advance(due - clock.nowNs());
    loop.pump(UINT32_MAX);

    float pan = -1.f;
    QUANTAP_NATIVE_EXPECT_EQ(
        hal.getFloat(91, kAudioStereoPanControlPropertyValue, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain, &pan),
        0);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(pan, quantap_dac_balance_pan_scalar(50));
    QUANTAP_NATIVE_EXPECT_EQ(loop.dac().readSnapshot().handoffPhase, quantapDACHandoffPhaseIdle);
    quantap_dac_deadline_release(deadline);
}

void testDoPHardwareVolumeRestoreGainResumesControl() {
    DoPFileHarness h;
    h.setUp();

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_source_to_sink_file_start(h.control, h.path.c_str(), nullptr, kOut, 24, 0, 1, 0, 0, 1, 0, 0, 0),
        1);
    QuantapDACVolumeRequest hw{};
    hw.mode = quantapDACVolumeHardware;
    hw.scalar = 0.6f;
    hw.pcmGain = 1.0f;
    hw.rangeLoDb = -60.f;
    hw.rangeHiDb = 0.f;
    hw.stages = 1;
    setVolumeAndPump(h.control, hw);

    QuantapDACControlSnapshot before{};
    quantap_control_dac_snapshot(h.control, &before);
    QUANTAP_NATIVE_EXPECT_EQ(before.analogOwned, 1);

    quantap_control_dac_enter_silent(h.control, 0.0);
    quantap_control_pump(h.control, UINT32_MAX);
    quantap_control_dac_snapshot(h.control, &before);
    QUANTAP_NATIVE_EXPECT_EQ(before.egressAccepting, 0);

    halOutputRestoreGain(h.slot, "test-dop-hw-restore");
    quantap_control_pump(h.control, UINT32_MAX);

    QuantapDACControlSnapshot after{};
    quantap_control_dac_snapshot(h.control, &after);
    QUANTAP_NATIVE_EXPECT_EQ(after.egressAccepting, 1);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(after.gainTarget, 1.0f);
    h.tearDown();
}

void testDoPTeardownOnPowerSleepAndDeviceChange() {
    for (int mode = 0; mode < 2; ++mode) {
        DoPFileHarness h;
        h.setUp();
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_source_to_sink_file_start(h.control, h.path.c_str(), nullptr, kOut, 24, 0, 1, 0, 0, 1, 0, 0, 0),
            1);
        QuantapDACDeadline* deadline = h.slot->hal.deadline;
        QUANTAP_NATIVE_EXPECT(deadline != nullptr);
        quantap_dac_deadline_retain(deadline);
        QUANTAP_NATIVE_EXPECT_EQ(h.slot->hal.dopPassthrough, 1);
        QUANTAP_NATIVE_EXPECT(quantap::dac::isDoPPassthrough(deadline));

        if (mode == 0) {
            halStopFileForPowerSleep(h.slot);
        } else {
            halStopFileOnDeviceChange(h.slot);
        }
        renderDoPFrames(deadline, 4);

        QUANTAP_NATIVE_EXPECT_EQ(h.slot->hal.dopPassthrough, 0);
        QUANTAP_NATIVE_EXPECT(h.slot->hal.deadline == nullptr);
        QUANTAP_NATIVE_EXPECT_EQ(h.slot->hal.unitRunning, 0);

        quantap_dac_deadline_release(deadline);
        h.tearDown();
    }
}

void testDoPIgnoresSoftBalanceAndMutedRestoreGainStaysSilent() {
    DoPFileHarness h;
    h.setUp();
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_source_to_sink_file_start(h.control, h.path.c_str(), nullptr, kOut, 24, 0, 1, 0, 0, 1, 0, 0, 0),
        1);
    QuantapDACDeadline* deadline = h.slot->hal.deadline;
    QUANTAP_NATIVE_EXPECT(deadline != nullptr);
    if (deadline == nullptr) {
        h.tearDown();
        return;
    }

    // Even if softBalance is injected directly, fillOut must ignore it on DoP passthrough
    // and setUSBPassthrough must zero softBalance.
    deadline->softBalance.store(50, std::memory_order_release);
    std::vector<int32_t> rendered(16, 0);
    AudioBufferList abl{};
    abl.mNumberBuffers = 1;
    abl.mBuffers[0].mNumberChannels = 2;
    abl.mBuffers[0].mDataByteSize = static_cast<UInt32>(rendered.size() * sizeof(int32_t));
    abl.mBuffers[0].mData = rendered.data();
    // Feed a known DoP 0x05/0xFA marker pair into the ring and verify fillOut preserves bits.
    const int32_t dopWords[4] = {
        static_cast<int32_t>(0x05696900u),
        static_cast<int32_t>(0x05696900u),
        static_cast<int32_t>(0xFA696900u),
        static_cast<int32_t>(0xFA696900u),
    };
    Transport t = deadline->loadTransport();
    t.clientIsFloat = 0;
    t.containerBytes = 4;
    t.bits = 24;
    t.alignedHigh = 1;
    t.bytesPerFrame = 8;
    t.channels = 2;
    t.usbPassthrough = quantapDACTransportPassDoP;
    (void)deadline->fillOut(&abl, 2, 2, t, 1.0f, 1.0f, reinterpret_cast<const uint8_t*>(dopWords));
    QUANTAP_NATIVE_EXPECT_EQ(rendered[0], dopWords[0]);
    QUANTAP_NATIVE_EXPECT_EQ(rendered[1], dopWords[1]);
    QUANTAP_NATIVE_EXPECT_EQ(rendered[2], dopWords[2]);
    QUANTAP_NATIVE_EXPECT_EQ(rendered[3], dopWords[3]);

    quantap::dac::setUSBPassthrough(deadline, quantapDACTransportPassDoP);
    QUANTAP_NATIVE_EXPECT_EQ(deadline->softBalance.load(std::memory_order_acquire), 0);

    // Muted DoP must stay muted across halRestorePlaybackGain().
    QuantapDACVolumeRequest mutedReq{};
    mutedReq.mode = quantapDACVolumeSoftware;
    mutedReq.pcmGain = 0.0f;
    mutedReq.muted = 1;
    mutedReq.stages = 1;
    setVolumeAndPump(h.control, mutedReq);
    halRestorePlaybackGain(h.slot, "test-dop-muted-restore");
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(deadline->outputGain, 0.0f);

    // GaplessFileStream::ensureNextDoPMode(false) must fail closed if file cannot reopen as PCM.
    quantap::file::GaplessFileStream stream;
    QUANTAP_NATIVE_EXPECT(stream.open(h.path.c_str(), false, true));
    QUANTAP_NATIVE_EXPECT(stream.setNext(h.path.c_str(), false, true));
    QUANTAP_NATIVE_EXPECT(stream.hasNext());
    std::remove(h.path.c_str());
    QUANTAP_NATIVE_EXPECT(!stream.ensureNextDoPMode(false));
    QUANTAP_NATIVE_EXPECT(!stream.hasNext());
    QUANTAP_NATIVE_EXPECT(!stream.advanceAfterFormatSwitch(false));
    h.tearDown();
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(DoPPlaybackAndHALTests) {
    testDoPFileStartSeekPauseResumeHonorsBinaryGainAndMute();
    testDoPStartUnderPanicMuteOrSleepKeepsEgressClosed();
    testDoPBlockedWhenDSPOnOrLocalDACOff();
    testKeepExistingUnitReopensWhenDoPAndExistingClientIsFloatOr16Bit();
    testHALBringUpAURejectsFloatFallbackAndUnder24BitForDoP();
    testFileStopClearsDoPAndUSBPassthroughWithoutRevivingLive();
    testSyncReopenedOutputAllowsMutedStartThenUnmuteForPCMAndDoP();
    testDACControlEnterSilentSnapsImmediatelyInDoPMode();
    testServiceHandoffDoPEarlyExitAppliesPan();
    testDoPHardwareVolumeRestoreGainResumesControl();
    testDoPTeardownOnPowerSleepAndDeviceChange();
    testDoPIgnoresSoftBalanceAndMutedRestoreGainStaysSilent();
}
