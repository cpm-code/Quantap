import Foundation

struct ProfileSettingDescriptor: Sendable {
    let id: String
    let area: ProfileSettingArea
    let subArea: String
    let label: String
    let tolerance: Double
    let appliesTo: (@MainActor (StreamSession) -> Bool)?
    let capture: @MainActor (StreamSession) -> ProfileSettingValue
    let apply: @MainActor (StreamSession, ProfileSettingValue) -> Void
    let format: @MainActor (StreamSession, ProfileSettingValue) -> String

    init(
        id: String,
        area: ProfileSettingArea,
        subArea: String,
        label: String,
        tolerance: Double = 1e-4,
        appliesTo: (@MainActor (StreamSession) -> Bool)? = nil,
        capture: @escaping @MainActor (StreamSession) -> ProfileSettingValue,
        apply: @escaping @MainActor (StreamSession, ProfileSettingValue) -> Void,
        format: @escaping @MainActor (StreamSession, ProfileSettingValue) -> String
    ) {
        self.id = id
        self.area = area
        self.subArea = subArea
        self.label = label
        self.tolerance = tolerance
        self.appliesTo = appliesTo
        self.capture = capture
        self.apply = apply
        self.format = format
    }

    func valuesEqual(_ lhs: ProfileSettingValue, _ rhs: ProfileSettingValue) -> Bool {
        switch (lhs, rhs) {
        case (.double(let a), .double(let b)):
            abs(a - b) <= tolerance
        default:
            lhs == rhs
        }
    }
}

struct ProfileSettingDisplayRow: Identifiable, Sendable {
    let id: String
    let area: ProfileSettingArea
    let subArea: String
    let label: String
    let valueText: String
    let liveValueText: String?
    let differsFromLive: Bool
}

@MainActor
enum ProfileSettingsRegistry {
    static let extendedDescriptors: [ProfileSettingDescriptor] = [
        // Outputs → DSD
        ProfileSettingDescriptor(
            id: "outputs.dsd.dop",
            area: .outputs,
            subArea: loc("DSD"),
            label: loc("DoP 1.1 (Local DAC)"),
            appliesTo: { $0.lan.outputMode == .localDAC && $0.selectedMonitorUIDString != nil },
            capture: { $0.lan.outputMode == .localDAC ? .bool($0.isCurrentDACDoPEnabled) : .bool(false) },
            apply: { session, value in
                guard session.lan.outputMode == .localDAC,
                      let on = value.boolValue,
                      session.selectedMonitorUIDString != nil else { return }
                session.setCurrentDACDoPEnabled(on)
            },
            format: { _, value in (value.boolValue ?? false) ? loc("On") : loc("Off") }
        ),
        ProfileSettingDescriptor(
            id: "outputs.dsd.lowPass",
            area: .outputs,
            subArea: loc("DSD"),
            label: loc("DSD → PCM Low-Pass"),
            capture: { .int($0.dsp.dsdPCMLowPass.rawValue) },
            apply: { session, value in
                guard let raw = value.intValue else { return }
                session.setDSDPCMLowPass(DSDPCMLowPass.clamped(raw))
            },
            format: { _, value in
                DSDPCMLowPass.clamped(value.intValue ?? 0).displayLabel
            }
        ),
        ProfileSettingDescriptor(
            id: "outputs.dsd.gain",
            area: .outputs,
            subArea: loc("DSD"),
            label: loc("DSD → PCM Gain"),
            capture: { .int($0.dsp.dsdPCMGain.rawValue) },
            apply: { session, value in
                guard let raw = value.intValue else { return }
                session.setDSDPCMGain(DSDPCMGain.clamped(raw))
            },
            format: { _, value in
                DSDPCMGain.clamped(value.intValue ?? 0).displayLabel
            }
        ),
        ProfileSettingDescriptor(
            id: "outputs.dsd.filterPhase",
            area: .outputs,
            subArea: loc("DSD"),
            label: loc("DSD → PCM Filter Phase"),
            capture: { .int($0.dsp.dsdPCMFilterPhase.rawValue) },
            apply: { session, value in
                guard let raw = value.intValue else { return }
                session.setDSDPCMFilterPhase(DSDPCMFilterPhase.clamped(raw))
            },
            format: { _, value in
                DSDPCMFilterPhase.clamped(value.intValue ?? 0).displayLabel
            }
        ),
        // Outputs → Sync
        ProfileSettingDescriptor(
            id: "outputs.sync.offsetMs",
            area: .outputs,
            subArea: loc("Sync"),
            label: loc("Sync Offset"),
            tolerance: 0.5,
            capture: { .double($0.telemetry.syncOffsetMs) },
            apply: { session, value in
                guard let ms = value.doubleValue else { return }
                session.output.setSyncOffsetMs(ms)
            },
            format: { _, value in
                let raw = value.doubleValue ?? 0
                let clamped = min(max(raw.isFinite ? raw : 0, -5_000), 5_000)
                let ms = Int(clamped.rounded())
                if ms == 0 { return "0 ms" }
                return ms > 0 ? "+\(ms) ms" : "\(ms) ms"
            }
        ),
        // Outputs → Bit Depth
        ProfileSettingDescriptor(
            id: "outputs.pipe.always24",
            area: .outputs,
            subArea: loc("Bit Depth"),
            label: loc("Always Widen to 24-bit"),
            capture: { .bool($0.dsp.always24BitPipe) },
            apply: { session, value in
                guard let on = value.boolValue else { return }
                session.setAlways24BitPipe(on)
            },
            format: { _, value in (value.boolValue ?? false) ? loc("On") : loc("Off") }
        ),
        ProfileSettingDescriptor(
            id: "outputs.pipe.always32",
            area: .outputs,
            subArea: loc("Bit Depth"),
            label: loc("Always Widen to 32-bit"),
            capture: { .bool($0.dsp.always32BitPipe) },
            apply: { session, value in
                guard let on = value.boolValue else { return }
                session.setAlways32BitPipe(on)
            },
            format: { _, value in (value.boolValue ?? false) ? loc("On") : loc("Off") }
        ),
        // DSP → Output
        ProfileSettingDescriptor(
            id: "dsp.output.limitCeilingDb",
            area: .dsp,
            subArea: loc("Output"),
            label: loc("True-Peak Limiter Ceiling"),
            tolerance: 0.005,
            capture: { .double($0.dsp.dspLimitCeiling.db) },
            apply: { session, value in
                guard let db = value.doubleValue else { return }
                session.setDSPLimitCeiling(DSPLimitCeiling.clamped(db))
            },
            format: { _, value in
                String(format: "%.2f dBTP", value.doubleValue ?? DSPLimitCeiling.default.db)
            }
        ),
        ProfileSettingDescriptor(
            id: "dsp.output.ispHeadroom",
            area: .dsp,
            subArea: loc("Output"),
            label: loc("ISP Headroom (−3 dB)"),
            capture: { .bool($0.dsp.dspISPHeadroom) },
            apply: { session, value in
                guard let on = value.boolValue else { return }
                session.setDSPISPHeadroom(on)
            },
            format: { _, value in (value.boolValue ?? false) ? loc("−3 dB") : loc("Off") }
        ),
        // DSP → Equal-Loudness
        ProfileSettingDescriptor(
            id: "dsp.loudness.refDb",
            area: .dsp,
            subArea: loc("Equal-Loudness"),
            label: loc("Reference Level"),
            tolerance: 0.05,
            capture: { .double($0.dsp.dspLoudnessRefDb) },
            apply: { session, value in
                guard let refDb = value.doubleValue else { return }
                session.setDSPLoudness(refDb: refDb)
            },
            format: { _, value in
                String(format: "%.1f dB", value.doubleValue ?? -20.0)
            }
        ),
        ProfileSettingDescriptor(
            id: "dsp.loudness.strength",
            area: .dsp,
            subArea: loc("Equal-Loudness"),
            label: loc("Strength"),
            tolerance: 0.005,
            capture: { .double($0.dsp.dspLoudnessStrength) },
            apply: { session, value in
                guard let strength = value.doubleValue else { return }
                session.setDSPLoudness(strength: strength)
            },
            format: { _, value in
                let raw = value.doubleValue ?? 0.5
                let clamped = min(max(raw.isFinite ? raw : 0.5, 0), 1)
                let pct = Int((clamped * 100).rounded())
                return "\(pct)%"
            }
        ),
        ProfileSettingDescriptor(
            id: "dsp.peq.linearPhase",
            area: .dsp,
            subArea: "PEQ",
            label: loc("Linear-Phase PEQ"),
            capture: { .bool($0.dsp.dspTone.linearPhase) },
            apply: { session, value in
                guard let on = value.boolValue else { return }
                session.setToneLinearPhase(on)
            },
            format: { _, value in (value.boolValue ?? false) ? loc("Linear") : loc("Min") }
        ),
        ProfileSettingDescriptor(
            id: "dsp.peq.tiltDb",
            area: .dsp,
            subArea: "PEQ",
            label: loc("Tilt"),
            tolerance: 0.05,
            capture: { .double($0.dsp.dspTone.tiltDb) },
            apply: { session, value in
                guard let db = value.doubleValue else { return }
                session.setToneTilt(db)
            },
            format: { _, value in DSPToneCurve.trimCaption(value.doubleValue ?? 0) }
        ),
        ProfileSettingDescriptor(
            id: "dsp.peq.bassDb",
            area: .dsp,
            subArea: "PEQ",
            label: loc("Bass"),
            tolerance: 0.05,
            capture: { .double($0.dsp.dspTone.bassDb) },
            apply: { session, value in
                guard let db = value.doubleValue else { return }
                session.setToneBass(db)
            },
            format: { _, value in DSPToneCurve.trimCaption(value.doubleValue ?? 0) }
        ),
        ProfileSettingDescriptor(
            id: "dsp.peq.trebleDb",
            area: .dsp,
            subArea: "PEQ",
            label: loc("Treble"),
            tolerance: 0.05,
            capture: { .double($0.dsp.dspTone.trebleDb) },
            apply: { session, value in
                guard let db = value.doubleValue else { return }
                session.setToneTreble(db)
            },
            format: { _, value in DSPToneCurve.trimCaption(value.doubleValue ?? 0) }
        ),
        ProfileSettingDescriptor(
            id: "dsp.binaural.code",
            area: .dsp,
            subArea: loc("Crossfeed"),
            label: loc("HRTF Virtual Speakers"),
            capture: { .int(Int($0.dsp.dspBinaural)) },
            apply: { session, value in
                guard let code = value.intValue else { return }
                session.setDSPBinaural(Int32(code))
            },
            format: { _, value in binauralLabel(Int32(value.intValue ?? 0)) }
        ),
        // Library → ReplayGain
        ProfileSettingDescriptor(
            id: "library.replayGain.mode",
            area: .library,
            subArea: loc("ReplayGain"),
            label: loc("Mode"),
            capture: { .string($0.dsp.replayGainMode.rawValue) },
            apply: { session, value in
                guard let raw = value.stringValue, let mode = ReplayGainMode(rawValue: raw) else { return }
                session.setReplayGainMode(mode)
            },
            format: { _, value in
                guard let raw = value.stringValue, let mode = ReplayGainMode(rawValue: raw) else { return loc("Off") }
                return mode.displayLabel
            }
        ),
        ProfileSettingDescriptor(
            id: "library.replayGain.preventClipping",
            area: .library,
            subArea: loc("ReplayGain"),
            label: loc("Prevent Clipping"),
            capture: { .bool($0.dsp.replayGainPreventClipping) },
            apply: { session, value in
                guard let on = value.boolValue else { return }
                session.setReplayGainPreventClipping(on)
            },
            format: { _, value in (value.boolValue ?? true) ? loc("On") : loc("Off") }
        ),
        // Audio Engine → Fade
        ProfileSettingDescriptor(
            id: "engine.fade.enabled",
            area: .engine,
            subArea: loc("Fade"),
            label: loc("Output Fade"),
            capture: { .bool(!$0.removeFade) },
            apply: { session, value in
                guard let on = value.boolValue else { return }
                session.setRemoveFade(!on)
            },
            format: { _, value in (value.boolValue ?? false) ? loc("On") : loc("Off (bit-exact)") }
        ),
        ProfileSettingDescriptor(
            id: "engine.fade.inMs",
            area: .engine,
            subArea: loc("Fade"),
            label: loc("Fade-in Duration"),
            capture: { .int($0.outputFadeInMs) },
            apply: { session, value in
                guard let ms = value.intValue else { return }
                session.setOutputFadeInMs(ms)
            },
            format: { _, value in "\(value.intValue ?? 0) ms" }
        ),
        ProfileSettingDescriptor(
            id: "engine.fade.outMs",
            area: .engine,
            subArea: loc("Fade"),
            label: loc("Fade-out Duration"),
            capture: { .int($0.outputFadeOutMs) },
            apply: { session, value in
                guard let ms = value.intValue else { return }
                session.setOutputFadeOutMs(ms)
            },
            format: { _, value in "\(value.intValue ?? 0) ms" }
        ),
        // Audio Engine → Buffer & Capture
        ProfileSettingDescriptor(
            id: "engine.io.doubleBuffer",
            area: .engine,
            subArea: loc("Buffer & Capture"),
            label: loc("Double IO Buffer"),
            capture: { .bool($0.tapIOBufferDoublePeriod) },
            apply: { session, value in
                guard let on = value.boolValue else { return }
                session.setTapIOBufferDoublePeriod(on)
            },
            format: { _, value in (value.boolValue ?? false) ? loc("On (~22 ms)") : loc("Off (~11 ms)") }
        ),
        ProfileSettingDescriptor(
            id: "engine.io.workgroup",
            area: .engine,
            subArea: loc("Buffer & Capture"),
            label: loc("Audio Workgroup"),
            capture: { .bool($0.useAudioWorkgroup) },
            apply: { session, value in
                guard let on = value.boolValue else { return }
                session.setUseAudioWorkgroup(on)
            },
            format: { _, value in (value.boolValue ?? false) ? loc("On") : loc("Off") }
        ),
        ProfileSettingDescriptor(
            id: "engine.capture.allowLossyIntro",
            area: .engine,
            subArea: loc("Buffer & Capture"),
            label: loc("Allow Lossy Intro"),
            capture: { .bool($0.allowLossyIntro) },
            apply: { session, value in
                guard let on = value.boolValue else { return }
                session.setAllowLossyIntro(on)
            },
            format: { _, value in (value.boolValue ?? false) ? loc("On") : loc("Off") }
        ),
        ProfileSettingDescriptor(
            id: "engine.capture.trackRateHistory",
            area: .engine,
            subArea: loc("Buffer & Capture"),
            label: loc("Track Sample-Rate History"),
            capture: { .bool($0.gridHunt.useTrackSampleRateHistory) },
            apply: { session, value in
                guard let on = value.boolValue else { return }
                session.setUseTrackSampleRateHistory(on)
            },
            format: { _, value in (value.boolValue ?? false) ? loc("On") : loc("Off") }
        ),
        ProfileSettingDescriptor(
            id: "engine.capture.albumBadgeHint",
            area: .engine,
            subArea: loc("Buffer & Capture"),
            label: loc("Album Badge Hunt Hint"),
            capture: { .bool($0.gridHunt.useAlbumBadgeHuntHint) },
            apply: { session, value in
                guard let on = value.boolValue else { return }
                session.setUseAlbumBadgeHuntHint(on)
            },
            format: { _, value in (value.boolValue ?? false) ? loc("On") : loc("Off") }
        ),
        // Interface → Appearance & Layout
        ProfileSettingDescriptor(
            id: "ui.prefersGlass",
            area: .interface,
            subArea: loc("Appearance & Layout"),
            label: loc("Liquid Glass Chrome"),
            capture: { _ in .bool(AppSettingsStore.shared.prefersGlassChrome) },
            apply: { _, value in
                guard let on = value.boolValue else { return }
                AppSettingsStore.shared.prefersGlassChrome = on
            },
            format: { _, value in (value.boolValue ?? true) ? loc("On") : loc("Classic") }
        ),
        ProfileSettingDescriptor(
            id: "ui.showTestOutput",
            area: .interface,
            subArea: loc("Appearance & Layout"),
            label: loc("Show Test Output"),
            capture: { _ in .bool(AppSettingsStore.shared.showTestOutput) },
            apply: { session, value in
                guard let on = value.boolValue else { return }
                let store = AppSettingsStore.shared
                let prev = store.onShowTestOutputDisabled
                if session.dsp.applyingOutputProfile {
                    store.onShowTestOutputDisabled = nil
                }
                defer {
                    if session.dsp.applyingOutputProfile {
                        store.onShowTestOutputDisabled = prev
                    }
                }
                store.showTestOutput = on
                if !session.dsp.applyingOutputProfile {
                    AppSettingsStore.enforceTestOutputVisibility(showTestOutput: on, session: session)
                }
            },
            format: { _, value in (value.boolValue ?? false) ? loc("On") : loc("Off") }
        ),
        ProfileSettingDescriptor(
            id: "ui.panelOrder",
            area: .interface,
            subArea: loc("Appearance & Layout"),
            label: loc("Panel Order"),
            capture: { _ in
                .string(DashboardPanelOrder.encode(AppSettingsStore.shared.panelOrder).joined(separator: ","))
            },
            apply: { _, value in
                guard let raw = value.stringValue else { return }
                let resolved = DashboardPanelOrder.resolve(raw.split(separator: ",").map(String.init))
                AppSettingsStore.shared.panelOrder = resolved
            },
            format: { _, value in
                guard let raw = value.stringValue else { return loc("Default") }
                let names = DashboardPanelOrder.resolve(raw.split(separator: ",").map(String.init)).map(\.displayName)
                return names.joined(separator: " → ")
            }
        ),
        ProfileSettingDescriptor(
            id: "ui.analyser.spectrum",
            area: .interface,
            subArea: loc("Analyser"),
            label: loc("Live Spectrum FFT"),
            capture: { .bool($0.analyser.spectrumEnable.runsFFT) },
            apply: { session, value in
                guard let on = value.boolValue else { return }
                session.analyser.setSpectrumEnable(SpectrumEnable.fromToggle(on))
            },
            format: { _, value in (value.boolValue ?? false) ? loc("On") : loc("Off") }
        ),
    ]

    static func captureExtended(from session: StreamSession) -> [String: ProfileSettingValue] {
        var values: [String: ProfileSettingValue] = [:]
        values.reserveCapacity(extendedDescriptors.count)
        for descriptor in extendedDescriptors {
            values[descriptor.id] = descriptor.capture(session)
        }
        return values
    }

    static func applyExtended(_ values: [String: ProfileSettingValue]?, to session: StreamSession) {
        guard let values, !values.isEmpty else { return }
        for descriptor in extendedDescriptors {
            guard let target = values[descriptor.id] else { continue }
            let current = descriptor.capture(session)
            if !descriptor.valuesEqual(current, target) {
                descriptor.apply(session, target)
            }
        }
    }

    static func extendedMatchesLive(_ values: [String: ProfileSettingValue]?, session: StreamSession) -> Bool {
        guard let values else { return true }
        for descriptor in extendedDescriptors {
            if let appliesTo = descriptor.appliesTo, !appliesTo(session) { continue }
            guard let saved = values[descriptor.id] else { continue }
            let live = descriptor.capture(session)
            if !descriptor.valuesEqual(saved, live) {
                return false
            }
        }
        return true
    }

    static func displayRows(for profile: OutputProfile?, session: StreamSession) -> [ProfileSettingDisplayRow] {
        var rows: [ProfileSettingDisplayRow] = coreDisplayRows(for: profile, session: session)
        for descriptor in extendedDescriptors {
            let applicable = descriptor.appliesTo?(session) ?? true
            let liveValue = descriptor.capture(session)
            let liveText = descriptor.format(session, liveValue)
            if let profile {
                let savedValue = profile.extendedSettings?[descriptor.id]
                let valueText = savedValue.map { descriptor.format(session, $0) } ?? loc("Not stored (legacy)")
                let differs = applicable && (savedValue.map { !descriptor.valuesEqual($0, liveValue) } ?? false)
                rows.append(ProfileSettingDisplayRow(
                    id: descriptor.id,
                    area: descriptor.area,
                    subArea: descriptor.subArea,
                    label: descriptor.label,
                    valueText: valueText,
                    liveValueText: differs ? liveText : nil,
                    differsFromLive: differs
                ))
            } else {
                rows.append(ProfileSettingDisplayRow(
                    id: descriptor.id,
                    area: descriptor.area,
                    subArea: descriptor.subArea,
                    label: descriptor.label,
                    valueText: liveText,
                    liveValueText: nil,
                    differsFromLive: false
                ))
            }
        }
        let areaOrder = Dictionary(uniqueKeysWithValues: ProfileSettingArea.allCases.enumerated().map { ($1, $0) })
        return rows.sorted { lhs, rhs in
            let la = areaOrder[lhs.area] ?? 0
            let ra = areaOrder[rhs.area] ?? 0
            if la != ra { return la < ra }
            if lhs.subArea != rhs.subArea { return lhs.subArea < rhs.subArea }
            return lhs.label < rhs.label
        }
    }

    static func markdownSummary(for profile: OutputProfile?, session: StreamSession) -> String {
        let rows = displayRows(for: profile, session: session)
        var lines: [String] = []
        let heading = profile.map { loc("Quantap Profile: \($0.name)") } ?? loc("Quantap Live Settings")
        lines.append(heading)
        lines.append("")
        var currentArea: ProfileSettingArea?
        var currentSubArea = ""
        for row in rows {
            if row.area != currentArea {
                if currentArea != nil { lines.append("") }
                lines.append("## \(row.area.title)")
                currentArea = row.area
                currentSubArea = ""
            }
            if row.subArea != currentSubArea {
                lines.append("### \(row.subArea)")
                currentSubArea = row.subArea
            }
            if row.differsFromLive, let live = row.liveValueText {
                lines.append("- \(row.label): \(row.valueText) (live: \(live))")
            } else {
                lines.append("- \(row.label): \(row.valueText)")
            }
        }
        return lines.joined(separator: "\n")
    }

    private static func coreDisplayRows(for profile: OutputProfile?, session: StreamSession) -> [ProfileSettingDisplayRow] {
        var rows: [ProfileSettingDisplayRow] = []
        func addCore(
            id: String,
            subArea: String,
            label: String,
            saved: String,
            live: String,
            differsOverride: Bool? = nil
        ) {
            let differs = profile != nil && (differsOverride ?? (saved != live))
            let displayLive: String? = if differs {
                saved == live ? loc("\(live) (modified)") : live
            } else {
                nil
            }
            rows.append(ProfileSettingDisplayRow(
                id: id,
                area: .dsp,
                subArea: subArea,
                label: label,
                valueText: profile != nil ? saved : live,
                liveValueText: displayLive,
                differsFromLive: differs
            ))
        }

        let liveDSPEnabled = session.dsp.isUpsamplingEnabled ? loc("On") : loc("Off")
        let savedDSPEnabled = (profile?.dspEnabled ?? session.dsp.isUpsamplingEnabled) ? loc("On") : loc("Off")
        addCore(id: "dsp.engine.enabled", subArea: loc("Engine"), label: loc("DSP Enabled"), saved: savedDSPEnabled, live: liveDSPEnabled)

        let liveMult = multiplierLabel(session.dsp.upsampleMultiplierMode)
        let savedMult = multiplierLabel(profile?.dspMultiplierMode ?? session.dsp.upsampleMultiplierMode)
        addCore(id: "dsp.engine.multiplier", subArea: loc("Engine"), label: loc("Upsample Multiplier"), saved: savedMult, live: liveMult)

        let liveFilter = session.dsp.matchedDSPUserConfig?.name
            ?? "\(DSPSincKernel.TapLength.shortLabel(session.dsp.upsampleFilterLength)) · \(session.dsp.dspPhase.explainerPickerLabel)"
        let savedFilter: String = if let profile {
            if let id = profile.dspConfigID, let preset = session.dspConfig(id: id) {
                preset.name
            } else if let custom = profile.customDSPConfig {
                "\(DSPSincKernel.TapLength.shortLabel(custom.filterLength)) · \(custom.phase.explainerPickerLabel)"
            } else {
                liveFilter
            }
        } else {
            liveFilter
        }
        let liveCustomDSP = OutputProfileCustomDSP(
            filterLength: DSPSincKernel.TapLength.clamped(session.dsp.upsampleFilterLength),
            phase: session.dsp.dspPhase,
            passband: session.dsp.dspPassband,
            allowImaging: session.dsp.dspAllowImaging,
            prototype: session.dsp.dspPrototype,
            phaseMath: session.dsp.dspPhaseMath,
            hybridSplit: session.dsp.dspHybridSplit,
            convolve: DSPCompatible.clampConvolve(session.dsp.dspConvolve, phase: session.dsp.dspPhase),
            outputBits: session.dsp.dspOutputBits
        )
        let filterDiffers: Bool? = if let profile {
            if let savedCustom = profile.customDSPConfig {
                profile.dspConfigID != session.dsp.matchedDSPUserConfig?.id || liveCustomDSP != savedCustom
            } else {
                savedFilter != liveFilter
            }
        } else {
            nil
        }
        addCore(
            id: "dsp.interpolator.preset",
            subArea: loc("Interpolator"),
            label: loc("Filter"),
            saved: savedFilter,
            live: liveFilter,
            differsOverride: filterDiffers
        )

        let liveBits = outputBitsLabel(session.dsp.dspOutputBits)
        let savedBits = outputBitsLabel(profile?.dspOutputBits ?? profile?.customDSPConfig?.outputBits ?? session.dsp.dspOutputBits)
        addCore(id: "dsp.output.bits", subArea: loc("Output"), label: loc("Output Bit Depth"), saved: savedBits, live: liveBits)

        let livePEQOn = session.dsp.dspTone.on ? loc("On") : loc("Off")
        let savedPEQOn = (profile?.effectiveToneEnabled ?? session.dsp.dspTone.on) ? loc("On") : loc("Off")
        addCore(id: "dsp.peq.enabled", subArea: "PEQ", label: loc("PEQ Enabled"), saved: savedPEQOn, live: livePEQOn)

        let livePEQName = session.dsp.matchedDSPToneUserConfig?.displayLabelWithKind
            ?? (session.dsp.dspTone.on ? loc("Custom \(session.dsp.dspTone.shortBadge)") : loc("Off"))
        let savedPEQName: String = if let profile {
            if let id = profile.toneConfigID, let preset = session.peqConfig(id: id) {
                preset.displayLabelWithKind
            } else if let custom = profile.customToneCurve {
                loc("Custom \(custom.shortBadge)")
            } else {
                profile.effectiveToneEnabled ? loc("Preset") : loc("Off")
            }
        } else {
            livePEQName
        }
        let peqDiffers: Bool?
        if let profile {
            if let savedCustom = profile.customToneCurve {
                let sampleRate = session.dsp.toneSampleRate
                let normalized = sampleRate > 0 ? savedCustom.clamped(sampleRate: sampleRate) : savedCustom
                let curveMatches = profile.extendedSettings?["dsp.peq.linearPhase"] != nil
                    ? session.dsp.dspTone.matchesShape(of: normalized)
                    : (session.dsp.dspTone == normalized)
                peqDiffers = profile.toneConfigID != session.dsp.matchedDSPToneUserConfig?.id || !curveMatches
            } else {
                peqDiffers = savedPEQName != livePEQName
            }
        } else {
            peqDiffers = nil
        }
        addCore(
            id: "dsp.peq.preset",
            subArea: "PEQ",
            label: loc("PEQ Curve"),
            saved: savedPEQName,
            live: livePEQName,
            differsOverride: peqDiffers
        )

        let liveXfeed = crossfeedLabel(session.dsp.dspCrossfeed)
        let savedXfeed = crossfeedLabel(profile?.crossfeedCode ?? session.dsp.dspCrossfeed)
        addCore(id: "dsp.crossfeed.mode", subArea: loc("Crossfeed"), label: loc("Crossfeed"), saved: savedXfeed, live: liveXfeed)

        let liveLoudness = session.dsp.dspLoudnessEnabled ? loc("On") : loc("Off")
        let savedLoudness = (profile?.loudnessEnabled ?? session.dsp.dspLoudnessEnabled) ? loc("On") : loc("Off")
        addCore(id: "dsp.loudness.enabled", subArea: loc("Equal-Loudness"), label: loc("Enabled"), saved: savedLoudness, live: liveLoudness)

        return rows
    }

    private static func multiplierLabel(_ mode: DSPMultiplierMode) -> String {
        switch mode {
        case .auto: loc("Auto")
        case .times1: loc("1× (no upsampling)")
        default: "\(mode.rawValue)×"
        }
    }

    private static func outputBitsLabel(_ pick: DSPOutputPick) -> String {
        switch pick {
        case .follow: loc("Follow")
        case .bits24: "24-bit"
        case .bits32: "32-bit"
        }
    }

    private static func crossfeedLabel(_ code: Int32) -> String {
        let preset = DSPCrossfeedCode.preset(code)
        let base = DSPCrossfeedCode.presets.first(where: { $0.code == preset })?.label ?? loc("Off")
        if preset != 0, DSPCrossfeedCode.bassCentre(code) {
            return loc("\(base) + Bass centre")
        }
        return base
    }

    private static func binauralLabel(_ code: Int32) -> String {
        let preset = DSPBinauralCode.preset(code)
        let base = DSPBinauralCode.presets.first(where: { $0.code == preset })?.label ?? loc("Off")
        if preset != 0, DSPBinauralCode.earlyReflections(code) {
            return loc("HRTF \(base) · Room")
        }
        return preset != 0 ? loc("HRTF \(base)") : base
    }
}
