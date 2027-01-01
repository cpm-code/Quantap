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

    @discardableResult
    mutating func record(
        previous: DSPToneCurve,
        current: DSPToneCurve,
        coalesceKey: String? = nil,
        now: TimeInterval = ProcessInfo.processInfo.systemUptime
    ) -> Set<UUID> {
        guard previous != current else { return [] }
        var evicted = Set(redoStack.compactMap { $0.convolution?.id })
        redoStack.removeAll()
        if let coalesceKey,
           coalesceKey == lastCoalesceKey,
           now - lastRecordTime <= Self.coalesceWindow,
           !undoStack.isEmpty {
            lastRecordTime = now
            return evicted
        }
        undoStack.append(previous)
        if undoStack.count > Self.maxDepth {
            let dropCount = undoStack.count - Self.maxDepth
            for dropped in undoStack.prefix(dropCount) {
                if let id = dropped.convolution?.id {
                    evicted.insert(id)
                }
            }
            undoStack.removeFirst(dropCount)
        }
        lastCoalesceKey = coalesceKey
        lastRecordTime = now
        return evicted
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
            .union(dsp.protectedConvolutionIDs)
            .union(Set(dsp.outputProfiles.compactMap { $0.customToneCurve?.convolution?.id }))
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
        let evicted = dsp.toneUndoStack.record(previous: previous, current: next)
        releaseConvolutionIfOrphaned(previous: previous, next: next)
        for id in evicted {
            releaseConvolutionIfOrphaned(id: id, live: next)
        }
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

    func setToneLinearPhase(_ on: Bool) {
        guard dsp.dspTone.linearPhase != on else { return }
        var next = dsp.dspTone
        next.linearPhase = on
        commitToneCurve(next)
        pushToneLive()
        log(.format, on ? "PEQ phase: linear" : "PEQ phase: minimum")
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
        let evicted = dsp.toneUndoStack.referencedConvolutionIDs
        dsp.toneUndoStack = DSPToneUndoStack()
        for id in evicted {
            releaseConvolutionIfOrphaned(id: id)
        }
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
        let evicted = dsp.toneUndoStack.record(previous: previous, current: dsp.dspTone)
        for id in evicted {
            releaseConvolutionIfOrphaned(id: id, live: dsp.dspTone)
        }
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
        let evicted = dsp.toneUndoStack.record(previous: previous, current: dsp.dspTone, coalesceKey: "trim")
        for id in evicted {
            releaseConvolutionIfOrphaned(id: id, live: dsp.dspTone)
        }
        pushToneLive(debouncePersist: true)
    }

    func setToneTilt(_ db: Double) {
        let clamped = DSPToneCurve.clampTiltDb(db)
        guard abs(dsp.dspTone.tiltDb - clamped) >= 0.01 else {
            dsp.dspTone.tiltDb = clamped
            return
        }
        let previous = dsp.dspTone
        dsp.dspTone.tiltDb = clamped
        let evicted = dsp.toneUndoStack.record(previous: previous, current: dsp.dspTone, coalesceKey: "voicing-tilt")
        for id in evicted {
            releaseConvolutionIfOrphaned(id: id, live: dsp.dspTone)
        }
        pushToneLive(debouncePersist: true)
    }

    func setToneBass(_ db: Double) {
        let clamped = DSPToneCurve.clampShelfDb(db)
        guard abs(dsp.dspTone.bassDb - clamped) >= 0.01 else {
            dsp.dspTone.bassDb = clamped
            return
        }
        let previous = dsp.dspTone
        dsp.dspTone.bassDb = clamped
        let evicted = dsp.toneUndoStack.record(previous: previous, current: dsp.dspTone, coalesceKey: "voicing-bass")
        for id in evicted {
            releaseConvolutionIfOrphaned(id: id, live: dsp.dspTone)
        }
        pushToneLive(debouncePersist: true)
    }

    func setToneTreble(_ db: Double) {
        let clamped = DSPToneCurve.clampShelfDb(db)
        guard abs(dsp.dspTone.trebleDb - clamped) >= 0.01 else {
            dsp.dspTone.trebleDb = clamped
            return
        }
        let previous = dsp.dspTone
        dsp.dspTone.trebleDb = clamped
        let evicted = dsp.toneUndoStack.record(previous: previous, current: dsp.dspTone, coalesceKey: "voicing-treble")
        for id in evicted {
            releaseConvolutionIfOrphaned(id: id, live: dsp.dspTone)
        }
        pushToneLive(debouncePersist: true)
    }

    func resetToneVoicing() {
        guard dsp.dspTone.hasVoicing else { return }
        var next = dsp.dspTone
        next.tiltDb = 0
        next.bassDb = 0
        next.trebleDb = 0
        commitToneCurve(next)
        pushToneLive()
        log(.format, "PEQ voicing reset")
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
        let evicted = dsp.toneUndoStack.record(previous: previous, current: dsp.dspTone, coalesceKey: "band:\(index)")
        for id in evicted {
            releaseConvolutionIfOrphaned(id: id, live: dsp.dspTone)
        }
        releaseConvolutionIfOrphaned(previous: previous, next: dsp.dspTone)
        pushToneLive(debouncePersist: true)
    }

    func setToneGraphicNode(_ index: Int, db: Double) {
        setToneGraphicNodes([(index, db)], coalesceKey: "graphic:\(index)")
    }

    func setToneGraphicNodes(_ updates: [(Int, Double)], coalesceKey: String = "graphic-drag") {
        guard dsp.dspTone.usesGraphicEQ, !updates.isEmpty else { return }
        let previous = dsp.dspTone
        var changed = false
        for (index, rawDb) in updates where dsp.dspTone.graphicNodes.indices.contains(index) {
            let clamped = min(max(rawDb, DSPToneBand.minGainDb), DSPToneBand.maxGainDb)
            if abs(dsp.dspTone.graphicNodes[index].db - clamped) > 1e-6 {
                dsp.dspTone.graphicNodes[index].db = clamped
                changed = true
            }
        }
        guard changed else { return }
        let evicted = dsp.toneUndoStack.record(previous: previous, current: dsp.dspTone, coalesceKey: coalesceKey)
        for id in evicted {
            releaseConvolutionIfOrphaned(id: id, live: dsp.dspTone)
        }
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
        var abChanged = false
        if let idx = list.firstIndex(where: { $0.sourceID == config.sourceID && config.sourceID != nil }) {
            var updated = config
            updated.id = list[idx].id
            list[idx] = updated
            if updated.id == dspAB.dspABPEQPresetID {
                abChanged = true
            }
        } else if list.count < DSPToneUserConfig.maxCount {
            list.insert(config, at: 0)
        }
        dsp.dspToneUserConfigs = list
        persistToneUserConfigs()
        pushToneLive()
        if abChanged {
            syncDSPABCompareAfterLiveChange()
        }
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
            next.trimDb = DSPToneCurve.clampTrimDb(result.autoTrimDb)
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
        let affectedAB = dspAB.dspABPEQPresetID == config.id
        if dsp.dspTone == next {
            guard affectedAB else { return }
            if dspAB.dspABPEQSlot == .preset {
                dspAB.dspABPEQSlot = .live
            }
            dspAB.dspABPEQPresetID = nil
            syncDSPABCompareAfterLiveChange()
            return
        }
        commitToneCurve(next)
        if config.sourceKind == "opra" {
            dsp.lastOPRAGhostCurve = next
        }
        if affectedAB {
            if dspAB.dspABPEQSlot == .preset {
                dspAB.dspABPEQSlot = .live
            }
            dspAB.dspABPEQPresetID = nil
        }
        pushToneLive()
        if affectedAB {
            syncDSPABCompareAfterLiveChange()
        }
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
