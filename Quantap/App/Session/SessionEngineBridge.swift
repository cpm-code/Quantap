import CoreAudio
import Foundation

struct EngineDesiredState: Equatable, Sendable {
    // periphery:ignore - compared via synthesized Equatable
    let source: InputSourceMode
    // periphery:ignore - compared via synthesized Equatable
    let outputMode: OutputMode
    // periphery:ignore - compared via synthesized Equatable
    let outputDevice: AudioObjectID
    // periphery:ignore - compared via synthesized Equatable
    let remoteRendererID: String?
    // periphery:ignore - compared via synthesized Equatable
    let dspOn: Bool
    // periphery:ignore - compared via synthesized Equatable
    let multiplier: Int
    // periphery:ignore - compared via synthesized Equatable
    let endpointBits: Int
    // periphery:ignore - compared via synthesized Equatable
    let abArmed: Bool
}

struct EngineIntent: Equatable, Sendable {
    let source: InputSourceMode
    let outputMode: OutputMode
    let outputDevice: AudioObjectID
    let remoteRendererID: String?
    let dspOn: Bool
    let multiplier: Int
    let endpointBits: Int
    let abArmed: Bool
    let intentVersion: UInt64

    var desiredState: EngineDesiredState {
        EngineDesiredState(
            source: source,
            outputMode: outputMode,
            outputDevice: outputDevice,
            remoteRendererID: remoteRendererID,
            dspOn: dspOn,
            multiplier: multiplier,
            endpointBits: endpointBits,
            abArmed: abArmed
        )
    }

    func matchesDesiredState(of other: EngineIntent) -> Bool {
        desiredState == other.desiredState
    }
}

struct EngineSnapshot: Equatable, Sendable {
    let appliedIntentVersion: UInt64
    let enginePlaying: Bool
    let activeOutputDevice: AudioObjectID
    let activeUpstreamSource: Int32
    let multiplier: Int32
}

@MainActor
final class SessionEngineBridge {
    private(set) var intentVersion: UInt64 = 0
    private(set) var lastPostedDesiredState: EngineDesiredState?

    func shouldCoalesce(_ state: EngineDesiredState) -> Bool {
        lastPostedDesiredState == state
    }

    @discardableResult
    func recordPosted(_ state: EngineDesiredState) -> UInt64 {
        intentVersion &+= 1
        lastPostedDesiredState = state
        return intentVersion
    }
}

extension StreamSession {
    func currentEngineIntent() -> EngineIntent {
        let endpointBits: Int = if dsp.always32BitPipe {
            32
        } else if dsp.always24BitPipe {
            24
        } else {
            max(rendererMaxBitDepth, 24)
        }
        return EngineIntent(
            source: inputSource,
            outputMode: lan.outputMode,
            outputDevice: devices.selectedMonitorID,
            remoteRendererID: usesRemoteHTTP ? lan.selectedRenderer?.id : nil,
            dspOn: dsp.isUpsamplingEnabled,
            multiplier: max(dsp.upsampleMultiplier, 1),
            endpointBits: endpointBits,
            abArmed: dspAB.abArmed,
            intentVersion: engineBridge.intentVersion
        )
    }

    @discardableResult
    func noteEngineIntentPosted(coalesceIfUnchanged: Bool = false) -> (version: UInt64, posted: Bool) {
        let state = currentEngineIntent().desiredState
        if coalesceIfUnchanged, engineBridge.shouldCoalesce(state) {
            return (engineBridge.intentVersion, false)
        }
        let version = engineBridge.recordPosted(state)
        return (version, true)
    }

    func readEngineSnapshot() -> EngineSnapshot {
        if isPreview {
            let upstream = inputSource == .localFiles
                ? Int32(quantapUpstreamSourceFile.rawValue)
                : Int32(quantapUpstreamSourceMusicTap.rawValue)
            return EngineSnapshot(
                appliedIntentVersion: engineBridge.intentVersion,
                enginePlaying: isStreaming,
                activeOutputDevice: devices.selectedMonitorID,
                activeUpstreamSource: upstream,
                multiplier: Int32(clamping: max(dsp.upsampleMultiplier, 1))
            )
        }
        var chrome = QuantapSourceToSinkSourceChrome()
        let hasChrome = output.copySourceToSinkSourceChrome(&chrome)
        let playing = quantap_sourcesink_is_playing_for(output.sourceToSinkControlLoop()) != 0
        let upstream = quantap_source_to_sink_upstream_source()
        return EngineSnapshot(
            appliedIntentVersion: engineBridge.intentVersion,
            enginePlaying: playing,
            activeOutputDevice: output.sourceToSinkOutputDeviceID,
            activeUpstreamSource: upstream,
            multiplier: hasChrome ? chrome.multiplier : 1
        )
    }
}
