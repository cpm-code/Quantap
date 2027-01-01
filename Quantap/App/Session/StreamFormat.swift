import AudioToolbox
import AVFoundation
import CoreAudio
import Foundation

func pipeInt(_ value: Int) -> Int32 {
    Int32(clamping: value)
}

struct StreamFormat: Equatable, Hashable, Sendable, CustomStringConvertible {
    var sampleRate: Double
    var bitDepth: Int
    var channels: Int
    var isFloat: Bool

    static let cdRate: Double = quantap_pcm_rate_at(0)
    static let dvdRate: Double = quantap_pcm_rate_at(1)
    static let cdTimes2: Double = quantap_pcm_rate_at(2)
    static let dvdTimes2: Double = quantap_pcm_rate_at(3)
    static let cdTimes4: Double = quantap_pcm_rate_at(4)
    static let dvdTimes4: Double = quantap_pcm_rate_at(5)
    static let cdTimes8: Double = quantap_pcm_rate_at(6)
    static let dvdTimes8: Double = quantap_pcm_rate_at(7)
    static let cdTimes16: Double = quantap_pcm_rate_at(8)
    static let dvdTimes16: Double = quantap_pcm_rate_at(9)

    static let cdRateHz = Int(quantapPCMIntRate44100)
    static let dvdRateHz = Int(quantapPCMIntRate48000)

    static let fallback = StreamFormat(sampleRate: cdRate, bitDepth: 16, channels: 2)
    static let minRate: Double = quantap_pcm_min_rate()

    static func isLiveRate(_ rate: Double) -> Bool {
        quantap_stream_rate_is_live(rate) != 0
    }

    init(sampleRate: Double, bitDepth: Int, channels: Int, isFloat: Bool = false) {
        var fields = QuantapStreamFormatFields()
        quantap_stream_format_sanitize(sampleRate, Int32(bitDepth), Int32(channels), isFloat ? 1 : 0, &fields)
        self.sampleRate = fields.sampleRate
        self.bitDepth = Int(fields.bitDepth)
        self.channels = Int(fields.channels)
        self.isFloat = fields.isFloat != 0
    }

    static func dspIngress(sampleRate: Double) -> StreamFormat {
        StreamFormat(sampleRate: sampleRate, bitDepth: 32, channels: 2)
    }

    static func pcmWidth(_ bits: Int) -> Int {
        Int(quantap_pcm_width(pipeInt(bits)))
    }

    static func tapWidth(_ bits: Int) -> Int {
        Int(quantap_tap_width(pipeInt(bits)))
    }

    var bytesPerFrame: Int {
        Int(quantap_stream_bytes_per_frame(pipeInt(channels), pipeInt(bitDepth)))
    }

    var framesPerSecond: Int {
        Int(quantap_stream_frames_per_second(sampleRate))
    }

    static func live(sampleRate: Double, bitDepth: Int, channels: Int) -> StreamFormat {
        StreamFormat(sampleRate: sampleRate, bitDepth: bitDepth, channels: channels)
    }

    static func sanitizedRate(_ rate: Double, fallback: Double = cdRate) -> Double {
        quantap_sanitized_rate(rate, fallback)
    }

    var description: String {
        "\(depthLabel) / \(rateLabel) / \(channels)ch"
    }

    static func rateLabel(for rate: Double) -> String {
        let fps = Int32(sanitizedRate(rate).rounded())
        return QuantapCString.fill(64) { quantap_rate_label(rate, fps, $0, $1) }
    }

    var rateLabel: String {
        Self.rateLabel(for: sampleRate)
    }

    var depthLabel: String {
        "\(bitDepth)-bit"
    }

    func httpSinkFormat(contentBits: Int) -> StreamFormat {
        StreamFormat(sampleRate: sampleRate, bitDepth: contentBits, channels: channels, isFloat: isFloat)
    }

    var shortLabel: String {
        "\(depthLabel) \(rateLabel)"
    }

    static let usbPCMRates: [Double] = loadUSBPCMRates()

    private static func loadUSBPCMRates() -> [Double] {
        var rates = [Double](repeating: 0, count: 16)
        let wrote = quantap_usb_pcm_rates(&rates, Int32(rates.count))
        let take = min(max(Int(wrote), 0), rates.count)
        return Array(rates.prefix(take))
    }

    func matchesRate(_ rate: Double) -> Bool {
        LocalDACClock.rateMatches(sampleRate, rate)
    }

    func matches(_ other: StreamFormat) -> Bool {
        bitDepth == other.bitDepth
            && channels == other.channels
            && isFloat == other.isFloat
            && matchesRate(other.sampleRate)
    }

    static func == (lhs: StreamFormat, rhs: StreamFormat) -> Bool {
        lhs.matches(rhs)
    }

    var dlnaMimeType: String {
        QuantapCString.fill(128) {
            quantap_stream_dlna_mime(pipeInt(bitDepth), pipeInt(framesPerSecond), pipeInt(channels), $0, $1)
        }
    }

    func capped(to caps: RendererCapabilities) -> StreamFormat {
        caps.cap(self)
    }
}

enum UnitVolumeDACBump: Equatable, Sendable {
    static let defaultEnabled = true

    static var epsilonDb: Double {
        quantap_dac_volume_bump_epsilon_db()
    }

    static let title = "DAC volume"

    static let help = "When PEQ or ISP headroom lowers level, add that difference on the output volume (USB or software) if the control still has room. For PEQ, quieter is the average level across the band, so a broad cut still counts when some frequency is at 0 dB. The limiter and True Peak path stay as they are. On by default (applies when PEQ or ISP headroom is enabled)."

    enum Decision: Equatable, Sendable {
        case off
        case needsHardware
        case peqNotLower
        case dacFull
        case bumped(Double)
    }

    static func peqLowersDb(levelDb: Double) -> Double {
        quantap_dac_volume_bump_peq_lowers_db(levelDb)
    }

    static func headroomDb(currentDb: Double, ceilingDb: Double) -> Double {
        quantap_dac_volume_bump_headroom_db(currentDb, ceilingDb)
    }

    static func decibels(enabled: Bool, peqLowersDb: Double, headroomDb: Double) -> Double {
        quantap_dac_volume_bump_decibels(enabled ? 1 : 0, peqLowersDb, headroomDb)
    }

    static func decision(enabled: Bool, dspOn: Bool, hearing: Bool, levelDb: Double, currentDb: Double, ceilingDb: Double) -> Decision {
        var bump = 0.0
        switch Int(quantap_dac_volume_bump_decision(enabled ? 1 : 0, dspOn ? 1 : 0, hearing ? 1 : 0, levelDb, currentDb, ceilingDb, &bump)) {
        case quantapDACVolumeBumpNeedsHardware: return .needsHardware
        case quantapDACVolumeBumpPEQNotLower: return .peqNotLower
        case quantapDACVolumeBumpDACFull: return .dacFull
        case quantapDACVolumeBumpBumped: return .bumped(bump)
        default: return .off
        }
    }

    static func caption(_ decision: Decision) -> String {
        switch decision {
        case .off: "Off"
        case .needsHardware: "On · DAC volume is not in use"
        case .peqNotLower: "On · No headroom cut active"
        case .dacFull: "On · DAC volume is already full"
        case .bumped(let db): String(format: "On · DAC %+.1f dB", db)
        }
    }

    static func scalar(slider: Double, bumpDb: Double, range: ClosedRange<Float>, ceilingDb: Float) -> Double {
        quantap_unit_volume_bump_scalar(slider, bumpDb, range.lowerBound, range.upperBound, ceilingDb)
    }

    static func capPinsDecibels(slider: Double, lowersDb: Double, range: ClosedRange<Float>, ceilingDb: Float) -> Bool {
        quantap_volume_peq_cap_pins_db(slider, lowersDb, range.lowerBound, range.upperBound, ceilingDb) != 0
    }

    static func capMarkPercent(lowersDb: Double, range: ClosedRange<Float>, ceilingDb: Float, safetyPercent: Int) -> Int? {
        let percent = quantap_volume_peq_cap_mark_percent(
            lowersDb, range.lowerBound, range.upperBound, ceilingDb, Int32(safetyPercent)
        )
        return percent < 0 ? nil : Int(percent)
    }
}
