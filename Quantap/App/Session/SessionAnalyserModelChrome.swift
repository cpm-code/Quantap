import AppKit
import AudioToolbox
import AVFoundation
import CoreAudio
import Foundation
import Network
import Observation
import os
import UniformTypeIdentifiers

extension SessionAnalyserModel {
    func dacLaneRate(_ hz: Double) -> String? {
        guard let session else { return nil }
        return LocalDACClock.laneRateLabel(laneHz: hz, deviceHz: session.dacDeviceSampleRate)
    }

    static func byteRateLabel(_ bytesPerSecond: Double) -> String {
        if bytesPerSecond < 500 { return "0 Mbps" }
        return String(format: "%.1f Mbps", bytesPerSecond * 8 / 1_000_000)
    }

    static func publishedByteRate(_ bytesPerSecond: Double) -> Double {
        guard bytesPerSecond.isFinite, bytesPerSecond >= 500 else { return 0 }
        let mbps = SessionChromeCadence.rounded(bytesPerSecond * 8 / 1_000_000, places: 1)
        return mbps * 1_000_000 / 8
    }

    @discardableResult
    func updateDisplayTimerCadence(displayLive precomputed: Bool? = nil) -> Bool {
        let displayLive = precomputed ?? isDisplayChromeLive()
        guard let session else { return displayLive }
        if session.displayTimer != nil, displayTimerLive == displayLive {
            return displayLive
        }
        session.displayTimer?.invalidate()
        let interval = SessionChromeCadence.chromeTickSeconds(streamingOrMonitoring: displayLive)
        let target = MainTimerTarget { [weak self] in
            guard let session = self?.session else { return }
            if NSApp.isHidden || self?.screensAsleep == true, !session.isStreaming { return }
            let windowVisible = self?.screensAsleep == true ? false : SessionChromeCadence.anyDashboardWindowVisible()
            session.analyser.syncMeterPump(anyWindowVisible: windowVisible)
            session.analyser.logDACStatus()
            if LiveScroll.allowsLayout {
                session.analyser.refreshSessionChrome(anyWindowVisible: windowVisible)
                session.analyser.runSessionPolicyIfDue()
            } else {
                session.analyser.applySourceToSinkOpeningChrome()
            }
        }
        let timer = Timer(timeInterval: interval, target: target, selector: #selector(MainTimerTarget.fire(_:)), userInfo: nil, repeats: true)
        // Schedule in .default, not .common, so scroll and text-selection tracking skip chrome ticks.
        RunLoop.main.add(timer, forMode: .default)
        session.displayTimer = timer
        displayTimerLive = displayLive
        return displayLive
    }

    func startDisplayTimer() {
        guard let session else { return }
        if !session.isPreview {
            SessionExecutionControl.active.onMainNudge = { [weak self] in
                self?.session?.applyPendingHostPipePerforms()
                self?.session?.paintSourceToSinkSourceChrome()
                self?.session?.playbackEngine.pollActiveSource()
            }
        }
        let displayLive = updateDisplayTimerCadence()
        let pump = session.meterPump
        session.teardownBag.setCustomTeardown(forKey: "meterPump", runPrevious: false) {
            pump.stop()
        }
        syncMeterPump(displayLive: displayLive)
        let nc = NotificationCenter.default
        let visibilityTokens: [NSObjectProtocol] = [
            NSApplication.didUnhideNotification,
            NSWindow.didDeminiaturizeNotification,
            NSWindow.didChangeOcclusionStateNotification,
        ].map { name in
            MainNotificationObserver(name: name, center: nc) { [weak self] _ in
                guard let self, self.session != nil, !NSApp.isHidden, !self.screensAsleep,
                      SessionChromeCadence.anyDashboardWindowVisible() else { return }
                syncMeterPump(anyWindowVisible: true)
                refreshSessionChrome(anyWindowVisible: true)
            }
        }
        let wsnc = NSWorkspace.shared.notificationCenter
        let sleepTokens: [NSObjectProtocol] = [
            MainNotificationObserver(name: NSWorkspace.screensDidSleepNotification, center: wsnc) { [weak self] _ in
                guard let self, self.session != nil else { return }
                screensAsleep = true
                syncMeterPump(displayLive: false, anyWindowVisible: false)
            },
            MainNotificationObserver(name: NSWorkspace.screensDidWakeNotification, center: wsnc) { [weak self] _ in
                guard let self, self.session != nil else { return }
                screensAsleep = false
                guard !NSApp.isHidden else { return }
                let vis = SessionChromeCadence.anyDashboardWindowVisible()
                syncMeterPump(anyWindowVisible: vis)
                if vis {
                    refreshSessionChrome(anyWindowVisible: true)
                }
            },
        ]
        session.teardownBag.replaceObservers(
            forKey: "chromeVisibility",
            visibilityTokens.map { ($0, nc) } + sleepTokens.map { ($0, wsnc) }
        )
    }

    /// Stops the analyser pump when no dashboard window is visible, and resets it
    /// only when chrome is no longer live.
    func syncMeterPump(displayLive: Bool? = nil, anyWindowVisible: Bool? = nil) {
        guard let session else { return }
        let live = displayLive ?? isDisplayChromeLive()
        if session.displayTimer != nil {
            _ = updateDisplayTimerCadence(displayLive: live)
        }
        let pump = session.meterPump
        if !live {
            if pump.stop() {
                pump.reset()
            }
            return
        }
        if SessionChromeCadence.meterPumpShouldRun(
            streamingOrMonitoring: true,
            appHidden: NSApp.isHidden || screensAsleep,
            anyWindowVisible: anyWindowVisible ?? SessionChromeCadence.anyDashboardWindowVisible()
        ) {
            pump.start()
        } else {
            pump.stop()
        }
    }

    func isDisplayChromeLive() -> Bool {
        session?.playbackEngine.isDisplayChromeLive() ?? false
    }

    /// C++ `playing` is the Listen session; `live` is only AUHAL attachment. Do not gate this on paint.
    func applySourceToSinkOpeningChrome(
        dacChrome preloaded: QuantapSourceToSinkDACChrome? = nil,
        syncMenuBar: Bool = true
    ) {
        session?.playbackEngine.applyDownstreamOpeningChrome(dacChrome: preloaded, syncMenuBar: syncMenuBar)
    }

    /// Reads lock-free/cached snapshots only; never call `AudioObjectGet`/`Set` here because they contend with the HAL IOProc workloop lock.
    func refreshSessionChrome(anyWindowVisible: Bool? = nil) {
        guard let session else { return }
        session.playbackEngine.pollActiveSource()
        let windowVisible = anyWindowVisible ?? SessionChromeCadence.anyDashboardWindowVisible()
        let dacChrome = session.output.currentSourceToSinkDACChrome()
        applySourceToSinkOpeningChrome(dacChrome: dacChrome, syncMenuBar: false)
        if session.usesLocalDAC {
            session.output.setMonitorLive(dacChrome.live != 0)
        }
        let capChrome = session.captureChromeSnapshot(musicIO: dacChrome.musicIO != 0)
        MenuBarStatusController.shared.sync(chrome: capChrome)
        guard LiveScroll.allowsPaint,
              !NSApp.isHidden,
              !screensAsleep,
              windowVisible else { return }
        session.music.flushHeldPlayerInfo()
        // Update cached physical rate before the HAL-busy guard so the DAC card stays current during clock writes.
        if dacChrome.physicalHz >= StreamFormat.minRate {
            session.setIfChanged(\.devices.dacPhysicalSampleRate, dacChrome.physicalHz)
        }
        let sourceChrome = session.paintSourceToSinkSourceChrome(anyWindowVisible: windowVisible)
        // A failed bind can be followed by Source→Sink going live; drop the stale failure text then.
        let listen = session.output.listenSnapshot(dacLive: dacChrome.live != 0)
        if OutputSinkChrome.sinksReady(listen),
           OutputSinkChrome.isFailedSinkStatus(
               session.captureModel.status,
               localDACFailedPrefix: SessionOutputController.localDACFailedPrefix
           ) {
            session.setIfChanged(\.captureModel.status, session.output.sourceToSinkLiveStatus)
        }
        guard dacChrome.halBusy == 0, !session.metersBusy else { return }
        session.devices.refreshDACCardStatus()
        if let until = session.captureModel.mixHopWatchBadgeSuppressUntil, Date() >= until {
            session.captureModel.mixHopWatchBadgeSuppressUntil = nil
        }
        let chromeStart = DSPLoopClock.ns()
        session.metersBusy = true
        defer {
            session.metersBusy = false
            publishChromeHealthSnapshots(chromeStart: chromeStart)
        }
        session.syncCaptureUI(paintSource: false, dacChrome: dacChrome)
        let httpSnap = session.http.chromeSnapshot(lanHost: session.lan.cachedLANIPv4)
        syncDACAndNetworkChrome(dacChrome: dacChrome, httpSnap: httpSnap)
        syncTelemetryAndLatencyChrome(dacChrome: dacChrome, sourceChrome: sourceChrome, httpSnap: httpSnap)
        session.refreshSignalPathChrome(dacChrome: dacChrome)
    }

    private func publishChromeHealthSnapshots(chromeStart: UInt64) {
        guard let session else { return }
        session.chromeHealthMonitor.recordChromeTick(nanoseconds: DSPLoopClock.ns() - chromeStart)
        let nextChrome = session.chromeHealthMonitor.snapshot()
        if !nextChrome.sameShownCost(as: session.telemetry.chromeHealth) {
            session.telemetry.chromeHealth = nextChrome
        }
        let nextSpectrum = session.meterPump.spectrumHealth.snapshot()
        if !nextSpectrum.sameShownCost(as: session.telemetry.spectrumHealth) {
            session.telemetry.spectrumHealth = nextSpectrum
        }
        let nextMeters = MeterPresentHealthMonitor.shared.snapshot()
        if !nextMeters.sameShownCost(as: session.telemetry.meterPresentHealth) {
            session.telemetry.meterPresentHealth = nextMeters
        }
    }

    private func syncDACAndNetworkChrome(
        dacChrome: QuantapSourceToSinkDACChrome,
        httpSnap: (loopback: URL?, lan: URL?, description: URL?, connectedClients: Int, bytesSent: Int, format: StreamFormat)
    ) {
        guard let session else { return }
        session.setIfChanged(\.lan.streamURL, session.usesRemoteHTTP ? httpSnap.lan : httpSnap.loopback)
        session.setIfChanged(\.telemetry.httpClientCount, httpSnap.connectedClients)
        session.output.noteRemoteHTTPClients(httpSnap.connectedClients)
        session.output.applyListenStatus(dacLive: dacChrome.live != 0)
        session.setIfChanged(\.lan.dmrState, session.localRenderer.hopState)
        if session.usesLocalRenderer,
           LocalRendererPlay.chromeFollowsStoppedHop(
               dlnaPlaying: session.lan.dlnaStatus == .playing,
               hopPlaying: session.lan.dmrState.isPlaying,
               hopPaused: session.lan.dmrState == .pausedPlayback,
               hopTransitioning: session.lan.dmrState == .transitioning
           ) {
            session.lan.setDLNAStatus(.stopped)
            session.output.setMonitorLive(false)
            session.output.applyListenStatus(dacLive: dacChrome.live != 0)
        }
        session.setIfChanged(\.devices.dacExclusive, dacChrome.exclusive != 0)
        session.setIfChanged(\.devices.localDACLive, session.meterPump.store.dacIsLive)
        let halClient = session.output.halClientKind(from: dacChrome)
        let declined = dacChrome.integerDeclined != 0
        if halClient != session.devices.dacHALClientKind {
            if let layout = halClient.integerLayout {
                session.log(.stream, "Local DAC HAL client \(layout.clientLabel) on \(session.devices.monitorOutputName)")
            } else if halClient.isFloat32Declined {
                session.log(.stream, "Local DAC HAL client float32 — integer declined on \(session.devices.monitorOutputName)")
            }
        }
        session.setIfChanged(\.devices.dacHALClientKind, halClient)
        session.setIfChanged(\.devices.dacIntegerClientDeclined, declined)
        session.setIfChanged(\.devices.dacIntegerDeclineReason, session.output.integerDeclineReason(from: dacChrome))
        let readBack = dacChrome.physicalFacts
        if let width = HopWidth.fromNative(readBack.hop), width != .unknown {
            session.setIfChanged(\.devices.dacPhysicalWidth, width)
            session.setIfChanged(\.devices.dacPhysicalAlignedHigh, readBack.alignedHigh != 0)
        } else {
            session.setIfChanged(\.devices.dacPhysicalWidth, DACPhysicalDepth.deviceWidth(session.liveDACPhysicalBits))
        }
        session.setIfChanged(\.lan.serverDescriptionURL, httpSnap.description)
        session.setIfChanged(\.lan.serverLANURL, httpSnap.lan)
        session.setIfChanged(\.lan.dmrURI, session.localRenderer.hopURI)
        if session.supportsOffGridMeasurement {
            session.setIfChanged(\.inputFormat, session.musicSourceDisplayFormat(tapClockFormat()))
        }
    }

    private func syncTelemetryAndLatencyChrome(
        dacChrome: QuantapSourceToSinkDACChrome,
        sourceChrome: QuantapSourceToSinkSourceChrome?,
        httpSnap: (loopback: URL?, lan: URL?, description: URL?, connectedClients: Int, bytesSent: Int, format: StreamFormat)
    ) {
        guard let session else { return }
        let snap = session.meterStore.snapshot()
        session.playbackEngine.syncActiveSourcePlayingChrome(dacChrome: dacChrome)
        publishSourceToSinkHALHealth(sourceChrome)
        var dspChrome = QuantapSourceToSinkDSPChrome()
        let dspLive = SourceToSinkDeadlineBridge.copyDSPChrome(&dspChrome)
        publishSourceToSinkDSPHealth(dspChrome, live: dspLive)
        let nextHeaderBadge = DiagnosticsHeaderAlert.current(
            hal: session.telemetry.halHealth,
            dsp: session.telemetry.dspHealth,
            bitTestActive: session.diagnostics.bitExactDiagnosticActive,
            showsDAC: session.showsDAC
        )
        session.setIfChanged(\.telemetry.diagnosticsHeaderBadge, nextHeaderBadge)
        if case .running(let running) = session.captureModel.captureState {
            session.setIfChanged(\.tapIOFormat, session.tapIOFormat ?? running)
        }
        if session.lan.streamURL != nil {
            session.lan.setDLNAFormat(httpSnap.format)
        }
        session.setIfChanged(\.telemetry.bufferFill, SessionChromeCadence.rounded(snap.fill, places: 2))
        session.setIfChanged(\.telemetry.bufferSeconds, SessionChromeCadence.rounded(snap.seconds, places: 1))
        session.setIfChanged(\.telemetry.bufferHolding, snap.holding)
        session.setIfChanged(\.dspAB.dspABPipeHold, dspChrome.laneHold != 0)
        session.setIfChanged(\.dspAB.dspABCompareReady, dspChrome.compareReady != 0)
        if dspChrome.compareReady != 0 {
            session.setIfChanged(\.dspAB.dspABCompareDesigning, false)
        }
        session.setIfChanged(\.dspAB.dspABPipeCompare, dspChrome.laneCompare != 0)
        let tonePeak = (session.dsp.isUpsamplingEnabled && session.dspAB.isHearingToneShaping)
            ? SessionChromeCadence.rounded(dspChrome.tonePeak, places: 2)
            : 0
        session.setIfChanged(\.telemetry.dspTonePeak, tonePeak)
        sampleHopRates(tx: httpSnap.bytesSent)
        publishDSPDelayVisual(
            tapFrames: Int(dspChrome.tapFrames),
            compareFrames: Int(dspChrome.compareFrames),
            multiplier: Int(dspChrome.multiplier)
        )
        let measuredMs = session.isStreaming ? quantap_timing_live_delay_ms() : 0
        let fallbackRate = session.format.sampleRate > 0
            ? session.format.sampleRate
            : (session.inputFormat?.sampleRate ?? (session.tapIOFormat?.sampleRate ?? StreamFormat.cdRate))
        let halMs = fallbackRate > 0 ? Double(session.telemetry.halHealth.ioBufferFrames) / fallbackRate * 1_000 : 0
        let latencyMs: Double = if !session.isStreaming {
            0
        } else if measuredMs > 0 {
            SessionChromeCadence.rounded(measuredMs, places: 0)
        } else {
            SessionChromeCadence.rounded(snap.seconds * 1_000 + halMs, places: 0)
        }
        session.setIfChanged(\.telemetry.pipelineLatencyMs, latencyMs)
    }

    func dspDelayPaintMultiplier(live: Int? = nil) -> Int {
        let chromeL: Int
        if let live {
            chromeL = live
        } else {
            var chrome = QuantapSourceToSinkDSPChrome()
            chromeL = SourceToSinkDeadlineBridge.copyDSPChrome(&chrome) ? Int(chrome.multiplier) : 0
        }
        return DelayFillPaint.resolvedMultiplier(live: chromeL, fallback: session?.resolvedDSPLiveL() ?? 1)
    }

    func publishDSPDelayVisual() {
        var chrome = QuantapSourceToSinkDSPChrome()
        _ = SourceToSinkDeadlineBridge.copyDSPChrome(&chrome)
        publishDSPDelayVisual(
            tapFrames: Int(chrome.tapFrames),
            compareFrames: Int(chrome.compareFrames),
            multiplier: Int(chrome.multiplier)
        )
    }

    func publishDSPDelayVisual(tapFrames: Int, compareFrames: Int, multiplier: Int? = nil) {
        guard let session else { return }
        guard session.dsp.isUpsamplingEnabled else {
            clearDSPDelayVisualCache()
            session.setIfChanged(\.telemetry.dspKernelFill, 0)
            session.setIfChanged(\.telemetry.dspPeakFraction, 0)
            session.setIfChanged(\.telemetry.dspDelaySeconds, 0)
            session.setIfChanged(\.telemetry.dspDelayRemainingSeconds, 0)
            clearDSPCompareDelayVisual()
            return
        }
        let L = dspDelayPaintMultiplier(live: multiplier)
        guard let visual = resolveDSPDelayVisual(multiplier: L) else { return }
        let rate = dspDelayPaintRate()
        publishDSPDelayVisualFields(visual: visual, rate: rate, multiplier: L, tapFrames: tapFrames)
        publishDSPCompareDelayVisual(rate: rate, multiplier: L, tapFrames: compareFrames)
    }

    func clearDSPDelayVisualCache() {
        guard let session else { return }
        session.dsp.dspDelayVisualKey = nil
        session.dsp.dspDelayVisualCached = nil
        session.dsp.dspCompareDelayVisualKey = nil
        session.dsp.dspCompareDelayVisualCached = nil
    }

    func resolveDSPDelayVisual(multiplier: Int? = nil) -> DSPSincKernel.DelayVisual? {
        guard let session, session.dsp.isUpsamplingEnabled else {
            clearDSPDelayVisualCache()
            return nil
        }
        let key = DSPSincKernel.DelayVisualKey(
            length: session.dsp.upsampleFilterLength,
            multiplier: dspDelayPaintMultiplier(live: multiplier),
            phase: session.dsp.dspPhase,
            passband: session.dsp.dspPassband,
            allowImaging: session.dsp.dspAllowImaging,
            convolve: session.dsp.dspConvolve
        )
        if key == session.dsp.dspDelayVisualKey, let cached = session.dsp.dspDelayVisualCached {
            session.chromeHealthMonitor.recordDSPDelayCache(hit: true)
            return cached
        }
        session.chromeHealthMonitor.recordDSPDelayCache(hit: false)
        let visual = DSPSincKernel.delayVisual(for: key)
        session.dsp.dspDelayVisualKey = key
        session.dsp.dspDelayVisualCached = visual
        return visual
    }

    func resolveDSPCompareDelayVisual(multiplier: Int? = nil) -> DSPCompareDelayVisualSpec? {
        guard let session else { return nil }
        guard session.dspAB.dspABSecondInterpolatorLive, let key = dspCompareDelayVisualCacheKey(multiplier: multiplier) else {
            session.dsp.dspCompareDelayVisualKey = nil
            session.dsp.dspCompareDelayVisualCached = nil
            return nil
        }
        if key == session.dsp.dspCompareDelayVisualKey, let cached = session.dsp.dspCompareDelayVisualCached {
            return cached
        }
        let spec = dspCompareDelayVisualSpec(for: key)
        session.dsp.dspCompareDelayVisualKey = key
        session.dsp.dspCompareDelayVisualCached = spec
        return spec
    }

    func dspCompareDelayVisualCacheKey(multiplier: Int? = nil) -> DSPCompareDelayVisualKey? {
        guard let session, session.dspAB.dspABUsesSecondInterpolator else { return nil }
        let L = dspDelayPaintMultiplier(live: multiplier)
        if session.dspAB.dspABCompareTarget.isHold {
            return nil
        }
        if session.dspAB.dspABCompareTarget.isPEQCompare {
            return DSPCompareDelayVisualKey(
                target: session.dspAB.dspABCompareTarget,
                visual: DSPSincKernel.DelayVisualKey(
                    length: session.dsp.upsampleFilterLength,
                    multiplier: L,
                    phase: session.dsp.dspPhase,
                    passband: session.dsp.dspPassband,
                    allowImaging: session.dsp.dspAllowImaging,
                    convolve: session.dsp.dspConvolve
                )
            )
        }
        guard let id = session.dspAB.dspABCompareTarget.dspID, let config = session.dspConfig(id: id) else { return nil }
        let taps = DSPSincKernel.TapLength.clamped(config.taps)
        let conv = DSPCompatible.clampConvolve(config.convolve, phase: config.phase)
        return DSPCompareDelayVisualKey(
            target: session.dspAB.dspABCompareTarget,
            visual: DSPSincKernel.DelayVisualKey(
                length: taps,
                multiplier: L,
                phase: config.phase,
                passband: config.passband,
                allowImaging: config.allowImaging,
                convolve: conv
            )
        )
    }

    func dspCompareDelayVisualSpec(for key: DSPCompareDelayVisualKey) -> DSPCompareDelayVisualSpec {
        DSPCompareDelayVisualSpec(visual: DSPSincKernel.delayVisual(for: key.visual), taps: key.visual.length)
    }

    func dspDelayPaintRate() -> Double {
        guard let session else { return StreamFormat.cdRate }
        return session.devices.tapSampleRate >= StreamFormat.minRate
            ? session.devices.tapSampleRate
            : (session.inputFormat?.sampleRate ?? StreamFormat.cdRate)
    }

    private func roundedDSPDelayMetrics(
        visual: DSPSincKernel.DelayVisual,
        rate: Double,
        multiplier: Int,
        tapFrames: Int
    ) -> (peak: Double, fill: Double, delay: Double, remaining: Double) {
        let L = max(multiplier, 1)
        return (
            SessionChromeCadence.rounded(visual.peakFraction, places: 3),
            SessionChromeCadence.rounded(visual.fillFraction(tapFrames: tapFrames, multiplier: L), places: 2),
            SessionChromeCadence.rounded(visual.delaySeconds(inputRate: rate, multiplier: L), places: 3),
            SessionChromeCadence.rounded(visual.remainingSeconds(tapFrames: tapFrames, multiplier: L, inputRate: rate), places: 2)
        )
    }

    func publishDSPDelayVisualFields(
        visual: DSPSincKernel.DelayVisual,
        rate: Double,
        multiplier: Int,
        tapFrames: Int
    ) {
        guard let session else { return }
        let m = roundedDSPDelayMetrics(visual: visual, rate: rate, multiplier: multiplier, tapFrames: tapFrames)
        session.setIfChanged(\.telemetry.dspPeakFraction, m.peak)
        session.setIfChanged(\.telemetry.dspKernelFill, m.fill)
        session.setIfChanged(\.telemetry.dspDelaySeconds, m.delay)
        session.setIfChanged(\.telemetry.dspDelayRemainingSeconds, m.remaining)
    }

    func clearDSPCompareDelayVisual() {
        guard let session else { return }
        session.setIfChanged(\.telemetry.dspCompareKernelFill, 0)
        session.setIfChanged(\.telemetry.dspComparePeakFraction, 0)
        session.setIfChanged(\.telemetry.dspCompareDelaySeconds, 0)
        session.setIfChanged(\.telemetry.dspCompareRemainingSeconds, 0)
        session.setIfChanged(\.telemetry.dspCompareTapCount, 0)
    }

    func publishDSPCompareDelayVisual(rate: Double, multiplier: Int, tapFrames: Int) {
        guard let spec = resolveDSPCompareDelayVisual(multiplier: multiplier) else {
            clearDSPCompareDelayVisual()
            return
        }
        publishDSPCompareDelayVisualFields(spec: spec, rate: rate, multiplier: multiplier, tapFrames: tapFrames)
    }

    func publishDSPCompareDelayVisualFields(
        spec: DSPCompareDelayVisualSpec,
        rate: Double,
        multiplier: Int,
        tapFrames: Int
    ) {
        guard let session else { return }
        let m = roundedDSPDelayMetrics(visual: spec.visual, rate: rate, multiplier: multiplier, tapFrames: tapFrames)
        session.setIfChanged(\.telemetry.dspComparePeakFraction, m.peak)
        session.setIfChanged(\.telemetry.dspCompareKernelFill, m.fill)
        session.setIfChanged(\.telemetry.dspCompareDelaySeconds, m.delay)
        session.setIfChanged(\.telemetry.dspCompareRemainingSeconds, m.remaining)
        session.setIfChanged(\.telemetry.dspCompareTapCount, spec.taps)
    }
}
