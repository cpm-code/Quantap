import AppKit
import SwiftUI

extension DSPSetupView {
    func interpolatorControls(live: DSPSetupLive) -> some View {
        VStack(alignment: .leading, spacing: 14) {
            controlGroup("Oversampling") {
                controlGrid {
                    oversamplingLPicker
                    pickerColumn(title: "Filter length (taps)") {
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
                        pickerColumn(title: "Timing (kernel)", caption: session.dsp.dspPhase.hearingCaption) {
                            Picker("", selection: .mainActor(
                                get: { session.dsp.dspPhase },
                                set: { session.dsp.setDSPPhase($0) }
                            )) {
                                ForEach(DSPPhaseMenuSection.allCases, id: \.self) { section in
                                    Section(section.hearingLabel) {
                                        ForEach(DSPPhase.cases(in: section), id: \.self) { phase in
                                            Text(phase.hearingPickerLabel).tag(phase)
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }

            if live.showFilter {
                controlGroup("Cutoff (passband)") {
                    controlGrid {
                        if live.passband {
                            pickerColumn(title: "How high it goes (passband)") {
                                Picker("", selection: .mainActor(
                                    get: { session.dsp.dspPassband },
                                    set: { session.dsp.setDSPPassband($0) }
                                )) {
                                    ForEach(DSPPassband.allCases, id: \.self) { band in
                                        Text(band.hearingPickerLabel).tag(band)
                                    }
                                }
                            }
                            .infoHover(session.dsp.dspPassband.whatItIs, title: "Passband")
                            controlColumn(title: "Leftover copies (imaging)") {
                                Toggle(isOn: .mainActor(
                                    get: { session.dsp.dspAllowImaging },
                                    set: { session.dsp.setDSPAllowImaging($0) }
                                )) {
                                    Text("Allow")
                                }
                                .toggleStyle(.checkbox)
                                .controlSize(.regular)
                                .infoHover("Lets a little of the first image through so the filter can be less steep.", title: "Imaging")
                            }
                        }
                        if live.prototype {
                            pickerColumn(title: "Window (prototype)") {
                                Picker("", selection: .mainActor(
                                    get: { session.dsp.dspPrototype },
                                    set: { session.dsp.setDSPPrototype($0) }
                                )) {
                                    ForEach(DSPPrototype.allCases, id: \.self) { proto in
                                        Text(proto.hearingPickerLabel).tag(proto)
                                    }
                                }
                            }
                            .infoHover(session.dsp.dspPrototype.whatItIs, title: "Window")
                        }
                    }
                }
            }

            if live.split || live.showStructure {
                controlGroup(live.split ? "Two paths (hybrid)" : "How it’s built (structure)") {
                    controlGrid {
                        if live.split {
                            pickerColumn(title: "Split (hybrid)") {
                                Picker("", selection: .mainActor(
                                    get: { session.dsp.dspHybridSplit },
                                    set: { session.dsp.setDSPHybridSplit($0) }
                                )) {
                                    ForEach(DSPHybridSplit.allCases, id: \.self) { split in
                                        Text(split.hearingPickerLabel).tag(split)
                                    }
                                }
                            }
                            .infoHover(session.dsp.dspHybridSplit.whatItIs, title: "Split")
                        }
                        if live.showStructure {
                            pickerColumn(title: live.split ? "How it’s built (structure)" : "Engine (structure)") {
                                Picker("", selection: .mainActor(
                                    get: { session.dsp.dspConvolve },
                                    set: { session.dsp.setDSPConvolve($0) }
                                )) {
                                    ForEach(live.convolves, id: \.self) { conv in
                                        Text(conv.hearingPickerLabel).tag(conv)
                                    }
                                }
                            }
                            .infoHover("How the interpolator is built. Choices follow Timing.", title: "Structure")
                        }
                    }
                }
            }

            if live.phaseMath {
                controlGroup("In-between (phase math)") {
                    controlGrid {
                        pickerColumn(title: "Phase math") {
                            Picker("", selection: .mainActor(
                                get: { session.dsp.dspPhaseMath },
                                set: { session.dsp.setDSPPhaseMath($0) }
                            )) {
                                ForEach(DSPPhaseMath.allCases, id: \.self) { math in
                                    Text(math.hearingPickerLabel).tag(math)
                                }
                            }
                        }
                        .infoHover(session.dsp.dspPhaseMath.whatItIs, title: "Phase math")
                    }
                }
            }
        }
    }

    var outputControls: some View {
        controlGrid(columns: 2) {
            let choices = session.dspOutPickerChoices
            controlColumn(title: DSPOutputDepth.cardLabel, titleMinHeight: 0) {
                if choices.isEmpty {
                    Text("16-bit sink — DSP off")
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
            pickerColumn(title: "True-peak ceiling", titleMinHeight: 0) {
                Picker("", selection: .mainActor(
                    get: { session.dsp.dspLimitCeiling },
                    set: { session.setDSPLimitCeiling($0) }
                )) {
                    ForEach(DSPLimitCeiling.allCases) { ceiling in
                        Text(ceiling.pickerLabel).tag(ceiling)
                    }
                }
            }
            .infoHover(session.dsp.dspLimitCeiling.whatItIs, title: "True-peak ceiling")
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
            Text(session.dsp.matchedDSPUserConfig?.name ?? "Presets")
        }
        .buttonStyle(.bordered)
        .infoHover("MQT is the default. Shipped snapshots plus your saves. A name is a knob snapshot, not a quality ranking.", title: "Presets")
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
