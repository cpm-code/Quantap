import AppKit
import AVFoundation
import CoreAudio
import Foundation
import Network
import Observation

enum TapLifecycleEvent: Equatable, Sendable, CaseIterable {
    case install
    case mixRateSwitch
    case dspPipeChange
    case bitExactDiagnostic
    case nativeDepth
    case startIngest
    case stopIngest
    case tapIOStopped
    case musicQuit
    case processTeardown
}

enum TapLifecycleAction: Equatable, Sendable, CaseIterable {
    case create
    case waitSheet
    case recoverIO
    case reclockInPlace
    case ingestOnly
    case destroy
    case none

    init(cCode: Int32) {
        self = policyFromCode(cCode, unknown: .none)
    }
}

struct TapLifecycleSnapshot: Equatable, Sendable {
    var tapInstalled: Bool
    var ioRunning: Bool
    var tapHALBusy: Bool
    var micGranted: Bool
    var musicPIDLive: Bool
    /// A second `AudioDeviceStart` on mix reclock mints a new System Audio Recording client.
    var ioStartArmed: Bool
    /// tccd prompts on the first `AudioDeviceStart`, not on `CreateProcessTap`.
    var tccMinted: Bool = false
    var reclocking: Bool = false
}

extension TapLifecycleEvent {
    init(cCode: Int32) {
        self = policyFromCode(cCode, unknown: .install)
    }
}

enum TapLifecycle {
    static func action(
        for event: TapLifecycleEvent,
        snapshot: TapLifecycleSnapshot
    ) -> TapLifecycleAction {
        let code = quantap_tap_lifecycle_action(policyCode(event), quantapSnap(snapshot))
        return TapLifecycleAction(cCode: code)
    }
}

extension TapLifecycleSnapshot {
    static func flags(tapMinted: Bool, ioStartArmed: Bool) -> TapLifecycleSnapshot {
        TapLifecycleSnapshot(
            tapInstalled: tapMinted || ioStartArmed,
            ioRunning: ioStartArmed,
            tapHALBusy: false,
            micGranted: true,
            musicPIDLive: true,
            ioStartArmed: ioStartArmed,
            tccMinted: tapMinted
        )
    }

    static let beforeMint = flags(tapMinted: false, ioStartArmed: false)
    static let afterAllow = flags(tapMinted: true, ioStartArmed: true)
}

enum HALBufferProbe {
    static func line(
        side: String,
        rate: Double,
        requested: UInt32,
        granted: UInt32,
        minimum: UInt32,
        maximum: UInt32,
        status: String
    ) -> String {
        let hz: Int
        if rate.isFinite, rate > 0 {
            let rounded = rate.rounded()
            hz = rounded < Double(Int.max) ? Int(rounded) : 0
        } else {
            hz = 0
        }
        return "hal-buf \(side) rate=\(hz) req=\(requested) granted=\(granted) range=[\(minimum),\(maximum)] status=\(status)"
    }

    static func log(
        side: String,
        device: AudioObjectID,
        rate: Double,
        requested: UInt32,
        status: String
    ) {
        let snap = read(device)
        QuantapLog.fieldTrace(
            line(
                side: side,
                rate: rate,
                requested: requested,
                granted: snap.granted,
                minimum: snap.minimum,
                maximum: snap.maximum,
                status: status
            ),
            component: .source
        )
    }

    static func granted(_ device: AudioObjectID) -> UInt32 {
        read(device).granted
    }

    private static func read(_ device: AudioObjectID) -> (granted: UInt32, minimum: UInt32, maximum: UInt32) {
        guard device != 0 else { return (0, 0, 0) }
        var snap = QuantapTapBufferSnap()
        _ = quantap_tap_buffer_read(device, &snap)
        return (snap.granted, snap.minimum, snap.maximum)
    }
}

enum TapTeardownAdmit {
    static let worker = Int32(quantapTapTeardownCallerWorker)
    static let terminate = Int32(quantapTapTeardownCallerTerminate)

    static func admits(caller: Int32) -> Bool {
        quantap_tap_teardown_admits(caller, CaptureHALWorker.isCurrent ? 1 : 0) != 0
    }
}

enum TapIORunningWait {
    static func isLive(armed: Bool, tapPresent: Bool) -> Bool {
        quantap_tap_io_running_wait_is_live(armed ? 1 : 0, tapPresent ? 1 : 0) != 0
    }
}

func hostPostLockMakeTable() -> QuantapHostPostLock {
    QuantapHostPostLock(dacSense: nil, taskCancelled: nil, logMixClock: hostPostLockLogMix)
}

func playPathHoldDownstream() -> Int32 {
    quantap_play_path_hold_downstream()
}

func hostPostLockLogMix(_: UnsafeMutableRawPointer, _ line: UnsafePointer<CChar>) {
    QuantapLog.mixClock(.general, QuantapCString.decode(line), component: .mixClock)
}

extension StreamSession {
    func publishPostLockMode() {
        quantap_host_post_lock_publish_mode(isLocalDACMode ? 1 : 0, output.monitorLive ? 1 : 0)
    }

    func wipePlayPath() {
        // Request FDL discontinuity before the barrier wipe so DSP drops any block predating the wipe.
        fanout.wipePlayPathWithBarrier(packRing: buffer)
    }

    /// Cuts TAP->DSP->fanout->HTTP/DAC and closes C++ hunt egress (Swift accept=0 alone does not zero the DAC gate).
    func holdDownstreamPlayPath() {
        guard playPathHoldDownstream() != 0 else { return }
        output.setSourceToSinkEgressAccepting(false)
    }

    /// Nonisolated so `deinit` can drop this session's C++ play path without a main hop.
    nonisolated func clearPlayPath() {
        quantap_play_path_clear_owner(hostPipeCommitCtx())
    }
}
