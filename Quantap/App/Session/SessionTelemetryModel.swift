import Foundation
import Observation

@MainActor
@Observable
final class SessionTelemetryModel {
    @ObservationIgnored weak var session: StreamSession?

    var diagnosticsHeaderBadge: DiagnosticsHeaderAlert.Badge?
    var halHealth = HALHealth()
    var halPressure = false
    var dspHealth = DSPLoopHealth()
    var chromeHealth = ChromeHealth()
    var spectrumHealth = SpectrumHealth()
    var meterPresentHealth = MeterPresentHealth()
    var syncOffsetMs: Double = 0
    var pipelineLatencyMs: Double = 0

    var bufferFill: Double = 0
    var bufferSeconds: Double = 0
    var bufferHolding = false
    var httpClientCount = 0
    var httpTxRate = 0.0
    var httpRxRate = 0.0
    var httpTxActive = false
    var httpRxActive = false

    var dspTonePeak: Float = 0
    var dspKernelFill: Double = 0
    var dspPeakFraction: Double = 0
    var dspDelaySeconds: Double = 0
    var dspDelayRemainingSeconds: Double = 0
    var dspCompareKernelFill: Double = 0
    var dspComparePeakFraction: Double = 0
    var dspCompareDelaySeconds: Double = 0
    var dspCompareRemainingSeconds: Double = 0
    var dspCompareTapCount: Int = 0

    var tapModified24 = false
    var tapFloatPCMUnitDyadic = false
    var tapSilent = false
    /// Packed C++ silence bridge verdict; paint only.
    var sourceToSinkSilence: Int32 = 0
    var tapSlidingGridOn = false
    var tapSlidingGridOff = false
    var tapSlidingGridBuilding = false
    var tapIoprocSawOffUnitDyadic = false
    var tapOffIoprocRun = 0
    var tapBudgetIoprocUsed = 0
    var tapIoprocBudget = 0
    var tapSlidingConfirmWindows = 0
    var tapOffIoprocTotal = 0
    var tapOffBurstHard = 0
    var tapGridConfirm = 0
    var tapGridConfirm16 = 0
    var tapGridConfirm24 = 0
    var tapCadenceMeasuredHz: Double = 0
    var tapCadenceExpectedHz: Double = 0
    var tapCadenceLost = false
    var tapNoData = true
    var tapZeroData = false
    var tapHuntSweeps = 0
    @ObservationIgnored var lastMusicControlsSeq: UInt32 = 0
    var tapSampleDump = ""
    var tapProbeLogPath = ""
}

extension SessionTelemetryModel {
    func resetSourceSlidingTelemetry() {
        guard let session else { return }
        session.setIfChanged(\.telemetry.tapSlidingGridOn, false)
        session.setIfChanged(\.telemetry.tapSlidingGridOff, false)
        session.setIfChanged(\.telemetry.tapSlidingGridBuilding, false)
        session.setIfChanged(\.telemetry.tapIoprocSawOffUnitDyadic, false)
        session.setIfChanged(\.telemetry.tapOffIoprocRun, 0)
        session.setIfChanged(\.telemetry.tapBudgetIoprocUsed, 0)
        session.setIfChanged(\.telemetry.tapIoprocBudget, 0)
        session.setIfChanged(\.telemetry.tapSlidingConfirmWindows, 0)
        session.setIfChanged(\.telemetry.tapOffIoprocTotal, 0)
        session.setIfChanged(\.telemetry.tapOffBurstHard, 0)
        session.setIfChanged(\.telemetry.tapCadenceMeasuredHz, 0)
        session.setIfChanged(\.telemetry.tapCadenceExpectedHz, 0)
        session.setIfChanged(\.telemetry.tapCadenceLost, false)
        session.setIfChanged(\.telemetry.tapNoData, true)
        session.setIfChanged(\.telemetry.tapZeroData, false)
        session.setIfChanged(\.telemetry.tapHuntSweeps, 0)
    }

    func applySourceSlidingTelemetry(_ chrome: QuantapSourceToSinkSourceChrome) {
        guard let session else { return }
        session.setIfChanged(\.telemetry.tapSlidingGridOn, chrome.slidingOn != 0)
        session.setIfChanged(\.telemetry.tapSlidingGridOff, chrome.slidingOff != 0)
        session.setIfChanged(\.telemetry.tapSlidingGridBuilding, chrome.slidingBuilding != 0)
        session.setIfChanged(\.telemetry.tapIoprocSawOffUnitDyadic, chrome.sawOffUnitDyadic != 0)
        session.setIfChanged(\.telemetry.tapOffIoprocRun, Int(chrome.offIoprocRun))
        session.setIfChanged(\.telemetry.tapBudgetIoprocUsed, Int(chrome.budgetIoprocUsed))
        session.setIfChanged(\.telemetry.tapIoprocBudget, Int(chrome.ioprocBudget))
        session.setIfChanged(\.telemetry.tapSlidingConfirmWindows, Int(chrome.confirmWindows))
        session.setIfChanged(\.telemetry.tapOffIoprocTotal, Int(chrome.offIoprocTotal))
        session.setIfChanged(\.telemetry.tapOffBurstHard, Int(chrome.offBurstHard))
        let quantizedCadenceHz = chrome.cadenceMeasuredHz > 0
            ? (chrome.cadenceMeasuredHz * 10).rounded() / 10
            : chrome.cadenceMeasuredHz
        session.setIfChanged(\.telemetry.tapCadenceMeasuredHz, quantizedCadenceHz)
        session.setIfChanged(\.telemetry.tapCadenceExpectedHz, chrome.cadenceExpectedHz)
        session.setIfChanged(\.telemetry.tapCadenceLost, chrome.cadenceLost != 0)
        session.setIfChanged(\.telemetry.tapNoData, chrome.noData != 0)
        session.setIfChanged(\.telemetry.tapZeroData, chrome.zeroData != 0)
        session.setIfChanged(\.telemetry.tapHuntSweeps, Int(chrome.huntSweeps))
        if chrome.musicControlsSeq != lastMusicControlsSeq {
            lastMusicControlsSeq = chrome.musicControlsSeq
            session.music.refreshMusicPlaybackSettings(force: true)
        }
    }
}
