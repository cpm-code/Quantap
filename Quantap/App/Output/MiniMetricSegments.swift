import SwiftUI

struct MiniMetricSegmentChrome<Content: View>: View {
    @ViewBuilder var content: () -> Content

    var body: some View {
        HStack(spacing: 0, content: content)
            .background(Color.primary.opacity(0.06), in: RoundedRectangle(cornerRadius: 4))
            .overlay {
                RoundedRectangle(cornerRadius: 4)
                    .strokeBorder(Color.primary.opacity(0.16), lineWidth: 0.5)
            }
    }
}

struct EnumMiniMetricSegments<Value: CaseIterable & Identifiable>: View
    where Value.AllCases: RandomAccessCollection {
    var selection: Value
    var title: KeyPath<Value, String>
    var onSelect: (Value) -> Void

    var body: some View {
        MiniMetricSegmentChrome {
            ForEach(Array(Value.allCases)) { value in
                let on = value.id == selection.id
                Button { onSelect(value) } label: {
                    Text(value[keyPath: title])
                        .font(.system(size: 9, weight: .regular))
                        .foregroundStyle(on ? Color.white : Color.primary)
                        .frame(height: 14)
                        .padding(.horizontal, 6)
                        .background {
                            if on {
                                RoundedRectangle(cornerRadius: 3)
                                    .fill(Color.accentColor)
                            }
                        }
                }
                .buttonStyle(.plain)
                .accessibilityLabel(value[keyPath: title])
            }
        }
    }
}

struct WireBitSegments: View {
    var selection: Int
    /// Width Auto is using. Nil when a number is pinned.
    var followed: Int?
    var choices: [Int]
    /// Regular matches DSP setup menus; compact is the hop-card size.
    var regular = false
    var label: (Int) -> String
    var isFollow: (Int) -> Bool
    var enabled: (Int) -> Bool
    var onSelect: (Int) -> Void

    var body: some View {
        MiniMetricSegmentChrome {
            ForEach(choices, id: \.self) { bits in
                segment(bits)
            }
        }
    }

    private func segment(_ bits: Int) -> some View {
        let on = bits == selection
        let live = followed == bits && isFollow(selection)
        let allowed = enabled(bits)
        return Button {
            guard allowed else { return }
            onSelect(bits)
        } label: {
            Text(label(bits))
                .font(.system(size: regular ? 13 : 9, weight: live ? .bold : .regular))
                .foregroundStyle(on ? Color.white : (live ? Color.accentColor : Color.primary))
                .frame(height: regular ? 22 : 14)
                .padding(.horizontal, regular ? 8 : 6)
                .overlay(alignment: .bottom) {
                    if live {
                        Capsule()
                            .fill(Color.accentColor)
                            .frame(height: 1)
                            .padding(.horizontal, 5)
                            .padding(.bottom, 1)
                    }
                }
                .background {
                    if on {
                        RoundedRectangle(cornerRadius: 3)
                            .fill(Color.accentColor)
                    }
                }
        }
        .buttonStyle(.plain)
        .opacity(allowed ? 1 : 0.35)
        .accessibilityLabel(label(bits))
    }
}

struct DSPOutputBitsSegments: View {
    var session: StreamSession
    var choices: [Int]
    var regular = false

    var body: some View {
        let followed = session.dspOutFollowsSink
            ? DSPOutputDepth.following(rendererMax: session.dspOutputCeiling)
            : nil
        WireBitSegments(
            selection: session.dspOutPickerSelection,
            followed: followed,
            choices: choices,
            regular: regular,
            label: { bits in DSPOutputDepth.pickerLabel(bits, followed: followed) },
            isFollow: DSPOutputDepth.isFollow,
            enabled: { DSPOutputDepth.isEnabled($0, rendererMax: session.rendererMaxBitDepth) },
            onSelect: { bits in
                MainActor.assumeIsolated { session.setDSPOutputBits(bits) }
            }
        )
    }
}

enum DACClientBadgeTone: Equatable {
    case integer
    case float
    case idle

    static func tone(client: DACHALClientKind, integerDeclined: Bool) -> DACClientBadgeTone {
        if client.isInteger { return .integer }
        if client.isIdle { return integerDeclined ? .float : .idle }
        return .float
    }

    var color: Color {
        switch self {
        case .integer: .green
        case .float: .orange
        case .idle: .secondary
        }
    }
}
