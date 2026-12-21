@testable import Quantap
import Testing

@MainActor
struct AnalyserBodyOffNoticeTests {
    @Test func analyserBodyOffShowsANoticeNotAnEmptyPane() {
        #expect(AnalyserBody.resolve(runsFFT: true) == .plot)
        guard case .notice(let notice) = AnalyserBody.resolve(runsFFT: false) else {
            Issue.record("off must be a notice")
            return
        }
        #expect(notice.text == SpectrumCopy.offStateHelp)
        #expect(notice.symbol == SpectrumCopy.offStateSymbol)
        #expect(notice.text.hasPrefix("Analyser is off."))
        #expect(notice.text.contains("live spectrum and loudness meters"))
        #expect(!(notice.text.contains("120 Hz FFT")))
        #expect(!(notice.text.contains("TAP card")))
        #expect(notice.symbol == "power")
        #expect(!(notice.urgent))
    }
}
