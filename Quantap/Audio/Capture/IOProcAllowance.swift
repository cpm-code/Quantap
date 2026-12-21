import Foundation

enum IOProcDial: Int, CaseIterable, Sendable {
    case huntWait = 0
    case cleanLock = 1
    case scrub = 2
    case noGapWait = 3

    var title: String {
        switch self {
        case .huntWait: "Wait before next rate"
        case .cleanLock: "Clean blocks to lock"
        case .scrub: "Scrub allowance"
        case .noGapWait: "Gapless track-change wait"
        }
    }
}

enum IOProcFamily: CaseIterable, Sendable {
    case cd
    case mid
    case hi

    var rates: [Double] {
        switch self {
        case .cd: [StreamFormat.cdRate, StreamFormat.dvdRate]
        case .mid: [StreamFormat.cdTimes2, StreamFormat.dvdTimes2]
        case .hi: [StreamFormat.cdTimes4, StreamFormat.dvdTimes4]
        }
    }

    var anchor: Double {
        rates[0]
    }

    var label: String {
        rates.map { StreamFormat.rateLabel(for: $0) }.joined(separator: " / ")
    }
}

enum IOProcAllowance {
    static let defaultsKey = "ioprocAllowances"

    private static func read(_ op: Int32, hz: Double = 0, dial: Int32 = 0, value: Int32 = 0) -> Int {
        Int(quantap_grid_ioproc_dial(op, hz, dial, value))
    }

    static var minimum: Int {
        read(Int32(quantapIOProcOpMin))
    }

    static var maximum: Int {
        read(Int32(quantapIOProcOpMax))
    }

    static func minimum(hz: Double, dial: IOProcDial) -> Int {
        read(Int32(quantapIOProcOpMin), hz: hz, dial: Int32(dial.rawValue))
    }

    static func key(family: IOProcFamily, dial: IOProcDial) -> String {
        "\(Int(family.anchor.rounded())).\(dial.rawValue)"
    }

    static func count(hz: Double, dial: IOProcDial) -> Int {
        read(Int32(quantapIOProcOpCount), hz: hz, dial: Int32(dial.rawValue))
    }

    static func defaultCount(hz: Double, dial: IOProcDial) -> Int {
        read(Int32(quantapIOProcOpDefault), hz: hz, dial: Int32(dial.rawValue))
    }

    static func set(hz: Double, dial: IOProcDial, count: Int) {
        _ = read(Int32(quantapIOProcOpSet), hz: hz, dial: Int32(dial.rawValue), value: Int32(count))
    }

    static func reset() {
        _ = read(Int32(quantapIOProcOpReset))
    }

    static func milliseconds(hz: Double, count: Int) -> Double {
        Double(read(Int32(quantapIOProcOpMsCenti), hz: hz, value: Int32(count))) / 100
    }

    static func familyLabel(family: IOProcFamily, dial: IOProcDial, count: Int) -> String {
        let times = family.rates.map { rate -> String in
            let ms = milliseconds(hz: rate, count: count)
            return String(format: "%.0f ms", ms.rounded())
        }.joined(separator: " / ")
        let unit = count == 1 ? "block" : "blocks"
        return "\(family.label) · \(dial.title) · \(count) \(unit) · \(times)"
    }

    static func snapshot() -> [String: Int] {
        var out: [String: Int] = [:]
        for family in IOProcFamily.allCases {
            for dial in IOProcDial.allCases {
                out[key(family: family, dial: dial)] = count(hz: family.anchor, dial: dial)
            }
        }
        return out
    }

    static func stepperRange(hz: Double, dial: IOProcDial) -> ClosedRange<Int> {
        let floor = minimum(hz: hz, dial: dial)
        switch dial {
        case .huntWait, .noGapWait:
            return floor...maximum
        case .cleanLock:
            let scrub = count(hz: hz, dial: .scrub)
            return floor...max(floor, scrub)
        case .scrub:
            // Unclamped above cleanLock; lowering scrub clamps cleanLock down.
            return floor...maximum
        }
    }

    static func applyStored(_ raw: Any?) {
        reset()
        guard let dict = raw as? [String: Any] else { return }
        // Apply scrub before cleanLock so the cleanLock <= scrub clamp sees the new ceiling.
        let order: [IOProcDial] = [.scrub, .huntWait, .cleanLock, .noGapWait]
        for family in IOProcFamily.allCases {
            for dial in order {
                guard let n = intValue(dict[key(family: family, dial: dial)]) else { continue }
                set(hz: family.anchor, dial: dial, count: n)
            }
        }
    }

    static func provingMark() -> String {
        let parts = IOProcFamily.allCases.map { family -> String in
            let n = count(hz: family.anchor, dial: .scrub)
            return "\(n) at \(family.label)"
        }.joined(separator: ", ")
        return "Scrub allowance \(parts)."
    }

    private static func intValue(_ raw: Any?) -> Int? {
        if let n = raw as? Int { return n }
        if let n = raw as? NSNumber { return n.intValue }
        return nil
    }
}
