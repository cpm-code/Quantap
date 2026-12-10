import Foundation
import os
@testable import Quantap
import XCTest

final class DSPToneImportTests: XCTestCase {
    func testAutoEQParametricEQTenFilters() {
        let text = """
        Preamp: -6.1 dB
        Filter 1: ON LSC Fc 105 Hz Gain 6.4 dB Q 0.70
        Filter 2: ON PK Fc 8800 Hz Gain 5.1 dB Q 1.42
        Filter 3: ON PK Fc 118 Hz Gain -3.1 dB Q 0.50
        Filter 4: ON PK Fc 37 Hz Gain 0.7 dB Q 3.96
        Filter 5: ON PK Fc 3169 Hz Gain -1.7 dB Q 3.89
        Filter 6: ON HSC Fc 10000 Hz Gain -2.1 dB Q 0.70
        Filter 7: ON PK Fc 1227 Hz Gain -1.2 dB Q 2.53
        Filter 8: ON PK Fc 2055 Hz Gain 1.2 dB Q 3.23
        Filter 9: ON PK Fc 587 Hz Gain 0.4 dB Q 1.19
        Filter 10: ON PK Fc 5332 Hz Gain -1.1 dB Q 5.75
        """
        guard case .success(let result) = DSPToneImport.parse(text) else {
            return XCTFail("parse")
        }
        XCTAssertEqual(result.format, .apoFilters)
        XCTAssertEqual(result.droppedFilters, 0)
        XCTAssertEqual(result.curve.trimDb, -6.1, accuracy: 0.01)
        XCTAssertEqual(result.curve.bands.count, 10)
        XCTAssertEqual(result.curve.bands[0].kind, .lowShelf)
        XCTAssertEqual(result.curve.bands[0].frequency, 105, accuracy: 0.1)
        XCTAssertEqual(result.curve.bands[0].gainDb, 6.4, accuracy: 0.05)
        XCTAssertEqual(result.curve.bands[0].q, 0.70, accuracy: 0.01)
        XCTAssertEqual(result.curve.bands[2].q, 0.50, accuracy: 0.01)
        XCTAssertEqual(result.curve.bands[5].kind, .highShelf)
        XCTAssertEqual(result.curve.bands[5].frequency, 10_000, accuracy: 0.1)
        XCTAssertEqual(result.curve.bands[9].frequency, 5_332, accuracy: 0.1)
        XCTAssertEqual(result.curve.bands[9].gainDb, -1.1, accuracy: 0.05)
        XCTAssertEqual(result.curve.bands[9].q, 5.75, accuracy: 0.01)
        XCTAssertTrue(result.curve.bands.allSatisfy { $0.topology == .cookbook })
    }

    func testAutoEQFixedBandEQTenPeaks() {
        let text = """
        Preamp: -7.4 dB
        Filter 1: ON PK Fc 31 Hz Gain 7.0 dB Q 1.41
        Filter 2: ON PK Fc 62 Hz Gain 2.6 dB Q 1.41
        Filter 3: ON PK Fc 125 Hz Gain -1.2 dB Q 1.41
        Filter 4: ON PK Fc 250 Hz Gain -2.2 dB Q 1.41
        Filter 5: ON PK Fc 500 Hz Gain 0.5 dB Q 1.41
        Filter 6: ON PK Fc 1000 Hz Gain -1.0 dB Q 1.41
        Filter 7: ON PK Fc 2000 Hz Gain 0.7 dB Q 1.41
        Filter 8: ON PK Fc 4000 Hz Gain -1.2 dB Q 1.41
        Filter 9: ON PK Fc 8000 Hz Gain 5.1 dB Q 1.41
        Filter 10: ON PK Fc 16000 Hz Gain -3.6 dB Q 1.41
        """
        guard case .success(let result) = DSPToneImport.parse(text) else {
            return XCTFail("parse")
        }
        XCTAssertEqual(result.format, .apoFilters)
        XCTAssertEqual(result.droppedFilters, 0)
        XCTAssertEqual(result.curve.trimDb, -7.4, accuracy: 0.01)
        XCTAssertTrue(result.curve.bands.allSatisfy { $0.kind == .peak && $0.enabled })
        XCTAssertTrue(result.curve.bands.allSatisfy { $0.topology == .cookbook })
        XCTAssertEqual(result.curve.bands[0].frequency, 31, accuracy: 0.1)
        XCTAssertEqual(result.curve.bands[0].gainDb, 7.0, accuracy: 0.05)
        XCTAssertEqual(result.curve.bands[9].frequency, 16_000, accuracy: 0.1)
        XCTAssertEqual(result.curve.bands[9].gainDb, -3.6, accuracy: 0.05)
    }

    func testGraphicEQKeepsEveryNodeAndInterpolates() {
        let text = """
        GraphicEQ: 20 -0.2; 31.5 -0.2; 40 -0.5; 63 -2.8; 80 -4.0; 125 -7.1; 250 -8.1; 500 -6.5; 1000 -6.8; 2000 -5.3; 4000 -5.2; 8000 -1.8; 16000 -9.1; 18000 -12.0; 20000 -16.0
        """
        guard case .success(let result) = DSPToneImport.parse(text) else {
            return XCTFail("parse")
        }
        XCTAssertEqual(result.format, .graphicEQ)
        XCTAssertEqual(result.droppedFilters, 0)
        XCTAssertFalse(result.needsNote)
        XCTAssertTrue(result.curve.usesGraphicEQ)
        XCTAssertEqual(result.curve.graphicNodes.count, 15)
        XCTAssertTrue(result.curve.bands.isEmpty)
        let eq = DSPParametricEQ(sampleRate: StreamFormat.cdRate, curve: result.curve)
        XCTAssertEqual(eq.magnitudeDb(atHz: 63), -2.8, accuracy: 0.05)
        XCTAssertEqual(eq.magnitudeDb(atHz: 1_000), -6.8, accuracy: 0.05)
        XCTAssertEqual(eq.magnitudeDb(atHz: 16_000), -9.1, accuracy: 0.05)
    }

    func testGraphicEQSparseKeepsNodes() {
        let text = "GraphicEQ: 100 2.0; 1000 -1.5; 8000 3.0"
        guard case .success(let result) = DSPToneImport.parse(text) else {
            return XCTFail("parse")
        }
        XCTAssertEqual(result.format, .graphicEQ)
        XCTAssertEqual(result.curve.graphicNodes.count, 3)
        XCTAssertEqual(result.curve.graphicNodes[0].hz, 100, accuracy: 0.1)
        XCTAssertEqual(result.curve.graphicNodes[0].db, 2.0, accuracy: 0.05)
        XCTAssertEqual(result.curve.graphicNodes[2].hz, 8_000, accuracy: 0.1)
        XCTAssertTrue(result.curve.bands.isEmpty)
        let exported = DSPToneImport.apoText(result.curve)
        XCTAssertTrue(exported.contains("GraphicEQ:"))
        XCTAssertTrue(exported.contains("1000"))
    }

    func testREWSpacingAndOffNoneAndBandwidth() {
        let text = """
        Filter Settings as text
        Equaliser: Generic
        Filter  1: ON  PK       Fc    1000 Hz  Gain  -3.00 dB  Q  4.000
        Filter  2: ON  LS       Fc     105 Hz  Gain   2.00 dB  Q  0.700
        Filter  3: ON  HS       Fc   10000 Hz  Gain  -1.50 dB  Q  0.700
        Filter  4: ON  HP       Fc      20 Hz  Q  0.7070
        Filter  5: ON  NO       Fc      60 Hz  Q 10.000
        Filter  6: OFF None
        Filter  7: ON  PK       Fc     250 Hz  Gain   1.50 dB  BW Oct  0.333
        """
        guard case .success(let result) = DSPToneImport.parse(text) else {
            return XCTFail("parse")
        }
        XCTAssertEqual(result.format, .apoFilters)
        let on = result.curve.bands.filter(\.enabled)
        XCTAssertEqual(on.count, 6)
        XCTAssertEqual(on[0].kind, .peak)
        XCTAssertEqual(on[0].frequency, 1_000, accuracy: 0.1)
        XCTAssertEqual(on[1].kind, .lowShelf)
        XCTAssertEqual(on[2].kind, .highShelf)
        XCTAssertEqual(on[3].kind, .lowCut)
        XCTAssertEqual(on[4].kind, .notch)
        XCTAssertEqual(on[5].kind, .peak)
        XCTAssertEqual(on[5].q, DSPToneImport.qFromBandwidthOctaves(0.333), accuracy: 0.05)
    }

    func testElevenParametricFiltersAreKept() {
        var lines = ["Preamp: -1.0 dB"]
        for i in 1...11 {
            lines.append("Filter \(i): ON PK Fc \(i * 100) Hz Gain 1.0 dB Q 1.00")
        }
        guard case .success(let result) = DSPToneImport.parse(lines.joined(separator: "\n")) else {
            return XCTFail("parse")
        }
        XCTAssertEqual(result.droppedFilters, 0)
        XCTAssertFalse(result.needsNote)
        XCTAssertEqual(result.curve.bands.filter(\.enabled).count, 11)
        XCTAssertEqual(result.curve.bands[10].frequency, 1_100, accuracy: 0.1)
        let eq = DSPParametricEQ(sampleRate: StreamFormat.cdRate, curve: result.curve)
        XCTAssertGreaterThan(eq.magnitudeDb(atHz: 1_100), 0.4)
    }

    func testGraphicEQSineMatchesNodeGain() {
        let text = "GraphicEQ: 500 -6.0; 1000 -6.0; 2000 -6.0"
        guard case .success(let result) = DSPToneImport.parse(text) else {
            return XCTFail("parse")
        }
        let eq = DSPParametricEQ(sampleRate: StreamFormat.cdRate, curve: result.curve)
        let n = 8_192
        var left = [Double](repeating: 0, count: n)
        var right = [Double](repeating: 0, count: n)
        let omega = 2 * Double.pi * 1_000 / StreamFormat.cdRate
        for i in 0..<n {
            let s = 0.1 * sin(omega * Double(i))
            left[i] = s
            right[i] = s
        }
        left.withUnsafeMutableBufferPointer { l in
            right.withUnsafeMutableBufferPointer { r in
                eq.process(left: l.baseAddress!, right: r.baseAddress!, frames: n)
            }
        }
        let want = 0.1 * pow(10, -6.0 / 20) / sqrt(2)
        let rms = sqrt(left.dropFirst(2_500).reduce(0) { $0 + $1 * $1 } / Double(n - 2_500))
        XCTAssertEqual(rms, want, accuracy: want * 0.25)
    }

    func testPrefersFilterLinesOverGraphicEQ() {
        let text = """
        GraphicEQ: 25 -0.2; 40 0.5; 16000 -3.0
        Preamp: -2.0 dB
        Filter 1: ON PK Fc 1000 Hz Gain -3.0 dB Q 1.41
        """
        guard case .success(let result) = DSPToneImport.parse(text) else {
            return XCTFail("parse")
        }
        XCTAssertEqual(result.format, .apoFilters)
        XCTAssertEqual(result.curve.trimDb, -2.0, accuracy: 0.01)
        XCTAssertEqual(result.curve.bands.filter(\.enabled).count, 1)
        XCTAssertEqual(result.curve.bands[0].frequency, 1_000, accuracy: 0.1)
    }

    func testAPORoundTrip() {
        let text = """
        Preamp: -6.1 dB
        Filter 1: ON LSC Fc 105 Hz Gain 6.4 dB Q 0.70
        Filter 2: ON PK Fc 8800 Hz Gain 5.1 dB Q 1.42
        Filter 3: ON HSC Fc 10000 Hz Gain -2.1 dB Q 0.70
        Filter 4: ON HP Fc 40 Hz Q 0.71
        """
        guard case .success(let first) = DSPToneImport.parse(text) else {
            return XCTFail("parse")
        }
        let exported = DSPToneImport.apoText(first.curve)
        guard case .success(let second) = DSPToneImport.parse(exported) else {
            return XCTFail("round-trip")
        }
        XCTAssertEqual(second.curve.trimDb, first.curve.trimDb, accuracy: 0.05)
        let a = first.curve.bands.filter(\.enabled)
        let b = second.curve.bands.filter(\.enabled)
        XCTAssertEqual(a.count, b.count)
        for (lhs, rhs) in zip(a, b) {
            XCTAssertEqual(lhs.kind, rhs.kind)
            XCTAssertEqual(lhs.frequency, rhs.frequency, accuracy: 0.6)
            XCTAssertEqual(lhs.gainDb, rhs.gainDb, accuracy: 0.06)
            XCTAssertEqual(lhs.q, rhs.q, accuracy: 0.02)
        }
        XCTAssertTrue(exported.contains("LSC"))
        XCTAssertTrue(exported.contains("HSC"))
        XCTAssertTrue(exported.contains("HP"))
    }

    func testAPORoundTripKeepsAnalogMatchedTopology() {
        var curve = DSPToneCurve.default
        curve.on = true
        curve.trimDb = -3
        curve.bands[5] = DSPToneBand(
            enabled: true, kind: .peak, frequency: 16_000, gainDb: 6, q: 1, topology: .analogMatched
        )
        let exported = DSPToneImport.apoText(curve)
        XCTAssertTrue(exported.contains("Topology AnalogMatched"))
        guard case .success(let result) = DSPToneImport.parse(exported) else {
            return XCTFail("parse")
        }
        let peaks = result.curve.bands.filter { $0.kind == .peak && $0.enabled }
        XCTAssertEqual(peaks.count, 1)
        XCTAssertEqual(peaks[0].topology, .analogMatched)
        XCTAssertEqual(peaks[0].frequency, 16_000, accuracy: 0.6)
        XCTAssertEqual(peaks[0].gainDb, 6, accuracy: 0.06)
    }

    func testJSONRoundTripTurnsCurveOn() throws {
        var curve = DSPToneCurve.shippedTilt()
        curve.on = false
        let data = try JSONEncoder().encode(curve)
        let text = try XCTUnwrap(String(data: data, encoding: .utf8))
        guard case .success(let result) = DSPToneImport.parse(text) else {
            return XCTFail("parse")
        }
        XCTAssertEqual(result.format, .json)
        XCTAssertTrue(result.curve.on)
        XCTAssertEqual(result.curve.bands[0].frequency, curve.bands[0].frequency, accuracy: 0.1)
        XCTAssertEqual(result.curve.bands[9].gainDb, -2, accuracy: 0.05)
    }

    func testBandwidthOctavesMatchesAPO() {
        XCTAssertEqual(DSPToneImport.qFromBandwidthOctaves(1), 1 / (2 * sinh(log(2) / 2)), accuracy: 1e-9)
        XCTAssertEqual(DSPToneImport.qFromBandwidthOctaves(1), 1.414213562, accuracy: 0.002)
    }

    func testEmptyAndUnrecognized() {
        XCTAssertEqual(DSPToneImport.parse(""), .failure(.empty))
        XCTAssertEqual(DSPToneImport.parse("   "), .failure(.empty))
        XCTAssertEqual(DSPToneImport.parse("not a curve"), .failure(.unrecognized))
    }

    func testJSONRoundTripKeepsAnalogMatchedAndOmittedTopologyIsCookbook() throws {
        var curve = DSPToneCurve.default
        curve.on = true
        curve.bands[5] = DSPToneBand(
            enabled: true, kind: .peak, frequency: 1_000, gainDb: 6, q: 1, topology: .analogMatched
        )
        let data = try JSONEncoder().encode(curve)
        let decoded = try JSONDecoder().decode(DSPToneCurve.self, from: data)
        XCTAssertEqual(decoded.bands[5].topology, .analogMatched)

        let omitted = Data(#"{"enabled":true,"kind":"peak","frequency":1000,"gainDb":6,"q":1}"#.utf8)
        let band = try JSONDecoder().decode(DSPToneBand.self, from: omitted)
        XCTAssertEqual(band.topology, .cookbook)
        XCTAssertEqual(band.kind, .peak)
        XCTAssertEqual(band.frequency, 1_000, accuracy: 0.1)
    }

    func testAPOCookbookExportOmitsTopologyToken() {
        var curve = DSPToneCurve.default
        curve.on = true
        curve.bands[5] = DSPToneBand(
            enabled: true, kind: .peak, frequency: 1_000, gainDb: 6, q: 1, topology: .cookbook
        )
        let exported = DSPToneImport.apoText(curve)
        XCTAssertFalse(exported.lowercased().contains("topology"))
        XCTAssertTrue(exported.contains("PK"))
        guard case .success(let result) = DSPToneImport.parse(exported) else {
            return XCTFail("parse")
        }
        let peaks = result.curve.bands.filter { $0.kind == .peak && $0.enabled }
        XCTAssertEqual(peaks.count, 1)
        XCTAssertEqual(peaks[0].topology, .cookbook)
    }

    func testAPOHyphenatedAndSpacedTopologyTokensAreAnalogMatched() {
        let hyphen = "Filter 1: ON PK Fc 16000 Hz Gain 6.0 dB Q 1.00 Topology Analog-Matched"
        let spaced = "Filter 1: ON LP Fc 16000 Hz Q 1.20 Topology analog matched"
        guard let pk = DSPToneImport.parseFilterLine(hyphen),
              let lp = DSPToneImport.parseFilterLine(spaced)
        else {
            return XCTFail("parse line")
        }
        XCTAssertEqual(pk.topology, .analogMatched)
        XCTAssertEqual(pk.kind, .peak)
        XCTAssertEqual(lp.topology, .analogMatched)
        XCTAssertEqual(lp.kind, .highCut)
        XCTAssertEqual(lp.q, 1.20, accuracy: 0.01)
    }

    func testAPONotchNeverEmitsTopologyAndHighCutRoundTrips() {
        var curve = DSPToneCurve.default
        curve.on = true
        curve.bands[0] = DSPToneBand(
            enabled: true, kind: .highCut, frequency: 16_000, gainDb: 0, q: 1.2, topology: .analogMatched
        )
        curve.bands[1] = DSPToneBand(
            enabled: true, kind: .notch, frequency: 60, gainDb: 0, q: 10, topology: .analogMatched
        )
        let exported = DSPToneImport.apoText(curve)
        XCTAssertTrue(exported.contains("LP"))
        XCTAssertTrue(exported.contains("NO"))
        XCTAssertTrue(exported.contains("Topology AnalogMatched"))
        let notchLine = exported.split(separator: "\n").first { $0.contains("NO") }.map(String.init) ?? ""
        XCTAssertFalse(notchLine.lowercased().contains("topology"), notchLine)
        guard case .success(let result) = DSPToneImport.parse(exported) else {
            return XCTFail("parse")
        }
        let lp = result.curve.bands.first { $0.kind == .highCut }
        let notch = result.curve.bands.first { $0.kind == .notch }
        XCTAssertEqual(lp?.topology, .analogMatched)
        XCTAssertEqual(notch?.topology, .cookbook)
    }

    func testRegexCacheSharesCompiledPatternsAndRejectsBadOnes() {
        let a = DSPToneImport.regex("(?i)freq\\s*([+-]?\\d+(?:\\.\\d+)?)")
        let b = DSPToneImport.regex("(?i)freq\\s*([+-]?\\d+(?:\\.\\d+)?)")
        XCTAssertNotNil(a)
        XCTAssertTrue(a === b)
        XCTAssertNil(DSPToneImport.regex("("))
        XCTAssertNil(DSPToneImport.regex("("), "bad pattern stays nil")
        let graphic = DSPToneImport.regex(#"(?i)graphiceq:\s*(.+)"#, options: [.dotMatchesLineSeparators])
        let graphicAgain = DSPToneImport.regex(#"(?i)graphiceq:\s*(.+)"#, options: [.dotMatchesLineSeparators])
        XCTAssertTrue(graphic === graphicAgain)
        XCTAssertFalse(graphic === a)
        let fresh = #"unique-\#(UUID().uuidString)-(\d+)"#
        let seen = OSAllocatedUnfairLock(initialState: [ObjectIdentifier]())
        DispatchQueue.concurrentPerform(iterations: 16) { _ in
            guard let compiled = DSPToneImport.regex(fresh) else { return }
            seen.withLock { $0.append(ObjectIdentifier(compiled)) }
        }
        let identifiers = seen.withLock { $0 }
        XCTAssertEqual(identifiers.count, 16)
        XCTAssertEqual(Set(identifiers).count, 1)
    }

    /// Write failures raise the export sheet. The import title stays on import.
    func testExportFailureUsesExportAlertNotImport() {
        XCTAssertEqual(DSPToneSetupCopy.importFailTitle, "Could not import curve")
        XCTAssertEqual(DSPToneSetupCopy.exportFailTitle, "Could not export curve")
        XCTAssertNotEqual(DSPToneSetupCopy.importFailTitle, DSPToneSetupCopy.exportFailTitle)
        XCTAssertFalse(DSPToneSetupCopy.exportFailTitle.localizedCaseInsensitiveContains("import"))
        XCTAssertFalse(DSPToneSetupCopy.importFailTitle.localizedCaseInsensitiveContains("export"))
        XCTAssertEqual(DSPToneSetupCopy.exportWriteFailed(fileName: "ParametricEQ.txt"), "Could not write ParametricEQ.txt.")
        XCTAssertEqual(DSPToneSetupCopy.exportWriteFailed(fileName: "curve.json"), "Could not write curve.json.")
        XCTAssertEqual(DSPToneSetupCopy.exportWriteFailed(fileName: "My Curve.txt"), "Could not write My Curve.txt.")
        XCTAssertEqual(DSPToneSetupCopy.exportWriteFailed(fileName: ""), "Could not write .")
    }
}
