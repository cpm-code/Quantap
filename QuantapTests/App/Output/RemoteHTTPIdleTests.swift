@testable import Quantap
import Testing

struct RemoteHTTPIdleTests {
    @Test func idleCauseAllCasesAreExhaustiveAndDistinct() {
        #expect(RemoteHTTPIdleCause.allCases.count == 2)
        #expect(Set(RemoteHTTPIdleCause.allCases.map(\.rawValue)).count == 2)
        #expect(!(RemoteHTTPIdleCause.none.isIdle))
        #expect(RemoteHTTPIdleCause.rateNotAdvertised.isIdle)
        for cause in RemoteHTTPIdleCause.allCases {
            _ = cause.isIdle
        }
    }

    @Test func idleChromeCoversEveryCauseAndEmptyPackedLabel() throws {
        #expect(RemoteHTTPIdleCause.none.chrome(packedLabel: "24-bit 96 kHz") == nil)
        #expect(RemoteHTTPIdleCause.none.chrome(packedLabel: "") == nil)
        #expect(RemoteHTTPIdleCause.none.chrome(packedLabel: "  \n") == nil)

        let labeled = RemoteHTTPIdleCause.rateNotAdvertised.chrome(packedLabel: "24-bit 96 kHz")
        #expect(labeled == "HTTP idle — 24-bit 96 kHz not advertised (no SRC). Lower Max PCM, turn DSP off, or use WAV.")
        let blank = RemoteHTTPIdleCause.rateNotAdvertised.chrome(packedLabel: "")
        #expect(blank == "HTTP idle — this mode not advertised (no SRC). Lower Max PCM, turn DSP off, or use WAV.")
        let whitespace = RemoteHTTPIdleCause.rateNotAdvertised.chrome(packedLabel: "  \n")
        #expect(whitespace == blank)
        for cause in RemoteHTTPIdleCause.allCases where cause.isIdle {
            let chrome = cause.chrome(packedLabel: "16-bit 44.1 kHz")
            #expect(chrome != nil, "\(cause.rawValue)")
            #expect(try !#require(chrome?.isEmpty as Bool?), "\(cause.rawValue)")
            #expect(try #require(chrome?.contains("HTTP idle") as Bool?), "\(cause.rawValue)")
            #expect(try #require(chrome?.contains("no SRC") as Bool?), "\(cause.rawValue)")
        }
    }

    @Test func idleGatePriorityAndCapsUnknownStaysArmed() {
        let rejected = RemoteHTTPIdleFacts(
            usesRemoteHTTP: true,
            remoteCapsUnknown: false,
            acceptsPacked: false,
            packedLabel: "24-bit 176.4 kHz"
        )
        #expect(RemoteHTTPIdleGate.cause(rejected) == .rateNotAdvertised)
        #expect(RemoteHTTPIdleGate.chrome(rejected) == RemoteHTTPIdleCause.rateNotAdvertised.chrome(packedLabel: "24-bit 176.4 kHz"))

        let accepted = RemoteHTTPIdleFacts(
            usesRemoteHTTP: true,
            remoteCapsUnknown: false,
            acceptsPacked: true,
            packedLabel: "24-bit 44.1 kHz"
        )
        #expect(RemoteHTTPIdleGate.cause(accepted) == .none)
        #expect(RemoteHTTPIdleGate.chrome(accepted) == nil)

        let unknown = RemoteHTTPIdleFacts(
            usesRemoteHTTP: true,
            remoteCapsUnknown: true,
            acceptsPacked: false,
            packedLabel: "24-bit 96 kHz"
        )
        #expect(RemoteHTTPIdleGate.cause(unknown) == .none, "caps unknown stays armed — Play still runs")
        #expect(RemoteHTTPIdleGate.chrome(unknown) == nil)

        let localOnly = RemoteHTTPIdleFacts(
            usesRemoteHTTP: false,
            remoteCapsUnknown: false,
            acceptsPacked: false,
            packedLabel: "24-bit 96 kHz"
        )
        #expect(RemoteHTTPIdleGate.cause(localOnly) == .none)
        #expect(RemoteHTTPIdleGate.chrome(localOnly) == nil)
    }

    @Test func idleGateCartesianRemoteCapsAcceptPacked() {
        for usesRemote in [false, true] {
            for capsUnknown in [false, true] {
                for accepts in [false, true] {
                    for label in ["", "24-bit 44.1 kHz", "  16-bit 48 kHz  "] {
                        let facts = RemoteHTTPIdleFacts(
                            usesRemoteHTTP: usesRemote,
                            remoteCapsUnknown: capsUnknown,
                            acceptsPacked: accepts,
                            packedLabel: label
                        )
                        let cause = RemoteHTTPIdleGate.cause(facts)
                        let expectIdle = usesRemote && !capsUnknown && !accepts
                        #expect(cause.isIdle == expectIdle, "\(facts)")
                        #expect(cause == (expectIdle ? .rateNotAdvertised : .none), "\(facts)")
                        let chrome = RemoteHTTPIdleGate.chrome(facts)
                        if expectIdle {
                            #expect(chrome == RemoteHTTPIdleCause.rateNotAdvertised.chrome(packedLabel: label), "\(facts)")
                        } else {
                            #expect(chrome == nil, "\(facts)")
                        }
                    }
                }
            }
        }
    }

    @Test func idleAgainstRenduOpenWAVAndL16OnlyGrid() {
        let rendu = RendererCapabilities.parse(
            sinkProtocolInfo: """
            http-get:*:audio/wav:*,\
            http-get:*:audio/L16;rate=44100;channels=2:*,\
            http-get:*:audio/L16;rate=48000;channels=2:*,\
            http-get:*:audio/L16;rate=88200;channels=2:*,\
            http-get:*:audio/L16;rate=96000;channels=2:*,\
            http-get:*:audio/L16;rate=176400;channels=2:*,\
            http-get:*:audio/L16;rate=192000;channels=2:*
            """
        )
        #expect(rendu.pcmRateOpen, "WAV without rate opens any PCM rate")
        #expect(rendu.bitDepths.sorted() == [16, 24])
        #expect(!(rendu.bitDepths.contains(32)))
        #expect(rendu.accepts(StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2)))
        #expect(rendu.accepts(StreamFormat(sampleRate: 176_400, bitDepth: 24, channels: 2)))
        #expect(rendu.accepts(StreamFormat(sampleRate: 352_800, bitDepth: 24, channels: 2)))
        #expect(!(rendu.accepts(StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 32, channels: 2))))

        let openAccepted = RemoteHTTPIdleFacts(
            usesRemoteHTTP: true,
            remoteCapsUnknown: false,
            acceptsPacked: rendu.accepts(
                StreamFormat(sampleRate: 176_400, bitDepth: 24, channels: 2)
            ),
            packedLabel: "24-bit 176.4 kHz"
        )
        #expect(RemoteHTTPIdleGate.cause(openAccepted) == .none)

        let l16Only = RendererCapabilities.parse(sinkProtocolInfo: "http-get:*:audio/L16;rate=44100;channels=2:*")
        #expect(!(l16Only.pcmRateOpen))
        #expect(l16Only.bitDepths == [16])
        let rejected24 = RemoteHTTPIdleFacts(
            usesRemoteHTTP: true,
            remoteCapsUnknown: false,
            acceptsPacked: l16Only.accepts(
                StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2)
            ),
            packedLabel: "24-bit 44.1 kHz"
        )
        #expect(RemoteHTTPIdleGate.cause(rejected24) == .rateNotAdvertised)

        let userCeiling = RendererCapabilities.usbGrid(maxRate: StreamFormat.dvdRate, maxDepth: 24)
        #expect(userCeiling.userCeiling)
        let overCeiling = RemoteHTTPIdleFacts(
            usesRemoteHTTP: true,
            remoteCapsUnknown: false,
            acceptsPacked: userCeiling.accepts(
                StreamFormat(sampleRate: 96_000, bitDepth: 24, channels: 2)
            ),
            packedLabel: "24-bit 96 kHz"
        )
        #expect(RemoteHTTPIdleGate.cause(overCeiling) == .rateNotAdvertised)
        let underCeiling = RemoteHTTPIdleFacts(
            usesRemoteHTTP: true,
            remoteCapsUnknown: false,
            acceptsPacked: userCeiling.accepts(
                StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2)
            ),
            packedLabel: "24-bit 44.1 kHz"
        )
        #expect(RemoteHTTPIdleGate.cause(underCeiling) == .none)
    }

    @Test func dLNATransportStatusNamedCasesHaveNonEmptyLabels() {
        #expect(DLNATransportStatus.namedCases.count == 9)
        #expect(DLNATransportStatus.allCases.count == 10)
        var seen = Set<String>()
        for status in DLNATransportStatus.namedCases {
            let label = status.label
            #expect(!(label.isEmpty), "\(status)")
            #expect(seen.insert(label).inserted, "duplicate label \(label)")
        }
        #expect(DLNATransportStatus.noControlURL.label == "No AVTransport URL")
        #expect(DLNATransportStatus.settingURI.label == "SetAVTransportURI")
        #expect(DLNATransportStatus.playing.label == "Playing")
        #expect(DLNATransportStatus.serverOnly.label == "HTTP up, no renderer")
    }

    @Test func dLNATransportStatusFailedChromeFallsBackWhenEmpty() {
        let rows: [(String, String)] = [
            ("", "Play failed"), ("   ", "Play failed"), ("\n\t", "Play failed"),
            ("UPnP Error 701", "UPnP Error 701"), ("  SOAP timeout  ", "SOAP timeout"),
        ]
        for (msg, want) in rows {
            #expect(DLNATransportStatus.failed(msg).label == want, "\(msg)")
        }
        for status in DLNATransportStatus.allCases {
            #expect(!(status.label.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty))
        }
    }

    @Test func outputsHTTPStatusStillConsumesIdleReasonString() throws {
        let reason = try #require(RemoteHTTPIdleCause.rateNotAdvertised.chrome(packedLabel: "24-bit 96 kHz"))
        #expect(OutputsHTTPStatus.idleLine(idle: true, reason: reason) == reason)
        #expect(OutputsHTTPStatus.idleLine(idle: false, reason: reason) == nil)
        #expect(OutputsHTTPStatus.idleLine(idle: true, reason: "") == nil)
    }
}
