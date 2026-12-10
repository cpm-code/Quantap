import CoreAudio
import Foundation

enum DashboardPanelID: String, CaseIterable, Sendable {
    case dsp
    case abCompare
    case tone
    case crossfeed
    case interpolator
    case dspOutput
    case outputs
    case remoteRenderers
    case diagnostics
    case tapProbe
    case diagCapture
    case diagChrome
    case diagBitExact
    case diagTrace
    case diagLogging
    case analyser
    case analyserCompare

    var storageKey: String {
        "dashboardPanelExpanded.\(rawValue)"
    }

    var displayName: String {
        switch self {
        case .dsp: "DSP"
        case .abCompare: "A|B"
        case .tone: "PEQ"
        case .crossfeed: "Crossfeed"
        case .interpolator: "Interpolator"
        case .dspOutput: "Output"
        case .outputs: String(localized: "Outputs")
        case .remoteRenderers: String(localized: "Remote renderers")
        case .diagnostics: String(localized: "Diagnostics")
        case .tapProbe: String(localized: "Tap probe")
        case .diagCapture: String(localized: "Audio path")
        case .diagChrome: String(localized: "UI")
        case .diagBitExact: String(localized: "Bit tests")
        case .diagTrace: String(localized: "PCM trace")
        case .diagLogging: String(localized: "Logging")
        case .analyser: String(localized: "Analyser")
        case .analyserCompare: String(localized: "Compare")
        }
    }

    var isTopLevel: Bool {
        Self.topLevel.contains(self)
    }

    var diagnosticsSymbol: String? {
        switch self {
        case .diagCapture: "waveform"
        case .diagChrome: "gauge.with.dots.needle.33percent"
        case .diagBitExact: "checkmark.seal"
        case .diagTrace: "list.number"
        case .diagLogging: "text.alignleft"
        case .tapProbe: "doc.text"
        default: nil
        }
    }

    static var dspNested: [DashboardPanelID] {
        // Same order as DSPBlock processPlanar: PEQ, Crossfeed, FIR, then A/B and Output.
        [.tone, .crossfeed, .interpolator, .abCompare, .dspOutput]
    }

    static var outputsNested: [DashboardPanelID] {
        [.remoteRenderers]
    }

    static var diagnosticsNested: [DashboardPanelID] {
        [
            .diagCapture, .diagChrome, .diagBitExact, .diagTrace,
            .diagLogging, .tapProbe,
        ]
    }

    static var analyserNested: [DashboardPanelID] {
        [.analyserCompare]
    }

    static var topLevel: [DashboardPanelID] {
        [.outputs, .dsp, .analyser, .diagnostics]
    }
}

enum DashboardTopLevelPanelID: String, CaseIterable, Sendable {
    case outputs
    case dsp
    case analyser
    case diagnostics

    init?(panelID: DashboardPanelID) {
        switch panelID {
        case .outputs: self = .outputs
        case .dsp: self = .dsp
        case .analyser: self = .analyser
        case .diagnostics: self = .diagnostics
        default: return nil
        }
    }

    var panelID: DashboardPanelID {
        switch self {
        case .outputs: .outputs
        case .dsp: .dsp
        case .analyser: .analyser
        case .diagnostics: .diagnostics
        }
    }
}

enum DashboardPanelMove: String, Equatable, Sendable, CaseIterable {
    case up
    case down
    case top
    case bottom

    var title: String {
        switch self {
        case .up: String(localized: "Move Up")
        case .down: String(localized: "Move Down")
        case .top: String(localized: "Move to Top")
        case .bottom: String(localized: "Move to Bottom")
        }
    }
}

struct DashboardPanelReorder: Sendable {
    var canMove: @Sendable (DashboardPanelID, DashboardPanelMove) -> Bool
    var move: @Sendable (DashboardPanelID, DashboardPanelMove) -> Void
    var reset: @Sendable () -> Void

    func availableMoves(_ id: DashboardPanelID) -> [DashboardPanelMove] {
        DashboardPanelMove.allCases.filter { canMove(id, $0) }
    }
}

enum DashboardPanelOrder {
    static let storageKey = "dashboardPanelOrder"
    static var defaultOrder: [DashboardPanelID] {
        DashboardPanelID.topLevel
    }

    static func resolve(_ stored: [String]?) -> [DashboardPanelID] {
        let known = defaultOrder
        guard let stored else { return known }
        if stored.isEmpty { return known }
        var seen = Set<DashboardPanelID>()
        var ordered: [DashboardPanelID] = []
        ordered.reserveCapacity(known.count)
        for raw in stored {
            guard let id = DashboardPanelID(rawValue: raw), id.isTopLevel else { continue }
            if seen.contains(id) { continue }
            seen.insert(id)
            ordered.append(id)
        }
        for id in known where !seen.contains(id) {
            ordered.append(id)
        }
        return ordered
    }

    static func encode(_ order: [DashboardPanelID]) -> [String] {
        resolve(order.map(\.rawValue)).map(\.rawValue)
    }

    static func load(defaults: UserDefaults) -> [DashboardPanelID] {
        resolve(defaults.stringArray(forKey: storageKey))
    }

    static func save(_ order: [DashboardPanelID], defaults: UserDefaults) {
        defaults.set(encode(order), forKey: storageKey)
    }

    static func reset(defaults: UserDefaults) {
        defaults.removeObject(forKey: storageKey)
    }

    static func canMove(
        _ order: [DashboardPanelID],
        id: DashboardPanelID,
        action: DashboardPanelMove
    ) -> Bool {
        destinationIndex(order, id: id, action: action) != nil
    }

    static func moved(
        _ order: [DashboardPanelID],
        id: DashboardPanelID,
        action: DashboardPanelMove
    ) -> [DashboardPanelID] {
        guard let from = resolved(order).firstIndex(of: id), let to = destinationIndex(order, id: id, action: action) else {
            return resolved(order)
        }
        return moved(resolved(order), from: from, to: to)
    }

    static func moved(
        _ order: [DashboardPanelID],
        from: Int,
        to: Int
    ) -> [DashboardPanelID] {
        let current = resolved(order)
        guard current.indices.contains(from), to >= 0, to <= current.count, from != to else { return current }
        var next = current
        let item = next.remove(at: from)
        let dest = min(max(to, 0), next.count)
        next.insert(item, at: dest)
        return next
    }

    static func dropped(
        _ order: [DashboardPanelID],
        sourceRaw: String?,
        onto target: DashboardPanelID
    ) -> [DashboardPanelID] {
        let current = resolved(order)
        guard let sourceRaw, let source = DashboardPanelID(rawValue: sourceRaw), source.isTopLevel, target.isTopLevel, let from = current.firstIndex(of: source), let to = current.firstIndex(of: target) else { return current }
        return moved(current, from: from, to: to)
    }

    static func destinationIndex(
        _ order: [DashboardPanelID],
        id: DashboardPanelID,
        action: DashboardPanelMove
    ) -> Int? {
        let current = resolved(order)
        guard let from = current.firstIndex(of: id) else { return nil }
        switch action {
        case .up:
            guard from > 0 else { return nil }
            return from - 1
        case .down:
            guard from < current.count - 1 else { return nil }
            return from + 1
        case .top:
            guard from > 0 else { return nil }
            return 0
        case .bottom:
            guard from < current.count - 1 else { return nil }
            return current.count - 1
        }
    }

    private static func resolved(_ order: [DashboardPanelID]) -> [DashboardPanelID] {
        resolve(order.map(\.rawValue))
    }
}

struct HALObjectID: Equatable, Hashable, Sendable {
    let rawValue: AudioObjectID

    static let none = HALObjectID(0)

    init(_ rawValue: AudioObjectID) {
        self.rawValue = rawValue
    }

    var isPresent: Bool {
        rawValue != 0 && rawValue != AudioObjectID(kAudioObjectUnknown)
    }

    var present: AudioObjectID? {
        isPresent ? rawValue : nil
    }

    static func present(_ raw: AudioObjectID) -> HALObjectID? {
        let id = HALObjectID(raw)
        return id.isPresent ? id : nil
    }
}

extension AudioObjectID { var asHAL: HALObjectID {
    HALObjectID(self)
} }

enum AppleMusicBundle: Equatable, Sendable, CaseIterable {
    case music
    case musicMac
    case iTunes

    var rawValue: String {
        QuantapCString.fill(32) { quantap_apple_music_bundle_id(Int32(indexCode), $0, $1) }
    }

    init?(rawValue: String) {
        let code = quantap_apple_music_bundle_parse(rawValue)
        switch code {
        case 0: self = .music
        case 1: self = .musicMac
        case 2: self = .iTunes
        default: return nil
        }
    }

    static func matches(_ id: String?) -> Bool {
        guard let id else { return false }
        return quantap_apple_music_bundle_matches(id) != 0
    }

    static func matches(bundleID: String?, localizedName: String?) -> Bool {
        quantap_apple_music_bundle_matches_running(bundleID, localizedName) != 0
    }

    private var indexCode: Int {
        switch self {
        case .music: 0
        case .musicMac: 1
        case .iTunes: 2
        }
    }
}

typealias CaptureKind = QuantapCaptureKind; extension QuantapCaptureKind: CaseIterable, Identifiable {
    public static var allCases: [QuantapCaptureKind] {
        [.processTap, .loopback]
    }

    public var id: String {
        persistName
    }

    private func paint() -> (persist: String, menu: String) {
        QuantapCString.fillPair(24, 48) { p, pn, m, mn in
            quantap_capture_kind_paint(Int32(rawValue), p, pn, m, mn)
        }
    }

    var persistName: String {
        paint().persist
    }

    var menuLabel: String {
        paint().menu
    }

    init?(rawValue: String) {
        let code = quantap_capture_kind_parse(rawValue)
        guard code >= 0, let value = QuantapCaptureKind(rawValue: QuantapCaptureKind.RawValue(code))
        else { return nil }
        self = value
    }
}
