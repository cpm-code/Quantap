@testable import Quantap
import XCTest

final class RemoteHTTPIdleTests: XCTestCase {
    func testIdleCauseAllCasesAreExhaustiveAndDistinct() {
        XCTAssertEqual(RemoteHTTPIdleCause.allCases.count, 2)
        XCTAssertEqual(Set(RemoteHTTPIdleCause.allCases.map(\.rawValue)).count, 2)
        XCTAssertFalse(RemoteHTTPIdleCause.none.isIdle)
        XCTAssertTrue(RemoteHTTPIdleCause.rateNotAdvertised.isIdle)
        for cause in RemoteHTTPIdleCause.allCases {
            _ = cause.isIdle
        }
    }

    func testIdleChromeCoversEveryCauseAndEmptyPackedLabel() throws {
        XCTAssertNil(RemoteHTTPIdleCause.none.chrome(packedLabel: "24-bit 96 kHz"))
        XCTAssertNil(RemoteHTTPIdleCause.none.chrome(packedLabel: ""))
        XCTAssertNil(RemoteHTTPIdleCause.none.chrome(packedLabel: "  \n"))

        let labeled = RemoteHTTPIdleCause.rateNotAdvertised.chrome(packedLabel: "24-bit 96 kHz")
        XCTAssertEqual(labeled, "HTTP idle — 24-bit 96 kHz not advertised (no SRC). Lower Max PCM, turn DSP off, or use WAV.")
        let blank = RemoteHTTPIdleCause.rateNotAdvertised.chrome(packedLabel: "")
        XCTAssertEqual(blank, "HTTP idle — this mode not advertised (no SRC). Lower Max PCM, turn DSP off, or use WAV.")
        let whitespace = RemoteHTTPIdleCause.rateNotAdvertised.chrome(packedLabel: "  \n")
        XCTAssertEqual(whitespace, blank)
        for cause in RemoteHTTPIdleCause.allCases where cause.isIdle {
            let chrome = cause.chrome(packedLabel: "16-bit 44.1 kHz")
            XCTAssertNotNil(chrome, cause.rawValue)
            XCTAssertFalse(try XCTUnwrap(chrome?.isEmpty), cause.rawValue)
            XCTAssertTrue(try XCTUnwrap(chrome?.contains("HTTP idle")), cause.rawValue)
            XCTAssertTrue(try XCTUnwrap(chrome?.contains("no SRC")), cause.rawValue)
        }
    }

    func testIdleGatePriorityAndCapsUnknownStaysArmed() {
        let rejected = RemoteHTTPIdleFacts(
            usesRemoteHTTP: true,
            remoteCapsUnknown: false,
            acceptsPacked: false,
            packedLabel: "24-bit 176.4 kHz"
        )
        XCTAssertEqual(RemoteHTTPIdleGate.cause(rejected), .rateNotAdvertised)
        XCTAssertEqual(
            RemoteHTTPIdleGate.chrome(rejected),
            RemoteHTTPIdleCause.rateNotAdvertised.chrome(packedLabel: "24-bit 176.4 kHz")
        )

        let accepted = RemoteHTTPIdleFacts(
            usesRemoteHTTP: true,
            remoteCapsUnknown: false,
            acceptsPacked: true,
            packedLabel: "24-bit 44.1 kHz"
        )
        XCTAssertEqual(RemoteHTTPIdleGate.cause(accepted), .none)
        XCTAssertNil(RemoteHTTPIdleGate.chrome(accepted))

        let unknown = RemoteHTTPIdleFacts(
            usesRemoteHTTP: true,
            remoteCapsUnknown: true,
            acceptsPacked: false,
            packedLabel: "24-bit 96 kHz"
        )
        XCTAssertEqual(RemoteHTTPIdleGate.cause(unknown), .none, "caps unknown stays armed — Play still runs")
        XCTAssertNil(RemoteHTTPIdleGate.chrome(unknown))

        let localOnly = RemoteHTTPIdleFacts(
            usesRemoteHTTP: false,
            remoteCapsUnknown: false,
            acceptsPacked: false,
            packedLabel: "24-bit 96 kHz"
        )
        XCTAssertEqual(RemoteHTTPIdleGate.cause(localOnly), .none)
        XCTAssertNil(RemoteHTTPIdleGate.chrome(localOnly))
    }

    func testIdleGateCartesianRemoteCapsAcceptPacked() {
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
                        XCTAssertEqual(cause.isIdle, expectIdle, "\(facts)")
                        XCTAssertEqual(cause, expectIdle ? .rateNotAdvertised : .none, "\(facts)")
                        let chrome = RemoteHTTPIdleGate.chrome(facts)
                        if expectIdle {
                            XCTAssertEqual(chrome, RemoteHTTPIdleCause.rateNotAdvertised.chrome(packedLabel: label), "\(facts)")
                        } else {
                            XCTAssertNil(chrome, "\(facts)")
                        }
                    }
                }
            }
        }
    }

    func testIdleAgainstRenduOpenWAVAndL16OnlyGrid() {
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
        XCTAssertTrue(rendu.pcmRateOpen, "WAV without rate opens any PCM rate")
        XCTAssertEqual(rendu.bitDepths.sorted(), [16, 24])
        XCTAssertFalse(rendu.bitDepths.contains(32))
        XCTAssertTrue(rendu.accepts(StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2)))
        XCTAssertTrue(rendu.accepts(StreamFormat(sampleRate: 176_400, bitDepth: 24, channels: 2)))
        XCTAssertTrue(rendu.accepts(StreamFormat(sampleRate: 352_800, bitDepth: 24, channels: 2)))
        XCTAssertFalse(rendu.accepts(StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 32, channels: 2)))

        let openAccepted = RemoteHTTPIdleFacts(
            usesRemoteHTTP: true,
            remoteCapsUnknown: false,
            acceptsPacked: rendu.accepts(
                StreamFormat(sampleRate: 176_400, bitDepth: 24, channels: 2)
            ),
            packedLabel: "24-bit 176.4 kHz"
        )
        XCTAssertEqual(RemoteHTTPIdleGate.cause(openAccepted), .none)

        let l16Only = RendererCapabilities.parse(sinkProtocolInfo: "http-get:*:audio/L16;rate=44100;channels=2:*")
        XCTAssertFalse(l16Only.pcmRateOpen)
        XCTAssertEqual(l16Only.bitDepths, [16])
        let rejected24 = RemoteHTTPIdleFacts(
            usesRemoteHTTP: true,
            remoteCapsUnknown: false,
            acceptsPacked: l16Only.accepts(
                StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2)
            ),
            packedLabel: "24-bit 44.1 kHz"
        )
        XCTAssertEqual(RemoteHTTPIdleGate.cause(rejected24), .rateNotAdvertised)

        let userCeiling = RendererCapabilities.usbGrid(maxRate: StreamFormat.dvdRate, maxDepth: 24)
        XCTAssertTrue(userCeiling.userCeiling)
        let overCeiling = RemoteHTTPIdleFacts(
            usesRemoteHTTP: true,
            remoteCapsUnknown: false,
            acceptsPacked: userCeiling.accepts(
                StreamFormat(sampleRate: 96_000, bitDepth: 24, channels: 2)
            ),
            packedLabel: "24-bit 96 kHz"
        )
        XCTAssertEqual(RemoteHTTPIdleGate.cause(overCeiling), .rateNotAdvertised)
        let underCeiling = RemoteHTTPIdleFacts(
            usesRemoteHTTP: true,
            remoteCapsUnknown: false,
            acceptsPacked: userCeiling.accepts(
                StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2)
            ),
            packedLabel: "24-bit 44.1 kHz"
        )
        XCTAssertEqual(RemoteHTTPIdleGate.cause(underCeiling), .none)
    }

    func testDLNATransportStatusNamedCasesHaveNonEmptyLabels() {
        XCTAssertEqual(DLNATransportStatus.namedCases.count, 9)
        XCTAssertEqual(DLNATransportStatus.allCases.count, 10)
        var seen = Set<String>()
        for status in DLNATransportStatus.namedCases {
            let label = status.label
            XCTAssertFalse(label.isEmpty, "\(status)")
            XCTAssertTrue(seen.insert(label).inserted, "duplicate label \(label)")
        }
        XCTAssertEqual(DLNATransportStatus.noControlURL.label, "No AVTransport URL")
        XCTAssertEqual(DLNATransportStatus.settingURI.label, "SetAVTransportURI")
        XCTAssertEqual(DLNATransportStatus.playing.label, "Playing")
        XCTAssertEqual(DLNATransportStatus.serverOnly.label, "HTTP up, no renderer")
    }

    func testDLNATransportStatusFailedChromeFallsBackWhenEmpty() {
        let rows: [(String, String)] = [
            ("", "Play failed"), ("   ", "Play failed"), ("\n\t", "Play failed"),
            ("UPnP Error 701", "UPnP Error 701"), ("  SOAP timeout  ", "SOAP timeout"),
        ]
        for (msg, want) in rows {
            XCTAssertEqual(DLNATransportStatus.failed(msg).label, want, msg)
        }
        for status in DLNATransportStatus.allCases {
            XCTAssertFalse(status.label.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty)
        }
    }

    func testOutputsHTTPStatusStillConsumesIdleReasonString() throws {
        let reason = try XCTUnwrap(RemoteHTTPIdleCause.rateNotAdvertised.chrome(packedLabel: "24-bit 96 kHz"))
        XCTAssertEqual(OutputsHTTPStatus.idleLine(idle: true, reason: reason), reason)
        XCTAssertNil(OutputsHTTPStatus.idleLine(idle: false, reason: reason))
        XCTAssertNil(OutputsHTTPStatus.idleLine(idle: true, reason: ""))
    }
}
