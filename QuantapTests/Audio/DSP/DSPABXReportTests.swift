import Foundation
@testable import Quantap
import Testing

@Suite("DSP ABX Report & Binomial p-Value")
struct DSPABXReportTests {
    private func makeSession(outcomes: [Bool]) -> DSPABXSession {
        var session = DSPABXSession()
        guard !outcomes.isEmpty else { return session }
        session.start(totalTrials: outcomes.count, nextRandom: { true })
        for correct in outcomes {
            session.vote(guessIsB: correct, nextRandom: { true })
        }
        return session
    }

    @Test func zeroOfZeroReportHasUnitPValueAndNoTrialSection() {
        let session = makeSession(outcomes: [])
        #expect(session.pValue == 1.0)
        #expect(session.formattedPValue == "p = 1.0000")
        #expect(session.formattedShortPValue == "p = 1.000")

        let report = session.reportText(systemA: "Direct", systemB: "MQT 16×", bTrimDb: 0.0)
        let lines = report.components(separatedBy: "\n")
        #expect(lines.count == 5)
        #expect(lines.last == "Score: 0 / 0 (p = 1.0000)")
        #expect(!report.contains("Trial "))
    }

    @Test func singleTrialReportsExactBinomialTail() {
        let hit = makeSession(outcomes: [true])
        #expect(hit.pValue == 0.5)
        #expect(hit.formattedPValue == "p = 0.5000")
        #expect(hit.formattedShortPValue == "p = 0.500")
        #expect(hit.reportText(systemA: "A", systemB: "B", bTrimDb: 0.0).contains("Score: 1 / 1 (p = 0.5000)"))

        let miss = makeSession(outcomes: [false])
        #expect(miss.pValue == 1.0)
        #expect(miss.formattedPValue == "p = 1.0000")
        #expect(miss.formattedShortPValue == "p = 1.000")
        #expect(miss.reportText(systemA: "A", systemB: "B", bTrimDb: 0.0).contains("Score: 0 / 1 (p = 1.0000)"))
    }

    @Test func extremeScoresFormatTinyAndUnitPValues() {
        let perfect16 = makeSession(outcomes: Array(repeating: true, count: 16))
        #expect(perfect16.pValue < 0.0001)
        #expect(perfect16.formattedPValue == "p < 0.0001")
        #expect(perfect16.formattedShortPValue == "p < 0.001")
        #expect(perfect16.reportText(systemA: "A", systemB: "B", bTrimDb: 0.0).contains("Score: 16 / 16 (p < 0.0001)"))

        let perfect20 = makeSession(outcomes: Array(repeating: true, count: 20))
        #expect(perfect20.pValue < 0.0001)
        #expect(perfect20.formattedPValue == "p < 0.0001")
        #expect(perfect20.formattedShortPValue == "p < 0.001")
        #expect(perfect20.reportText(systemA: "A", systemB: "B", bTrimDb: 0.0).contains("Score: 20 / 20 (p < 0.0001)"))

        let zero20 = makeSession(outcomes: Array(repeating: false, count: 20))
        #expect(zero20.pValue == 1.0)
        #expect(zero20.formattedPValue == "p = 1.0000")
        #expect(zero20.formattedShortPValue == "p = 1.000")
        #expect(zero20.reportText(systemA: "A", systemB: "B", bTrimDb: 0.0).contains("Score: 0 / 20 (p = 1.0000)"))
    }

    @Test func reportFormatsAndNormalizesBTrimDb() {
        let session = makeSession(outcomes: [])
        let cases: [(Double, String)] = [
            (2.4, "B Trim: +2.4 dB"),
            (-1.2, "B Trim: -1.2 dB"),
            (0.0, "B Trim: +0.0 dB"),
            (-0.0, "B Trim: +0.0 dB"),
            (0.04, "B Trim: +0.0 dB"),
            (-0.04, "B Trim: +0.0 dB"),
            (-0.05, "B Trim: -0.1 dB"),
        ]
        for (trim, expected) in cases {
            let report = session.reportText(systemA: "A", systemB: "B", bTrimDb: trim)
            #expect(report.contains(expected), "Expected '\(expected)' for trim \(trim), got:\n\(report)")
        }
    }
}
