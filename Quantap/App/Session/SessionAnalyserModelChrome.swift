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
        LocalDACClock.laneRateLabel(laneHz: hz, deviceHz: session.dacDeviceSampleRate)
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

    func startDisplayTimer() {
        if !session.isPreview {
            SessionExecutionControl.active.onMainNudge = { [weak self] in
                self?.session?.paintSourceToSinkSourceChrome()
            }
        }
        session.displayTimer?.invalidate()
        let displayLive = isDisplayChromeLive()
        let interval = SessionChromeCadence.chromeTickSeconds(streamingOrMonitoring: displayLive)
        let timer = Timer(timeInterval: interval, repeats: true) { [weak self] _ in
            MainActor.assumeIsolated {
                guard let session = self?.session else { return }
                if NSApp.isHidden, !session.isStreaming { return }
                session.analyser.syncMeterPump()
                session.analyser.logDACStatus()
                if LiveScroll.allowsLayout {
                    session.analyser.refreshSessionChrome()
                    session.analyser.runSessionPolicyIfDue()
                } else {
                    session.analyser.applySourceToSinkOpeningChrome()
                }
            }
        }
        // Schedule in .default, not .common, so scroll and text-selection tracking skip chrome ticks.
        RunLoop.main.add(timer, forMode: .default)
        session.displayTimer = timer
        let pump = session.meterPump
        session.teardownBag.setCustomTeardown(forKey: "meterPump", runPrevious: false) {
            pump.stop()
        }
        syncMeterPump(displayLive: displayLive)
        let nc = NotificationCenter.default
        nonisolated(unsafe) let visibilityTokens: [NSObjectProtocol] = [
            NSApplication.didUnhideNotification,
            NSWindow.didDeminiaturizeNotification,
            NSWindow.didChangeOcclusionStateNotification,
        ].map { name in
            nc.addObserver(forName: name, object: nil, queue: .main) { [weak self] _ in
                MainActor.assumeIsolated {
                    guard let self, self.session != nil, !NSApp.isHidden, SessionChromeCadence.anyDashboardWindowVisible() else { return }
                    self.syncMeterPump()
                    self.refreshSessionChrome()
                }
            }
        }
        session.teardownBag.setCustomTeardown(forKey: "chromeVisibility", runPrevious: true) {
            for token in visibilityTokens {
                NotificationCenter.default.removeObserver(token)
            }
        }
    }

    /// Stops the analyser pump when no dashboard window is visible, and resets it
    /// only when chrome is no longer live.
    func syncMeterPump(displayLive: Bool? = nil) {
        let live = displayLive ?? isDisplayChromeLive()
        let pump = session.meterPump
        if !live {
            if pump.stop() {
                pump.reset()
            }
            return
        }
        if SessionChromeCadence.meterPumpShouldRun(
            streamingOrMonitoring: true,
            appHidden: NSApp.isHidden,
            anyWindowVisible: SessionChromeCadence.anyDashboardWindowVisible()
        ) {
            pump.start()
        } else {
            pump.stop()
        }
    }

    func isDisplayChromeLive() -> Bool {
        if session.isStreaming { return true }
        var openChrome = QuantapSourceToSinkSourceChrome()
        return session.output.copySourceToSinkSourceChrome(&openChrome)
            && (openChrome.tapInstalled != 0 || openChrome.ioArmed != 0 || openChrome.playing != 0)
    }

    /// C++ `playing` is the Listen session; `live` is only AUHAL attachment. Do not gate this on paint.
    func applySourceToSinkOpeningChrome(
        dacChrome preloaded: QuantapSourceToSinkDACChrome? = nil,
        syncMenuBar: Bool = true
    ) {
        guard !session.isPreview else { return }
        let dacChrome = preloaded ?? session.output.currentSourceToSinkDACChrome()
        if dacChrome.playing != 0 {
            session.setIfChanged(\.isStreaming, true)
            session.setIfChanged(\.phase, .playing)
            if dacChrome.live != 0,
               session.captureModel.status.hasPrefix("Opening ")
               || session.captureModel.status.hasPrefix("Monitoring ")
               || session.captureModel.status.hasPrefix("Waiting ") {
                session.setIfChanged(\.captureModel.status, session.output.sourceToSinkLiveStatus)
            } else if dacChrome.live == 0,
                      session.captureModel.status.hasPrefix("Opening ") {
                session.setIfChanged(\.captureModel.status, session.output.sourceToSinkWaitingStatus)
            }
        } else if session.isStreaming {
            session.setIfChanged(\.isStreaming, false)
            session.setIfChanged(\.phase, .monitoring)
            let nextStatus = session.output.canStartTap
                ? "Monitoring Music — Start streams to \(session.lan.selectedRenderer?.name ?? "output")"
                : "Waiting for an output sink"
            session.setIfChanged(\.captureModel.status, nextStatus)
        } else if !session.enginePlaying, session.captureModel.status.hasPrefix("Opening ") {
            let nextStatus = session.output.canStartTap
                ? "Monitoring Music — Start streams to \(session.lan.selectedRenderer?.name ?? "output")"
                : "Waiting for an output sink"
            session.setIfChanged(\.captureModel.status, nextStatus)
        }
        if syncMenuBar {
            MenuBarStatusController.shared.sync()
        }
    }

    /// Reads lock-free/cached snapshots only; never call `AudioObjectGet`/`Set` here because they contend with the HAL IOProc workloop lock.
    func refreshSessionChrome() {
        let dacChrome = session.output.currentSourceToSinkDACChrome()
        applySourceToSinkOpeningChrome(dacChrome: dacChrome, syncMenuBar: false)
        MenuBarStatusController.shared.sync()
        guard LiveScroll.allowsPaint,
              !NSApp.isHidden,
              SessionChromeCadence.anyDashboardWindowVisible() else { return }
        session.music.flushHeldPlayerInfo()
        // Update cached physical rate before the HAL-busy guard so the DAC card stays current during clock writes.
        if dacChrome.physicalHz >= StreamFormat.minRate {
            session.setIfChanged(\.devices.dacPhysicalSampleRate, dacChrome.physicalHz)
        }
        let sourceChrome = session.paintSourceToSinkSourceChrome()
        // A failed bind can be followed by Source→Sink going live; drop the stale failure text then.
        if dacChrome.live != 0, session.captureModel.status.hasPrefix(SessionOutputController.localDACFailedPrefix) {
            session.setIfChanged(\.captureModel.status, session.output.sourceToSinkLiveStatus)
        }
        guard !session.output.sourceToSinkHALBusy, !session.metersBusy else { return }
        session.devices.refreshDACCardStatus()
        if let until = session.captureModel.mixHopWatchBadgeSuppressUntil, Date() >= until {
            session.captureModel.mixHopWatchBadgeSuppressUntil = nil
        }
        let chromeStart = DSPLoopClock.ns()
        session.metersBusy = true
        defer {
            session.metersBusy = false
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
        session.syncCaptureUI(paintSource: false, dacChrome: dacChrome)
        let httpURLs = session.http.snapshotURLs()
        session.setIfChanged(\.lan.streamURL, httpURLs.loopback ?? httpURLs.lan)
        session.setIfChanged(\.telemetry.httpClientCount, session.http.connectedClients)
        session.setIfChanged(\.lan.dmrState, session.localRenderer.hopState)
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
        session.setIfChanged(\.lan.serverDescriptionURL, httpURLs.description)
        session.setIfChanged(\.lan.serverLANURL, httpURLs.lan)
        session.setIfChanged(\.lan.rendererLocation, session.localRenderer.location)
        session.setIfChanged(\.lan.rendererControlURL, session.localRenderer.controlURL)
        session.setIfChanged(\.lan.dmrURI, session.localRenderer.hopURI)
        if session.isMusicSource {
            session.setIfChanged(\.inputFormat, tapClockFormat())
        } else if let actual = session.tapIOFormat {
            session.setIfChanged(\.inputFormat, actual)
        }
        let snap = session.meterStore.snapshot()
        let musicPlaying: Bool = if session.isMusicSource {
            // Music posts playerInfo only on transitions, so fall back to TAP Music IO if launched mid-track.
            session.coordinator.chromePlaying(tapMusicIO: dacChrome.musicIO != 0)
        } else {
            snap.tap.l > 0.001
        }
        session.setIfChanged(\.music.musicPlaying, musicPlaying)
        if let sourceChrome {
            publishSourceToSinkHALHealth(sourceChrome)
        }
        var dspChrome = QuantapSourceToSinkDSPChrome()
        let dspLive = SourceToSinkDeadlineDoor.copyDSPChrome(&dspChrome)
        publishSourceToSinkDSPHealth(dspChrome, live: dspLive)
        let nextHeaderBadge = DiagnosticsHeaderAlert.current(
            hal: session.telemetry.halHealth,
            dsp: session.telemetry.dspHealth,
            bitTestActive: session.diagnostics.bitExactDiagnosticActive
        )
        session.setIfChanged(\.telemetry.diagnosticsHeaderBadge, nextHeaderBadge)
        session.restageSourceToSinkHearingToneIfStale()
        if case .running(let running) = session.captureModel.captureState {
            session.setIfChanged(\.tapIOFormat, session.tapIOFormat ?? running)
        }
        if session.lan.streamURL != nil {
            session.setIfChanged(\.lan.dlnaFormat, session.http.format)
        }
        session.setIfChanged(\.telemetry.bufferFill, SessionChromeCadence.rounded(snap.fill, places: 2))
        session.setIfChanged(\.telemetry.bufferSeconds, SessionChromeCadence.rounded(snap.seconds, places: 1))
        session.setIfChanged(\.telemetry.bufferHolding, snap.holding)
        // Packed A/B sample deltas are not published by Source→Sink — leave 0.
        session.setIfChanged(\.dspAB.dspABFIRHoldDelta, 0)
        session.setIfChanged(\.dspAB.dspABFIRTapDelta, 0)
        session.setIfChanged(\.dspAB.dspABPipeHold, dspChrome.laneHold != 0)
        session.setIfChanged(\.dspAB.dspABCompareReady, dspChrome.compareReady != 0)
        session.setIfChanged(\.dspAB.dspABCompareDesigning, false)
        session.setIfChanged(\.dspAB.dspABPipeCompare, dspChrome.laneCompare != 0)
        session.setIfChanged(\.dspAB.dspABCompareDelta, 0)
        let tonePeak = (session.dsp.isUpsamplingEnabled && session.dspAB.isHearingToneShaping)
            ? SessionChromeCadence.rounded(dspChrome.tonePeak, places: 2)
            : 0
        session.setIfChanged(\.telemetry.dspTonePeak, tonePeak)
        sampleHopRates()
        publishDSPDelayVisual(
            tapFrames: Int(dspChrome.tapFrames),
            compareFrames: Int(dspChrome.compareFrames),
            multiplier: Int(dspChrome.multiplier)
        )
        let measuredMs = session.isStreaming ? quantap_timing_live_delay_ms() : 0
        let fallbackRate = session.devices.tapSampleRate > 0 ? session.devices.tapSampleRate : (session.tapIOFormat?.sampleRate ?? StreamFormat.cdRate)
        let halMs = fallbackRate > 0 ? Double(session.telemetry.halHealth.ioBufferFrames) / fallbackRate * 1_000 : 0
        let latencyMs: Double = if !session.isStreaming {
            0
        } else if measuredMs > 0 {
            SessionChromeCadence.rounded(measuredMs, places: 0)
        } else {
            SessionChromeCadence.rounded(snap.seconds * 1_000 + halMs, places: 0)
        }
        session.setIfChanged(\.telemetry.pipelineLatencyMs, latencyMs)
        session.refreshSignalPathChrome()
    }
}
