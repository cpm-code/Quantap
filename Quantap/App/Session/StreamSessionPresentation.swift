import AppKit
import CoreAudio
import Foundation
import Network
import Observation

extension StreamSession {
    var endpointLimitsTapRate: Bool {
        let caps = analyser.endpointCaps()
        let src = playbackEngine.effectiveSourceFormat
        let wanted = src.sampleRate
        let capped = StreamFormat(
            sampleRate: wanted,
            bitDepth: min(24, src.bitDepth),
            channels: src.channels
        ).capped(to: caps)
        return quantap_endpoint_limits_tap_rate(
            caps.isUnknown ? 1 : 0,
            caps.pcmRateOpen ? 1 : 0,
            wanted,
            capped.sampleRate,
            StreamFormat.minRate
        ) != 0
    }

    var resolvedTapHz: Double {
        if playbackEngine.activeSource.usesMixerRateFeedback {
            return LocalDACClock.liveRate(analyser.tapClockFormat().sampleRate, or: StreamFormat.cdRate)
        }
        return LocalDACClock.liveRate(playbackEngine.activeSource.sourceFormat?.sampleRate ?? 0, or: StreamFormat.cdRate)
    }

    var isTapDepthConfirmed: Bool {
        CaptureChrome.isDepthConfirmed(gridConfirm: telemetry.tapGridConfirm)
    }

    var isTapSlidingOnGrid: Bool {
        CaptureChrome.isSlidingOnGrid(slidingOn: telemetry.tapSlidingGridOn)
    }

    func mixClockSessionSnapshot(musicIO: Bool) -> MixClockSessionSnapshot {
        MixClockSessionSnapshot(
            gridPhase: gridHuntState,
            reclockPhase: reclockPhase,
            holdCause: mixLocalDACHoldCause,
            playingMode: GridSession.playingMode(
                silent: telemetry.tapSilent,
                musicIO: musicIO
            ),
            huntCadence: captureModel.huntCadenceChrome
        )
    }

    var mixClockSessionSnapshot: MixClockSessionSnapshot {
        mixClockSessionSnapshot(musicIO: output.sourceToSinkMusicIO)
    }

    /// Uses raw `track`/`musicTrackTitle` (avoiding Observation re-entry) and `@ObservationIgnored`-free session mirrors.
    var captureChrome: CaptureChrome {
        captureChromeSnapshot(musicIO: output.sourceToSinkMusicIO)
    }

    func captureChromeSnapshot(musicIO: Bool) -> CaptureChrome {
        let cardName = CaptureChrome.musicCardTrackName(
            trackName: music.track?.name,
            trackArtist: music.track?.artist,
            fallbackTitle: music.musicTrackTitle
        )
        let mixClock = mixClockSessionSnapshot(musicIO: musicIO)
        return CaptureChrome(
            usesLoopback: usesLoopback,
            tapIOFormat: tapIOFormat,
            tapSampleRate: playbackEngine.activeSource.usesMixerRateFeedback
                ? devices.tapSampleRate
                : (playbackEngine.activeSource.sourceFormat?.sampleRate ?? 0),
            loopbackSampleRate: devices.loopbackSampleRate,
            inputFormat: inputFormat,
            lastMusicFormat: playbackEngine.effectiveSourceFormat,
            clockHz: resolvedTapHz,
            payloadKind: captureModel.tapPayloadKind,
            silent: telemetry.tapSilent || telemetry.tapZeroData,
            modified24: telemetry.tapModified24,
            floatPCMUnitDyadic: telemetry.tapFloatPCMUnitDyadic,
            slidingOn: telemetry.tapSlidingGridOn,
            slidingOff: telemetry.tapSlidingGridOff,
            slidingBuilding: telemetry.tapSlidingGridBuilding,
            endpointLimited: endpointLimitsTapRate,
            depthConfirmed: isTapDepthConfirmed,
            holdCause: mixClock.holdCause,
            stateKind: CaptureChrome.stateKind(captureModel.captureState),
            streaming: enginePlaying,
            reclockPhase: mixClock.reclockPhase,
            halPressure: telemetry.halPressure,
            tapAllowed: captureModel.isTapAllowed,
            musicSource: isMusicSource,
            musicPlaying: music.musicPlaying,
            musicTrackKnown: CaptureChrome.musicTrackKnown(cardName: cardName),
            outputWarning: devices.outputWarning,
            rateOrigin: GridSession.ownsLockRate(gridHuntState)
                ? sourceRateOrigin : nil,
            huntCadence: mixClock.huntCadence,
            gridPhase: gridHuntState,
            scrubProving: gridProveState == quantapGridProveStateProving
                && gridProveKind == quantapGridProveKindScrub,
            silence: telemetry.sourceToSinkSilence,
            noData: telemetry.tapNoData
        )
    }

    /// TAP IO / ASBD format (can differ from Mix Get while off-grid).
    var tapAudioFormat: StreamFormat? {
        captureChrome.audioFormat
    }

    var dspOutputFormat: StreamFormat {
        if !playbackEngine.activeSource.usesMixerRateFeedback {
            return format
        }
        // Source->Sink owns Mix*L egress; avoid Auto max-L pipeFormat here.
        if dsp.isUpsamplingEnabled,
           output.hasSourceToSinkDeadline(),
           devices.dacPhysicalSampleRate >= StreamFormat.minRate {
            let tap = analyser.tapClockFormat()
            return StreamFormat(sampleRate: devices.dacPhysicalSampleRate, bitDepth: liveDSPOutputBits, channels: tap.channels)
        }
        return analyser.pipeFormat(for: analyser.tapClockFormat())
    }

    func menuBarGrid(chrome: CaptureChrome) -> MenuBarStatus.Grid {
        MenuBarStatus.grid(
            streaming: chrome.streaming,
            holdCause: chrome.holdCause,
            silent: chrome.silent,
            modified24: chrome.modified24,
            slidingOn: chrome.slidingOn,
            scrubProving: chrome.scrubProving
        )
    }

    func menuBarSampleRate(chrome: CaptureChrome) -> Double {
        LocalDACClock.liveRate(chrome.clockHz, or: chrome.inputFormat?.sampleRate ?? chrome.lastMusicFormat.sampleRate)
    }

    func menuBarRate(sampleRate: Double) -> MenuBarStatus.Rate {
        MenuBarStatus.rate(sampleRate: sampleRate, caps: analyser.endpointCaps())
    }

    var menuBarClient: MenuBarStatus.Client {
        MenuBarStatus.Client.from(devices.dacHALClientKind, integerDeclined: devices.dacIntegerClientDeclined)
    }

    var isBitPerfect: Bool {
        let active = playbackEngine.activeSource
        if !active.usesMixerRateFeedback {
            guard active.isRateProven, isStreaming, phase == .playing, let dlna = lan.dlnaFormat else { return false }
            let pipe = format
            if let src = active.sourceFormat, !analyser.formatsAligned(src, pipe) { return false }
            guard pipe == dlna else { return false }
            return active.isPlaying(in: playbackEngine, dacChrome: QuantapSourceToSinkDACChrome())
        }
        // Require C++ lock so leftover slidingOn while hunting does not report Play.
        guard GridSession.mayProgressAfterLock(phase: gridHuntState), isStreaming, phase == .playing, !captureModel.mixLocalDACHolding, let dlna = lan.dlnaFormat else { return false }
        let pipe = format
        if isMusicSource, let music = inputFormat, !self.analyser.formatsAligned(music, pipe) { return false }
        guard pipe == dlna else { return false }
        if !isPreview, !output.hasSourceToSinkDeadline() {
            guard true, devices.outputWarning == nil else { return false }
        }
        return MixHuntChrome.showsBitPerfect(
            huntCadence: mixClockSessionSnapshot.huntCadence,
            streaming: enginePlaying,
            gridPhase: gridHuntState,
            musicPlaying: music.musicPlaying,
            silent: telemetry.tapSilent,
            slidingOn: telemetry.tapSlidingGridOn,
            slidingOff: telemetry.tapSlidingGridOff,
            scrubProving: gridProveState == quantapGridProveStateProving
                && gridProveKind == quantapGridProveKindScrub
        )
    }

    /// Published `PipeCeiling` depth (do not re-min against `dacPipeCaps` here).
    var rendererMaxBitDepth: Int {
        let rate = inputFormat?.sampleRate ?? format.sampleRate
        let caps = analyser.endpointCaps()
        return min(32, caps.maxBitDepth(at: rate) ?? 24)
    }

    var allowedDSPOutputBits: [Int] {
        DSPOutputDepth.allowed(rendererMax: rendererMaxBitDepth)
    }

    var dspOutPickerChoices: [Int] {
        DSPOutputDepth.pickerChoices(rendererMax: rendererMaxBitDepth)
    }

    var dspOutFollowsSink: Bool {
        dsp.dspOutputBits.isFollow
    }

    var dspOutPickerSelection: Int {
        dspOutFollowsSink ? DSPOutputDepth.followSink : liveDSPOutputBits
    }

    /// Reads `dacPhysicalBits` directly to avoid mutual recursion with `packedPipeBits`.
    var dspOutputCeiling: Int {
        DSPOutputDepth.outputCeiling(
            rendererMax: rendererMaxBitDepth,
            localDAC: isLocalDACMode,
            wireFollowsInput: dacWireFollowsInput,
            pinnedWireBits: devices.dacPhysicalBits.storedInt
        )
    }

    var liveDSPOutputBits: Int {
        DSPOutputDepth.following(dsp.dspOutputBits.storedInt, rendererMax: dspOutputCeiling)
    }

    var dacAdvertisedBitDepths: [Int] {
        DACPhysicalDepth.advertised(dsp.dacPipeCaps)
    }

    var packedPipeBits: Int {
        DACPhysicalDepth.inputBits(processHandoff.width)
    }

    var allowedDACPhysicalBits: [Int] {
        DACPhysicalDepth.allowed(advertised: dacAdvertisedBitDepths, packedBits: packedPipeBits)
    }

    var dacWirePickerChoices: [Int] {
        DACPhysicalDepth.pickerChoices(advertised: dacAdvertisedBitDepths, packedBits: packedPipeBits)
    }

    var dacWireFollowsInput: Bool {
        devices.dacPhysicalBits.isFollow
    }

    var dacWirePickerSelection: Int {
        dacWireFollowsInput ? DACPhysicalDepth.followInput : liveDACPhysicalBits
    }

    var liveDACPhysicalBits: Int {
        if dacWireFollowsInput {
            return DACPhysicalDepth.following(packedPipeBits, advertised: dacAdvertisedBitDepths)
        }
        return DACPhysicalDepth.clamp(
            devices.dacPhysicalBits.storedInt,
            advertised: dacAdvertisedBitDepths,
            packedBits: packedPipeBits
        )
    }

    var matchDACPipeBitDepth: Bool {
        DACPhysicalDepth.matchPipe(packedBits: packedPipeBits, deviceBits: liveDACPhysicalBits)
    }

    var httpContentType: String {
        lan.httpStreamBody.contentType(format: lan.dlnaFormat ?? http.format)
    }

    var loopbackRateLabel: String {
        guard devices.loopbackSampleRate > 0 else { return "—" }
        return StreamFormat.rateLabel(for: devices.loopbackSampleRate)
    }

    var tapQualityLabel: String {
        captureChrome.qualityLabel
    }

    var tapNativeBits: Int {
        captureChrome.nativeBits
    }

    var packedSourceBits: Int {
        PackedPipe.packedNativeBits(musicBits: (inputFormat ?? playbackEngine.effectiveSourceFormat).bitDepth, tapBits: tapNativeBits)
    }

    var musicHandoff: StageHandoff {
        .catap(rate: musicLogFormat?.rateLabel)
    }

    var tapRateLabel: String? {
        captureChrome.rateLabel
    }

    var tapIngest: StageHandoff {
        musicHandoff
    }

    var tapPackedHandoff: StageHandoff {
        captureModel.tapHandoff.asGiven(
            nativeBits: packedSourceBits,
            lock24: dsp.always24BitPipe,
            rendererMax: rendererMaxBitDepth,
            rate: tapRateLabel
        )
    }
}
