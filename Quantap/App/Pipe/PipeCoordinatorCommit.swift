import Foundation
import os

extension StreamSession {
    func samplePipeCommit(_ session: UnsafeMutablePointer<QuantapPipeCommitSession>) {
        let flow = hostPipeCommitScratch.flow
        if session.pointee.phase == 0, session.pointee.op == 0 {
            if session.pointee.initialMixHz == 0 {
                session.pointee.initialMixHz = session.pointee.mixHz
            }
            flow.pipeCommitStampedHz = 0
        }
        let pipe = session.pointee.kind == Int32(quantapPipeCommitKindOn)
            ? analyser.pipeFormat(for: analyser.tapClockFormat())
            : mixPipeFormatForDSPOff(mixHz: session.pointee.initialMixHz)
        session.pointee.mixHz = pipe.sampleRate
        session.pointee.pipeBits = Int32(pipe.bitDepth)
        session.pointee.pipeChannels = Int32(pipe.channels)
        let native = analyser.nativeFormat(for: analyser.tapClockFormat())
        tapIOFormat = native
        session.pointee.nativeHz = native.sampleRate
        session.pointee.nativeBits = Int32(native.bitDepth)
        session.pointee.nativeChannels = Int32(native.channels)
        if Int(session.pointee.op) == quantapPipeCommitHostRequestEgress,
           flow.egressPlayHz >= StreamFormat.minRate {
            flow.pipeCommitStampedHz = flow.egressPlayHz
        }
        fillPipeCommitSampleHostFacts(&session.pointee, pipe: pipe, stampedHz: flow.pipeCommitStampedHz)
    }

    func applyPipeCommitHostEffect(_ effect: QuantapHostEffect? = nil) {
        guard let active = effect ?? currentHostEffect() else { return }
        let duties = Int(active.duties)
        if (duties & quantapPipeCommitDutyAdoptMix) != 0 {
            adoptMixPipeAfterDSPOffPrepare(mixHz: active.mixHz)
        }
        if (duties & quantapPipeCommitDutyPublishFormat) != 0 {
            let pipe = analyser.pipeFormat(for: analyser.tapClockFormat())
            format = pipe
            lan.dlnaFormat = pipe
        }
    }

    func shouldDeferColdStartDACUSB() -> Bool {
        let global = AppSettingsStore.defaults.object(forKey: StreamSession.isUpsamplingEnabledKey) as? Bool
        let activeUID = devices.monitorUID(for: devices.selectedMonitorID)
        let uid = activeUID.isEmpty
            ? (AppSettingsStore.defaults.string(forKey: StreamSession.selectedMonitorUIDKey) ?? "")
            : activeUID
        let records = LocalDACEndpointRecord.records(from: AppSettingsStore.defaults.data(forKey: StreamSession.localDACEndpointByUIDKey))
        let row = LocalDACEndpointRecord.record(in: records, uid: uid)
        let storedOn = usesLocalDAC
            ? LocalDACEndpointRecord.storedDSPEnabled(record: row, global: global)
            : (global ?? false)
        let deferUSB = coldStartDACUSBShouldDefer(
            sessionOn: dsp.isUpsamplingEnabled,
            userChoseOff: dsp.dspUserChoseOff,
            globalOff: global == false,
            storedOn: storedOn,
            blocked: dspEnableGateSample().blocked != 0
        )
        if deferUSB {
            noteSourceToSinkFinalEgressHz(output.intendedFinalEgressHz())
        }
        return deferUSB
    }

    private func coldStartDACUSBShouldDefer(
        sessionOn: Bool,
        userChoseOff: Bool,
        globalOff: Bool,
        storedOn: Bool,
        blocked: Bool
    ) -> Bool {
        quantap_cold_start_dac_usb_should_defer(
            sessionOn ? 1 : 0,
            userChoseOff ? 1 : 0,
            globalOff ? 1 : 0,
            storedOn ? 1 : 0,
            blocked ? 1 : 0
        ) != 0
    }
}

private extension StreamSession {
    func fillPipeCommitSampleHostFacts(
        _ session: inout QuantapPipeCommitSession,
        pipe: StreamFormat,
        stampedHz: Double
    ) {
        let intended = output.intendedFinalEgressHz()
        let caps = analyser.endpointCaps()
        let unresolved = dspCapsUnresolved(caps)
        var inVal = QuantapPipeCommitSwiftSampleIn(
            isStreaming: enginePlaying ? 1 : 0,
            sessionDSPOn: dsp.isUpsamplingEnabled ? 1 : 0,
            upsampling: dsp.isUpsamplingEnabled ? 1 : 0,
            deferColdStartUSB:
            Int(session.op) == quantapPipeCommitHostSample && shouldDeferColdStartDACUSB() ? 1 : 0,
            pipeMatchesOutput: analyser.outputPipeMatches(pipe) ? 1 : 0,
            dacLive: output.sourceToSinkLive ? 1 : 0,
            dacExclusive: output.sourceToSinkExclusive ? 1 : 0,
            monitorLive: output.monitorLive ? 1 : 0,
            clockMatchesPlayRate: sourceToSinkClockMatchesLockedRate(pipe) ? 1 : 0,
            clientMatchesPlayRate: sourceToSinkClientMatchesPlayRate(pipe) ? 1 : 0,
            currentGeneration: dsp.dspPipeGeneration,
            packHz: buffer.format.sampleRate,
            stampedLogHz: stampedHz,
            intendedFinalEgressHz: intended,
            pipeHz: pipe.sampleRate,
            upsampleMultiplier: Int32(dsp.upsampleMultiplier),
            resolvedLiveL: unresolved ? 0 : Int32(resolvedDSPLiveL()),
            designMultiplier: Int32(dsp.upsampleMultiplierMode.designMultiplier)
        )
        quantap_pipe_commit_sample_host_fill(&session, &inVal)
    }
}
