import AudioToolbox
import CoreAudio
import Foundation

struct TapCadenceReady: Equatable, Sendable {
    var matches: Bool
    var lost: Bool
    var measuredHz: Double
    var wantHz: Double

    init(cadence: TapCadenceSnapshot, wantHz: Double) {
        let want = StreamFormat.sanitizedRate(wantHz)
        self.wantHz = want
        lost = cadence.lost
        measuredHz = cadence.measuredHz
        matches = cadence.matches(want)
    }

    init(matches: Bool, lost: Bool, measuredHz: Double, wantHz: Double = 0) {
        self.matches = matches
        self.lost = lost
        self.measuredHz = measuredHz
        self.wantHz = wantHz
    }
}

struct TapCadenceSnapshot: Equatable, Sendable {
    var measuredHz: Double
    var lost: Bool

    static let unknown = TapCadenceSnapshot(measuredHz: 0, lost: false)
    static let milliHzMask: UInt64 = (1 << 40) - 1
    static let lostBit: UInt64 = 1 << 40

    init(measuredHz: Double, lost: Bool) {
        self.measuredHz = measuredHz
        self.lost = lost
    }

    init(word: UInt64) {
        var hz = 0.0
        var lostFlag: Int32 = 0
        quantap_tap_path_cadence_decode(word, &hz, &lostFlag)
        measuredHz = hz
        lost = lostFlag != 0
    }

    var word: UInt64 {
        quantap_tap_path_cadence_encode(measuredHz, lost ? 1 : 0)
    }

    func matches(_ wantHz: Double) -> Bool {
        quantap_tap_cadence_window_matches_wanted(measuredHz, wantHz, lost ? 1 : 0) != 0
    }

    func ready(wantHz: Double) -> TapCadenceReady {
        TapCadenceReady(cadence: self, wantHz: wantHz)
    }
}

extension HALAudioDevice {
    private static func copyObjectIDs(
        _ fetch: (UnsafeMutablePointer<UInt32>?, UInt32, UnsafeMutablePointer<UInt32>) -> OSStatus
    ) -> [AudioObjectID] {
        var total: UInt32 = 0
        guard fetch(nil, 0, &total) == noErr, total > 0 else { return [] }
        var ids = [UInt32](repeating: 0, count: Int(total))
        var written = total
        guard fetch(&ids, total, &written) == noErr else { return [] }
        return ids.prefix(Int(written)).map { AudioObjectID($0) }.filter { $0 != 0 }
    }

    static func mixHALCopyStreamIDs(_ device: AudioObjectID, scope: AudioObjectPropertyScope) -> [AudioObjectID] {
        guard device != 0 else { return [] }
        return copyObjectIDs { buf, cap, count in
            quantap_mix_hal_copy_stream_ids(device, scope, buf, cap, count)
        }
    }

    static func mixHALGetNominalSampleRate(_ device: AudioObjectID) -> (OSStatus, Double) {
        var rate = 0.0
        let status = quantap_mix_hal_get_nominal_sample_rate(device, &rate)
        return (status, rate)
    }

    static func mixHALCopyDeviceIDs() -> [AudioObjectID] {
        copyObjectIDs { buf, cap, count in
            quantap_mix_hal_copy_device_ids(buf, cap, count)
        }
    }

    static func mixHALCopyDeviceName(_ device: AudioObjectID) -> (OSStatus, String) {
        var status: OSStatus = noErr
        let name = QuantapCString.fill(256) { buf, n in
            status = quantap_mix_hal_copy_device_name(device, buf, UInt32(n))
        }
        return status == noErr ? (status, name) : (status, "")
    }

    static func deviceName(_ device: AudioObjectID) throws -> String {
        let (status, name) = mixHALCopyDeviceName(device)
        guard status == noErr else {
            throw CaptureError.osStatus("Read device name", status)
        }
        return name.isEmpty ? "Output" : name
    }
}

extension StreamSession {
    func sampleDSPPrepareCommitMay(_ session: UnsafeMutablePointer<QuantapDSPPrepareCommitSession>) {
        var sampleIn = QuantapDSPPrepareCommitSampleMayIn(
            kind: session.pointee.kind,
            jobGeneration: session.pointee.jobGeneration,
            currentGeneration: dsp.dspPipeGeneration,
            sessionDSPOn: dsp.isUpsamplingEnabled ? 1 : 0,
            mixHz: session.pointee.mixHz,
            offEpoch: session.pointee.offEpoch
        )
        quantap_dsp_prepare_commit_sample_may_fill(&sampleIn, session)
    }

    func sampleDSPPrepareCommitAfter(
        _ session: UnsafeMutablePointer<QuantapDSPPrepareCommitSession>
    ) {
        session.pointee.sessionOn = dsp.isUpsamplingEnabled ? 1 : 0
        let target = session.pointee.kind == Int32(quantapDSPPrepareCommitKindOn)
            ? analyser.pipeFormat(for: analyser.tapClockFormat())
            : StreamFormat.fallback
        let pipeMatches = session.pointee.kind == Int32(quantapDSPPrepareCommitKindOn)
            && analyser.outputPipeMatches(target) ? 1 : 0
        var sampleIn = QuantapDSPPrepareCommitSampleAfterIn(
            kind: session.pointee.kind,
            sessionOn: session.pointee.sessionOn,
            isStreaming: enginePlaying ? 1 : 0,
            gridPhase: policyCode(gridHuntState),
            targetHz: target.sampleRate,
            minRate: StreamFormat.minRate,
            pipeMatches: Int32(pipeMatches)
        )
        var sampleOut = QuantapDSPPrepareCommitSampleAfterOut()
        quantap_dsp_prepare_commit_sample_after_bind(&sampleIn, session, &sampleOut)
        if sampleOut.shouldLogHold != 0 {
            QuantapLog.mixClock(.general, quantapBridgedFixedCString(sampleOut.holdLog), component: .hunt)
        }
    }

    func applyDSPPrepareCommitHostEffect(_ effect: QuantapHostEffect? = nil) {
        let duties = Int((effect ?? currentHostEffect())?.duties ?? 0)
        if (duties & quantapDSPPrepareCommitDutyPush) != 0 {
            postSourceToSinkControlSettingsIfOwned()
        }
        if (duties & quantapDSPPrepareCommitDutyApplyChain) != 0 {
            applyRememberedMusicChain()
        }
        if (duties & quantapDSPPrepareCommitDutyApplyVolume) != 0 {
            volume.applyOutputVolume(allowClientRestart: false)
        }
        if (duties & quantapDSPPrepareCommitDutyApplyBuffer) != 0 {
            output.applyLiveBufferTarget()
        }
    }

    func sampleDSPTapClockAdopt(_ session: UnsafeMutablePointer<QuantapDSPTapClockAdoptSession>) {
        let scratch = hostPipeCommitScratch.flow
        let tapClock = scratch.tapClockTap
        var sampleIn = QuantapDSPTapClockAdoptSampleLiveIn(
            op: session.pointee.op,
            cancelled: hostTaskCancelled() ? 1 : 0,
            sessionOn: dsp.isUpsamplingEnabled ? 1 : 0,
            inFlight: 0,
            tapHz: tapClock.sampleRate,
            musicBits: 0,
            musicChannels: 0,
            ringHz: devices.tapSampleRate,
            liveMultiplier: Int32(dsp.upsampleMultiplier),
            wantMultiplier: Int32(dsp.upsampleMultiplier)
        )
        var sampleScratch = QuantapDSPTapClockAdoptSampleHostOut()
        quantap_dsp_tap_clock_adopt_sample_host(&sampleIn, session, &sampleScratch)
        if sampleScratch.hasRequest != 0, sampleScratch.requestHas == 0 {
            scratch.tapClockTap = analyser.tapClockFormat()
        }
        guard session.pointee.op == Int32(quantapDSPTapClockAdoptHostSample) else { return }
        scratch.tapClockTap.sampleRate = sampleScratch.tapHz
    }
}

extension StreamSession {
    /// Restamp USB at egress R only while Ready.
    func restampPipeEgressIfReady(outputDeviceID: AudioDeviceID) {
        guard outputDeviceID != 0, pipeMode.isReady else { return }
        if !PipeModeEgress.mayProgramPipeReadyUSB(
            holdsUntilLock: GridSession.holdsPipeReadyUSB(phase: gridHuntState, streaming: enginePlaying)
        ) {
            QuantapLog.mixClock(.general, "volumeWire hunt hold — no USB program", component: .hunt)
            return
        }
        let R = pipeModeEgressRate()
        guard R >= StreamFormat.minRate else { return }
        let src = lan.dlnaFormat ?? format
        let play = StreamFormat(sampleRate: R, bitDepth: src.bitDepth == 0 ? 24 : src.bitDepth, channels: max(src.channels, 2))
        output.requestEgressClockOnly(format: play, reason: .volumeWire, outputDeviceID: outputDeviceID)
    }

    func pipeModeEgressRate() -> Double {
        let target: PipeModeTarget = dsp.isUpsamplingEnabled ? .mixTimesL : .mix
        return PipeModeEgress.rate(mixHz: mixHzForDSPOff(), multiplier: max(dsp.upsampleMultiplier, 1), target: target)
    }
}
