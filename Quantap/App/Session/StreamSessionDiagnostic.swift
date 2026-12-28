import Foundation

/// CATap is float32, so bit-exact Source diagnostics support 16- and 24-bit patterns only.
extension StreamSession {
    func beginBitExactDiagnostic(depth: SyntheticBitDepth? = nil) async {
        let depth = depth ?? diagnostics.bitExactDiagnosticDepth
        guard depth == .int16 || depth == .int24 else {
            log(.error, "Bit tests: synthetic Source is 16/24 only (float path)")
            return
        }
        let stereo = diagnostics.bitExactDiagnosticStereo
        await beginBitExactIngest(
            label: "\(depth.rawValue)-bit full-scale pattern \(stereo.bitTestLabel)",
            sourceKind: .synthetic(
                depth: depth,
                rateLabel: bitExactSourceRateLabel,
                stereo: stereo
            ),
            duration: EngineDiagnosticModeController.syntheticSafetyCap
        ) { rate in
            try SyntheticTapClip.generator(
                SyntheticTestPatternGenerator(
                    depth: depth,
                    sampleRate: rate,
                    stereo: stereo
                ),
                sampleRate: rate
            )
        }
    }

    var bitExactExportSampleRate: Double {
        LocalDACClock.liveRate(LocalDACClock.liveRate(format.sampleRate, or: playbackEngine.effectiveSourceFormat.sampleRate), or: StreamFormat.cdRate)
    }

    private var bitExactSourceRateLabel: String {
        StreamFormat.rateLabel(for: bitExactExportSampleRate)
    }

    var bitExactPathSnapshot: BitExactPathSnapshot {
        let source = diagnostics.bitExactDiagnosticSource ?? .synthetic(
            depth: diagnostics.bitExactDiagnosticDepth,
            rateLabel: bitExactSourceRateLabel,
            stereo: diagnostics.bitExactDiagnosticStereo
        )
        let remain: Int? = if diagnostics.bitExactDiagnosticActive, let ends = diagnostics.bitExactDiagnosticEndsAt {
            max(0, Int(ceil(ends.timeIntervalSinceNow)))
        } else {
            nil
        }
        let declined: Bool = devices.dacHALClientKind.isFloat32Declined
            || devices.dacIntegerClientDeclined
        return BitExactPathSnapshot(
            source: source,
            tapOutWidth: tapIdentifiedWidth,
            tapQuality: tapQualityLabel,
            handoffWidth: tapPackedHandoff.width,
            packedWidth: processHandoff.width,
            packedRateLabel: format.rateLabel,
            dspOn: dsp.isUpsamplingEnabled,
            always24: dsp.always24BitPipe,
            always24Parked: diagnostics.bitExactDiagnosticActive
                && diagnostics.bitExactDiagnosticSnapshot?.always24BitPipe == true,
            showsHTTP: showsHTTPOut,
            httpSending: showsHTTPOut && telemetry.httpTxActive,
            showsDAC: showsDAC,
            auhalWidth: dacAUHALWidth,
            deviceWidth: devices.dacPhysicalWidth,
            integerClient: devices.dacHALClientKind.isInteger,
            integerDeclined: declined,
            usbVolume: volume.usesHardwareVolume,
            deviceName: devices.monitorOutputName,
            remainingSeconds: remain,
            active: diagnostics.bitExactDiagnosticActive,
            ingestOn: isStreaming,
            musicPlaying: isSourcePlaying
        )
    }

    private var bitExactPlayFacts: BitExactPlayFacts {
        BitExactPlayFacts(
            ingestOn: isStreaming,
            musicPlaying: isSourcePlaying,
            holdCause: mixLocalDACHoldCause,
            isLocalDACMode: isLocalDACMode,
            localDACLive: output.sourceToSinkLive || output.monitorLive,
            usbVolume: volume.usesHardwareVolume,
            integerClient: devices.dacHALClientKind.isInteger,
            integerDeclined: devices.dacIntegerClientDeclined
        )
    }

    var bitExactPlayEnabled: Bool {
        BitExactPlayGate.mayBegin(bitExactPlayFacts)
    }

    var bitExactPlayDisabledReason: String {
        BitExactPlayGate.disabledReason(bitExactPlayFacts)
    }

    var bitExactDiagnosticHeaderLine: String {
        bitExactPathSnapshot.diagnosticHeader()
    }

    var bitExactDiagnosticChainLine: String {
        bitExactPathSnapshot.diagnosticDACChain()
    }

    var bitExactDiagnosticPathWarning: Bool {
        bitExactPathSnapshot.diagnosticHasWarning()
    }

    func beginBitExactIngest(
        label: String,
        sourceKind: BitExactDiagnosticSourceKind,
        pipeFormat targetPipe: StreamFormat? = nil,
        duration: TimeInterval = EngineDiagnosticModeController.duration,
        makeSource: (Double) throws -> SyntheticTapClip
    ) async {
        guard await canBeginBitExactDiagnostic() else { return }
        let snapshot = makeDiagnosticSnapshot()
        diagnostics.bitExactDiagnosticGeneration &+= 1
        let gen = diagnostics.bitExactDiagnosticGeneration
        let lock = EngineDiagnosticModeController.lock(from: snapshot, duration: duration)
        diagnostics.bitExactDiagnosticSnapshot = snapshot
        diagnostics.bitExactDiagnosticPipeFormat = format
        diagnostics.bitExactDiagnosticSourceLabel = label
        diagnostics.bitExactDiagnosticSource = sourceKind
        diagnostics.bitExactDiagnosticLastResult = ""
        diagnostics.setBitExactDiagnosticActive(true)
        applyDiagnosticLock(lock)
        parkAlways24ForDiagnostic(snapshot)
        parkAlways32ForDiagnostic(snapshot)

        guard await prepareDiagnosticPipe(snapshot: snapshot, targetPipe: targetPipe, gen: gen) else { return }
        if let depth = sourceKind.syntheticDepth, let stereo = sourceKind.syntheticStereo {
            diagnostics.bitExactDiagnosticSource = .synthetic(
                depth: depth,
                rateLabel: format.rateLabel,
                stereo: stereo
            )
        }
        let rate = LocalDACClock.liveRate(
            format.sampleRate,
            or: LocalDACClock.liveRate(playbackEngine.effectiveSourceFormat.sampleRate, or: StreamFormat.cdRate)
        )
        do {
            try beginSyntheticTapIngest(makeSource(rate))
        } catch {
            diagnostics.setBitExactDiagnosticActive(false)
            diagnostics.bitExactDiagnosticEndsAt = nil
            await dsp.restoreDiagnosticSnapshot(snapshot, rebuildPipe: true)
            await dsp.restoreDiagnosticPipeFormat(rebuild: true)
            diagnostics.bitExactDiagnosticSnapshot = nil
            diagnostics.bitExactDiagnosticLastResult = "Failed to start — \(error.localizedDescription)"
            log(.error, "Bit tests failed to start: \(error.localizedDescription)")
            return
        }
        scheduleBitExactTimeout(label: label, duration: lock.duration)
    }

    private func canBeginBitExactDiagnostic() async -> Bool {
        if isPreview {
            log(.info, "Bit tests skipped in preview")
            return false
        }
        if diagnostics.bitExactDiagnosticActive {
            await endBitExactDiagnostic(rebuildPipe: true, reason: "restart")
        }
        if let block = BitExactPlayGate.block(bitExactPlayFacts) {
            let reason = BitExactPlayGate.reason(block)
            diagnostics.bitExactDiagnosticLastResult = reason
            log(.error, reason)
            return false
        }
        switch TapLifecycle.action(for: .bitExactDiagnostic, snapshot: tapLifecycleSnapshot()) {
        case .waitSheet:
            log(.error, "Bit tests wait for the Allow sheet")
            return false
        case .create, .recoverIO, .destroy:
            log(.error, "Bit tests will not mint or Destroy the Music tap")
            return false
        case .ingestOnly, .reclockInPlace, .none:
            return true
        }
    }

    private func makeDiagnosticSnapshot() -> EngineDiagnosticSnapshot {
        EngineDiagnosticSnapshot(
            dspEnabled: dsp.isUpsamplingEnabled,
            toneABBypass: dspAB.dspToneABBypass,
            toneShaping: dsp.dspTone.isShaping,
            outputVolume: volume.outputVolume,
            allowAboveSafety: false,
            outputMuted: volume.outputMuted,
            always24BitPipe: dsp.always24BitPipe,
            always32BitPipe: dsp.always32BitPipe
        )
    }

    private func prepareDiagnosticPipe(
        snapshot: EngineDiagnosticSnapshot,
        targetPipe: StreamFormat?,
        gen: UInt64
    ) async -> Bool {
        guard playbackEngine.usesHostPackedPipe else { return true }
        if EngineDiagnosticModeController.needsPackedPipeRebuild(from: snapshot) {
            await rebuildPackedPipeNow(
                reason: "Bit tests diagnostic",
                rebuildKernel: EngineDiagnosticModeController.needsDSPKernelRebuild(from: snapshot)
            )
            guard diagnostics.bitExactDiagnosticGeneration == gen,
                  diagnostics.bitExactDiagnosticActive else { return false }
        }
        if let target = targetPipe,
           !LocalDACClock.rateMatches(format.sampleRate, target.sampleRate)
           || format.bitDepth != target.bitDepth
           || format.channels != target.channels {
            await rebuildDownstreamDepth(target, reason: "Bit tests WAV pipe")
            guard diagnostics.bitExactDiagnosticGeneration == gen,
                  diagnostics.bitExactDiagnosticActive else { return false }
        }
        return true
    }

    private func scheduleBitExactTimeout(label: String, duration: TimeInterval) {
        diagnostics.bitExactDiagnosticEndsAt = Date().addingTimeInterval(duration)
        log(.stream, "Bit tests — \(label) for \(Int(duration))s. \(bitExactPathSnapshot.diagnosticDACChain()). DSP/PEQ off. \(bitExactPathSnapshot.quantapVerdictSummary()).")
        let ns = UInt64(duration * 1_000_000_000)
        let task = Task { @MainActor [weak self] in
            // Bit-test length: the deadline is the event.
            _ = await CancelledWait.sleep(nanoseconds: ns)
            guard let self, !Task.isCancelled else { return }
            await endBitExactDiagnostic(rebuildPipe: true, reason: "timeout")
        }
        diagnostics.teardownBag.replaceTask(task, forKey: "bitExactDiagnostic")
    }

    func endBitExactDiagnostic(rebuildPipe: Bool, reason: String) async {
        diagnostics.bitExactDiagnosticGeneration &+= 1
        diagnostics.teardownBag.cancelTask(forKey: "bitExactDiagnostic")
        guard diagnostics.bitExactDiagnosticActive || diagnostics.bitExactDiagnosticSnapshot != nil else { return }
        playbackEngine.endSyntheticTest()
        let snap = bitExactPathSnapshot
        diagnostics.setBitExactDiagnosticActive(false)
        diagnostics.bitExactDiagnosticEndsAt = nil
        diagnostics.bitExactDiagnosticLastResult = "\(snap.quantapVerdictSummary()). Ended (\(reason))."
            + (snap.musicPlaying ? " Source packing restored — Music is back." : "")
        let snapshot = diagnostics.bitExactDiagnosticSnapshot
        diagnostics.bitExactDiagnosticSnapshot = nil
        if let snapshot {
            await dsp.restoreDiagnosticSnapshot(snapshot, rebuildPipe: rebuildPipe)
        }
        await dsp.restoreDiagnosticPipeFormat(rebuild: rebuildPipe)
        log(.stream, "Bit tests ended (\(reason)) — DSP, Always-24/32, and volume restored")
    }

    func abortBitExactDiagnosticForPanicMute(forceMuted: Bool) {
        diagnostics.bitExactDiagnosticGeneration &+= 1
        diagnostics.teardownBag.cancelTask(forKey: "bitExactDiagnostic")
        guard diagnostics.bitExactDiagnosticActive || diagnostics.bitExactDiagnosticSnapshot != nil else { return }
        playbackEngine.endSyntheticTest()
        let snap = bitExactPathSnapshot
        diagnostics.setBitExactDiagnosticActive(false)
        diagnostics.bitExactDiagnosticEndsAt = nil
        diagnostics.bitExactDiagnosticLastResult = "\(snap.quantapVerdictSummary()). Ended (panic mute)."
        let snapshot = diagnostics.bitExactDiagnosticSnapshot
        diagnostics.bitExactDiagnosticSnapshot = nil
        diagnostics.bitExactDiagnosticPipeFormat = nil
        if let snapshot {
            _ = dsp.applyDiagnosticSnapshotImmediately(snapshot, forceMuted: forceMuted)
        }
        log(.stream, "Bit tests ended (panic mute) — DSP, Always-24/32, and volume restored")
    }

    /// In-memory only. Do not persist UserDefaults / LAN — Stop restores.
    private func parkAlways24ForDiagnostic(_ snapshot: EngineDiagnosticSnapshot) {
        guard snapshot.always24BitPipe else { return }
        dsp.always24BitPipe = false
        playbackEngine.syncFormatChain(reason: "diagnostic park 24")
    }

    private func parkAlways32ForDiagnostic(_ snapshot: EngineDiagnosticSnapshot) {
        guard snapshot.always32BitPipe else { return }
        dsp.always32BitPipe = false
        playbackEngine.syncFormatChain(reason: "diagnostic park 32")
    }

    private func applyDiagnosticLock(_ lock: EngineDiagnosticLock) {
        volume.outputVolume = lock.outputVolume
        volume.outputMuted = lock.outputMuted
        volume.applyOutputVolume()
        if dsp.isUpsamplingEnabled != lock.dspEnabled {
            playbackEngine.applyPipeModeChange(
                dspOn: lock.dspEnabled,
                reason: "diagnostic lock",
                persist: false
            )
            if !lock.dspEnabled {
                parkDSPABHearing()
            }
        }
        if lock.toneABBypass, dsp.isUpsamplingEnabled {
            dspAB.dspToneABBypass = true
        }
    }
}

extension StreamSession {
    func beginSyntheticTapIngest(_ clip: SyntheticTapClip) throws {
        guard playbackEngine.beginSyntheticTest(
            left: clip.left,
            right: clip.right,
            sampleRate: clip.format.mSampleRate
        ) else {
            throw AudioTapSourceError.osStatus("Synthetic tap", -1)
        }
    }

    func resetDiagnosticsPeaks() {
        TimingGridView.resetPeaks()
        telemetry.halHealth.ioCyclePeak = telemetry.halHealth.ioCycleUsage
        telemetry.halHealth.tapOverloads = 0
        telemetry.halHealth.outputOverloads = 0
        telemetry.halHealth.renderUnderruns = 0
        telemetry.halHealth.abnormalStops = 0
        telemetry.halHealth.droppedIngests = 0
        telemetry.dspHealth.usagePeak = telemetry.dspHealth.usage
        telemetry.dspHealth.limitGainPeak = 1.0
        chromeHealthMonitor.reset()
        meterPump.spectrumHealth.reset()
        MeterPresentHealthMonitor.shared.reset()
        telemetry.chromeHealth = chromeHealthMonitor.snapshot()
        telemetry.spectrumHealth = meterPump.spectrumHealth.snapshot()
        telemetry.meterPresentHealth = MeterPresentHealthMonitor.shared.snapshot()
        log(.info, "Diagnostics peaks and counters reset")
    }

    func clearEvents() {
        diagnostics.events.removeAll()
    }
}
