import AppKit
import SwiftUI

enum DSPISPHeadroomChrome {
    struct Notice: Equatable, Sendable {
        var text: String
        var isWarning: Bool
    }

    static func notice(enabled: Bool, outputBits: Int, usesHTTPOut: Bool) -> Notice? {
        guard enabled else { return nil }
        if outputBits <= 16 {
            if usesHTTPOut {
                return Notice(
                    text: loc("16-bit renderer output: −3 dB costs 0.5 bit SNR and is not volume-compensated."),
                    isWarning: true
                )
            }
            return Notice(
                text: loc("16-bit output: −3 dB costs 0.5 bit SNR. Use 24-bit or 32-bit output for lossless headroom."),
                isWarning: true
            )
        }
        if usesHTTPOut {
            return Notice(
                text: loc("Renderer path: output is 3 dB quieter (no local DAC reboost)."),
                isWarning: false
            )
        }
        return nil
    }
}

extension DSPSetupView {
    func interpolatorControls(live: DSPSetupLive) -> some View {
        VStack(alignment: .leading, spacing: 14) {
            oversamplingControlGroup(live: live)
            if live.showFilter {
                filterCutoffControlGroup(live: live)
            }
            if live.split || live.showStructure {
                structureControlGroup(live: live)
            }
            if live.phaseMath {
                phaseMathControlGroup
            }
        }
    }

    private func oversamplingControlGroup(live: DSPSetupLive) -> some View {
        controlGroup(loc("Oversampling")) {
            controlGrid {
                oversamplingLPicker
                pickerColumn(title: loc("Filter length (taps)")) {
                    Picker("", selection: .mainActor(
                        get: { session.dsp.upsampleFilterLength },
                        set: { session.dsp.setUpsampleFilterLength($0) }
                    )) {
                        ForEach(DSPSincKernel.TapLength.allowed, id: \.self) { length in
                            Text(DSPSincKernel.TapLength.pickerLabel(length)).tag(length)
                        }
                    }
                }
                if live.kernel {
                    pickerColumn(title: loc("Timing (kernel)"), caption: session.dsp.dspPhase.explainerCaption) {
                        Picker("", selection: .mainActor(
                            get: { session.dsp.dspPhase },
                            set: { session.dsp.setDSPPhase($0) }
                        )) {
                            ForEach(DSPPhaseMenuSection.allCases, id: \.self) { section in
                                Section(section.hearingLabel) {
                                    ForEach(DSPPhase.cases(in: section), id: \.self) { phase in
                                        Text(phase.explainerPickerLabel).tag(phase)
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    private func filterCutoffControlGroup(live: DSPSetupLive) -> some View {
        controlGroup(loc("Cutoff (passband)")) {
            controlGrid {
                if live.passband {
                    enumPickerColumn(
                        title: loc("How high it goes (passband)"),
                        cases: DSPPassband.allCases,
                        get: { session.dsp.dspPassband },
                        set: { session.dsp.setDSPPassband($0) },
                        label: \.explainerPickerLabel
                    )
                    .infoHover(session.dsp.dspPassband.whatItIs, title: loc("Passband"))
                    controlColumn(title: loc("Leftover copies (imaging)")) {
                        Toggle(isOn: .mainActor(
                            get: { session.dsp.dspAllowImaging },
                            set: { session.dsp.setDSPAllowImaging($0) }
                        )) {
                            Text("Allow")
                        }
                        .toggleStyle(.checkbox)
                        .controlSize(.regular)
                        .infoHover(
                            loc("Lets a little of the first image through so the filter can be less steep."),
                            title: loc("Imaging")
                        )
                    }
                }
                if live.prototype {
                    enumPickerColumn(
                        title: loc("Window (prototype)"),
                        cases: DSPPrototype.allCases,
                        get: { session.dsp.dspPrototype },
                        set: { session.dsp.setDSPPrototype($0) },
                        label: \.explainerPickerLabel
                    )
                    .infoHover(session.dsp.dspPrototype.whatItIs, title: loc("Window"))
                }
            }
        }
    }

    private func structureControlGroup(live: DSPSetupLive) -> some View {
        controlGroup(live.split ? loc("Two paths (hybrid)") : loc("How it’s built (structure)")) {
            controlGrid {
                if live.split {
                    enumPickerColumn(
                        title: loc("Split (hybrid)"),
                        cases: DSPHybridSplit.allCases,
                        get: { session.dsp.dspHybridSplit },
                        set: { session.dsp.setDSPHybridSplit($0) },
                        label: \.explainerPickerLabel
                    )
                    .infoHover(session.dsp.dspHybridSplit.whatItIs, title: loc("Split"))
                }
                if live.showStructure {
                    enumPickerColumn(
                        title: live.split ? loc("How it’s built (structure)") : loc("Engine (structure)"),
                        cases: live.convolves,
                        get: { session.dsp.dspConvolve },
                        set: { session.dsp.setDSPConvolve($0) },
                        label: \.explainerPickerLabel
                    )
                    .infoHover(loc("How the interpolator is built. Choices follow Timing."), title: loc("Structure"))
                }
            }
        }
    }

    private var phaseMathControlGroup: some View {
        controlGroup(loc("In-between (phase math)")) {
            controlGrid {
                enumPickerColumn(
                    title: loc("Phase math"),
                    cases: DSPPhaseMath.allCases,
                    get: { session.dsp.dspPhaseMath },
                    set: { session.dsp.setDSPPhaseMath($0) },
                    label: \.explainerPickerLabel
                )
                .infoHover(session.dsp.dspPhaseMath.whatItIs, title: loc("Phase math"))
            }
        }
    }

    var outputControls: some View {
        controlGrid(columns: 3) {
            let choices = session.dspOutPickerChoices
            controlColumn(title: DSPOutputDepth.cardLabel, titleMinHeight: 0) {
                if choices.isEmpty {
                    Text(DSPOutputDepth.sinkOffCopy(showsDAC: session.showsDAC))
                        .font(.caption)
                        .foregroundStyle(.secondary)
                } else {
                    DSPOutputBitsSegments(session: session, choices: choices, regular: true)
                }
            }
            .disabled(choices.isEmpty)
            .infoHover(
                DSPOutputDepth.pickerHelp(
                    choicesEmpty: choices.isEmpty,
                    allows32: session.allowedDSPOutputBits.contains(32)
                ),
                title: DSPOutputDepth.cardLabel
            )
            enumPickerColumn(
                title: loc("True-peak ceiling"),
                titleMinHeight: 0,
                cases: DSPLimitCeiling.allCases,
                get: { session.dsp.dspLimitCeiling },
                set: { session.setDSPLimitCeiling($0) },
                label: \.pickerLabel
            )
            .infoHover(session.dsp.dspLimitCeiling.whatItIs, title: loc("True-peak ceiling"))
            controlColumn(title: loc("ISP headroom"), titleMinHeight: 0) {
                Toggle(isOn: .mainActor(
                    get: { session.dsp.dspISPHeadroom },
                    set: { session.setDSPISPHeadroom($0) }
                )) {
                    Text(loc("−3 dB trim"))
                }
                .toggleStyle(.checkbox)
                .controlSize(.regular)
                if let notice = DSPISPHeadroomChrome.notice(
                    enabled: session.dsp.dspISPHeadroom,
                    outputBits: session.liveDSPOutputBits,
                    usesHTTPOut: session.usesHTTPOut
                ) {
                    Label(notice.text, systemImage: notice.isWarning ? "exclamationmark.triangle.fill" : "info.circle")
                        .font(.caption2)
                        .foregroundStyle(notice.isWarning ? .orange : .secondary)
                        .fixedSize(horizontal: false, vertical: true)
                }
            }
            .infoHover(
                loc("Applies a −3 dB pre-upsample trim so +1.5 to +3.0 dBTP inter-sample peaks pass untouched by the true-peak limiter."),
                title: loc("ISP headroom")
            )
        }
    }

    var presetsMenu: some View {
        Menu {
            QuantapPresetMenuItems(
                factory: DSPUserConfig.factory,
                user: session.dsp.dspUserConfigs,
                matchedID: session.dsp.matchedDSPUserConfig?.id,
                onSelect: { config in
                    Task { @MainActor in session.dsp.applyDSPUserConfig(config) }
                },
                onSave: {
                    if let matched = session.dsp.matchedDSPUserConfig,
                       !DSPUserConfig.isFactoryName(matched.name) {
                        dspConfigName = matched.name
                    } else {
                        dspConfigName = ""
                    }
                    showSaveDSPConfig = true
                },
                onDelete: { session.deleteDSPUserConfig($0) },
                extraItems: { EmptyView() }
            )
        } label: {
            Text(session.dsp.matchedDSPUserConfig?.name ?? loc("Presets"))
        }
        .buttonStyle(.bordered)
        .disabled(BitExactChrome.locksInteractiveSettings(session.diagnostics.bitExactDiagnosticActive))
        .infoHover(loc("MQT is the default. Built-in and custom presets."), title: loc("Presets"))
    }

    func controlGroup(
        _ title: String,
        @ViewBuilder content: () -> some View
    ) -> some View {
        DashboardControlGroup(title: title, content: content)
    }

    func controlGridColumns(count: Int) -> [GridItem] {
        Array(repeating: GridItem(.flexible(minimum: 128), spacing: 12, alignment: .top), count: count)
    }

    func controlGrid(columns: Int = 3, @ViewBuilder content: () -> some View) -> some View {
        LazyVGrid(columns: controlGridColumns(count: columns), alignment: .leading, spacing: 10) {
            content()
        }
    }

    /// Title slot is a fixed height, bottom-aligned, so every menu starts on one line.
    func controlColumn(
        title: String,
        caption: String? = nil,
        titleMinHeight: CGFloat = 28,
        @ViewBuilder content: () -> some View
    ) -> some View {
        VStack(alignment: .leading, spacing: 4) {
            Text(title)
                .font(.caption)
                .foregroundStyle(.secondary)
                .lineLimit(2)
                .minimumScaleFactor(0.85)
                .frame(maxWidth: .infinity, minHeight: titleMinHeight, alignment: .bottomLeading)
            content()
                .frame(maxWidth: .infinity, minHeight: 22, alignment: .leading)
            if let caption {
                Text(caption)
                    .font(.caption2)
                    .foregroundStyle(.secondary)
                    .fixedSize(horizontal: false, vertical: true)
            }
        }
        .frame(maxWidth: .infinity, alignment: .topLeading)
    }

    func enumPickerColumn<Option: Hashable & Sendable>(
        title: String,
        caption: String? = nil,
        titleMinHeight: CGFloat = 28,
        cases: [Option],
        get: @escaping @MainActor () -> Option,
        set: @escaping @MainActor (Option) -> Void,
        label: @escaping (Option) -> String
    ) -> some View {
        pickerColumn(title: title, caption: caption, titleMinHeight: titleMinHeight) {
            Picker("", selection: .mainActor(get: get, set: set)) {
                ForEach(cases, id: \.self) { option in
                    Text(label(option)).tag(option)
                }
            }
        }
    }

    func pickerColumn(
        title: String,
        caption: String? = nil,
        titleMinHeight: CGFloat = 28,
        @ViewBuilder content: () -> some View
    ) -> some View {
        controlColumn(title: title, caption: caption, titleMinHeight: titleMinHeight) {
            content()
                .pickerStyle(.menu)
                .labelsHidden()
                .controlSize(.regular)
        }
    }
}
