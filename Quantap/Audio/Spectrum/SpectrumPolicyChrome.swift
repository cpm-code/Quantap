import Dispatch
import Foundation

enum SpectrumDelta {
    static let floorDb: Double = -24
    static let ceilingDb: Double = 24
    static let clipDb: Double = 48
}

enum SpectrumDeltaKind: String, CaseIterable, Equatable, Sendable {
    case off
    case dspMinusTap
    case shapedMinusTap
    case shapedMinusDSP = "shapedMinusDsp"
    case holdMinusTap
    case shapedMinusHold
    case compare
    case hold

    static let `default`: SpectrumDeltaKind = .off

    var paneTitle: String {
        switch self {
        case .off: "Δ"
        case .dspMinusTap: SpectrumDeltaEnd.title(a: .dsp, b: .source)
        case .shapedMinusTap: SpectrumDeltaEnd.title(a: .shaped, b: .source)
        case .shapedMinusDSP: SpectrumDeltaEnd.title(a: .shaped, b: .dsp)
        case .holdMinusTap: SpectrumDeltaEnd.title(a: .hold, b: .source)
        case .shapedMinusHold: SpectrumDeltaEnd.title(a: .shaped, b: .hold)
        case .compare: "A/B  B − A"
        case .hold: "FIR − Hold"
        }
    }

    var help: String {
        switch self {
        case .off: "Empty while DSP is off."
        case .dspMinusTap: "Interpolator minus Source. 0 = match. Above Source Nyquist is images."
        case .shapedMinusTap:
            "Packed words minus Source. 0 = match. Above Source Nyquist is the noise-shaper pile plus images."
        case .shapedMinusDSP:
            "Packed words minus the interpolator. 0 = match. The ultrasonic pile at L≥4 is the shaper."
        case .holdMinusTap:
            "Hold zero-order hold minus Source. 0 = match. Above Source Nyquist is the Bypass staircase."
        case .shapedMinusHold:
            "Packed words minus Hold ZOH. 0 = match. Above Source Nyquist is the shaper against the staircase."
        case .compare: "Second interpolator minus the live one. DSP A/B compare is in the path."
        case .hold: "Interpolator minus Hold ZOH at Source×L. You are hearing Hold; below Source Nyquist this is FIR ringing, above it is images Hold has that the FIR kills."
        }
    }

    var isLive: Bool {
        self != .off
    }

    static func resolve(
        dspLive: Bool,
        a: SpectrumDeltaEnd = .source,
        b: SpectrumDeltaEnd = .source
    ) -> SpectrumDeltaKind {
        guard dspLive else { return .off }
        return matching(a: a, b: b) ?? .off
    }

    static func matching(a: SpectrumDeltaEnd, b: SpectrumDeltaEnd) -> SpectrumDeltaKind? {
        switch (a, b) {
        case (.dsp, .source): .dspMinusTap
        case (.shaped, .source): .shapedMinusTap
        case (.shaped, .dsp): .shapedMinusDSP
        case (.hold, .source): .holdMinusTap
        case (.shaped, .hold): .shapedMinusHold
        case (.dsp, .hold): .hold
        case (.compare, .dsp): .compare
        default: nil
        }
    }

    static func clamped(_ raw: String) -> SpectrumDeltaKind {
        SpectrumDeltaKind(rawValue: raw) ?? .default
    }
}

enum SpectrumDeltaEnd: String, CaseIterable, Equatable, Sendable {
    case source
    case dsp
    case shaped
    case hold
    case compare

    static let `default`: SpectrumDeltaEnd = .source

    var pickerLabel: String {
        switch self {
        case .source: "Source"
        case .dsp: SpectrumOverlayTrace.dsp.pickerLabel
        case .shaped: SpectrumOverlayTrace.shaped.pickerLabel
        case .hold: "Hold"
        case .compare: "Compare"
        }
    }

    var menuLabel: String {
        pickerLabel
    }

    var help: String {
        switch self {
        case .source:
            CaptureChrome.GridVoteHop.spectrumSourceShortHelp
        case .dsp: "Interpolator output, before the quantizer."
        case .shaped: "Packed words after HP-TPDF+NS."
        case .hold: "Hold zero-order hold at Source×L."
        case .compare: "Second interpolator. Empty unless A/B compare is in the path."
        }
    }

    static func title(a: SpectrumDeltaEnd, b: SpectrumDeltaEnd) -> String {
        "\(a.pickerLabel) − \(b.pickerLabel)"
    }

    static func clamped(_ raw: String) -> SpectrumDeltaEnd {
        SpectrumDeltaEnd(rawValue: raw) ?? .default
    }
}

enum SpectrumOverlayTrace: String, CaseIterable, Equatable, Hashable, Sendable {
    case tap
    case dsp
    case shaped
    case bypassHold
    case tone
    case soloDelta

    static let `default`: SpectrumOverlayTrace = .tap

    var pickerLabel: String {
        switch self {
        case .tap: "Source"
        case .dsp: "DSP Unshaped"
        case .shaped: "DSP Shaped"
        case .bypassHold: "Hold"
        case .tone: "PEQ"
        case .soloDelta: "Solo Δ"
        }
    }

    static var holdTitle: String {
        bypassHold.pickerLabel
    }

    var help: String {
        switch self {
        case .tap:
            CaptureChrome.GridVoteHop.spectrumSourceHopHelp
        case .dsp: "Interpolator output at Source×L, before the quantizer. Teal. Empty while DSP is off."
        case .shaped:
            "Packed words after HP-TPDF+NS. Green passband is anti-aliased onto Source so it tracks blue; Images / NS use the undecimated Source×L FFT. Empty while DSP is off."
        case .bypassHold:
            "Hold zero-order hold at Source×L — the Bypass staircase of the original Source, before PEQ, lined up to the exact DSP output sample. Purple. Images live above Source Nyquist. Packed whenever diagnostic hold runs, including while you still hear the FIR."
        case .tone:
            "Source after the PEQ curve: the same window, timing, and FFT as Source, so the gap to blue is what PEQ did. Indigo. Empty while PEQ is off or DSP is off."
        case .soloDelta:
            "Hold ZOH minus DSP Unshaped at Source×L, sample for sample in the same window: what the DSP added or removed. While PEQ shapes, Hold is taken after PEQ so the curve does not show. Pink. The chip only shows or hides this trace."
        }
    }

    var drawsUnderPrimary: Bool {
        switch self {
        case .tap: false
        case .dsp, .shaped, .bypassHold, .tone, .soloDelta: true
        }
    }

    func isLive(in frame: SpectrumFrame) -> Bool {
        isLive(in: SpectrumChrome.from(frame))
    }

    func isLive(in chrome: SpectrumChrome) -> Bool {
        switch self {
        case .tap:
            true
        case .dsp:
            chrome.dspTraceLive
        case .shaped:
            chrome.shapedLive
        case .bypassHold:
            chrome.bypassHoldLive
        case .tone:
            chrome.toneLive
        case .soloDelta:
            chrome.soloLive
        }
    }

    static func clamped(_ raw: String) -> SpectrumOverlayTrace {
        SpectrumOverlayTrace(rawValue: raw) ?? .default
    }
}
