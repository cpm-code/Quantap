import AVFoundation
import CoreAudio
import Foundation

extension CaptureChrome {
    static let unknownTrackName = "—"

    static func musicTrackKnown(cardName: String) -> Bool {
        let trimmed = cardName.trimmingCharacters(in: .whitespacesAndNewlines)
        return !trimmed.isEmpty && trimmed != unknownTrackName
    }

    static func musicCardTrackName(
        trackName: String?,
        trackArtist: String?,
        fallbackTitle: String
    ) -> String {
        if let name = trackName, !name.isEmpty {
            let artist = trackArtist ?? ""
            if artist.isEmpty { return name }
            return "\(artist) — \(name)"
        }
        let title = fallbackTitle.trimmingCharacters(in: .whitespacesAndNewlines)
        guard musicTrackKnown(cardName: title) else { return unknownTrackName }
        return title
    }

    enum MusicCardArtHoverRole: String, Equatable, Sendable, CaseIterable {
        case track
        case album
        case kind

        var label: String {
            switch self {
            case .track: "Track"
            case .album: "Album"
            case .kind: "Kind"
            }
        }

        var help: String {
            switch self {
            case .track:
                "Artist — title, same as the Music log Track column."
            case .album:
                "Album name from Music playerInfo — not year, rate, or playlist."
            case .kind:
                "Music file kind from AppleScript (codec / service), not sample rate or bit depth."
            }
        }
    }

    static func musicCardArtHoverLine(role: MusicCardArtHoverRole, value: String) -> String? {
        let trimmed = value.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty else { return nil }
        switch role {
        case .track:
            guard musicTrackKnown(cardName: trimmed) else { return nil }
            return trimmed
        case .album, .kind:
            return "\(role.label) · \(trimmed)"
        }
    }

    static func musicCardArtHover(
        cardName: String,
        album: String,
        kind: String
    ) -> String {
        MusicCardArtHoverRole.allCases.compactMap { role in
            let value: String = switch role {
            case .track: cardName
            case .album: album
            case .kind: kind
            }
            return musicCardArtHoverLine(role: role, value: value)
        }
        .joined(separator: "\n")
    }
}

enum MixDumpHALWrite: Equatable, Sendable, CaseIterable {
    case usbInteger
    case nominalAndKeepLayout
    case nominalOnly

    init(cCode: Int32) {
        self = policyFromCode(cCode, unknown: .nominalOnly)
    }

    var logName: String {
        switch self {
        case .usbInteger: "usbInteger"
        case .nominalAndKeepLayout: "keepLayout"
        case .nominalOnly: "nominalOnly"
        }
    }
}

enum MixDumpHAL {
    static func write(
        isMixDumpDevice: Bool,
        tapMinted: Bool,
        ioStartArmed: Bool
    ) -> MixDumpHALWrite {
        let code = quantap_mix_dump_hal_write(isMixDumpDevice ? 1 : 0, tapMinted ? 1 : 0, ioStartArmed ? 1 : 0)
        return MixDumpHALWrite(cCode: code)
    }

    static func mayRememberLoopback(tapMinted: Bool, ioStartArmed: Bool) -> Bool {
        quantap_mix_dump_may_move_system_default(tapMinted ? 1 : 0, ioStartArmed ? 1 : 0) != 0
    }
}

enum GridHuntOrder {
    static let productionRates: [GridHuntRate] = GridHuntRate.allCases
    static let presetKey = "gridHuntOrderPreset"
    static let customKey = "gridHuntOrderCustom"

    static func label(for rates: [Double]) -> String {
        rates.map { StreamFormat.rateLabel(for: $0) }.joined(separator: " → ")
    }

    static func label(for order: [GridHuntRate]) -> String {
        label(for: order.map(\.hz))
    }

    static func decodePreset(_ raw: String?) -> GridHuntOrderPreset {
        guard let raw, let preset = GridHuntOrderPreset(rawValue: raw) else {
            return .production
        }
        return preset
    }

    static func decodeCustom(_ raw: [Int]?) -> [GridHuntRate]? {
        guard let raw, raw.count == GridHuntRate.allCases.count else { return nil }
        var seen = Set<UInt8>()
        var out: [GridHuntRate] = []
        for value in raw {
            guard let rate = GridHuntRate.from(raw: Int64(value)),
                  seen.insert(UInt8(rate.rawValue)).inserted else { return nil }
            out.append(rate)
        }
        return out
    }

    static func resolvedRates(
        preset: GridHuntOrderPreset,
        custom: [GridHuntRate]
    ) -> [Double] {
        if let fixed = preset.fixedRates { return fixed }
        let order = decodeCustom(custom.map { Int($0.rawValue) }) ?? productionRates
        return order.map(\.hz)
    }

    static func load(from defaults: UserDefaults = .standard) -> (
        preset: GridHuntOrderPreset,
        custom: [GridHuntRate],
        rates: [Double]
    ) {
        let preset = decodePreset(defaults.string(forKey: presetKey))
        let storedCustom = decodeCustom(defaults.array(forKey: customKey) as? [Int])
        let custom = storedCustom ?? productionRates
        let rates = resolvedRates(preset: preset, custom: custom)
        return (preset, custom, rates)
    }

    @discardableResult
    static func apply(
        preset: GridHuntOrderPreset,
        custom: [GridHuntRate]
    ) -> Bool {
        if preset == .custom,
           decodeCustom(custom.map { Int($0.rawValue) }) == nil {
            quantap_grid_hunt_reset_order()
            return false
        }
        let rates = resolvedRates(preset: preset, custom: custom)
        guard rates.count == GridHuntRate.allCases.count else {
            quantap_grid_hunt_reset_order()
            return false
        }
        let buf = rates
        let ok = buf.withUnsafeBufferPointer { ptr in
            guard let base = ptr.baseAddress else { return false }
            return quantap_grid_hunt_set_order(base, Int32(buf.count)) != 0
        }
        if !ok {
            quantap_grid_hunt_reset_order()
        }
        return ok
    }

    @discardableResult
    static func applyFromStore(defaults: UserDefaults = .standard) -> Bool {
        let loaded = load(from: defaults)
        return apply(preset: loaded.preset, custom: loaded.custom)
    }
}

extension CaptureChrome {
    enum RateOrigin: String, Equatable, Sendable, CaseIterable {
        case db
        case discovered
        case file

        var badge: String {
            CaptureChromePaint.cString(cap: 16) { buf, cap in
                quantap_capture_rate_origin_badge(policyCode(self), buf, cap)
            }
        }

        var help: String {
            CaptureChromePaint.cString(cap: 128) { buf, cap in
                quantap_capture_rate_origin_help(policyCode(self), buf, cap)
            }
        }

        var tone: Tone {
            policyFromCode(quantap_capture_rate_origin_tone(policyCode(self)), unknown: .blue)
        }

        static func resolve(
            seedHz: Double?,
            lockedHz: Double,
            historyEnabled: Bool = TrackRateRace.historyEnabledDefault,
            fileSeed: Bool = false
        ) -> RateOrigin? {
            let code = quantap_capture_rate_origin_resolve(
                seedHz ?? 0,
                seedHz != nil ? 1 : 0,
                lockedHz,
                historyEnabled ? 1 : 0,
                fileSeed ? 1 : 0
            )
            if code < 0 { return nil }
            return policyFromCode(code, unknown: .discovered)
        }

        static func locked(lockedHz: Double, current: RateOrigin?) -> RateOrigin? {
            let code = quantap_music_locked_source_origin(
                lockedHz,
                current != nil ? 1 : 0,
                current.map { policyCode($0) } ?? 0
            )
            if code < 0 { return nil }
            return policyFromCode(code, unknown: .discovered)
        }

        static func afterHistoryEnabled(_ current: RateOrigin?, historyEnabled: Bool) -> RateOrigin? {
            let code = quantap_music_origin_after_history_enabled(
                current.map { policyCode($0) } ?? 0,
                current != nil ? 1 : 0,
                historyEnabled ? 1 : 0
            )
            if code < 0 { return nil }
            return policyFromCode(code, unknown: .discovered)
        }

        static var badges: [String] {
            allCases.map(\.badge)
        }
    }
}

enum HALIOPeriod {
    static func bufferFrames(for rate: Double) -> UInt32 {
        quantap_tap_hal_buffer_frames(rate)
    }

    static func mixHopBufferRate(have: Double, want: Double) -> Double {
        quantap_mix_hal_hop_buffer_rate(have, want)
    }

    static func setDoublePeriod(_ on: Bool) {
        quantap_tap_hal_buffer_double_set(on ? 1 : 0)
    }

    static func setAudioWorkgroup(_ on: Bool) {
        quantap_tap_hal_workgroup_set(on ? 1 : 0)
    }
}

enum TapIOBuffer {
    static let pinRate: Double = StreamFormat.dvdTimes4

    static var pinFrames: UInt32 {
        HALIOPeriod.bufferFrames(for: pinRate)
    }

    static func readQuantum(liveHz: Double) -> UInt32 {
        quantap_tap_io_read_quantum(liveHz)
    }

    static func mayConsume(queuedFrames: Int, liveHz: Double) -> Bool {
        quantap_tap_io_may_consume(Int32(queuedFrames), liveHz) != 0
    }

    static func maySet(ioStartArmed: Bool) -> Bool {
        quantap_tap_io_buffer_may_set(ioStartArmed ? 1 : 0) != 0
    }
}

enum TapBufferLine {
    static func caption(holding: Bool, queuedSeconds: Double, targetSeconds: Double) -> String {
        CaptureChromePaint.cString(cap: 48) { buf, cap in
            quantap_tap_buffer_caption(holding ? 1 : 0, queuedSeconds, targetSeconds, buf, cap)
        }
    }

    static var help: String {
        CaptureChromePaint.cString(cap: 96) { buf, cap in
            quantap_tap_buffer_help(buf, cap)
        }
    }
}
