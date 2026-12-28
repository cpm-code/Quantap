// Test-only bridge: production DACAUHALPolicy façades were removed.

import AudioToolbox
import Foundation
@testable import Quantap

enum DACAUHALPolicy {
    static func defersClientRestartForPipeRebuild(_ rebuildsPipe: Bool) -> Bool {
        quantap_dac_auhal_defers_client_restart_for_pipe_rebuild(rebuildsPipe ? 1 : 0) != 0
    }

    static func integerDeclineChromeReason(status: OSStatus, rateHz: Double) -> String {
        let hz = rateHz >= StreamFormat.minRate ? String(format: "%.0f Hz", rateHz) : "unknown rate"
        if status == noErr {
            return "integer AUHAL declined at \(hz)"
        }
        return "integer AUHAL declined at \(hz) (HAL \(status))"
    }
}
