import SwiftUI

struct DSPABOutlineBox: View {
    var session: StreamSession

    var body: some View {
        VStack(alignment: .leading, spacing: 8) {
            DSPABSlotRadioRow(
                title: "Interpolator",
                selection: Binding(
                    get: { session.dspAB.dspABInterpSlot },
                    set: { slot in DashboardLayout.snap { session.setDSPABBankSlot(.interpolator, slot) } }
                ),
                titleForSlot: { session.dspAB.dspABRadioTitle(.interpolator, $0) },
                help: session.dspAB.dspABInterpHelp,
                value: session.dspAB.dspABHearingLabel(.interpolator),
                radiosEnabled: session.dspAB.dspABRadiosEnabled,
                menu: { interpPresetMenu }
            )
            DSPABSlotRadioRow(
                title: "PEQ",
                selection: Binding(
                    get: { session.dspAB.dspABPEQSlot },
                    set: { slot in DashboardLayout.snap { session.setDSPABBankSlot(.peq, slot) } }
                ),
                titleForSlot: { session.dspAB.dspABRadioTitle(.peq, $0) },
                help: session.dspAB.dspToneABHelp,
                value: session.dspAB.dspABHearingLabel(.peq),
                radiosEnabled: session.dspAB.dspABRadiosEnabled,
                menu: { peqPresetMenu }
            )
            Text(session.dspAB.dspABCostCaption)
                .font(.caption2)
                .foregroundStyle(
                    session.dspAB.dspABSecondInterpolatorLive ? Color.orange : Color.secondary
                )
                .fixedSize(horizontal: false, vertical: true)
        }
        .frame(maxWidth: .infinity, alignment: .leading)
        .accessibilityElement(children: .contain)
        .accessibilityLabel(DSPABCopy.outlineTitle)
    }

    private var interpPresetMenu: some View {
        presetMenu(
            bank: .interpolator,
            factory: DSPUserConfig.factory,
            userConfigs: session.dsp.dspUserConfigs,
            selectedID: session.dspAB.dspABInterpPresetID,
            presetName: session.dspAB.dspABPresetName(.interpolator),
            slot: session.dspAB.dspABInterpSlot,
            help: session.dspAB.dspABInterpHelp
        )
    }

    private var peqPresetMenu: some View {
        presetMenu(
            bank: .peq,
            factory: DSPToneUserConfig.factory,
            userConfigs: session.dsp.dspToneUserConfigs,
            selectedID: session.dspAB.dspABPEQPresetID,
            presetName: session.dspAB.dspABPresetName(.peq),
            slot: session.dspAB.dspABPEQSlot,
            help: session.dspAB.dspToneABHelp
        )
    }

    private func presetMenu<P: QuantapNamedPreset>(
        bank: DSPABBank,
        factory: [P],
        userConfigs: [P],
        selectedID: UUID?,
        presetName: String?,
        slot: DSPABSlot,
        help: String
    ) -> some View {
        Menu {
            ForEach(factory) { config in
                compareButton(bank: bank, config: config, selectedID: selectedID)
            }
            if !userConfigs.isEmpty {
                Divider()
                ForEach(userConfigs) { config in
                    compareButton(bank: bank, config: config, selectedID: selectedID)
                }
            }
        } label: {
            Text(presetName ?? DSPABCopy.presetLabel)
        }
        .disabled(!session.dsp.isUpsamplingEnabled)
        .tint(slot == .preset ? .orange : .accentColor)
        .infoHover(help, title: DSPABCopy.presetLabel)
    }

    @ViewBuilder
    private func compareButton<P: QuantapNamedPreset>(
        bank: DSPABBank,
        config: P,
        selectedID: UUID?
    ) -> some View {
        let target: DSPABCompareTarget = bank == .interpolator ? .dsp(config.id) : .peq(config.id)
        let blocked = session.dspABCompareBlockReason(target)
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
