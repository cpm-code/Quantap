import AppKit
import SwiftUI

@MainActor
enum StageCardMetrics {
    static let height: CGFloat = MusicCardArtChrome.siblingCardHeight
    static let padding: CGFloat = MusicCardArtChrome.cardPadding
    static let meterHeight: CGFloat = LiveHopMeterView.compactHeight
    static let hopHeroSize: CGFloat = 20
    static let rowLabelWidth: CGFloat = 56
}

struct StageCardRow {
    let label: String
    let staticValue: String?
    let liveValue: (@MainActor () -> String)?

    init(_ label: String, _ value: String) {
        self.label = label
        staticValue = value
        liveValue = nil
    }

    init(_ label: String, live: @escaping @MainActor () -> String) {
        self.label = label
        staticValue = nil
        liveValue = live
    }
}

struct StageCardRowView: View {
    let row: StageCardRow
    let help: String?
    let accentSuffix: String?

    var body: some View {
        DashboardCaptionRow(
            label: row.label,
            value: row.liveValue?() ?? row.staticValue ?? "",
            labelWidth: StageCardMetrics.rowLabelWidth,
            help: help,
            accentSuffix: accentSuffix
        )
    }
}

struct StageCard<
    Accessory: View,
    Meter: View,
    MeterDot: View,
    HeaderAccessory: View,
    Artwork: View
>: View {
    var title: String
    var systemImage: String?
    var status: String
    var statusColor: Color
    var statusHelp: String?
    var iconColor: Color
    var format: StreamFormat?
    var hopLanes: [HopLane]
    var rateCaption: String?
    var showsRateDepth: Bool
    var showBitDepth: Bool
    var bitDepthText: String?
    var bitDepthCaption: String?
    var bitDepthCaptionColor: Color
    var bitDepthHelp: String?
    var rows: [StageCardRow]
    var rowHelps: [String: String]
    var rowAccentSuffixes: [String: String]
    var rateOriginBadge: String?
    var rateOriginBadgeColor: Color
    var rateOriginBadgeHelp: String?
    var extraBadge: String?
    var extraBadgeColor: Color
    var extraBadgeHelp: String?
    var accessory: Accessory
    var meter: Meter
    var metersOn: Bool?
    var onToggleMeters: (() -> Void)?
    var meterDot: MeterDot
    var headerAccessory: HeaderAccessory
    var artwork: Artwork
    var collapsed: Bool
    var onToggleCollapsed: (() -> Void)?

    init(
        title: String,
        systemImage: String? = nil,
        status: String,
        statusColor: Color,
        statusHelp: String? = nil,
        iconColor: Color? = nil,
        format: StreamFormat?,
        hopLanes: [HopLane] = [],
        rateCaption: String? = nil,
        showsRateDepth: Bool = true,
        showBitDepth: Bool = true,
        bitDepthText: String? = nil,
        bitDepthCaption: String? = nil,
        bitDepthCaptionColor: Color = .secondary,
        bitDepthHelp: String? = nil,
        rows: [(String, String)] = [],
        liveRows: [StageCardRow]? = nil,
        rowHelps: [String: String] = [:],
        rowAccentSuffixes: [String: String] = [:],
        rateOriginBadge: String? = nil,
        rateOriginBadgeColor: Color = .secondary,
        rateOriginBadgeHelp: String? = nil,
        extraBadge: String? = nil,
        extraBadgeColor: Color = .orange,
        extraBadgeHelp: String? = nil,
        accessory: Accessory = EmptyView(),
        meter: Meter = EmptyView(),
        metersOn: Bool? = nil,
        onToggleMeters: (() -> Void)? = nil,
        meterDot: MeterDot = EmptyView(),
        headerAccessory: HeaderAccessory = EmptyView(),
        artwork: Artwork = EmptyView(),
        collapsed: Bool = false,
        onToggleCollapsed: (() -> Void)? = nil
    ) {
        self.title = title
        self.systemImage = systemImage
        self.status = status
        self.statusColor = statusColor
        self.statusHelp = statusHelp
        self.iconColor = iconColor ?? statusColor
        self.format = format
        self.hopLanes = hopLanes
        self.rateCaption = rateCaption
        self.showsRateDepth = showsRateDepth
        self.showBitDepth = showBitDepth
        self.bitDepthText = bitDepthText
        self.bitDepthCaption = bitDepthCaption
        self.bitDepthCaptionColor = bitDepthCaptionColor
        self.bitDepthHelp = bitDepthHelp
        self.rows = liveRows ?? rows.map { StageCardRow($0.0, $0.1) }
        self.rowHelps = rowHelps
        self.rowAccentSuffixes = rowAccentSuffixes
        self.rateOriginBadge = rateOriginBadge
        self.rateOriginBadgeColor = rateOriginBadgeColor
        self.rateOriginBadgeHelp = rateOriginBadgeHelp
        self.extraBadge = extraBadge
        self.extraBadgeColor = extraBadgeColor
        self.extraBadgeHelp = extraBadgeHelp
        self.accessory = accessory
        self.meter = meter
        self.metersOn = metersOn
        self.onToggleMeters = onToggleMeters
        self.meterDot = meterDot
        self.headerAccessory = headerAccessory
        self.artwork = artwork
        self.collapsed = collapsed
        self.onToggleCollapsed = onToggleCollapsed
    }

    @State var cardHovered = false

    var hasArtwork: Bool {
        Artwork.self != EmptyView.self
    }

    var hasAccessory: Bool {
        Accessory.self != EmptyView.self
    }

    var showsArtworkDetailColumn: Bool {
        MusicCardArtChrome.showsDetailColumn(rowsEmpty: rows.isEmpty, hasAccessory: hasAccessory)
    }

    var hugsCoverWidth: Bool {
        hasArtwork
            && MusicCardArtChrome.hugsCoverColumn(
                rowsEmpty: rows.isEmpty,
                hasAccessory: hasAccessory
            )
    }

    var musicCoverPlacement: MusicCardArtChrome.CoverPlacement {
        MusicCardArtChrome.coverPlacement(rowsEmpty: rows.isEmpty, hasAccessory: hasAccessory)
    }

    var body: some View {
        if collapsed {
            collapsedSlice
        } else if hugsCoverWidth {
            MusicCoverAloneCardLayout {
                coverAloneChrome
            }
        } else {
            cardChrome
        }
    }

    @ViewBuilder var meterDotBadge: some View {
        if MeterDot.self != EmptyView.self {
            meterDot
                .frame(width: VUHiddenDot.diameter, height: VUHiddenDot.diameter)
                .offset(x: 2, y: -1)
                .allowsHitTesting(false)
                .accessibilityHidden(true)
        }
    }

    var collapsedSlice: some View {
        Button {
            onToggleCollapsed?()
        } label: {
            VStack(spacing: 8) {
                if let systemImage {
                    Image(systemName: systemImage)
                        .font(.system(size: 12, weight: .semibold))
                        .foregroundStyle(iconColor)
                        .overlay(alignment: .topTrailing) { meterDotBadge }
                }
                Circle()
                    .fill(statusColor)
                    .frame(width: 6, height: 6)
            }
            .frame(maxWidth: .infinity, maxHeight: .infinity)
            .padding(.vertical, 10)
            .frame(
                minWidth: HopCardSlice.width,
                idealWidth: HopCardSlice.width,
                maxWidth: HopCardSlice.width,
                minHeight: MusicCardArtChrome.siblingCardHeight,
                maxHeight: .infinity
            )
            .quantapChromeCard(cornerRadius: QuantapChrome.Radius.hopSlice, style: .continuous)
            .contentShape(Rectangle())
        }
        .buttonStyle(.plain)
        .infoHover(HopCardSlice.showHelp, title: title)
        .accessibilityLabel(String(localized: "Show \(title)"))
        .accessibilityHint(HopCardSlice.showHelp)
    }

    var coverAloneChrome: some View {
        VStack(alignment: .leading, spacing: MusicCardArtChrome.stackSpacing) {
            cardHeader
            coverAloneBodySlot
                .frame(maxWidth: .infinity, maxHeight: .infinity)
        }
        .padding(StageCardMetrics.padding)
        .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topLeading)
        .quantapStageCardSurface { cardHovered = $0 }
    }

    var cardChrome: some View {
        VStack(alignment: .leading, spacing: hasArtwork ? MusicCardArtChrome.stackSpacing : 8) {
            if hasArtwork {
                cardHeader
                if showsRateDepth {
                    rateBlock
                }
                if showsArtworkDetailColumn {
                    HStack(alignment: .top, spacing: MusicCardArtChrome.detailSpacing) {
                        artworkSlot
                        detailRows
                            .frame(maxWidth: .infinity, alignment: .topLeading)
                    }
                } else {
                    artworkSlot
                        .frame(
                            maxWidth: .infinity,
                            maxHeight: .infinity,
                            alignment: musicCoverPlacement.alignment
                        )
                }
            } else {
                cardBody
            }
        }
        .padding(StageCardMetrics.padding)
        .frame(
            minWidth: 0,
            maxWidth: .infinity,
            minHeight: StageCardMetrics.height,
            alignment: .topLeading
        )
        .quantapStageCardSurface { cardHovered = $0 }
    }

    var coverAloneBodySlot: some View {
        GeometryReader { geo in
            let side = MusicCardArtChrome.artSide(forBodySize: geo.size)
            artwork
                .frame(width: side, height: side)
                .clipShape(
                    RoundedRectangle(cornerRadius: MusicCardArtChrome.cornerRadius, style: .continuous)
                )
                .frame(
                    width: geo.size.width,
                    height: geo.size.height,
                    alignment: musicCoverPlacement.alignment
                )
        }
    }

    var artworkSlot: some View {
        artwork
            .frame(width: MusicCardArtChrome.maxSide, height: MusicCardArtChrome.maxSide)
            .clipShape(
                RoundedRectangle(cornerRadius: MusicCardArtChrome.cornerRadius, style: .continuous)
            )
    }

    var cardBody: some View {
        VStack(alignment: .leading, spacing: 8) {
            cardHeader
            if showsRateDepth {
                rateBlock
            }
            if metersOn != nil {
                meterSlot
            }
            detailRows
            Spacer(minLength: 0)
        }
    }
}

extension StageCard {
    var cardHeader: some View {
        HStack(spacing: 6) {
            if let systemImage {
                Image(systemName: systemImage)
                    .font(.system(size: 11, weight: .semibold))
                    .symbolRenderingMode(.monochrome)
                    .foregroundStyle(iconColor)
            }
            Text(title.uppercased())
                .font(.caption.weight(.semibold))
                .foregroundStyle(.secondary)
                .lineLimit(1)
            if let metersOn {
                Button {
                    onToggleMeters?()
                } label: {
                    Image(systemName: "waveform")
                        .font(.system(size: 8, weight: .semibold))
                        .foregroundStyle(.secondary)
                        .opacity(metersOn ? (cardHovered ? 0.45 : 0) : 0.32)
                        .frame(width: 16, height: 16)
                        .contentShape(Rectangle())
                        .overlay(alignment: .topTrailing) {
                            if !metersOn { meterDotBadge }
                        }
                }
                .buttonStyle(.plain)
                .infoHover(metersOn ? "Hide VU meters" : "Show VU meters")
                .accessibilityLabel(metersOn ? "Hide VU meters" : "Show VU meters")
            }
            if onToggleCollapsed != nil {
                Button {
                    onToggleCollapsed?()
                } label: {
                    Image(systemName: "eye.slash")
                        .font(.system(size: 8, weight: .semibold))
                        .foregroundStyle(.secondary)
                        .opacity(cardHovered ? 0.9 : 0.4)
                        .frame(width: 16, height: 16)
                        .contentShape(Rectangle())
                }
                .buttonStyle(.plain)
                .infoHover(HopCardSlice.hideHelp)
                .accessibilityLabel(String(localized: "Hide \(title)"))
            }
            Spacer(minLength: 4)
            headerBadges
        }
        .frame(maxWidth: .infinity, alignment: .leading)
    }

    var headerBadges: some View {
        HStack(spacing: StageCardHeaderTrail.spacing) {
            if HeaderAccessory.self != EmptyView.self {
                headerAccessory
            }
            if let rateOriginBadge, StageCardHeaderTrail.showsRateOrigin(rateOriginBadge) {
                DashboardCapsuleBadge(text: rateOriginBadge, color: rateOriginBadgeColor, weight: .bold)
                    .infoHover(rateOriginBadgeHelp ?? rateOriginBadge, title: rateOriginBadge)
            }
            if let extraBadge, StageCardHeaderTrail.showsExtra(extraBadge) {
                DashboardCapsuleBadge(text: extraBadge, color: extraBadgeColor, weight: .bold)
                    .infoHover(extraBadgeHelp ?? extraBadge, title: extraBadge)
            }
            if StageCardHeaderTrail.showsStatus(status) {
                let capsule = DashboardCapsuleBadge(text: status, color: statusColor, weight: .semibold)
                if let statusHelp, !statusHelp.isEmpty {
                    capsule.infoHover(statusHelp, title: status)
                } else {
                    capsule
                }
            }
        }
    }
}

private extension View {
    func quantapStageCardSurface(onHover: @escaping (Bool) -> Void) -> some View {
        quantapChromeCard(cornerRadius: QuantapChrome.Radius.card)
            .clipShape(RoundedRectangle(cornerRadius: QuantapChrome.Radius.card))
            .background {
                HoverTrackingView(onChange: onHover)
            }
    }
}
