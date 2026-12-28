#include "DSPPrepareCommitSession.h"
#include "FixedText.hpp"
#include "GridSessionBridge.h"
#include "HostPipeCommitCallbacks.h"
#include "HostPipeSamplePolicyBridge.h"
#include "MixPlaybackBridge.h"
#include "PipeCommitSession.h"
#include "QuantapRTLog.h"

extern "C" {

const char* quantap_dsp_prepare_commit_volume_gate_label(int32_t kind) {
    return kind == quantapDSPPrepareCommitKindOff ? "Off commit volume" : "On commit volume";
}

int32_t quantap_dsp_prepare_commit_on_will_rebuild(
    int32_t isStreaming,
    int32_t targetRateOK,
    int32_t pipeMatches) {
    return (isStreaming != 0 && targetRateOK != 0 && pipeMatches == 0) ? 1 : 0;
}

int32_t quantap_dsp_prepare_commit_pipe_commit_kind(int32_t kind) {
    return kind == quantapDSPPrepareCommitKindOff ? quantapPipeCommitKindOff : quantapPipeCommitKindOn;
}

void quantap_dsp_prepare_commit_sample_after_fill(
    int32_t kind,
    int32_t isStreaming,
    int32_t targetRateOK,
    int32_t pipeMatches,
    char* labelBuf,
    int32_t labelCap,
    int32_t* outWillRebuild) {
    if (labelBuf == nullptr || labelCap <= 0) {
        return;
    }
    copyCStrSigned(labelBuf, labelCap, quantap_dsp_prepare_commit_volume_gate_label(kind));
    if (outWillRebuild == nullptr) {
        return;
    }
    *outWillRebuild = 0;
    if (kind == quantapDSPPrepareCommitKindOn) {
        *outWillRebuild = quantap_dsp_prepare_commit_on_will_rebuild(isStreaming, targetRateOK, pipeMatches);
    }
}

int32_t quantap_dsp_prepare_commit_off_abort_log_format(
    uint64_t jobGeneration,
    uint64_t currentGeneration,
    int32_t sessionDSPOn,
    char* buf,
    int32_t cap) {
    if (buf == nullptr || cap <= 0) {
        return 0;
    }
    return formatIntoChecked(buf, static_cast<size_t>(cap), "dsp-off prepare abort gen={}/{} sessionOn={}", static_cast<unsigned long long>(jobGeneration), static_cast<unsigned long long>(currentGeneration), sessionDSPOn);
}

int32_t quantap_dsp_prepare_commit_on_abort_log_format(
    uint64_t jobGeneration,
    uint64_t currentGeneration,
    int32_t sessionDSPOn,
    char* buf,
    int32_t cap) {
    if (buf == nullptr || cap <= 0) {
        return 0;
    }
    return formatIntoChecked(buf, static_cast<size_t>(cap), "dsp-on prepare abort gen={}/{} sessionOn={}", static_cast<unsigned long long>(jobGeneration), static_cast<unsigned long long>(currentGeneration), sessionDSPOn);
}

int32_t quantap_dsp_prepare_commit_restore_after_abort_log_format(
    uint64_t jobGeneration,
    char* buf,
    int32_t cap) {
    if (buf == nullptr || cap <= 0) {
        return 0;
    }
    return formatIntoChecked(buf, static_cast<size_t>(cap), "dsp-off prepare aborted gen={} — restoring Mix×L pipe", static_cast<unsigned long long>(jobGeneration));
}

void quantap_dsp_prepare_commit_sample_may_fill(
    const QuantapDSPPrepareCommitSampleMayIn* in,
    QuantapDSPPrepareCommitSession* out) {
    if (in == nullptr || out == nullptr) {
        return;
    }
    out->sessionOn = in->sessionDSPOn;
    out->jobGeneration = in->jobGeneration;
    out->currentGeneration = in->currentGeneration;
    out->mixHz = in->mixHz;
    out->offEpoch = in->offEpoch;
    if (in->kind == quantapDSPPrepareCommitKindOff) {
        out->mayCommit = quantap_dsp_pipe_may_commit_prepare(
            in->jobGeneration, in->currentGeneration, in->sessionDSPOn);
    } else {
        out->mayCommit = quantap_dsp_pipe_may_commit_on(
            in->jobGeneration, in->currentGeneration, in->sessionDSPOn);
    }
}

void quantap_dsp_prepare_commit_sample_after_bind(
    const QuantapDSPPrepareCommitSampleAfterIn* in,
    QuantapDSPPrepareCommitSession* session,
    QuantapDSPPrepareCommitSampleAfterOut* out) {
    if (in == nullptr || session == nullptr || out == nullptr) {
        return;
    }
    quantap_dsp_prepare_commit_sample_after_host(in, out);
    session->gateOpen = out->gateOpen;
    session->willRebuild = out->willRebuild;
}

void quantap_dsp_prepare_commit_sample_after_host(
    const QuantapDSPPrepareCommitSampleAfterIn* in,
    QuantapDSPPrepareCommitSampleAfterOut* out) {
    if (in == nullptr || out == nullptr) {
        return;
    }
    out->targetRateOK = quantap_host_pipe_target_rate_ok(in->targetHz, in->minRate);
    out->gateOpen = 0;
    out->willRebuild = 0;
    out->shouldLogHold = 0;
    out->holdLog[0] = '\0';
    char label[32] = {};
    quantap_dsp_prepare_commit_sample_after_fill(
        in->kind,
        in->isStreaming,
        out->targetRateOK,
        in->pipeMatches,
        label,
        32,
        &out->willRebuild);
    const int gateMay = quantap_grid_session_may_program_pipe_ready_usb(in->gridPhase, in->isStreaming);
    if (gateMay != 0) {
        out->gateOpen = 1;
        return;
    }
    out->shouldLogHold = 1;
    formatIntoChecked(
        out->holdLog,
        sizeof(out->holdLog),
        "{} held after await — rate unproven phase={} streaming={}",
        label,
        in->gridPhase,
        in->isStreaming);
}

int32_t quantap_dsp_prepare_commit_log_abort_line(
    int32_t kind,
    uint64_t jobGeneration,
    uint64_t currentGeneration,
    int32_t sessionDSPOn,
    char* buf,
    int32_t cap) {
    if (buf == nullptr || cap <= 0) {
        return 0;
    }
    if (kind == quantapDSPPrepareCommitKindOff) {
        return quantap_dsp_prepare_commit_off_abort_log_format(
            jobGeneration, currentGeneration, sessionDSPOn, buf, cap);
    }
    return quantap_dsp_prepare_commit_on_abort_log_format(
        jobGeneration, currentGeneration, sessionDSPOn, buf, cap);
}

} // extern "C"

namespace {

void stageLogAbort(void* ctx, const QuantapDSPPrepareCommitSession* session) {
    if (ctx == nullptr || session == nullptr) {
        return;
    }
    char buf[160] = {};
    const int32_t ok = quantap_dsp_prepare_commit_log_abort_line(
        session->kind,
        session->jobGeneration,
        session->currentGeneration,
        session->sessionOn,
        buf,
        static_cast<int32_t>(sizeof(buf)));
    if (ok == 0) {
        return;
    }
    if (quantap_host_session_bound(ctx) != 0) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDSP, "%s", buf);
    } else {
        quantap_host_set_text(ctx, quantapHostTextFormatLog, buf);
    }
}

void stageRestoreAbortLog(void* ctx, const QuantapDSPPrepareCommitSession* session) {
    if (ctx == nullptr || session == nullptr) {
        return;
    }
    char buf[96] = {};
    const int32_t ok = quantap_dsp_prepare_commit_restore_after_abort_log_format(
        session->jobGeneration, buf, static_cast<int32_t>(sizeof(buf)));
    if (ok == 0) {
        return;
    }
    if (quantap_host_session_bound(ctx) != 0) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDSP, "%s", buf);
    } else {
        quantap_host_set_text(ctx, quantapHostTextFormatLog, buf);
    }
}

void armCommitScratch(QuantapDSPPrepareCommitSession* session) {
    if (session == nullptr) {
        return;
    }
    const int isOff = session->kind == quantapDSPPrepareCommitKindOff;
    session->armPipeCommitKind = quantap_dsp_prepare_commit_pipe_commit_kind(session->kind);
    session->armPipeCommitMixHz = session->mixHz;
    session->armPipeCommitGen = session->jobGeneration;
    session->armPipeCommitOffEpoch = isOff != 0 ? session->offEpoch : 0;
    session->armPipeCommitUseOffEpoch = isOff != 0 ? 1 : 0;
}

} // namespace

extern "C" {

int32_t quantap_dsp_prepare_commit_perform_is_prepare_op(int32_t op) {
    return (op >= quantapDSPPrepareCommitHostStopDSP &&
            op <= quantapDSPPrepareCommitHostApplyBuffer) ||
                   op == quantapDSPPrepareCommitHostApplyEffect
               ? 1
               : 0;
}

void quantap_dsp_prepare_commit_perform(
    void* ctx, int32_t op, QuantapDSPPrepareCommitSession* session) {
    switch (op) {
    case quantapDSPPrepareCommitHostStopDSP:
        quantap_host_perform(ctx, op);
        return;
    case quantapDSPPrepareCommitHostLogAbort:
        stageLogAbort(ctx, session);
        if (quantap_host_session_bound(ctx) == 0) {
            quantap_host_perform(ctx, op);
        }
        return;
    case quantapDSPPrepareCommitHostRestoreAbort:
        stageRestoreAbortLog(ctx, session);
        if (quantap_host_session_bound(ctx) == 0) {
            quantap_host_perform(ctx, op);
        }
        return;
    case quantapDSPPrepareCommitHostCommit:
        armCommitScratch(session);
        if (quantap_host_session_bound(ctx) != 0 && session != nullptr) {
            quantap_pipe_commit_arm(
                session->armPipeCommitKind, session->armPipeCommitMixHz, session->armPipeCommitGen);
            return;
        }
        quantap_host_perform(ctx, op);
        return;
    default:
        quantap_host_perform(ctx, op);
        break;
    }
}

} // extern "C"
