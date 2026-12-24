import Foundation

struct DSPToneUndoStack: Equatable {
    static let maxDepth = 20
    static let coalesceWindow: TimeInterval = 0.45

    private(set) var undoStack: [DSPToneCurve] = []
    private(set) var redoStack: [DSPToneCurve] = []
    private var lastCoalesceKey: String?
    private var lastRecordTime: TimeInterval = -.infinity

    var canUndo: Bool {
        !undoStack.isEmpty
    }

    var canRedo: Bool {
        !redoStack.isEmpty
    }

    var referencedConvolutionIDs: Set<UUID> {
        Set((undoStack + redoStack).compactMap { $0.convolution?.id })
    }

    mutating func record(
        previous: DSPToneCurve,
        current: DSPToneCurve,
        coalesceKey: String? = nil,
        now: TimeInterval = ProcessInfo.processInfo.systemUptime
    ) {
        guard previous != current else { return }
        redoStack.removeAll()
        if let coalesceKey,
           coalesceKey == lastCoalesceKey,
           now - lastRecordTime <= Self.coalesceWindow,
           !undoStack.isEmpty {
            lastRecordTime = now
            return
        }
        undoStack.append(previous)
        if undoStack.count > Self.maxDepth {
            undoStack.removeFirst(undoStack.count - Self.maxDepth)
        }
        lastCoalesceKey = coalesceKey
        lastRecordTime = now
    }

    mutating func undo(current: DSPToneCurve) -> DSPToneCurve? {
        guard let previous = undoStack.popLast() else { return nil }
        redoStack.append(current)
        if redoStack.count > Self.maxDepth {
            redoStack.removeFirst(redoStack.count - Self.maxDepth)
        }
        lastCoalesceKey = nil
        lastRecordTime = -.infinity
        return previous
    }

    mutating func redo(current: DSPToneCurve) -> DSPToneCurve? {
        guard let next = redoStack.popLast() else { return nil }
        undoStack.append(current)
        if undoStack.count > Self.maxDepth {
            undoStack.removeFirst(undoStack.count - Self.maxDepth)
        }
        lastCoalesceKey = nil
        lastRecordTime = -.infinity
        return next
    }
}

extension StreamSession {
    func pushToneLive(debouncePersist: Bool = false) {
        let clamped = dsp.dspTone.clamped(sampleRate: dsp.toneSampleRate)
        dsp.dspTone = clamped
        if debouncePersist {
            schedulePersistTone()
        } else {
            persistTone()
        }
        if dsp.isUpsamplingEnabled {
            applyDSPABSlots(restageCompareTone: false)
        } else {
            volume.unitVolumeCurveToken &+= 1
            volume.syncUnitVolumeDACBump()
            stageSourceToSinkHearingTone()
        }
    }

    func referencedConvolutionIDs(live: DSPToneCurve) -> Set<UUID> {
        DSPConvolutionStore.referencedIDs(live: live, presets: dsp.dspToneUserConfigs)
            .union(dsp.toneUndoStack.referencedConvolutionIDs)
    }

    /// Convolution presets share on-disk IR files by UUID; delete an IR only when neither Live, undo history, nor any saved preset references it.
    func releaseConvolutionIfOrphaned(id: UUID?, live: DSPToneCurve? = nil) {
        guard let id else { return }
        DSPConvolutionStore.removeUnlessReferenced(id: id, by: referencedConvolutionIDs(live: live ?? dsp.dspTone))
    }

    private func releaseConvolutionIfOrphaned(previous: DSPToneCurve, next: DSPToneCurve) {
        guard let old = previous.convolution?.id, old != next.convolution?.id else { return }
        releaseConvolutionIfOrphaned(id: old, live: next)
    }

    private func commitToneCurve(_ next: DSPToneCurve) {
        let previous = dsp.dspTone
        dsp.dspTone = next
        dsp.toneUndoStack.record(previous: previous, current: next)
        releaseConvolutionIfOrphaned(previous: previous, next: next)
        dsp.toneSoloBandIndex = nil
    }

    func setToneSoloBand(_ index: Int?) {
        let next: Int? = if let index, dsp.dspTone.bands.indices.contains(index),
                            !dsp.dspTone.usesGraphicEQ, !dsp.dspTone.usesConvolution {
            index
        } else {
            nil
        }
        guard dsp.toneSoloBandIndex != next else { return }
        dsp.toneSoloBandIndex = next
        pushToneLive()
        if let next {
            log(.format, "PEQ solo band \(next + 1)")
        } else {
            log(.format, "PEQ solo off")
        }
    }

    func cancelPendingTonePersist() {
        dsp.tonePersistPending = false
        teardownBag.cancelTask(forKey: "persistTone")
    }

    func persistTone() {
        cancelPendingTonePersist()
        guard !isPreview else { return }
        if let data = DSPToneUserConfig.encodeCurve(dsp.dspTone) {
            AppSettingsStore.defaults.set(data, forKey: StreamSession.dspToneCurveKey)
        }
    }

    func resetToneAndABForDefaultsReload() {
        cancelPendingTonePersist()
        dsp.toneSoloBandIndex = nil
        dsp.toneUndoStack = DSPToneUndoStack()
        dsp.lastOPRAGhostCurve = nil
        if dspAB.dspABPEQPresetID != nil {
            dspAB.dspABPEQPresetID = nil
            dropDSPABPEQPreset(reason: "PEQ Preset — reset to defaults.")
        }
        if dspAB.dspABInterpPresetID != nil {
            dspAB.dspABInterpPresetID = nil
            dropDSPABInterpPreset(reason: "Interpolator Preset — reset to defaults.")
        }
        if dsp.isUpsamplingEnabled {
            applyDSPABSlots(restageCompareTone: true)
        } else {
            stageSourceToSinkHearingTone()
        }
    }

    func flushPendingTonePersist() {
        if dsp.tonePersistPending {
            persistTone()
        }
    }

    func schedulePersistTone() {
        guard !isPreview else { return }
        dsp.tonePersistPending = true
        let task = Task { @MainActor [weak self] in
            try? await Task.sleep(for: .milliseconds(250))
            guard !Task.isCancelled, let self else { return }
            persistTone()
        }
        teardownBag.replaceTask(task, forKey: "persistTone")
    }

    func setToneOn(_ on: Bool) {
        guard dsp.dspTone.on != on else { return }
        let previous = dsp.dspTone
        dsp.dspTone.on = on
        dsp.toneUndoStack.record(previous: previous, current: dsp.dspTone)
        pushToneLive()
        let label = if dsp.dspTone.usesConvolution {
            "Convolution"
        } else if dsp.dspTone.usesGraphicEQ {
            "GraphicEQ"
        } else {
            "PEQ"
        }
        log(.format, on ? "\(label) on" : "\(label) off")
    }

    func setToneTrim(_ db: Double) {
        let clamped = DSPToneCurve.clampTrimDb(db)
        guard abs(dsp.dspTone.trimDb - clamped) >= 0.01 else {
            dsp.dspTone.trimDb = clamped
            return
        }
        let previous = dsp.dspTone
        dsp.dspTone.trimDb = clamped
        dsp.toneUndoStack.record(previous: previous, current: dsp.dspTone, coalesceKey: "trim")
        pushToneLive(debouncePersist: true)
    }

    func setToneBand(_ index: Int, _ band: DSPToneBand) {
        guard dsp.dspTone.bands.indices.contains(index) else { return }
        let previous = dsp.dspTone
        var leftConvolution = false
        if dsp.dspTone.usesConvolution {
            dsp.dspTone.convolution = nil
            dsp.dspTone.graphicNodes = []
            leftConvolution = true
        }
        let next = band.clamped(nyquist: dsp.toneNyquist)
        if dsp.dspTone.bands[index] != next {
            dsp.dspTone.bands[index] = next
        } else if !leftConvolution {
            return
        }
        dsp.toneUndoStack.record(previous: previous, current: dsp.dspTone, coalesceKey: "band:\(index)")
        releaseConvolutionIfOrphaned(previous: previous, next: dsp.dspTone)
        pushToneLive(debouncePersist: true)
    }

    func flattenTone() {
        let next = dsp.dspTone.flattened()
        guard next != dsp.dspTone else { return }
        commitToneCurve(next)
        pushToneLive()
        log(.format, "PEQ flattened")
    }

    func undoTone() {
        let current = dsp.dspTone
        guard let restored = dsp.toneUndoStack.undo(current: current) else { return }
        applyRestoredTone(restored, previous: current, logLabel: "PEQ undo")
    }

    func redoTone() {
        let current = dsp.dspTone
        guard let restored = dsp.toneUndoStack.redo(current: current) else { return }
        applyRestoredTone(restored, previous: current, logLabel: "PEQ redo")
    }

    private func applyRestoredTone(_ restored: DSPToneCurve, previous: DSPToneCurve, logLabel: String) {
        dsp.dspTone = restored.clamped(sampleRate: dsp.toneSampleRate)
        releaseConvolutionIfOrphaned(previous: previous, next: dsp.dspTone)
        dsp.toneSoloBandIndex = nil
        pushToneLive()
        log(.format, logLabel)
    }

    func applyOPRAToneConfig(_ config: DSPToneUserConfig) {
        var next = config.curve.clamped(sampleRate: dsp.toneSampleRate)
        next.convolution = nil
        commitToneCurve(next)
        dsp.lastOPRAGhostCurve = next
        var list = dsp.dspToneUserConfigs
        if let idx = list.firstIndex(where: { $0.sourceID == config.sourceID && config.sourceID != nil }) {
            var updated = config
            updated.id = list[idx].id
            list[idx] = updated
            if updated.id == dspAB.dspABPEQPresetID {
                dspAB.abCompareToneGen &+= 1
            }
        } else if list.count < DSPToneUserConfig.maxCount {
            list.insert(config, at: 0)
        }
        dsp.dspToneUserConfigs = list
        persistToneUserConfigs()
        pushToneLive()
        let author = config.author.map { " by \($0)" } ?? ""
        log(.format, "OPRA PEQ “\(config.name)”\(author)")
    }

    func trimToneToMinusPeak() {
        let trim = DSPToneCurve.trimToMinusPeak(curve: dsp.dspTone, sampleRate: dsp.toneSampleRate)
        setToneTrim(trim)
    }

    var toneBypassLevelMatchDb: Double {
        DSPToneCurve.bypassLevelMatchDb(curve: dsp.dspTone, sampleRate: dsp.toneSampleRate)
    }

    func applyImportedTone(_ text: String) -> SessionDSPModel.ToneImportOutcome {
        switch DSPToneImport.parse(text) {
        case .success(let result):
            var next = result.curve.clamped(sampleRate: dsp.toneSampleRate)
            next.convolution = nil
            commitToneCurve(next)
            pushToneLive()
            log(.format, "Imported \(result.caption)")
            return .applied(caption: result.caption, note: result.needsNote)
        case .failure(.empty):
            return .failed("Nothing to import.")
        case .failure(.unrecognized):
            return .failed("Not Equalizer APO, AutoEq, REW filter text, GraphicEQ, or Quantap JSON.")
        }
    }

    func applyImportedIRResult(
        _ imported: Swift.Result<DSPConvolutionImport.Result, DSPConvolutionImport.Failure>
    ) -> SessionDSPModel.ToneImportOutcome {
        switch imported {
        case .success(let result):
            var next = DSPToneCurve.default
            next.on = true
            next.trimDb = 0
            next.convolution = result.meta
            next.graphicNodes = []
            commitToneCurve(next.clamped(sampleRate: dsp.toneSampleRate))
            pushToneLive()
            log(.format, result.caption)
            return .applied(caption: result.caption, note: result.truncated)
        case .failure(.empty):
            return .failed("IR file is empty.")
        case .failure(.tooLong):
            return .failed("IR is longer than 65 536 taps.")
        case .failure(.unsupportedRate):
            return .failed("IR sample rate is out of range.")
        case .failure(.channelMismatch):
            return .failed("IR channel lengths do not match.")
        case .failure(.unreadable):
            return .failed("Could not read that audio file as an IR.")
        }
    }

    func exportToneAPO() -> String {
        DSPToneImport.apoText(dsp.dspTone)
    }

    func applyDSPToneUserConfig(_ config: DSPToneUserConfig) {
        let next = config.curve.clamped(sampleRate: dsp.toneSampleRate)
        guard dsp.dspTone != next else { return }
        commitToneCurve(next)
        if config.sourceKind == "opra" {
            dsp.lastOPRAGhostCurve = next
        }
        if dspAB.dspABPEQPresetID == config.id {
            if dspAB.dspABPEQSlot == .preset {
                dspAB.dspABPEQSlot = .live
            }
            dspAB.dspABPEQPresetID = nil
        }
        pushToneLive()
        log(.format, "PEQ preset “\(config.name)”")
    }

    private func upsertNamedPreset<P: QuantapNamedPreset>(
        rawName: String,
        into list: inout [P],
        defaultsKey: String,
        makeSnapshot: (_ name: String) -> P,
        onReplaced: (_ old: P, _ updated: P) -> Void = { _, _ in }
    ) -> String? {
        let name = P.sanitizeName(rawName)
        guard !name.isEmpty, !P.isFactoryName(name) else { return nil }
        let snapshot = makeSnapshot(name)
        if let index = list.firstIndex(where: {
            $0.name.compare(name, options: [.caseInsensitive, .diacriticInsensitive]) == .orderedSame
        }) {
            let old = list[index]
            var updated = snapshot
            updated.id = old.id
            list[index] = updated
            persistNamedPresets(list, forKey: defaultsKey)
            onReplaced(old, updated)
        } else if list.count >= P.maxCount {
            return nil
        } else {
            list.append(snapshot)
            persistNamedPresets(list, forKey: defaultsKey)
        }
        return name
    }

    private func persistNamedPresets<P: QuantapNamedPreset>(_ list: [P], forKey key: String) {
        guard !isPreview else { return }
        if let data = P.encodeList(list) {
            AppSettingsStore.defaults.set(data, forKey: key)
        }
    }

    @discardableResult
    func saveDSPToneUserConfig(named rawName: String) -> Bool {
        var orphanedIR: UUID?
        var nextIR: UUID?
        var replacedID: UUID?
        guard let name = upsertNamedPreset(
            rawName: rawName,
            into: &dsp.dspToneUserConfigs,
            defaultsKey: StreamSession.dspToneUserConfigsKey,
            makeSnapshot: { DSPToneUserConfig(id: UUID(), name: $0, curve: dsp.dspTone) },
            onReplaced: { old, updated in
                replacedID = updated.id
                orphanedIR = old.curve.convolution?.id
                nextIR = updated.curve.convolution?.id
            }
        ) else {
            return false
        }
        if let replacedID, replacedID == dspAB.dspABPEQPresetID {
            dspAB.abCompareToneGen &+= 1
            syncDSPABCompareAfterLiveChange()
        }
        if let orphanedIR, orphanedIR != nextIR {
            releaseConvolutionIfOrphaned(id: orphanedIR)
        }
        log(.format, "Saved tone preset “\(name)”")
        return true
    }

    func deleteDSPToneUserConfig(_ config: DSPToneUserConfig) {
        let removedIR = config.curve.convolution?.id
        dsp.dspToneUserConfigs.removeAll { $0.id == config.id }
        persistToneUserConfigs()
        releaseConvolutionIfOrphaned(id: removedIR)
        if dspAB.dspABPEQPresetID == config.id {
            dspAB.dspABPEQPresetID = nil
            dropDSPABPEQPreset(reason: "PEQ Preset — preset deleted.")
        }
        log(.format, "Deleted tone preset “\(config.name)”")
    }

    func persistToneUserConfigs() {
        persistNamedPresets(dsp.dspToneUserConfigs, forKey: StreamSession.dspToneUserConfigsKey)
    }
}

extension StreamSession {
    @discardableResult
    func saveDSPUserConfig(named rawName: String) -> Bool {
        var replacedID: UUID?
        guard let name = upsertNamedPreset(
            rawName: rawName,
            into: &dsp.dspUserConfigs,
            defaultsKey: StreamSession.dspUserConfigsKey,
            makeSnapshot: { name in
                DSPUserConfig(
                    id: UUID(),
                    name: name,
                    isUpsamplingEnabled: dsp.isUpsamplingEnabled,
                    upsampleMultiplierMode: dsp.upsampleMultiplierMode,
                    taps: dsp.upsampleFilterLength,
                    phase: dsp.dspPhase,
                    passband: dsp.dspPassband,
                    allowImaging: dsp.dspAllowImaging,
                    prototype: dsp.dspPrototype,
                    phaseMath: dsp.dspPhaseMath,
                    hybridSplit: dsp.dspHybridSplit,
                    convolve: dsp.dspConvolve
                )
            },
            onReplaced: { _, updated in
                replacedID = updated.id
            }
        ) else {
            return false
        }
        if let replacedID, replacedID == dspAB.dspABInterpPresetID {
            syncDSPABCompareAfterLiveChange()
        }
        if let line = HostPipePerformSwiftPolicy.dspUserConfigSavedLogFormat(name: name) {
            log(.format, line)
        }
        return true
    }

    func deleteDSPUserConfig(_ config: DSPUserConfig) {
        dsp.dspUserConfigs.removeAll { $0.id == config.id }
        persistDSPUserConfigs()
        if dspAB.dspABInterpPresetID == config.id {
            dspAB.dspABInterpPresetID = nil
            dropDSPABInterpPreset(reason: "Interpolator Preset — DSP preset deleted.")
        }
        if let line = HostPipePerformSwiftPolicy.dspUserConfigDeletedLogFormat(name: config.name) {
            log(.format, line)
        }
    }

    func persistDSPUserConfigs() {
        persistNamedPresets(dsp.dspUserConfigs, forKey: StreamSession.dspUserConfigsKey)
    }
}

extension StreamSession {
    func logSourceToSinkSettings(site: String, _ fields: String) {
        QuantapLog.fieldTraceLine(token: "play settings", where: site, fields, component: .settings)
    }

    func postSourceToSinkControlSettingsIfOwned(forcedMultiplierMode: DSPMultiplierMode? = nil) {
        postControlSession(op: Int32(quantapControlSessionSettings), multiplierMode: forcedMultiplierMode)
    }

    func stageSourceToSinkControlDSPIfOwned(dspOn: Bool) {
        var live = QuantapSourceToSinkLiveRun()
        live.limitCeilingDb = dsp.dspLimitCeiling.db
        live.soloDelta = dsp.dspSoloDelta ? 1 : 0
        live.crossfeedCode = dsp.dspCrossfeed
        live.loudnessCode = currentLoudnessCode()
        guard dspOn else {
            quantap_source_to_sink_stage_dsp_kernel(nil, live)
            return
        }
        dspAB.stageSourceToSinkControlAB(&live)
        var snap = sourceToSinkControlDSPKernelSnap()
        quantap_source_to_sink_stage_dsp_kernel(&snap, live)
    }

    func makeControlSessionPayload(
        op: Int32,
        dspOn: Bool? = nil,
        multiplierMode: DSPMultiplierMode? = nil
    ) -> QuantapControlSessionPayload {
        let on = dspOn ?? dsp.isUpsamplingEnabled
        var payload = QuantapControlSessionPayload()
        payload.op = op
        payload.dspOn = on ? 1 : 0
        payload.followsMusic = mixClockFollowsMusic ? 1 : 0
        let modeOnWire = multiplierMode ?? dsp.upsampleMultiplierMode
        payload.multiplier = on ? Int32(modeOnWire.rawValue) : 1
        payload.pipeMode = on ? Int32(quantapPipeModeMixTimesLReady) : Int32(quantapPipeModeMixReady)
        let fmt: StreamFormat = switch analyser.lockedMusicSeed() {
        case .ready(let locked):
            locked
        case .awaitingBits(let hz, channels: let channels):
            StreamFormat(sampleRate: hz, bitDepth: 0, channels: channels)
        case .none:
            analyser.fileSeedFormatForDSPHop() ?? StreamFormat(sampleRate: 0, bitDepth: 0, channels: 2)
        }
        payload.endpointRate = fmt.sampleRate
        payload.endpointBits = Int32(fmt.bitDepth)
        payload.outputDevice = devices.selectedMonitorID
        let loopbackPick = devices.selectedLoopbackID != 0
            ? devices.selectedLoopbackID
            : HALAudioDevice.pickLoopback(from: devices.loopbackDevices)?.id ?? 0
        payload.loopbackDevice = loopbackPick
        var dacMaxHz = 0.0
        if usesLocalDAC, devices.selectedMonitorID != 0 {
            if !devices.dacCaps.isUnknown, let maxHz = devices.dacCaps.rates.max() {
                dacMaxHz = maxHz
            } else if let maxHz = devices.monitorDevices.first(where: { $0.id == devices.selectedMonitorID })?.availableRates.max() {
                dacMaxHz = maxHz
            } else {
                let caps = HALAudioDevice.capabilities(of: devices.selectedMonitorID)
                if !caps.isUnknown {
                    devices.dacCaps = caps
                    dacMaxHz = caps.rates.max() ?? 0
                }
            }
        } else if !usesLocalDAC, !output.rendererCaps.isUnknown, let maxHz = output.rendererCaps.rates.max() {
            dacMaxHz = maxHz
        }
        payload.dacMaxRateHz = UInt32(max(0, dacMaxHz.rounded()))
        payload.dspOutputBits = Int32(dsp.dspOutputBits.rawValue)
        payload.dspOutputCeilingBits = Int32(dspOutputCeiling)
        return payload
    }

    func postControlSession(
        op: Int32,
        dspOn: Bool? = nil,
        multiplierMode: DSPMultiplierMode? = nil
    ) {
        let on = dspOn ?? dsp.isUpsamplingEnabled
        if op == Int32(quantapControlSessionSettings) {
            stageSourceToSinkControlDSPIfOwned(dspOn: on)
        }
        if playbackEngine.handleControlSession(op: op) {
            return
        }
        let modeOnWire = multiplierMode ?? dsp.upsampleMultiplierMode
        if op != Int32(quantapControlSessionSettings) {
            stageSourceToSinkControlDSPIfOwned(dspOn: on)
        }
        let payload = makeControlSessionPayload(op: op, dspOn: on, multiplierMode: modeOnWire)
        logSourceToSinkControlWire(op: op, dspOn: on, modeOnWire: modeOnWire, forcedMode: multiplierMode != nil)
        _ = SessionExecutionControl.active.loop.postSession(payload)
    }

    private func logSourceToSinkControlWire(
        op: Int32,
        dspOn: Bool,
        modeOnWire: DSPMultiplierMode,
        forcedMode: Bool
    ) {
        let resolved = DSPComboSnapshot.effectiveMultiplier(
            enabled: dspOn,
            mode: modeOnWire,
            applied: dsp.upsampleMultiplier,
            allowed: allowedMultipliers
        )
        let opLabel = switch Int(op) {
        case Int(quantapControlSessionSettings): "settings"
        case Int(quantapControlSessionStart): "start"
        case Int(quantapControlSessionStop): "stop"
        default: "session"
        }
        logSourceToSinkSettings(
            site: "wire",
            "op=\(opLabel) owns=1 dspOn=\(dspOn ? 1 : 0) "
                + "modeWire=\(modeOnWire.rawValue) manual=\(modeOnWire.isAuto ? 0 : 1) "
                + "resolvedL=\(resolved) taps=\(dsp.upsampleFilterLength) "
                + "limit=\(dsp.dspLimitCeiling.db) out=\(dsp.dspOutputBits.rawValue) outMax=\(dspOutputCeiling) "
                + "forced=\(forcedMode ? 1 : 0)"
        )
    }

    func sourceToSinkControlDSPKernelSnap() -> QuantapLivePipelineKernelSnap {
        let taps = DSPSincKernel.TapLength.clamped(dsp.upsampleFilterLength)
        let L = dsp.upsampleMultiplierMode.factor ?? max(dsp.upsampleMultiplier, 1)
        return QuantapLivePipelineKernelSnap(
            phase: dsp.dspPhase.doorCode,
            filterLength: Int32(taps),
            multiplier: Int32(L),
            passband: dsp.dspPassband.designCode,
            allowImaging: dsp.dspAllowImaging ? 1 : 0,
            prototype: dsp.dspPrototype.designCode,
            phaseMath: dsp.dspPhaseMath.doorCode,
            hybridSplit: dsp.dspHybridSplit.doorCode,
            convolve: dsp.dspConvolve.doorCode,
            blockFrames: Int32(DSPLive.blockFrames)
        )
    }

    func setUpsamplingEnabled(_ on: Bool, persist: Bool = true) {
        // Mirror and persist before `applyPipeMode`, which reads `isUpsamplingEnabled` as `engineOn` and exits before writing prefs.
        dsp.isUpsamplingEnabled = on
        if !on { captureModel.signalPathDSPLiveAttached = false }
        if persist, !isPreview {
            AppSettingsStore.defaults.set(on, forKey: StreamSession.isUpsamplingEnabledKey)
            if DSPEnablePersist.mayWriteEnabled(fromAutoClamp: false) {
                persistLocalDACEndpointPrefs(LocalDACEndpointRecord(dspEnabled: on))
            }
        }
        if !isMusicSource {
            dsp.dspUserChoseOff = !on
            if on { dsp.dspAutoOffNotice = nil }
        }
        playbackEngine.applyPipeModeChange(
            dspOn: on,
            reason: on ? "setUpsamplingEnabled on" : "setUpsamplingEnabled off",
            persist: persist,
            postControlSettings: true
        )
    }
}
