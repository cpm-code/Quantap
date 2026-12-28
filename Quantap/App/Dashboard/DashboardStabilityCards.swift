import AppKit
import SwiftUI

enum HopCardSlot: String, CaseIterable, Hashable {
    case music
    case tap
    case dsp
    case httpTx
    case httpRx
    case dac

    var bridgeSlot: Int32 {
        switch self {
        case .music: Int32(quantapHopCardSlotMusic.rawValue)
        case .tap: Int32(quantapHopCardSlotTap.rawValue)
        case .dsp: Int32(quantapHopCardSlotDSP.rawValue)
        case .httpTx: Int32(quantapHopCardSlotHTTPTx.rawValue)
        case .httpRx: Int32(quantapHopCardSlotHTTPRx.rawValue)
        case .dac: Int32(quantapHopCardSlotDAC.rawValue)
        }
    }

    static func decode(_ raw: [String]?) -> Set<HopCardSlot> {
        guard let raw else { return [] }
        return Set(raw.compactMap(HopCardSlot.init(rawValue:)))
    }

    static func encode(_ slots: Set<HopCardSlot>) -> [String] {
        slots.map(\.rawValue).sorted()
    }
}

enum HopCardSlice {
    static let width: CGFloat = 36
    static let hideHelp = "Hide card"
    static let showHelp = "Show card"

    static func groupWeight(shown: Int, collapsed: Int) -> CGFloat {
        CGFloat(quantap_hop_card_group_weight(Int32(shown), Int32(collapsed)))
    }
}

enum StageCardRowLayout {
    static func columnWidths(
        totalWidth: CGFloat,
        spacing: CGFloat,
        weights: [CGFloat],
        hugIdeals: [CGFloat]
    ) -> [CGFloat] {
        let count = weights.count
        guard count > 0 else { return [] }
        precondition(hugIdeals.count == count)
        let weightVals = weights.map { Double($0) }
        let hugVals = hugIdeals.map { Double($0) }
        var out = [Double](repeating: 0, count: count)
        let ok = weightVals.withUnsafeBufferPointer { weightBuf in
            hugVals.withUnsafeBufferPointer { hugBuf in
                out.withUnsafeMutableBufferPointer { outBuf in
                    quantap_stage_card_row_column_widths(
                        Double(totalWidth),
                        Double(spacing),
                        weightBuf.baseAddress,
                        hugBuf.baseAddress,
                        Int32(count),
                        outBuf.baseAddress
                    )
                }
            }
        }
        guard ok == 1 else { return [] }
        return out.map { CGFloat($0) }
    }
}

enum HopCardOverflow {
    static func hideMask(
        totalWidth: CGFloat,
        present: Set<HopCardSlot>,
        userCollapsed: Set<HopCardSlot>,
        musicHugWidth: CGFloat
    ) -> Set<HopCardSlot> {
        var presentMask: Int32 = 0
        var userMask: Int32 = 0
        for slot in HopCardSlot.allCases {
            let bit = Int32(1) << slot.bridgeSlot
            if present.contains(slot) { presentMask |= bit }
            if userCollapsed.contains(slot) { userMask |= bit }
        }
        let hide = quantap_hop_card_overflow_hide_mask(Double(totalWidth), presentMask, userMask, Double(musicHugWidth))
        return Set(HopCardSlot.allCases.filter { hide & (Int32(1) << $0.bridgeSlot) != 0 })
    }
}

enum StageCardHeaderTrail {
    static let spacing: CGFloat = 6

    enum Kind: String, Equatable, CaseIterable {
        case rateOrigin
        case extra
        case status
    }

    enum Item: Equatable, Identifiable {
        case rateOrigin(String)
        case extra(String)
        case status(String)

        var id: Kind {
            switch self {
            case .rateOrigin: .rateOrigin
            case .extra: .extra
            case .status: .status
            }
        }

        var kind: Kind {
            id
        }
    }

    static func showsRateOrigin(_ origin: String?) -> Bool {
        nonBlank(origin)
    }

    static func showsExtra(_ extra: String?) -> Bool {
        nonBlank(extra)
    }

    static func showsStatus(_ status: String) -> Bool {
        nonBlank(status)
    }

    private static func nonBlank(_ text: String?) -> Bool {
        guard let text else { return false }
        return !text.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty
    }

    static func items(rateOrigin: String? = nil, extra: String?, status: String) -> [Item] {
        var out: [Item] = []
        if let rateOrigin, nonBlank(rateOrigin) { out.append(.rateOrigin(rateOrigin)) }
        if let extra, nonBlank(extra) { out.append(.extra(extra)) }
        if nonBlank(status) { out.append(.status(status)) }
        return out
    }
}

struct DashboardSectionNotice: Equatable {
    var text: String
    var symbol: String = "info.circle"
    var urgent: Bool = false
}

enum DashboardReserve {
    static let noticeMinHeight: CGFloat = 22
    static let sessionLogListHeight: CGFloat = 180
    static let sessionEventCap = 80
    static let captionLineMinHeight: CGFloat = 14
}

enum NewestFirstLog {
    static func prepend<Element>(_ item: Element, onto items: [Element], cap: Int) -> [Element] {
        guard cap > 0 else { return [] }
        var next = items
        next.insert(item, at: 0)
        if next.count > cap {
            next.removeLast(next.count - cap)
        }
        return next
    }
}

enum RemoteRendererRowDetail {
    static func line(selected: Bool, capsSummary: String, profileSummary: String?) -> String? {
        if selected {
            let caps = capsSummary.trimmingCharacters(in: .whitespacesAndNewlines)
            return caps.isEmpty ? nil : caps
        }
        guard let profile = profileSummary?.trimmingCharacters(in: .whitespacesAndNewlines),
              !profile.isEmpty else { return nil }
        return profile
    }

    static func subtitle(host: String, detail: String?) -> String {
        let trimmedHost = host.trimmingCharacters(in: .whitespacesAndNewlines)
        let trimmedDetail = detail?.trimmingCharacters(in: .whitespacesAndNewlines) ?? ""
        if trimmedHost.isEmpty { return trimmedDetail }
        if trimmedDetail.isEmpty { return trimmedHost }
        return "\(trimmedHost) · \(trimmedDetail)"
    }
}

enum RemoteRendererSearchCaption {
    static let emptyList =
        "No remote renderer yet. Find remote renderers searches the selected network."

    static func line(adapterName: String, missing: Bool, pickerLabel: String?) -> String {
        let name = adapterName.trimmingCharacters(in: .whitespacesAndNewlines)
        if name.isEmpty {
            return "Searching all attached networks."
        }
        if missing {
            return "\(name) is unplugged."
        }
        let label = pickerLabel?.trimmingCharacters(in: .whitespacesAndNewlines) ?? ""
        return "Searching \(label.isEmpty ? name : label)."
    }
}

enum OutputVolumePathCaption {
    static func line(
        usesHardwareVolume: Bool,
        kind: HALHardwareVolumeKind,
        client: DACHALClientKind,
        integerDeclined: Bool
    ) -> String {
        if usesHardwareVolume {
            switch kind {
            case .usbDAC:
                if client.isInteger {
                    return "Integer mode · USB DAC volume"
                }
                if integerDeclined {
                    return "Float mode (integer unsupported) · USB DAC volume"
                }
                return "PCM bit-perfect · USB DAC chip"
            case .builtin:
                return builtinOrDevice(
                    client: client,
                    integerDeclined: integerDeclined,
                    integer: "Integer mode · Mac speakers",
                    declined: "Float mode (integer unsupported) · Mac speakers",
                    float: "Float mode · Mac speakers"
                )
            case .device:
                return builtinOrDevice(
                    client: client,
                    integerDeclined: integerDeclined,
                    integer: "Integer mode · device volume",
                    declined: "Float mode (integer unsupported) · device volume",
                    float: "Float mode · device volume"
                )
            case .none:
                return "Device volume"
            }
        }
        switch kind {
        case .usbDAC: return "Software volume · USB DAC held at 100%"
        case .builtin: return "Software volume · Mac speakers held at 100%"
        case .device: return "Software volume · device held at 100%"
        case .none: return "Software volume"
        }
    }

    private static func builtinOrDevice(
        client: DACHALClientKind,
        integerDeclined: Bool,
        integer: String,
        declined: String,
        float: String
    ) -> String {
        if client.isInteger { return integer }
        if integerDeclined || client == .float32Declined { return declined }
        return float
    }
}

enum HopWordChrome {
    static func color(_ width: HopWidth) -> Color {
        if width.isIntegerWord { return .green }
        if width.isFloat { return .orange }
        return .primary
    }
}

enum ListenButtonTitle {
    static let start = "Start"
    static let stop = "Stop"
    static let all = [start, stop]

    static func title(streaming: Bool) -> String {
        streaming ? stop : start
    }
}

enum ListenButtonChrome {
    static func hover(
        streaming: Bool,
        canStart: Bool,
        liveChain: LiveChainHealthFacts,
        firstRun: FirstRunFacts,
        blocked: String
    ) -> String {
        if streaming {
            return LiveChainHealthChecklist.listenHover(liveChain, streaming: true)
                ?? "Stop Listen (⌘↩). Music monitoring stays up."
        }
        return FirstRunChecklist.listenHover(firstRun, streaming: false)
            ?? (canStart ? "Start Listen to the armed output (⌘↩)." : blocked)
    }
}

enum DashboardStatusLine {
    enum Tone: Equatable, Sendable {
        case routine
        case attention
        case failure
    }

    static func text(_ status: String) -> String? {
        let trimmed = status.trimmingCharacters(in: .whitespacesAndNewlines)
        return trimmed.isEmpty ? nil : trimmed
    }

    static func tone(_ status: String) -> Tone {
        let trimmed = status.trimmingCharacters(in: .whitespacesAndNewlines)
        if DashboardStatusBadge.isFailure(trimmed) { return .failure }
        if DashboardStatusBadge.label(trimmed) == nil { return .routine }
        return .attention
    }
}

enum PanicMuteChrome {
    static func help(showsDAC: Bool, showsRemote: Bool) -> String {
        switch (showsDAC, showsRemote) {
        case (true, true): "Mute the Local DAC and remote renderer (⌘.)"
        case (true, false): "Mute the Local DAC (⌘.)"
        case (false, true): "Mute the remote renderer (⌘.)"
        case (false, false): "Panic Mute (⌘.)"
        }
    }

    static func menuTitle(showsDAC: Bool, showsRemote: Bool) -> String {
        switch (showsDAC, showsRemote) {
        case (true, true): "Panic Mute Local DAC and remote renderer"
        case (true, false): "Panic Mute Local DAC"
        case (false, true): "Panic Mute remote renderer"
        case (false, false): "Panic Mute"
        }
    }
}

enum DevicePickerChrome {
    static func monitorPlaceholder(listedEmpty: Bool, selectedID: UInt32, remoteMonitor: Bool = false) -> String? {
        if listedEmpty { return remoteMonitor ? "No Local DAC monitor found" : "No speakers or DAC found" }
        if selectedID == 0 { return remoteMonitor ? "Pick a Local DAC monitor" : "Pick a Local DAC" }
        return nil
    }

    static func keepsUnlistedSelection(selectedID: UInt32, listedIDs: [UInt32]) -> Bool {
        selectedID != 0 && !listedIDs.contains(selectedID)
    }

    static func loopbackPlaceholder(listedEmpty: Bool, selectedID: UInt32) -> String? {
        if listedEmpty { return "No loopback — install a 2-channel loopback driver" }
        if selectedID == 0 { return "Pick a loopback" }
        return nil
    }

    static func listedMonitorLabel(pickerLabel: String, deviceName: String, unmeasured: Bool) -> String {
        guard OutputSinkChrome.named(deviceName) != nil else {
            return unmeasured ? "— · unmeasured" : "—"
        }
        let name = OutputSinkChrome.named(pickerLabel) ?? OutputSinkChrome.displayName(deviceName)
        return unmeasured ? "\(name) · unmeasured" : name
    }
}

enum MenuBarSignalSummaryChrome {
    static func summary(labels: [String], destination: String) -> String {
        if labels.isEmpty {
            return OutputSinkChrome.named(destination) ?? "Idle"
        }
        return labels.joined(separator: " · ")
    }
}

enum LoudnessChrome {
    static func toggleEnabled(dspOn: Bool, showsDAC: Bool) -> Bool {
        dspOn && showsDAC
    }

    static func toggleHelp(showsDAC: Bool) -> String {
        if showsDAC {
            return "Low-volume Fletcher–Munson compensation (ISO 226:2023). Gently restores bass and upper treble as you turn volume down below your reference level, with peak-safe negative headroom."
        }
        return "Equal-Loudness follows Local DAC volume. The Local DAC is not in the path."
    }

    static func idleCopy(dspOn: Bool, showsDAC: Bool) -> String {
        if !showsDAC {
            return "Equal-Loudness needs Local DAC volume. The Local DAC is not in the path."
        }
        return dspOn
            ? "ISO 226:2023 low-volume Fletcher–Munson compensation is off."
            : "Turn DSP on to enable ISO 226 Equal-Loudness."
    }
}

enum DACBumpChrome {
    static func toggleEnabled(showsDAC: Bool) -> Bool {
        showsDAC
    }

    static func help(showsDAC: Bool) -> String {
        if showsDAC { return UnitVolumeDACBump.help }
        return "DAC volume bump needs the Local DAC in the path."
    }
}
