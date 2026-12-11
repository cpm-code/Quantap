import AVFoundation
import CoreAudio
import Foundation
@testable import Quantap
import Testing

enum AllowOnce {
    enum Grant: Equatable, Sendable, CaseIterable {
        case microphone
        case systemAudio
        case musicAutomation

        init(cCode: Int32) {
            self = policyFromCode(cCode, unknown: .microphone)
        }
    }

    enum Moment: String, CaseIterable, Equatable, Sendable {
        case idleInstall
        case mixClockWrite
        case mixRateSwitch
        case nativeDepth
        case dspPipeChange
        case bitExactDiagnostic
        case startIngest
        case stopIngest
        case volumeModeSwitch
        case dacFirstPin
        case localDACHog
        case tapIORecover
        case musicLaunch
        case musicHelperRelaunch
        case musicAppQuit
        case processTeardown
        case windowFocus
        case gridHunt
        case postLockRestart
        case musicVolumeForce

        init(cCode: Int32) {
            self = policyFromCode(cCode, unknown: .idleInstall)
        }
    }

    enum Op: String, CaseIterable, Equatable, Sendable {
        case createProcessTap
        case destroyProcessTap
        case audioDeviceStart
        /// After the first Start, setting TAP `BufferFrameSize` is an implicit Stop+Start.
        case tapBufferFrameSize
        case tapPropertyFormatSet
        case mixNominalSampleRate
        case mixPhysicalKeepLayout
        case mixPhysicalInteger
        case moveSystemDefault
        case bindTapToLoopbackStream
        case requestRecordPermission
        case localDACInputEnableIO
        case localDACAudioComponentInstanceNew
        case tellApplicationMusic

        init(cCode: Int32) {
            self = policyFromCode(cCode, unknown: .createProcessTap)
        }
    }

    static let afterAllowLive: [Moment] = [
        .mixClockWrite,
        .mixRateSwitch,
        .gridHunt,
        .nativeDepth,
        .dspPipeChange,
        .bitExactDiagnostic,
        .startIngest,
        .stopIngest,
        .volumeModeSwitch,
        .localDACHog,
        .musicHelperRelaunch,
        .windowFocus,
    ]

    static func grant(mintedBy op: Op) -> Grant? {
        let code = quantap_allow_once_grant(policyCode(op))
        guard code >= 0 else { return nil }
        return Grant(cCode: code)
    }

    static func requires(_ op: Op, during moment: Moment) -> Bool {
        quantap_allow_once_requires(policyCode(op), policyCode(moment)) != 0
    }

    static func permits(
        _ op: Op,
        during moment: Moment,
        snapshot: TapLifecycleSnapshot
    ) -> Bool {
        quantap_allow_once_permits(policyCode(op), policyCode(moment), quantapSnap(snapshot)) != 0
    }
}

func musicProcessTapBind(hasLoopbackUID: Bool) -> MusicProcessTap {
    let permit = AllowOnce.permits(.bindTapToLoopbackStream, during: .idleInstall, snapshot: .beforeMint)
    let kind = quantap_tap_install_bind_kind(hasLoopbackUID ? 1 : 0, permit ? 1 : 0)
    return kind == quantapTapInstallBindDeviceStream ? .deviceStream : .none
}

extension TapSlidingGridTests {}

extension CaptureTCCTests {
    static func factsJSON(
        rendererKey: String,
        heldKey: String,
        rendererValue: String = "hold",
        extra: String = ""
    ) -> Data {
        let tail = extra.isEmpty ? "" : ",\(extra)"
        return Data("""
        {"track":"Bluebird","reason":"native log","fromHz":44100,"toHz":96000,"bits":24,"mixHz":96000,
         "cadenceAtSet":44100,"cadenceAtResolve":96000,"lostAtSet":false,"lostAtResolve":false,
         "\(rendererKey)":"\(rendererValue)","\(heldKey)":true,"durationMs":400,"tapClock":"tap-clock mix-set"\(tail)}
        """.utf8)
    }
}

struct TapLSBVote {
    var voter = QuantapTapGridWindowVoter()
    let analyzer = AudioFormatAnalyzer(maxSamples: AudioFormatAnalyzer.windowFrames)

    init() {
        quantap_tap_grid_window_voter_clear(&voter)
    }

    var lastDepth: TapDepthKind? {
        tapGridWindowLastDepth(voter)
    }

    var commits: Int {
        Int(voter.commits)
    }

    mutating func absorbPlanar(left: [Float], right: [Float]) -> TapDepthKind? {
        var combined = TapGridProbe.silence
        combined.merge(with: TapProbeFixtures.probe(left, analyzer: analyzer))
        combined.merge(with: TapProbeFixtures.probe(right, analyzer: analyzer))
        return tapGridWindowVoterAbsorb(&voter, probe: combined)?.depthKind
    }
}
