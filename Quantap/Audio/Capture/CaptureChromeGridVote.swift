import AudioToolbox
import AVFoundation
import CoreAudio
import Foundation

extension CaptureChrome {
    enum GridVoteHop: String, Equatable, Sendable, CaseIterable {
        case sourceOut
        case tapOutAlias

        var title: String {
            let code = switch self {
            case .sourceOut: Int32(quantapCaptureGridVoteSourceOut)
            case .tapOutAlias: Int32(quantapCaptureGridVoteTapOutAlias)
            }
            return CaptureChromePaint.cString(cap: 32) { buf, cap in
                quantap_capture_grid_vote_hop_title(code, buf, cap)
            }
        }

        static var hopTitle: String {
            sourceOut.title
        }

        static var gridAlias: String {
            tapOutAlias.title
        }

        static var aliasRule: String {
            CaptureChromePaint.cString(cap: 160) { buf, cap in
                quantap_capture_grid_vote_hop_alias_rule(buf, cap)
            }
        }

        static func hopHoverHelp(qualityDetail: String) -> String {
            let detail = qualityDetail.trimmingCharacters(in: .whitespacesAndNewlines)
            return CaptureChromePaint.cString(cap: 384) { buf, cap in
                _ = quantap_capture_grid_vote_hop_hover_help(detail, buf, cap)
            }
        }

        static var spectrumSourceHopHelp: String {
            CaptureChromePaint.cString(cap: 384) { buf, cap in
                quantap_capture_grid_vote_spectrum_source_hop_help(buf, cap)
            }
        }

        static var spectrumSourceShortHelp: String {
            CaptureChromePaint.cString(cap: 320) { buf, cap in
                quantap_capture_grid_vote_spectrum_source_short_help(buf, cap)
            }
        }
    }
}

enum GridPlayingMode: Int, Equatable, Sendable, CaseIterable {
    case pauseHold = 0
    case proven = 1
}

enum CaptureRecordPermission: Equatable, Sendable, CaseIterable {
    case granted
    case denied
    case undetermined
}

enum CaptureTCCDecision: Equatable, Sendable, CaseIterable {
    case proceed
    case denied
    case waitInFlight
    case prompt
    case skipPrompt
}

enum CaptureTCC {
    static func decide(
        permission: CaptureRecordPermission,
        requestInFlight: Bool,
        allowPrompt: Bool
    ) -> CaptureTCCDecision {
        policyFromCode(
            quantap_capture_tcc_decide(
                policyCode(permission),
                requestInFlight ? 1 : 0,
                allowPrompt ? 1 : 0
            ),
            unknown: .skipPrompt
        )
    }
}

enum HALPressure {
    static var usageFloor: Double {
        quantap_hal_pressure_usage_floor()
    }

    static var quietCallbacks: UInt64 {
        quantap_hal_pressure_quiet_callbacks()
    }

    static var tapOverloadCount: Int {
        Int(quantap_hal_pressure_tap_overload_count())
    }

    static var overloadWindow: TimeInterval {
        quantap_hal_pressure_overload_window()
    }

    static func isPressed(
        usage: Double,
        callbacks: UInt64,
        tapOverloads: Int,
        lastEventAge: TimeInterval?
    ) -> Bool {
        quantap_hal_pressure_is_pressed(
            usage,
            callbacks,
            Int32(tapOverloads),
            lastEventAge == nil ? Int32(0) : Int32(1),
            lastEventAge ?? 0
        ) != 0
    }
}

extension TapLifecycle {
    static func mayRefreshMusicSettings(
        force: Bool,
        lastReadAt: Date,
        now: Date = Date()
    ) -> Bool {
        quantap_tap_music_settings_may_refresh(force ? 1 : 0, 1, now.timeIntervalSince(lastReadAt)) != 0
    }

    static func mayArmDevice(
        force: Bool,
        lastArmAttempt: Date?,
        now: Date = Date()
    ) -> Bool {
        quantap_tap_device_arm_may_attempt(
            force ? 1 : 0,
            lastArmAttempt != nil ? 1 : 0,
            lastArmAttempt.map { now.timeIntervalSince($0) } ?? 0
        ) != 0
    }
}

enum LocalDACStopReason: Equatable, Sendable, CaseIterable {
    case soapStop
    case sessionStopLocalDAC
    case sessionStopRemoteRenderer
    case loopbackReclock
    case serverShutdown
}

enum LocalDACStopAction: Equatable, Sendable, CaseIterable {
    case stopIOKeepHog
    case releaseAndDispose
}

enum LocalDACStopPolicy {
    static func action(for reason: LocalDACStopReason) -> LocalDACStopAction {
        policyFromCode(quantap_local_dac_stop_action(policyCode(reason)), unknown: .releaseAndDispose)
    }
}

enum GridMixHuntSkipReason: String, Equatable, Sendable, CaseIterable {
    case silent
    case dark
    case wrongHz
    case hogPark
    case gridOff
    case musicIdle
}

enum GridHuntOrderPreset: String, CaseIterable, Equatable, Sendable {
    case production
    case hiResFirst
    case hiResLadder
    case descending
    case custom

    var title: String {
        CaptureChromePaint.cString(cap: 80) { buf, cap in
            quantap_grid_hunt_order_preset_title(policyCode(self), buf, cap)
        }
    }

    var help: String {
        CaptureChromePaint.cString(cap: 128) { buf, cap in
            quantap_grid_hunt_order_preset_help(policyCode(self), buf, cap)
        }
    }

    var fixedRates: [Double]? {
        var rates = [Double](repeating: 0, count: 6)
        let count = rates.withUnsafeMutableBufferPointer { buf -> Int32 in
            guard let base = buf.baseAddress else { return 0 }
            return quantap_grid_hunt_order_preset_rates(policyCode(self), base, Int32(buf.count))
        }
        if count <= 0 { return nil }
        return Array(rates.prefix(Int(count)))
    }
}
