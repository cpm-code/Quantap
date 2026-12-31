import AudioToolbox
import AVFoundation
import CoreAudio
import Foundation

extension CaptureChrome {
    enum GridVoteHop: String, Equatable, Sendable, CaseIterable {
        case sourceOut
        case tapOutAlias

        var title: String {
            switch self {
            case .sourceOut: "Source Out"
            case .tapOutAlias: "TAP Out"
            }
        }

        static var hopTitle: String {
            sourceOut.title
        }

        static var gridAlias: String {
            tapOutAlias.title
        }

        static var aliasRule: String {
            "\(hopTitle) shows the verified 16- or 24-bit integer audio leaving the capture stage."
        }

        static func hopHoverHelp(qualityDetail: String) -> String {
            let detail = qualityDetail.trimmingCharacters(in: .whitespacesAndNewlines)
            guard !detail.isEmpty else { return aliasRule }
            return "\(aliasRule) \(detail)"
        }

        static var spectrumSourceHopHelp: String {
            "\(spectrumSourceShortHelp) Solid Nyquist. With DSP off this is what goes to the DAC."
        }

        static var spectrumSourceShortHelp: String {
            "\(hopTitle) packed grid (int16/int24), not float Source In. \(aliasRule)"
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

enum GridHuntOrderPreset: String, CaseIterable, Equatable, Sendable {
    case production
    case hiResFirst
    case hiResLadder
    case descending
    case custom

    var title: String {
        QuantapCString.fill(80) { buf, cap in
            quantap_grid_hunt_order_preset_title(policyCode(self), buf, cap)
        }
    }

    var fixedRates: [Double]? {
        let rates = QuantapCBuffer.fill(6, default: 0) {
            quantap_grid_hunt_order_preset_rates(policyCode(self), $0, $1)
        }
        return rates.isEmpty ? nil : rates
    }
}
