import Foundation

enum HTTPStreamPace {
    static var loopbackLeadSeconds: TimeInterval {
        quantap_http_pace_loopback_lead_seconds()
    }

    static var lanLeadSeconds: TimeInterval {
        quantap_http_pace_lan_lead_seconds()
    }

    static func allowedBytes(
        elapsed: TimeInterval,
        bytesPerSecond: Double,
        alreadySent: Int,
        leadSeconds: TimeInterval
    ) -> Int {
        Int(quantap_http_pace_allowed_bytes(
            elapsed,
            bytesPerSecond,
            Int64(alreadySent),
            leadSeconds
        ))
    }
}
