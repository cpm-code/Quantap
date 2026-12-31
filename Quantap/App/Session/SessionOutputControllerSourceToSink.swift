import AppKit
import AudioToolbox
import Foundation

extension SessionOutputController {
    func copySourceToSinkDeadline() -> OpaquePointer? {
        SourceToSinkDeadlineBridge.copyDeadline()
    }

    func hasSourceToSinkDeadline() -> Bool {
        SourceToSinkDeadlineBridge.hasDeadline()
    }

    func copySourceToSinkSourceChrome(_ chrome: inout QuantapSourceToSinkSourceChrome) -> Bool {
        quantap_source_to_sink_copy_source_chrome(&chrome) != 0
    }
}

extension SessionOutputController {
    @discardableResult
    func copySourceToSinkDACChrome(_ chrome: inout QuantapSourceToSinkDACChrome) -> Bool {
        quantap_source_to_sink_copy_dac_chrome(&chrome) != 0
    }

    func currentSourceToSinkDACChrome() -> QuantapSourceToSinkDACChrome {
        var chrome = QuantapSourceToSinkDACChrome()
        _ = copySourceToSinkDACChrome(&chrome)
        return chrome
    }

    func sourceToSinkControlLoop() -> OpaquePointer? {
        SessionExecutionControl.activeLoop.controlLoopRef
    }

    func sourceToSinkClockIntentCtx() -> UnsafeMutableRawPointer? {
        session?.hostPipeCommitCtx()
    }

    var sourceToSinkLive: Bool {
        currentSourceToSinkDACChrome().live != 0
    }

    var sourceToSinkExclusive: Bool {
        currentSourceToSinkDACChrome().exclusive != 0
    }

    var sourceToSinkDigitallySilent: Bool {
        currentSourceToSinkDACChrome().digitallySilent != 0
    }

    var sourceToSinkHALBusy: Bool {
        currentSourceToSinkDACChrome().halBusy != 0
    }

    var sourceToSinkMusicIO: Bool {
        currentSourceToSinkDACChrome().musicIO != 0
    }

    var sourceToSinkEgressAccepting: Bool {
        currentSourceToSinkDACChrome().egressAccepting != 0
    }

    var sourceToSinkPhysicalHz: Double {
        currentSourceToSinkDACChrome().physicalHz
    }

    var sourceToSinkOutputDeviceID: AudioDeviceID {
        AudioDeviceID(currentSourceToSinkDACChrome().outputDevice)
    }

    func halClientKind(from chrome: QuantapSourceToSinkDACChrome) -> DACHALClientKind {
        if chrome.clientKind == Int32(quantapDACHALClientInteger) {
            return .integer(
                DACIntegerLayout(
                    planar: false,
                    containerBytes: Int(chrome.auClientContainerBytes),
                    bits: Int(chrome.auClientBits),
                    payloadBits: Int(chrome.auClientBits),
                    alignedHigh: chrome.auClientAlignedHigh != 0,
                    channels: 2
                )
            )
        }
        if chrome.clientKind == Int32(quantapDACHALClientFloat32Declined) {
            return .float32Declined
        }
        if chrome.clientKind == Int32(quantapDACHALClientFloat32) {
            return .float32
        }
        return .idle
    }

    func integerDeclineReason(from chrome: QuantapSourceToSinkDACChrome) -> String? {
        guard chrome.integerDeclined != 0 else { return nil }
        let hz = chrome.integerDeclineRateHz >= StreamFormat.minRate
            ? StreamFormat.rateLabel(for: chrome.integerDeclineRateHz)
            : "unknown rate"
        return "integer AUHAL declined at \(hz)"
    }

    var sourceToSinkClientIsInteger: Bool {
        currentSourceToSinkDACChrome().clientKind == Int32(quantapDACHALClientInteger)
    }

    func setSourceToSinkEgressAccepting(_ on: Bool) {
        SourceToSinkDeadlineBridge.setEgressAccepting(on)
    }

    func setSourceToSinkEgressLead(frames: Int) {
        SourceToSinkDeadlineBridge.setEgressLead(frames: frames)
    }

    func logSourceToSinkStatus() {
        guard let session else { return }
        var status = QuantapDACStatus()
        guard SourceToSinkDeadlineBridge.copyStatus(&status) else { return }
        if let line = session.sourceToSinkStatusLog.next(status, streaming: session.enginePlaying) {
            QuantapLog.mixClock(.general, line, component: .dac)
        }
    }

    func sourceToSinkToneRate() -> (hz: Double, stale: Bool) {
        var stale: Int32 = 0
        let hz = quantap_source_to_sink_tone_rate(&stale)
        return (hz, stale != 0)
    }

    func stageSourceToSinkToneSpec(_ curve: DSPToneCurve) {
        curve.withQuantapToneSpec { spec in
            stageToneSpec(compareLane: 0, spec)
        }
    }

    func stageSourceToSinkCompareToneSpec(_ curve: DSPToneCurve?) {
        guard let curve else {
            stageToneSpec(compareLane: 1, nil)
            return
        }
        curve.withQuantapToneSpec { spec in
            stageToneSpec(compareLane: 1, spec)
        }
    }

    func stageSourceToSinkTrackPreGain(activeDb: Double, hasNext: Bool, nextDb: Double) {
        quantap_source_to_sink_stage_track_pre_gain(activeDb, hasNext ? 1 : 0, nextDb)
    }

    private func stageToneSpec(compareLane: Int32, _ spec: UnsafePointer<QuantapToneSpec>?) {
        quantap_source_to_sink_stage_tone_spec(compareLane, spec)
    }
}
