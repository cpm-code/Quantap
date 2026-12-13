import SwiftUI

struct DSPABOutlineBox: View {
    var session: StreamSession
    @State private var abxTrialCount = 10

    var body: some View {
        let armed = session.dspAB.abArmed
        let blind = session.dspAB.abxBlindActive
        VStack(alignment: .leading, spacing: 10) {
            hearingSwitcherRow(armed: armed, blind: blind)
            if session.dspAB.abMode == .abx {
                abxControlsRow(armed: armed)
            }
            systemSummaryRows(armed: armed)
            bGainTrimRow(armed: armed)
            if !blind {
                Text(session.dspAB.dspABCostCaption)
                    .font(.caption2)
                    .foregroundStyle(
                        session.dspAB.dspABSecondInterpolatorLive ? Color.orange : Color.secondary
                    )
                    .fixedSize(horizontal: false, vertical: true)
            }
        }
        .frame(maxWidth: .infinity, alignment: .leading)
        .accessibilityElement(children: .contain)
        .accessibilityLabel(DSPABCopy.outlineTitle)
    }

    @ViewBuilder
    private func hearingSwitcherRow(armed: Bool, blind: Bool) -> some View {
        let targets: [DSPABListenTarget] = session.dspAB.abMode == .abx && session.dspAB.abx.isRunning
            ? [.a, .b, .x]
            : [.a, .b]
        HStack(spacing: 10) {
            Picker("Listening", selection: Binding(
                get: { session.dspAB.abListen },
                set: { session.setDSPABListen($0) }
            )) {
                ForEach(targets) { target in
                    Text(target.rawValue).tag(target)
                }
            }
            .pickerStyle(.segmented)
            .labelsHidden()
            .frame(width: targets.count == 3 ? 160 : 112)
            .disabled(!armed)

            if !armed {
                Text("Arm A | B to run System B in parallel.")
                    .font(.caption2)
                    .foregroundStyle(.secondary)
            } else if blind {
                Text("Trial \(session.dspAB.abx.trials.count + 1) / \(session.dspAB.abx.totalTrials)")
                    .font(.caption.monospacedDigit().weight(.semibold))
                    .foregroundStyle(.primary)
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
            HStack(spacing: 8) {
                Button("X is A") { session.voteDSPABX(guessIsB: false) }
                    .buttonStyle(.bordered)
                    .controlSize(.small)
                Button("X is B") { session.voteDSPABX(guessIsB: true) }
                    .buttonStyle(.bordered)
                    .controlSize(.small)
                Spacer(minLength: 8)
                Button("Finish") { session.revealDSPABX() }
                    .buttonStyle(.bordered)
                    .controlSize(.small)
            }
        } else if abx.isRevealed {
            HStack(spacing: 10) {
                Text(String(format: "Score %d / %d · p = %.3f", abx.correctCount, abx.trials.count, abx.pValue))
                    .font(.caption.monospacedDigit().weight(.semibold))
                    .foregroundStyle(abx.pValue < 0.05 ? .green : .primary)
                Spacer(minLength: 8)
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
                Spacer(minLength: 0)
            }
        }
    }

    private func systemSummaryRows(armed _: Bool) -> some View {
        let xfeedName = DSPCrossfeedCode.presets.first { $0.code == session.dsp.dspCrossfeed }?.label ?? "Off"
        let liveSummary = "\(session.dspAB.dspABLiveName(.peq)) · Crossfeed \(xfeedName) · \(session.dspAB.dspABLiveName(.interpolator))"
        return VStack(alignment: .leading, spacing: 6) {
            HStack(alignment: .firstTextBaseline, spacing: 8) {
                Text("System A")
                    .font(.caption.weight(.semibold))
                    .foregroundStyle(.secondary)
                    .frame(width: 64, alignment: .leading)
                Text(liveSummary)
                    .font(.caption)
                    .foregroundStyle(.primary)
                    .lineLimit(1)
            }
            HStack(alignment: .center, spacing: 8) {
                Text("System B")
                    .font(.caption.weight(.semibold))
                    .foregroundStyle(.secondary)
                    .frame(width: 64, alignment: .leading)
                peqBMenu
                crossfeedBMenu
                filterBMenu
            }
        }
    }

    private var filterBMenu: some View {
        let label = switch session.dspAB.dspABInterpSlot {
        case .live: "Filter: Same"
        case .bypass: "Filter: Bypass"
        case .preset: "Filter: \(session.dspAB.dspABPresetName(.interpolator) ?? "Preset")"
        }
        return Menu(label) {
            Button("Same as A") { session.setDSPABBankSlot(.interpolator, .live) }
            Button("Bypass (Hold)") { session.setDSPABBankSlot(.interpolator, .bypass) }
            Divider()
            ForEach(DSPUserConfig.factory) { config in
                compareButton(bank: .interpolator, config: config, selectedID: session.dspAB.dspABInterpPresetID)
            }
            if !session.dsp.dspUserConfigs.isEmpty {
                Divider()
                ForEach(session.dsp.dspUserConfigs) { config in
                    compareButton(bank: .interpolator, config: config, selectedID: session.dspAB.dspABInterpPresetID)
                }
            }
        }
        .controlSize(.small)
        .disabled(!session.dsp.isUpsamplingEnabled)
    }

    private var peqBMenu: some View {
        let label = switch session.dspAB.dspABPEQSlot {
        case .live: "PEQ: Same"
        case .bypass: "PEQ: Bypass"
        case .preset: "PEQ: \(session.dspAB.dspABPresetName(.peq) ?? "Preset")"
        }
        return Menu(label) {
            Button("Same as A") { session.setDSPABBankSlot(.peq, .live) }
            Button("Bypass (Off)") { session.setDSPABBankSlot(.peq, .bypass) }
            Divider()
            ForEach(DSPToneUserConfig.factory) { config in
                compareButton(bank: .peq, config: config, selectedID: session.dspAB.dspABPEQPresetID)
            }
            if !session.dsp.dspToneUserConfigs.isEmpty {
                Divider()
                ForEach(session.dsp.dspToneUserConfigs) { config in
                    compareButton(bank: .peq, config: config, selectedID: session.dspAB.dspABPEQPresetID)
                }
            }
        }
        .controlSize(.small)
        .disabled(!session.dsp.isUpsamplingEnabled)
    }

    private var crossfeedBMenu: some View {
        let code = session.dspAB.abCompareCrossfeedCode
        let label = if code < 0 {
            "Xfeed: Same"
        } else {
            "Xfeed: \(DSPCrossfeedCode.presets.first { $0.code == code }?.label ?? "Off")"
        }
        return Menu(label) {
            Button("Same as A") { session.setDSPABCompareCrossfeed(-1) }
            Divider()
            ForEach(DSPCrossfeedCode.presets, id: \.code) { item in
                Button {
                    session.setDSPABCompareCrossfeed(item.code)
                } label: {
                    if code == item.code {
                        Label(item.label, systemImage: "checkmark")
                    } else {
                        Text(item.label)
                    }
                }
            }
        }
        .controlSize(.small)
        .disabled(!session.dsp.isUpsamplingEnabled)
    }

    private func bGainTrimRow(armed _: Bool) -> some View {
        let gain = session.dspAB.abCompareGainDb
        return HStack(spacing: 8) {
            Text("B Trim")
                .font(.caption.weight(.semibold))
                .foregroundStyle(.secondary)
                .frame(width: 64, alignment: .leading)
            Button("Auto") { session.autoLevelMatchDSPAB() }
                .buttonStyle(.bordered)
                .controlSize(.small)
                .disabled(!session.dsp.isUpsamplingEnabled)
            Button("−0.1") { session.setDSPABCompareGainDb(gain - 0.1) }
                .buttonStyle(.bordered)
                .controlSize(.small)
                .disabled(!session.dsp.isUpsamplingEnabled)
            Text(String(format: "%+.1f dB", gain))
                .font(.caption.monospacedDigit())
                .frame(width: 54, alignment: .center)
            Button("+0.1") { session.setDSPABCompareGainDb(gain + 0.1) }
                .buttonStyle(.bordered)
                .controlSize(.small)
                .disabled(!session.dsp.isUpsamplingEnabled)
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
            if case .block(let code, _, _) = session.dspABCompareVerdict(.dsp(config.id)),
               code == quantapDSPABBlockPresetDifferentL {
                session.dspABCompareBlockReason(.dsp(config.id))
            } else {
                nil
            }
        } else {
            nil
        }
        Button {
            session.setDSPABBankPreset(bank, config.id)
        } label: {
            if let blocked {
                Text("\(config.name) — \(blocked)")
            } else if selectedID == config.id {
                Label(config.name, systemImage: "checkmark")
            } else {
                Text(config.name)
            }
        }
        .disabled(blocked != nil)
    }
}
