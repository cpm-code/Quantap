import AppKit
import SwiftUI

struct DSPABOutlineBox: View {
    var session: StreamSession
    @State private var abxTrialCount = 10
    @State private var confirmEarlyFinish = false
    @State private var copiedReport = false
    @State private var copyFeedbackToken: Int = 0

    var body: some View {
        let armed = session.dspAB.abArmed
        let blind = session.dspAB.abxBlindActive
        VStack(alignment: .leading, spacing: 10) {
            Grid(alignment: .leading, horizontalSpacing: 8, verticalSpacing: 8) {
                GridRow {
                    rowLabel("Listen")
                    hearingSwitcherControls(armed: armed, blind: blind)
                        .gridCellColumns(3)
                }
                if session.dspAB.abMode == .abx {
                    GridRow {
                        rowLabel("ABX")
                        abxControlsRow(armed: armed)
                            .gridCellColumns(3)
                    }
                }
                systemSummaryRows
                GridRow {
                    rowLabel("B Trim")
                    bGainTrimControls()
                        .gridCellColumns(3)
                }
            }
            if !blind {
                Text(session.dspAB.dspABCostCaption)
                    .font(.caption2)
                    .foregroundStyle(
                        session.dspAB.dspABSecondInterpolatorLive ? Color.orange : Color.secondary
                    )
                    .fixedSize(horizontal: false, vertical: true)
                if !session.dspAB.dspABStatusNote.isEmpty {
                    Text(session.dspAB.dspABStatusNote)
                        .font(.caption2)
                        .foregroundStyle(.secondary)
                        .fixedSize(horizontal: false, vertical: true)
                }
            }
        }
        .frame(maxWidth: .infinity, alignment: .leading)
        .accessibilityElement(children: .contain)
        .accessibilityLabel(DSPABCopy.outlineTitle)
        .alert("Finish Blind Test Early?", isPresented: $confirmEarlyFinish) {
            Button("Keep Listening", role: .cancel) {}
            Button("Reveal Score", role: .destructive) {
                session.revealDSPABX()
            }
        } message: {
            Text("Only \(session.dspAB.abx.trials.count) of \(session.dspAB.abx.totalTrials) trials are complete.")
        }
    }

    private func rowLabel(_ title: String) -> some View {
        Text(title)
            .font(.caption.weight(.semibold))
            .foregroundStyle(.secondary)
            .frame(width: 64, alignment: .leading)
    }

    @ViewBuilder
    private func hearingSwitcherControls(armed: Bool, blind: Bool) -> some View {
        let targets: [DSPABListenTarget] = session.dspAB.abMode == .abx && session.dspAB.abx.isRunning
            ? [.a, .b, .x]
            : [.a, .b]
        let typing = TextEntryFocus.shared.isTyping
        HStack(spacing: 10) {
            Picker("Listen", selection: Binding(
                get: { session.dspAB.abListen },
                set: { session.setDSPABListen($0) }
            )) {
                ForEach(targets) { target in
                    Text(target.rawValue).tag(target)
                }
            }
            .pickerStyle(.segmented)
            .labelsHidden()
            .fixedSize()
            .disabled(!armed)
            .infoHover(
                loc("Switch live listening between A, B, or X (during blind ABX). Keys: A, B, X."),
                title: loc("Listen")
            )
            .background {
                Group {
                    Button("") { session.setDSPABListen(.a) }
                        .keyboardShortcut(BareKeyEquivalent.shortcut("a", enabled: armed, typing: typing))
                    Button("") { session.setDSPABListen(.b) }
                        .keyboardShortcut(BareKeyEquivalent.shortcut("b", enabled: armed, typing: typing))
                    Button("") { session.setDSPABListen(.x) }
                        .keyboardShortcut(BareKeyEquivalent.shortcut("x", enabled: armed && blind, typing: typing))
                }
                .opacity(0)
                .frame(width: 0, height: 0)
                .accessibilityHidden(true)
            }

            if !armed {
                Text("Arm A|B to run System B in parallel.")
                    .font(.caption2)
                    .foregroundStyle(.secondary)
            } else if blind {
                Text("Trial \(session.dspAB.abx.trials.count + 1) / \(session.dspAB.abx.totalTrials)")
                    .font(.caption.monospacedDigit().weight(.semibold))
                    .foregroundStyle(.primary)
                ProgressView(
                    value: Double(session.dspAB.abx.trials.count),
                    total: Double(max(session.dspAB.abx.totalTrials, 1))
                )
                .progressViewStyle(.linear)
                .frame(width: 72)
            } else if session.dspAB.dspABSecondInterpolatorLive, !session.dspAB.dspABCompareReady {
                Text("Priming B…")
                    .font(.caption2)
                    .foregroundStyle(Color.orange)
            } else {
                Text(session.dspAB.abEffectiveListenIsB ? "Hearing B (aligned)" : "Hearing A (aligned)")
                    .font(.caption2.weight(.semibold))
                    .foregroundStyle(session.dspAB.abEffectiveListenIsB ? Color.orange : .secondary)
            }
            Spacer(minLength: 0)
        }
    }

    @ViewBuilder
    private func abxControlsRow(armed: Bool) -> some View {
        let abx = session.dspAB.abx
        if abx.isRunning {
            let typing = TextEntryFocus.shared.isTyping
            HStack(spacing: 8) {
                Button("X is A (1)") { session.voteDSPABX(guessIsB: false) }
                    .buttonStyle(.bordered)
                    .controlSize(.small)
                    .keyboardShortcut(BareKeyEquivalent.shortcut("1", typing: typing))
                Button("X is B (2)") { session.voteDSPABX(guessIsB: true) }
                    .buttonStyle(.bordered)
                    .controlSize(.small)
                    .keyboardShortcut(BareKeyEquivalent.shortcut("2", typing: typing))
                Spacer(minLength: 8)
                Button("Finish") {
                    if abx.trials.count < abx.totalTrials {
                        confirmEarlyFinish = true
                    } else {
                        session.revealDSPABX()
                    }
                }
                .buttonStyle(.borderless)
                .foregroundStyle(.secondary)
                .controlSize(.small)
            }
        } else if abx.isRevealed {
            HStack(spacing: 10) {
                Text("Score \(abx.correctCount) / \(abx.trials.count) · \(abx.formattedShortPValue)")
                    .font(.caption.monospacedDigit().weight(.semibold))
                    .foregroundStyle(abx.pValue < 0.05 ? .green : .primary)
                Spacer(minLength: 8)
                Button {
                    let report = abx.reportText(
                        systemA: systemASummary,
                        systemB: systemBSummary,
                        bTrimDb: session.dspAB.abCompareGainDb
                    )
                    NSPasteboard.general.clearContents()
                    NSPasteboard.general.setString(report, forType: .string)
                    copyFeedbackToken &+= 1
                    let token = copyFeedbackToken
                    copiedReport = true
                    Task { @MainActor in
                        try? await Task.sleep(for: .milliseconds(1_500))
                        if copyFeedbackToken == token {
                            copiedReport = false
                        }
                    }
                } label: {
                    if copiedReport {
                        Label("Copied", systemImage: "checkmark")
                    } else {
                        Text("Copy Report")
                    }
                }
                .buttonStyle(.bordered)
                .controlSize(.small)
                Button("New Run") { session.startDSPABX(trials: abxTrialCount) }
                    .buttonStyle(.borderedProminent)
                    .controlSize(.small)
                    .disabled(!armed)
            }
        } else {
            HStack(spacing: 8) {
                Picker("Trials", selection: $abxTrialCount) {
                    Text("10 trials").tag(10)
                    Text("16 trials").tag(16)
                    Text("20 trials").tag(20)
                }
                .labelsHidden()
                .controlSize(.small)
                .frame(width: 96)
                Button("Start Blind Test") { session.startDSPABX(trials: abxTrialCount) }
                    .buttonStyle(.borderedProminent)
                    .controlSize(.small)
                    .disabled(!armed)
                    .infoHover(loc("Runs a blind ABX session comparing System A and System B."), title: "ABX")
                Spacer(minLength: 0)
            }
        }
    }

    private var currentCrossfeedLabel: String {
        let presetCode = DSPCrossfeedCode.preset(session.dsp.dspCrossfeed)
        let baseLabel = DSPCrossfeedCode.presets.first { $0.code == presetCode }?.label ?? "Off"
        return presetCode != 0 && DSPCrossfeedCode.bassCentre(session.dsp.dspCrossfeed)
            ? "\(baseLabel) + Bass"
            : baseLabel
    }

    private func bankMenuLabel(_ bank: DSPABBank, prefix: String) -> String {
        switch session.dspAB.dspABSlot(bank) {
        case .live: "\(prefix): Same"
        case .bypass: "\(prefix): Bypass"
        case .preset: "\(prefix): \(session.dspAB.dspABPresetName(bank) ?? "Preset")"
        }
    }

    private var compareCrossfeedLabel: String {
        let code = session.dspAB.abCompareCrossfeedCode
        if code < 0 {
            return "Xfeed: Same"
        }
        return "Xfeed: \(DSPCrossfeedCode.presets.first { $0.code == code }?.label ?? "Off")"
    }

    private var systemASummary: String {
        "PEQ: \(session.dspAB.dspABLiveName(.peq)), Xfeed: \(currentCrossfeedLabel), Filter: \(session.dspAB.dspABLiveName(.interpolator))"
    }

    private var systemBSummary: String {
        "\(bankMenuLabel(.peq, prefix: "PEQ")), \(compareCrossfeedLabel), \(bankMenuLabel(.interpolator, prefix: "Filter"))"
    }

    @ViewBuilder
    private var systemSummaryRows: some View {
        GridRow {
            rowLabel("System A")
            systemACell(prefix: "PEQ", value: session.dspAB.dspABLiveName(.peq))
            systemACell(prefix: "Xfeed", value: currentCrossfeedLabel)
            systemACell(prefix: "Filter", value: session.dspAB.dspABLiveName(.interpolator))
        }
        GridRow {
            rowLabel("System B")
            peqBMenu
            crossfeedBMenu
            filterBMenu
        }
    }

    private func systemACell(prefix: String, value: String) -> some View {
        HStack(spacing: 4) {
            Text("\(prefix):")
                .foregroundStyle(.secondary)
            Text(value)
                .foregroundStyle(.primary)
                .lineLimit(1)
                .truncationMode(.tail)
        }
        .font(.caption)
        .padding(.horizontal, 8)
        .padding(.vertical, 3)
        .frame(maxWidth: .infinity, alignment: .leading)
        .background(
            RoundedRectangle(cornerRadius: 5, style: .continuous)
                .fill(Color.primary.opacity(0.05))
        )
    }

    private var filterBMenu: some View {
        abBankMenu(
            bank: .interpolator,
            prefix: "Filter",
            bypassTitle: "Bypass (Hold)",
            slot: session.dspAB.dspABInterpSlot,
            factory: DSPUserConfig.factory.filter { $0.upsampleMultiplierMode != .times1 },
            user: session.dsp.dspUserConfigs,
            selectedID: session.dspAB.dspABInterpPresetID
        )
    }

    private var peqBMenu: some View {
        abBankMenu(
            bank: .peq,
            prefix: "PEQ",
            bypassTitle: "Bypass (Off)",
            slot: session.dspAB.dspABPEQSlot,
            factory: DSPToneUserConfig.factory,
            user: session.dsp.dspToneUserConfigs,
            selectedID: session.dspAB.dspABPEQPresetID
        )
    }

    private func abBankMenu<P: QuantapNamedPreset>(
        bank: DSPABBank,
        prefix: String,
        bypassTitle: String,
        slot: DSPABSlot,
        factory: [P],
        user: [P],
        selectedID: UUID?
    ) -> some View {
        let selectedMenuLabel = selectedID.flatMap { id in
            (factory + user).first { $0.id == id }?.menuDisplayLabel
        }
        let label = switch slot {
        case .live: loc("\(prefix): Same")
        case .bypass: loc("\(prefix): Bypass")
        case .preset: "\(prefix): \(selectedMenuLabel ?? session.dspAB.dspABPresetName(bank) ?? loc("Preset"))"
        }
        return Menu(label) {
            CheckmarkMenuButton(title: loc("Same as A"), selected: slot == .live) {
                session.setDSPABBankSlot(bank, .live)
            }
            CheckmarkMenuButton(title: bypassTitle, selected: slot == .bypass) {
                session.setDSPABBankSlot(bank, .bypass)
            }
            Divider()
            ForEach(factory) { config in
                compareButton(bank: bank, config: config, selectedID: selectedID)
            }
            if !user.isEmpty {
                Divider()
                ForEach(user) { config in
                    compareButton(bank: bank, config: config, selectedID: selectedID)
                }
            }
        }
        .controlSize(.small)
        .frame(maxWidth: .infinity, alignment: .leading)
        .infoHover(
            loc("Choose System B's \(prefix) setting (Same as A, Bypass, or a saved preset)."),
            title: loc("System B \(prefix)")
        )
    }

    private var crossfeedBMenu: some View {
        let code = session.dspAB.abCompareCrossfeedCode
        let label = if code < 0 {
            loc("Xfeed: Same")
        } else {
            loc("Xfeed: \(DSPCrossfeedCode.presets.first { $0.code == code }?.label ?? loc("Off"))")
        }
        return Menu(label) {
            CheckmarkMenuButton(title: loc("Same as A"), selected: code < 0) {
                session.setDSPABCompareCrossfeed(-1)
            }
            Divider()
            ForEach(DSPCrossfeedCode.presets, id: \.code) { item in
                CheckmarkMenuButton(title: item.label, selected: code == item.code) {
                    session.setDSPABCompareCrossfeed(item.code)
                }
            }
        }
        .controlSize(.small)
        .frame(maxWidth: .infinity, alignment: .leading)
        .infoHover(
            loc("Choose System B's Crossfeed setting (Same as A or an independent preset)."),
            title: loc("System B Crossfeed")
        )
    }

    private func bGainTrimControls() -> some View {
        let gain = session.dspAB.abCompareGainDb
        return HStack(spacing: 6) {
            Button("Auto") { session.autoLevelMatchDSPAB() }
                .buttonStyle(.bordered)
                .controlSize(.small)
                .infoHover(loc("Matches System B loudness to System A."), title: loc("Auto B Trim"))
            Button("−1.0") { session.setDSPABCompareGainDb(gain - 1.0) }
                .buttonStyle(.bordered)
                .controlSize(.small)
                .infoHover(loc("Lower System B level by 1.0 dB."), title: loc("B Trim −1.0 dB"))
            Button("−0.1") { session.setDSPABCompareGainDb(gain - 0.1) }
                .buttonStyle(.bordered)
                .controlSize(.small)
                .infoHover(loc("Lower System B level by 0.1 dB."), title: loc("B Trim −0.1 dB"))
            Text(String(format: "%+.1f dB", gain))
                .font(.caption.monospacedDigit())
                .frame(width: 54, alignment: .center)
            Button("+0.1") { session.setDSPABCompareGainDb(gain + 0.1) }
                .buttonStyle(.bordered)
                .controlSize(.small)
                .infoHover(loc("Raise System B level by 0.1 dB."), title: loc("B Trim +0.1 dB"))
            Button("+1.0") { session.setDSPABCompareGainDb(gain + 1.0) }
                .buttonStyle(.bordered)
                .controlSize(.small)
                .infoHover(loc("Raise System B level by 1.0 dB."), title: loc("B Trim +1.0 dB"))
            if abs(gain) >= 0.05 {
                Button("Reset") { session.setDSPABCompareGainDb(0.0) }
                    .buttonStyle(.borderless)
                    .controlSize(.small)
            }
            Spacer(minLength: 0)
        }
    }

    @ViewBuilder
    private func compareButton<P: QuantapNamedPreset>(
        bank: DSPABBank,
        config: P,
        selectedID: UUID?
    ) -> some View {
        let blocked: String? = if bank == .interpolator {
            {
                let verdict = session.dspABCompareVerdict(.dsp(config.id))
                if case .block(let code, _, _) = verdict, code == quantapDSPABBlockPresetDifferentL {
                    return verdict.message
                }
                return nil
            }()
        } else {
            nil
        }
        CheckmarkMenuButton(
            title: config.menuDisplayLabel,
            selected: selectedID == config.id,
            disabledReason: blocked
        ) {
            session.setDSPABBankPreset(bank, config.id)
        }
    }
}

struct CheckmarkMenuButton: View {
    let title: String
    let selected: Bool
    var disabledReason: String?
    let action: () -> Void

    var body: some View {
        Button(action: action) {
            if let disabledReason {
                Text("\(title) — \(disabledReason)")
            } else if selected {
                Label(title, systemImage: "checkmark")
            } else {
                Text(title)
            }
        }
        .disabled(disabledReason != nil)
    }
}

struct QuantapPresetMenuItems<P: QuantapNamedPreset, Extra: View>: View {
    let factory: [P]
    let user: [P]
    let matchedID: UUID?
    let onSelect: (P) -> Void
    let onSave: () -> Void
    let onDelete: (P) -> Void
    @ViewBuilder let extraItems: () -> Extra

    var body: some View {
        ForEach(factory) { config in
            row(config)
        }
        if !user.isEmpty {
            Divider()
            ForEach(user) { config in
                row(config)
            }
        }
        extraItems()
        Divider()
        Button("Save current as…", action: onSave)
        if !user.isEmpty {
            Menu("Delete") {
                ForEach(user) { config in
                    Button("Delete “\(config.menuDisplayLabel)”", role: .destructive) {
                        onDelete(config)
                    }
                }
            }
        }
    }

    private func row(_ config: P) -> some View {
        CheckmarkMenuButton(title: config.menuDisplayLabel, selected: matchedID == config.id) {
            onSelect(config)
        }
    }
}
