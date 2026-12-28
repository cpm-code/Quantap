import SwiftUI

struct SignalPathStrip: View {
    var snapshot: SignalPathSnapshot

    var body: some View {
        HStack(alignment: .center, spacing: 10) {
            ForEach(Array(snapshot.hopsList.enumerated()), id: \.element.id) { item in
                let index = item.offset
                let hop = item.element
                if index > 0 {
                    let prev = snapshot.hopsList[index - 1]
                    Image(systemName: "chevron.right")
                        .font(.callout.weight(.semibold))
                        .foregroundStyle(arrowColor(from: prev, to: hop))
                        .accessibilityHidden(true)
                }
                SignalPathChip(hop: hop)
            }
        }
        .padding(.horizontal, 12)
        .padding(.vertical, 5)
        .background(
            RoundedRectangle(cornerRadius: 8, style: .continuous)
                .fill(.quaternary.opacity(0.35))
        )
        .overlay(
            RoundedRectangle(cornerRadius: 8, style: .continuous)
                .strokeBorder(.separator, lineWidth: 1)
        )
        .frame(maxWidth: .infinity, alignment: .center)
        .accessibilityElement(children: .contain)
        .accessibilityLabel("Live Signal Path")
    }

    private func arrowColor(from: QuantapSignalPathHopPresentation, to: QuantapSignalPathHopPresentation) -> Color {
        if from.isGood, to.isGood {
            return Color.green.opacity(0.85)
        }
        if from.isDegraded || to.isDegraded {
            return Color.orange.opacity(0.9)
        }
        return Color.secondary.opacity(0.7)
    }
}

private struct SignalPathChip: View {
    var hop: QuantapSignalPathHopPresentation

    var body: some View {
        HStack(spacing: 4) {
            if hop.showsTick {
                Image(systemName: "checkmark.circle.fill")
                    .font(.body.weight(.semibold))
                    .accessibilityHidden(true)
            } else if hop.showsQuietMark {
                Image(systemName: "circle")
                    .font(.body.weight(.regular))
                    .foregroundStyle(Color.secondary.opacity(0.55))
                    .accessibilityHidden(true)
            } else if hop.tone == Int32(quantapSignalPathToneRed) {
                Image(systemName: "exclamationmark.triangle.fill")
                    .font(.body.weight(.semibold))
                    .accessibilityHidden(true)
            }
            Text(hop.label)
                .font(.callout.weight(.semibold))
                .lineLimit(1)
                .minimumScaleFactor(0.75)
        }
        .foregroundStyle(signalPathToneForeground(hop.tone))
        .accessibilityLabel(accessibilityLabel)
    }

    private var accessibilityLabel: String {
        var parts = [hop.label]
        if hop.showsTick { parts.append("proven") }
        if hop.showsQuietMark { parts.append("not ideal") }
        switch hop.tone {
        case Int32(quantapSignalPathToneBlue): parts.append("DSP on")
        case Int32(quantapSignalPathToneAmber):
            parts.append(hop.hopID == .volume ? "software volume" : "not ideal")
        case Int32(quantapSignalPathToneRed): parts.append("warning")
        case Int32(quantapSignalPathToneNeutral): parts.append("idle")
        default: break
        }
        return parts.joined(separator: ", ")
    }
}

private func signalPathToneForeground(_ tone: Int32) -> Color {
    switch tone {
    case Int32(quantapSignalPathToneGreen): .green
    case Int32(quantapSignalPathToneBlue): .blue
    case Int32(quantapSignalPathToneAmber): .orange
    case Int32(quantapSignalPathToneRed): .red
    default: .secondary
    }
}
