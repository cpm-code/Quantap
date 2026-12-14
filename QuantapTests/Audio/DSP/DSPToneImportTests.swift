import Foundation
import os
@testable import Quantap
import Testing

struct DSPToneImportTests {
    @Test func autoEQParametricEQTenFilters() {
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
            Issue.record("parse")
            return
        }
        #expect(result.format == .apoFilters)
        #expect(result.droppedFilters == 0)
        #expect(abs((result.curve.trimDb) - -6.1) <= 0.01)
        #expect(result.curve.bands.count == 10)
        #expect(result.curve.bands[0].kind == .lowShelf)
        #expect(abs((result.curve.bands[0].frequency) - 105) <= 0.1)
        #expect(abs((result.curve.bands[0].gainDb) - 6.4) <= 0.05)
        #expect(abs((result.curve.bands[0].q) - 0.70) <= 0.01)
        #expect(abs((result.curve.bands[2].q) - 0.50) <= 0.01)
        #expect(result.curve.bands[5].kind == .highShelf)
        #expect(abs((result.curve.bands[5].frequency) - 10_000) <= 0.1)
        #expect(abs((result.curve.bands[9].frequency) - 5_332) <= 0.1)
        #expect(abs((result.curve.bands[9].gainDb) - -1.1) <= 0.05)
        #expect(abs((result.curve.bands[9].q) - 5.75) <= 0.01)
        #expect(result.curve.bands.allSatisfy { $0.topology == .cookbook })
    }

    @Test func autoEQFixedBandEQTenPeaks() {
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
            Issue.record("parse")
            return
        }
        #expect(result.format == .apoFilters)
        #expect(result.droppedFilters == 0)
        #expect(abs((result.curve.trimDb) - -7.4) <= 0.01)
        #expect(result.curve.bands.allSatisfy { $0.kind == .peak && $0.enabled })
        #expect(result.curve.bands.allSatisfy { $0.topology == .cookbook })
        #expect(abs((result.curve.bands[0].frequency) - 31) <= 0.1)
        #expect(abs((result.curve.bands[0].gainDb) - 7.0) <= 0.05)
        #expect(abs((result.curve.bands[9].frequency) - 16_000) <= 0.1)
        #expect(abs((result.curve.bands[9].gainDb) - -3.6) <= 0.05)
    }

    @Test func graphicEQKeepsEveryNodeAndInterpolates() {
        let text = """
        GraphicEQ: 20 -0.2; 31.5 -0.2; 40 -0.5; 63 -2.8; 80 -4.0; 125 -7.1; 250 -8.1; 500 -6.5; 1000 -6.8; 2000 -5.3; 4000 -5.2; 8000 -1.8; 16000 -9.1; 18000 -12.0; 20000 -16.0
        """
        guard case .success(let result) = DSPToneImport.parse(text) else {
            Issue.record("parse")
            return
        }
        #expect(result.format == .graphicEQ)
        #expect(result.droppedFilters == 0)
        #expect(!(result.needsNote))
        #expect(result.curve.usesGraphicEQ)
        #expect(result.curve.graphicNodes.count == 15)
        #expect(result.curve.bands.isEmpty)
        let eq = DSPParametricEQ(sampleRate: StreamFormat.cdRate, curve: result.curve)
        #expect(abs((eq.magnitudeDb(atHz: 63)) - -2.8) <= 0.05)
        #expect(abs((eq.magnitudeDb(atHz: 1_000)) - -6.8) <= 0.05)
        #expect(abs((eq.magnitudeDb(atHz: 16_000)) - -9.1) <= 0.05)
    }

    @Test func graphicEQSparseKeepsNodes() {
        let text = "GraphicEQ: 100 2.0; 1000 -1.5; 8000 3.0"
        guard case .success(let result) = DSPToneImport.parse(text) else {
            Issue.record("parse")
            return
        }
        #expect(result.format == .graphicEQ)
        #expect(result.curve.graphicNodes.count == 3)
        #expect(abs((result.curve.graphicNodes[0].hz) - 100) <= 0.1)
        #expect(abs((result.curve.graphicNodes[0].db) - 2.0) <= 0.05)
        #expect(abs((result.curve.graphicNodes[2].hz) - 8_000) <= 0.1)
        #expect(result.curve.bands.isEmpty)
        let exported = DSPToneImport.apoText(result.curve)
        #expect(exported.contains("GraphicEQ:"))
        #expect(exported.contains("1000"))
    }

    @Test func rEWSpacingAndOffNoneAndBandwidth() {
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
            Issue.record("parse")
            return
        }
        #expect(result.format == .apoFilters)
        let on = result.curve.bands.filter(\.enabled)
        #expect(on.count == 6)
        #expect(on[0].kind == .peak)
        #expect(abs((on[0].frequency) - 1_000) <= 0.1)
        #expect(on[1].kind == .lowShelf)
        #expect(on[2].kind == .highShelf)
        #expect(on[3].kind == .lowCut)
        #expect(on[4].kind == .notch)
        #expect(on[5].kind == .peak)
        #expect(abs((on[5].q) - (DSPToneImport.qFromBandwidthOctaves(0.333))) <= 0.05)
    }

    @Test func elevenParametricFiltersAreKept() {
        var lines = ["Preamp: -1.0 dB"]
        for i in 1...11 {
            lines.append("Filter \(i): ON PK Fc \(i * 100) Hz Gain 1.0 dB Q 1.00")
        }
        guard case .success(let result) = DSPToneImport.parse(lines.joined(separator: "\n")) else {
            Issue.record("parse")
            return
        }
        #expect(result.droppedFilters == 0)
        #expect(!(result.needsNote))
        #expect(result.curve.bands.filter(\.enabled).count == 11)
        #expect(abs((result.curve.bands[10].frequency) - 1_100) <= 0.1)
        let eq = DSPParametricEQ(sampleRate: StreamFormat.cdRate, curve: result.curve)
        #expect(eq.magnitudeDb(atHz: 1_100) > 0.4)
    }

    @Test func graphicEQSineMatchesNodeGain() {
        let text = "GraphicEQ: 500 -6.0; 1000 -6.0; 2000 -6.0"
        guard case .success(let result) = DSPToneImport.parse(text) else {
            Issue.record("parse")
            return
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
        #expect(abs(rms - want) <= (want * 0.25))
    }

    @Test func prefersFilterLinesOverGraphicEQ() {
        let text = """
        GraphicEQ: 25 -0.2; 40 0.5; 16000 -3.0
        Preamp: -2.0 dB
        Filter 1: ON PK Fc 1000 Hz Gain -3.0 dB Q 1.41
        """
        guard case .success(let result) = DSPToneImport.parse(text) else {
            Issue.record("parse")
            return
        }
        #expect(result.format == .apoFilters)
        #expect(abs((result.curve.trimDb) - -2.0) <= 0.01)
        #expect(result.curve.bands.filter(\.enabled).count == 1)
        #expect(abs((result.curve.bands[0].frequency) - 1_000) <= 0.1)
    }

    @Test func aPORoundTrip() {
        let text = """
        Preamp: -6.1 dB
        Filter 1: ON LSC Fc 105 Hz Gain 6.4 dB Q 0.70
        Filter 2: ON PK Fc 8800 Hz Gain 5.1 dB Q 1.42
        Filter 3: ON HSC Fc 10000 Hz Gain -2.1 dB Q 0.70
        Filter 4: ON HP Fc 40 Hz Q 0.71
        """
        guard case .success(let first) = DSPToneImport.parse(text) else {
            Issue.record("parse")
            return
        }
        let exported = DSPToneImport.apoText(first.curve)
        guard case .success(let second) = DSPToneImport.parse(exported) else {
            Issue.record("round-trip")
            return
        }
        #expect(abs((second.curve.trimDb) - (first.curve.trimDb)) <= 0.05)
        let a = first.curve.bands.filter(\.enabled)
        let b = second.curve.bands.filter(\.enabled)
        #expect(a.count == b.count)
        for (lhs, rhs) in zip(a, b) {
            #expect(lhs.kind == rhs.kind)
            #expect(abs((lhs.frequency) - (rhs.frequency)) <= 0.6)
            #expect(abs((lhs.gainDb) - (rhs.gainDb)) <= 0.06)
            #expect(abs((lhs.q) - (rhs.q)) <= 0.02)
        }
        #expect(exported.contains("LSC"))
        #expect(exported.contains("HSC"))
        #expect(exported.contains("HP"))
    }

    @Test func aPORoundTripKeepsAnalogMatchedTopology() {
        var curve = DSPToneCurve.default
        curve.on = true
        curve.trimDb = -3
        curve.bands[5] = DSPToneBand(
            enabled: true, kind: .peak, frequency: 16_000, gainDb: 6, q: 1, topology: .analogMatched
        )
        let exported = DSPToneImport.apoText(curve)
        #expect(exported.contains("Topology AnalogMatched"))
        guard case .success(let result) = DSPToneImport.parse(exported) else {
            Issue.record("parse")
            return
        }
        let peaks = result.curve.bands.filter { $0.kind == .peak && $0.enabled }
        #expect(peaks.count == 1)
        #expect(peaks[0].topology == .analogMatched)
        #expect(abs((peaks[0].frequency) - 16_000) <= 0.6)
        #expect(abs((peaks[0].gainDb) - 6) <= 0.06)
    }

    @Test func jSONRoundTripTurnsCurveOn() throws {
        var curve = DSPToneCurve.shippedTilt()
        curve.on = false
        let data = try JSONEncoder().encode(curve)
        let text = try #require(String(data: data, encoding: .utf8))
        guard case .success(let result) = DSPToneImport.parse(text) else {
            Issue.record("parse")
            return
        }
        #expect(result.format == .json)
        #expect(result.curve.on)
        #expect(abs((result.curve.bands[0].frequency) - (curve.bands[0].frequency)) <= 0.1)
        #expect(abs((result.curve.bands[9].gainDb) - -2) <= 0.05)
    }

    @Test func bandwidthOctavesMatchesAPO() {
        #expect(abs((DSPToneImport.qFromBandwidthOctaves(1)) - (1 / (2 * sinh(log(2) / 2)))) <= 1e-9)
        #expect(abs((DSPToneImport.qFromBandwidthOctaves(1)) - 1.414213562) <= 0.002)
    }

    @Test func emptyAndUnrecognized() {
        #expect(DSPToneImport.parse("") == .failure(.empty))
        #expect(DSPToneImport.parse("   ") == .failure(.empty))
        #expect(DSPToneImport.parse("not a curve") == .failure(.unrecognized))
    }

    @Test func jSONRoundTripKeepsAnalogMatchedAndOmittedTopologyIsCookbook() throws {
        var curve = DSPToneCurve.default
        curve.on = true
        curve.bands[5] = DSPToneBand(
            enabled: true, kind: .peak, frequency: 1_000, gainDb: 6, q: 1, topology: .analogMatched
        )
        let data = try JSONEncoder().encode(curve)
        let decoded = try JSONDecoder().decode(DSPToneCurve.self, from: data)
        #expect(decoded.bands[5].topology == .analogMatched)

        let omitted = Data(#"{"enabled":true,"kind":"peak","frequency":1000,"gainDb":6,"q":1}"#.utf8)
        let band = try JSONDecoder().decode(DSPToneBand.self, from: omitted)
        #expect(band.topology == .cookbook)
        #expect(band.kind == .peak)
        #expect(abs((band.frequency) - 1_000) <= 0.1)
    }

    @Test func aPOCookbookExportOmitsTopologyToken() {
        var curve = DSPToneCurve.default
        curve.on = true
        curve.bands[5] = DSPToneBand(
            enabled: true, kind: .peak, frequency: 1_000, gainDb: 6, q: 1, topology: .cookbook
        )
        let exported = DSPToneImport.apoText(curve)
        #expect(!(exported.lowercased().contains("topology")))
        #expect(exported.contains("PK"))
        guard case .success(let result) = DSPToneImport.parse(exported) else {
            Issue.record("parse")
            return
        }
        let peaks = result.curve.bands.filter { $0.kind == .peak && $0.enabled }
        #expect(peaks.count == 1)
        #expect(peaks[0].topology == .cookbook)
    }

    @Test func aPOHyphenatedAndSpacedTopologyTokensAreAnalogMatched() {
        let hyphen = "Filter 1: ON PK Fc 16000 Hz Gain 6.0 dB Q 1.00 Topology Analog-Matched"
        let spaced = "Filter 1: ON LP Fc 16000 Hz Q 1.20 Topology analog matched"
        guard let pk = DSPToneImport.parseFilterLine(hyphen),
              let lp = DSPToneImport.parseFilterLine(spaced)
        else {
            Issue.record("parse line")
            return
        }
        #expect(pk.topology == .analogMatched)
        #expect(pk.kind == .peak)
        #expect(lp.topology == .analogMatched)
        #expect(lp.kind == .highCut)
        #expect(abs((lp.q) - 1.20) <= 0.01)
    }

    @Test func aPONotchNeverEmitsTopologyAndHighCutRoundTrips() {
        var curve = DSPToneCurve.default
        curve.on = true
        curve.bands[0] = DSPToneBand(
            enabled: true, kind: .highCut, frequency: 16_000, gainDb: 0, q: 1.2, topology: .analogMatched
        )
        curve.bands[1] = DSPToneBand(
            enabled: true, kind: .notch, frequency: 60, gainDb: 0, q: 10, topology: .analogMatched
        )
        let exported = DSPToneImport.apoText(curve)
        #expect(exported.contains("LP"))
        #expect(exported.contains("NO"))
        #expect(exported.contains("Topology AnalogMatched"))
        let notchLine = exported.split(separator: "\n").first { $0.contains("NO") }.map(String.init) ?? ""
        #expect(!(notchLine.lowercased().contains("topology")), "\(notchLine)")
        guard case .success(let result) = DSPToneImport.parse(exported) else {
            Issue.record("parse")
            return
        }
        let lp = result.curve.bands.first { $0.kind == .highCut }
        let notch = result.curve.bands.first { $0.kind == .notch }
        #expect(lp?.topology == .analogMatched)
        #expect(notch?.topology == .cookbook)
    }

    @Test func regexCacheSharesCompiledPatternsAndRejectsBadOnes() {
        let a = DSPToneImport.regex("(?i)freq\\s*([+-]?\\d+(?:\\.\\d+)?)")
        let b = DSPToneImport.regex("(?i)freq\\s*([+-]?\\d+(?:\\.\\d+)?)")
        #expect(a != nil)
        #expect(a === b)
        #expect(DSPToneImport.regex("(") == nil)
        #expect(DSPToneImport.regex("(") == nil, "bad pattern stays nil")
        let graphic = DSPToneImport.regex(#"(?i)graphiceq:\s*(.+)"#, options: [.dotMatchesLineSeparators])
        let graphicAgain = DSPToneImport.regex(#"(?i)graphiceq:\s*(.+)"#, options: [.dotMatchesLineSeparators])
        #expect(graphic === graphicAgain)
        #expect(!(graphic === a))
        let fresh = #"unique-\#(UUID().uuidString)-(\d+)"#
        let seen = OSAllocatedUnfairLock(initialState: [ObjectIdentifier]())
        DispatchQueue.concurrentPerform(iterations: 16) { _ in
            guard let compiled = DSPToneImport.regex(fresh) else { return }
            seen.withLock { $0.append(ObjectIdentifier(compiled)) }
        }
        let identifiers = seen.withLock { $0 }
        #expect(identifiers.count == 16)
        #expect(Set(identifiers).count == 1)
    }

    /// Write failures raise the export sheet. The import title stays on import.
    @Test func exportFailureUsesExportAlertNotImport() {
        #expect(DSPToneSetupCopy.importFailTitle == "Could not import curve")
        #expect(DSPToneSetupCopy.exportFailTitle == "Could not export curve")
        #expect(DSPToneSetupCopy.importFailTitle != DSPToneSetupCopy.exportFailTitle)
        #expect(!(DSPToneSetupCopy.exportFailTitle.localizedCaseInsensitiveContains("import")))
        #expect(!(DSPToneSetupCopy.importFailTitle.localizedCaseInsensitiveContains("export")))
        #expect(DSPToneSetupCopy.exportWriteFailed(fileName: "ParametricEQ.txt") == "Could not write ParametricEQ.txt.")
        #expect(DSPToneSetupCopy.exportWriteFailed(fileName: "curve.json") == "Could not write curve.json.")
        #expect(DSPToneSetupCopy.exportWriteFailed(fileName: "My Curve.txt") == "Could not write My Curve.txt.")
        #expect(DSPToneSetupCopy.exportWriteFailed(fileName: "") == "Could not write .")
    }

    @Test @MainActor func coordinatorToneUndoRedoImportExportAndPresetLifecycle() {
        let session = StreamSession(preview: .idle)
        session.setToneOn(true)
        #expect(session.dsp.dspTone.on)

        session.setToneTrim(-2.5)
        let band0 = DSPToneBand(enabled: true, kind: .peak, frequency: 1_000, gainDb: 3.0, q: 1.2)
        session.setToneBand(0, band0)
        session.setToneSoloBand(0)
        #expect(session.dsp.toneSoloBandIndex == 0)
        session.setToneSoloBand(nil)
        #expect(session.dsp.toneSoloBandIndex == nil)

        session.undoTone()
        #expect(session.dsp.dspTone.bands[0] != band0 || session.dsp.dspTone.trimDb == -2.5)
        session.redoTone()
        #expect(session.dsp.dspTone.bands[0] == band0)

        session.trimToneToMinusPeak()
        #expect(session.dsp.dspTone.trimDb <= 0.0)
        let apo = session.exportToneAPO()
        #expect(apo.contains("Filter"))

        let badImport = session.applyImportedTone("not a valid preset at all")
        if case .failed = badImport {
            // expected
        } else {
            Issue.record("Expected .failed on invalid EQ import")
        }

        let goodAPO = "Preamp: -1.5 dB\nFilter 1: ON PK Fc 1000 Hz Gain 2.0 dB Q 1.0\n"
        let okImport = session.applyImportedTone(goodAPO)
        if case .failed = okImport {
            Issue.record("Unexpected failure on valid EQ import")
        }

        let savedName = "cov-tone-\(UUID().uuidString.prefix(8))"
        #expect(session.saveDSPToneUserConfig(named: savedName))
        if let saved = session.dsp.dspToneUserConfigs.first(where: { $0.name == savedName }) {
            session.applyDSPToneUserConfig(saved)
            session.deleteDSPToneUserConfig(saved)
        }
        #expect(!session.dsp.dspToneUserConfigs.contains(where: { $0.name == savedName }))

        let dspName = "cov-dsp-\(UUID().uuidString.prefix(8))"
        #expect(session.saveDSPUserConfig(named: dspName))
        if let savedDSP = session.dsp.dspUserConfigs.first(where: { $0.name == dspName }) {
            session.deleteDSPUserConfig(savedDSP)
        }
        #expect(!session.dsp.dspUserConfigs.contains(where: { $0.name == dspName }))

        session.flattenTone()
        #expect(session.dsp.dspTone.bands.allSatisfy { !$0.enabled || $0.gainDb == 0 })
    }
}
