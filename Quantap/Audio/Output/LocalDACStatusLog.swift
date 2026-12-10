import AudioToolbox
import Foundation

extension LocalDACClock {
    private static func roundHz(_ rate: Double) -> Int {
        Int(rate + (rate >= 0 ? 0.5 : -0.5))
    }

    private static func offRate(_ a: Double, _ b: Double) -> Bool {
        a >= 1 && b >= 1 && !rateMatches(a, b)
    }

    static func dacFormatText(_ a: AudioStreamBasicDescription?) -> String {
        guard let a, a.mSampleRate > 0 else { return "-" }
        let encoding = (a.mFormatFlags & kAudioFormatFlagIsFloat != 0) ? "float" : "int"
        return "\(roundHz(a.mSampleRate))/\(a.mBitsPerChannel)b/\(a.mBytesPerFrame)B/\(a.mChannelsPerFrame)ch/\(encoding)"
    }

    static func dacFormatMismatches(
        nominal: Double?,
        physical: AudioStreamBasicDescription?,
        client: AudioStreamBasicDescription?,
        xport: DeadlineTransportSnapshot?,
        ring: StreamFormat?,
        ringFormat: StreamFormat
    ) -> [String] {
        guard let xport else { return ["xport"] }
        var out: [String] = []
        let xr = xport.sampleRate
        if let nominal, offRate(nominal, xr) { out.append("nominalR") }
        if let physical, offRate(physical.mSampleRate, xr) { out.append("physR") }
        if let client, client.mSampleRate > 0 {
            if offRate(client.mSampleRate, xr) { out.append("clientR") }
            let clientIsFloat = (client.mFormatFlags & kAudioFormatFlagIsFloat) != 0
            if clientIsFloat != (xport.clientIsFloat != 0) { out.append("clientFloat") }
            let ch = client.mChannelsPerFrame
            let clientBytesPerSample = ch > 0 ? Int32(client.mBytesPerFrame / ch) : 0
            if clientBytesPerSample > 0, clientBytesPerSample != xport.containerBytes {
                out.append("clientBps")
            }
        }
        if let ring {
            if offRate(ring.sampleRate, xr) { out.append("ringR") }
            if Int32(ring.bytesPerFrame) != xport.bytesPerFrame { out.append("ringBpf") }
        }
        if offRate(ringFormat.sampleRate, xr) { out.append("ringFmtR") }
        if Int32(ringFormat.bytesPerFrame) != xport.bytesPerFrame { out.append("ringFmtBpf") }
        return out
    }
}

struct DACStatusLog {
    private var lastKey: String?
    private var lastCallbacks: Int64 = -1
    private var lastRead: Int64 = 0
    private var lastHAL: Int64 = 0
    private var lastAt: UInt64 = 0
    private var hasTotals = false

    private static let reasonLabels: [Int32: String] = [
        Int32(quantapDACStatusPlayed): "play",
        Int32(quantapDACStatusShort): "short",
        Int32(quantapDACStatusPreroll): "preroll",
        Int32(quantapDACStatusHuntGated): "huntGate",
        Int32(quantapDACStatusNotLive): "notLive",
        Int32(quantapDACStatusEgressClosed): "egressClosed",
        Int32(quantapDACStatusNoRing): "noRing",
        Int32(quantapDACStatusOversize): "oversize",
    ]

    private static func roundHz(_ rate: Double) -> Int {
        Int(rate + (rate >= 0 ? 0.5 : -0.5))
    }

    private static func reasonLabel(_ reason: Int32) -> String {
        reasonLabels[reason] ?? "?\(reason)"
    }

    static func line(
        _ s: QuantapDACStatus,
        running: Bool,
        perSecond: (read: Double, hal: Double)? = nil
    ) -> String {
        let hz = s.sampleRate.isNaN ? 0 : roundHz(s.sampleRate)
        let rates = if let perSecond {
            " rd/s=\(roundHz(perSecond.read)) hal/s=\(roundHz(perSecond.hal))"
        } else {
            " rd/s=- hal/s=-"
        }
        let gain = String(format: "%.3f", s.outputGain)
        return "dac-status why=\(reasonLabel(s.reason)) run=\(running ? 1 : 0)"
            + " hal=\(s.halLive) live=\(s.live) egress=\(s.egressAccepting)"
            + " hunt=\(s.huntGated) pre=\(s.preRollMet)"
            + " avail=\(s.availFrames) lead=\(s.leadFrames)"
            + " want=\(s.wantFrames) got=\(s.gotFrames)"
            + " under=\(s.underrunStreak) silent=\(s.silentCallbacks)/\(s.callbacks)"
            + " gain=\(gain) R=\(hz) bpf=\(s.bytesPerFrame) ch=\(s.channels)\(rates)"
    }

    mutating func next(_ status: QuantapDACStatus?, streaming: Bool) -> String? {
        guard let s = status else { return nil }
        let nowNs = DispatchTime.now().uptimeNanoseconds
        let isRunning = s.callbacks != lastCallbacks
        lastCallbacks = s.callbacks
        let key = "\(s.reason) \(isRunning ? "true" : "false") \(s.halLive) \(s.live) \(s.egressAccepting) \(s.preRollMet)"
        var perSec: (read: Double, hal: Double)?
        if hasTotals, nowNs > lastAt, s.readFrames >= lastRead {
            let dt = Double(nowNs - lastAt) / 1e9
            if dt > 0 {
                perSec = (
                    read: Double(s.readFrames - lastRead) / dt,
                    hal: Double(s.halFrames - lastHAL) / dt
                )
            }
        }
        lastRead = s.readFrames
        lastHAL = s.halFrames
        lastAt = nowNs
        hasTotals = true
        let sameKey = lastKey == key
        lastKey = key
        if sameKey, !isRunning || !streaming { return nil }
        return Self.line(s, running: isRunning, perSecond: perSec)
    }
}
