import Foundation

private let bitExactSourceSynthetic: Int32 = 0
private let bitExactSourceWAV: Int32 = 1

private struct BitExactPathPaintResult {
    var header = ""
    var dacChain = ""
    var verdictWidth = ""
    var verdictDetail = ""
    var verdictSummary = ""
    var verdictWarning = false
    var hops: [BitExactDiagnosticHop] = []
    var hasWarning = false
    var text = ""
}

struct BitExactPathSnapshot: Equatable, Sendable {
    var source: BitExactDiagnosticSourceKind
    var tapOutWidth: HopWidth
    var tapQuality: String
    var handoffWidth: HopWidth
    var packedWidth: HopWidth
    var packedRateLabel: String
    var dspOn: Bool
    var always24: Bool
    var always24Parked: Bool
    var showsHTTP: Bool
    var httpSending: Bool
    var showsDAC: Bool
    var auhalWidth: HopWidth
    var deviceWidth: HopWidth
    var integerClient: Bool
    var integerDeclined: Bool
    var usbVolume: Bool
    var deviceName: String
    var remainingSeconds: Int?
    var active: Bool
    var ingestOn: Bool
    var musicPlaying: Bool

    private func trimmedDeviceName() -> String {
        let trimmed = deviceName.drop { $0 == " " || $0 == "\t" || $0 == "\n" }
        return trimmed.isEmpty || trimmed == "—" ? "the DAC" : String(trimmed)
    }

    private func paintHeader() -> String {
        if active {
            let cap = remainingSeconds.map { "\($0) s cap" } ?? "Stop anytime"
            let music = musicPlaying
                ? " · MUSIC IS PLAYING — pause in Music.app before Stop or the track jumps onto the DAC"
                : " · do not start Music"
            if source.loopsUntilStop {
                return "Look at \(trimmedDeviceName()) for Bit Test Passed · Stop when locked · \(cap)\(music)"
            }
            return "Look at Quantap verdict · Stop anytime · \(cap)\(music)"
        }
        let safety = BitExactListenSafety.short
        if !ingestOn {
            return "Start ingest, then Play. Pause Music. \(safety)."
        }
        if musicPlaying {
            return "\(BitExactMusicBanner.pauseBeforePlay) \(safety)."
        }
        return "\(safety). Pause Music so the track does not jump in when Play ends."
    }

    private func paintChain() -> String {
        if showsDAC {
            let packed = "DAC Packed \(packedWidth.label) \(packedRateLabel)"
            let auhal = if integerClient {
                "AUHAL \(auhalWidth.label) memcpy gain 1"
            } else if integerDeclined {
                "AUHAL \(auhalWidth.label) · integer declined"
            } else {
                "AUHAL \(auhalWidth.label)"
            }
            let device = "Device \(deviceWidth.label) \(usbVolume ? "USB Feature Unit 0 dBFS" : "software PCM 1")"
            return "\(packed) → \(auhal) → \(device)"
        }
        if showsHTTP {
            return "HTTP→ \(packedWidth.label) \(packedRateLabel) · DAC hop not in path"
        }
        return "No DAC / HTTP hop armed — Start ingest first"
    }

    private func paintVerdict() -> (width: String, detail: String, summary: String, warning: Bool) {
        if dspOn {
            return (
                "blocked",
                "DSP on — FIR / PEQ / dither, not Source words",
                "Quantap blocked — DSP on (not Source words)",
                true
            )
        }
        let handoffIs16in24 = handoffWidth == .int16in24
        if active, always24, handoffIs16in24 {
            return (
                "blocked",
                "Always-24 still 16-in-int24 — 16-bit ADI-2 will fail",
                "Quantap blocked — Always-24 16-in-int24",
                true
            )
        }
        if showsDAC, integerDeclined || !integerClient {
            let why = integerDeclined ? "integer declined" : "float32 client"
            return (
                "blocked",
                "AUHAL \(why) — ADI-2 Bit Test will not pass",
                "Quantap blocked — AUHAL \(why)",
                true
            )
        }
        if !showsDAC, !showsHTTP {
            return (
                "idle",
                "Start ingest first so Packed can reach a DAC",
                "Quantap idle — Start ingest first",
                true
            )
        }
        if showsDAC, integerClient {
            let park = always24Parked ? "Always-24 parked · " : (!active && always24 ? "Play parks Always-24 · " : "")
            return (
                "packed int",
                "\(park)integer AUHAL memcpy gain 1 · ADI-2 Bit Test is the DAC’s check of an RME WAV",
                "Quantap packed integer to AUHAL memcpy gain 1. Source grid is Quantap’s vote",
                false
            )
        }
        return (
            packedWidth.label,
            "packed PCM on HTTP · no DAC hop",
            "Quantap packed PCM on HTTP — no DAC hop",
            false
        )
    }

    private func deviceDetailText() -> String {
        let isDash = deviceName == "—"
        return switch (isDash, usbVolume) {
        case (true, true): "USB Feature Unit 0 dBFS · PCM memcpy"
        case (true, false): "software PCM 1 memcpy · chip held 0 dBFS analog"
        case (false, true): "USB Feature Unit 0 dBFS · PCM memcpy · \(deviceName)"
        case (false, false): "software PCM 1 memcpy · chip held 0 dBFS analog · \(deviceName)"
        }
    }

    private func pathPaint() -> BitExactPathPaintResult {
        var out = BitExactPathPaintResult()
        out.header = paintHeader()
        out.dacChain = paintChain()
        let verdict = paintVerdict()
        out.verdictWidth = verdict.width
        out.verdictDetail = verdict.detail
        out.verdictSummary = verdict.summary
        out.verdictWarning = verdict.warning

        var hops: [BitExactDiagnosticHop] = []
        let sourceIdleTapWidth: String
        if let depth = source.syntheticDepth, let stereo = source.syntheticStereo {
            let w = HopWidth.native(Int(depth.rawValue)).label
            sourceIdleTapWidth = w
            hops.append(BitExactDiagnosticHop(
                id: "source",
                caption: "Source",
                width: "\(w) \(source.rateLabel)",
                detail: "Quantap walking-bit/PRBS \(stereo.bitTestLabel) — not Music",
                warning: false
            ))
        } else if let width = source.wavWidth {
            let idleBits = switch width {
            case .int16, .int16in24, .int16in32: 16
            default: 24
            }
            sourceIdleTapWidth = HopWidth.native(idleBits).label
            hops.append(BitExactDiagnosticHop(
                id: "source",
                caption: "Source",
                width: width.label,
                detail: "“\(source.wavName)” · \(source.wavFormatLabel) — not Music decode · loops until Stop",
                warning: false
            ))
        } else {
            sourceIdleTapWidth = ""
            hops.append(BitExactDiagnosticHop(
                id: "source",
                caption: "Source",
                width: " ",
                detail: "Quantap walking-bit/PRBS  — not Music",
                warning: false
            ))
        }

        hops.append(BitExactDiagnosticHop(
            id: "convert",
            caption: "Convert",
            width: HopWidth.float32.label,
            detail: "CoreAudio integer→float Source In · Music IOProc skipped",
            warning: false
        ))

        let gridVoteTitle = CaptureChrome.GridVoteHop.hopTitle
        if active {
            hops.append(BitExactDiagnosticHop(
                id: "tap-out",
                caption: gridVoteTitle,
                width: tapOutWidth.label,
                detail: "\(tapQuality) · grid vote",
                warning: false
            ))
        } else {
            hops.append(BitExactDiagnosticHop(
                id: "tap-out",
                caption: gridVoteTitle,
                width: sourceIdleTapWidth,
                detail: "will vote the test pattern · Source card is still Music until Play",
                warning: false
            ))
        }

        let handoffIs16in24 = handoffWidth == .int16in24
        let leaked = active && always24 && handoffIs16in24
        let handoffDetail = if always24Parked {
            "Always-24 parked for this test · Source words native"
        } else if !active && always24 {
            "Play will park Always-24 (16-in-int24 fails 16-bit ADI-2)"
        } else if leaked {
            "Always-24 · 16 sitting in int24 · 16-bit ADI-2 Bit Test will fail"
        } else if always24 {
            "Always-24 on · Source words in \(handoffWidth.label)"
        } else {
            "Source words to the packed ring"
        }
        hops.append(BitExactDiagnosticHop(
            id: "handoff",
            caption: "Handoff",
            width: handoffWidth.label,
            detail: handoffDetail,
            warning: leaked
        ))

        if dspOn {
            hops.append(BitExactDiagnosticHop(
                id: "dsp",
                caption: "DSP",
                width: HopWidth.float64.label,
                detail: "on — not bit-perfect Source (FIR / PEQ / dither)",
                warning: true
            ))
        } else {
            hops.append(BitExactDiagnosticHop(
                id: "dsp",
                caption: "DSP",
                width: "—",
                detail: "off · Source words, no FIR / PEQ / dither",
                warning: false
            ))
        }

        let packedWidthText = "\(packedWidth.label) \(packedRateLabel)"
        hops.append(BitExactDiagnosticHop(
            id: "packed",
            caption: "Packed",
            width: packedWidthText,
            detail: "ring fanout to DAC / HTTP",
            warning: false
        ))

        if showsHTTP {
            hops.append(BitExactDiagnosticHop(
                id: "http",
                caption: "HTTP→",
                width: packedWidth.label,
                detail: httpSending ? "same packed PCM as DAC Packed" : "idle — not sending",
                warning: false
            ))
        }

        if showsDAC {
            hops.append(BitExactDiagnosticHop(
                id: "dac-packed",
                caption: "DAC Packed",
                width: packedWidthText,
                detail: "what the Local DAC reads from the ring",
                warning: false
            ))
            let (auhalDetail, auhalWarn) = if integerClient {
                ("memcpy gain 1 · integer client", false)
            } else if integerDeclined {
                ("integer declined · ADI-2 Bit Test will not pass", true)
            } else {
                ("float32 client · ADI-2 Bit Test will not pass", true)
            }
            hops.append(BitExactDiagnosticHop(
                id: "auhal",
                caption: "AUHAL",
                width: auhalWidth.label,
                detail: auhalDetail,
                warning: auhalWarn
            ))
            hops.append(BitExactDiagnosticHop(
                id: "device",
                caption: "Device",
                width: deviceWidth.label,
                detail: deviceDetailText(),
                warning: false
            ))
        } else {
            hops.append(BitExactDiagnosticHop(
                id: "dac",
                caption: "DAC",
                width: "—",
                detail: showsHTTP ? "not in path — packed PCM is HTTP only" : "not in path",
                warning: false
            ))
        }

        hops.append(BitExactDiagnosticHop(
            id: "verdict",
            caption: "Quantap",
            width: verdict.width,
            detail: verdict.detail,
            warning: verdict.warning
        ))

        out.hops = hops
        out.hasWarning = musicPlaying || hops.contains(where: \.warning)
        out.text = hops.map { hop in
            let capPad = hop.caption.padding(toLength: 10, withPad: " ", startingAt: 0)
            let widthPad = hop.width.padding(toLength: 12, withPad: " ", startingAt: 0)
            return "\(capPad) \(widthPad) \(hop.detail)"
        }.joined(separator: "\n")
        return out
    }

    func diagnosticHeader() -> String {
        pathPaint().header
    }

    func diagnosticDACChain() -> String {
        pathPaint().dacChain
    }

    func diagnosticText() -> String {
        pathPaint().text
    }

    func diagnosticHasWarning() -> Bool {
        pathPaint().hasWarning
    }

    func quantapVerdictSummary() -> String {
        pathPaint().verdictSummary
    }

    func diagnosticHops() -> [BitExactDiagnosticHop] {
        pathPaint().hops
    }
}

struct EngineDiagnosticSnapshot: Equatable, Sendable {
    var dspEnabled: Bool
    var dspABBypass: Bool
    var toneABBypass: Bool
    var toneShaping: Bool
    var outputVolume: Double
    var allowAboveSafety: Bool
    var outputMuted: Bool
    var always24BitPipe: Bool
    var always32BitPipe: Bool
}

struct EngineDiagnosticLock: Equatable, Sendable {
    var dspEnabled: Bool
    var dspABBypass: Bool
    var toneABBypass: Bool
    var outputVolume: Double
    var allowAboveSafety: Bool
    var outputMuted: Bool
    var duration: TimeInterval
}

struct BitExactDiagnosticSourceKind: Equatable, Sendable {
    private var kindCode: Int32
    var syntheticDepth: SyntheticBitDepth?
    var syntheticStereo: SyntheticStereoMode?
    var rateLabel: String
    var wavName: String
    var wavFormatLabel: String
    var wavWidth: HopWidth?

    static func synthetic(depth: SyntheticBitDepth, rateLabel: String, stereo: SyntheticStereoMode) -> Self {
        Self(
            kindCode: bitExactSourceSynthetic,
            syntheticDepth: depth,
            syntheticStereo: stereo,
            rateLabel: rateLabel,
            wavName: "",
            wavFormatLabel: "",
            wavWidth: nil
        )
    }

    static func wav(name: String, formatLabel: String, width: HopWidth) -> Self {
        Self(
            kindCode: bitExactSourceWAV,
            syntheticDepth: nil,
            syntheticStereo: nil,
            rateLabel: "",
            wavName: name,
            wavFormatLabel: formatLabel,
            wavWidth: width
        )
    }

    var loopsUntilStop: Bool {
        kindCode == bitExactSourceWAV
    }

    var isSynthetic: Bool {
        kindCode == bitExactSourceSynthetic
    }
}
