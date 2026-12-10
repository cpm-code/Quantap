import AppKit
import SwiftUI

struct StageCard: View {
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
    var rows: [(String, String)]
    var rowHelps: [String: String]
    var rowAccentSuffixes: [String: String]
    var rateOriginBadge: String?
    var rateOriginBadgeColor: Color
    var rateOriginBadgeHelp: String?
    var extraBadge: String?
    var extraBadgeColor: Color
    var extraBadgeHelp: String?
    var accessory: AnyView?
    var meter: AnyView?
    var metersOn: Bool?
    var onToggleMeters: (() -> Void)?
    var meterDot: AnyView?
    var headerAccessory: AnyView?
    var artwork: AnyView?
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
        rowHelps: [String: String] = [:],
        rowAccentSuffixes: [String: String] = [:],
        rateOriginBadge: String? = nil,
        rateOriginBadgeColor: Color = .secondary,
        rateOriginBadgeHelp: String? = nil,
        extraBadge: String? = nil,
        extraBadgeColor: Color = .orange,
        extraBadgeHelp: String? = nil,
        accessory: AnyView? = nil,
        meter: AnyView? = nil,
        metersOn: Bool? = nil,
        onToggleMeters: (() -> Void)? = nil,
        meterDot: AnyView? = nil,
        headerAccessory: AnyView? = nil,
        artwork: AnyView? = nil,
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
        self.rows = rows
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

    static let height: CGFloat = MusicCardArtChrome.siblingCardHeight
    static let padding: CGFloat = MusicCardArtChrome.cardPadding

    static let meterHeight: CGFloat = LiveHopMeterView.compactHeight
    static let hopHeroSize: CGFloat = 20
    static let rowLabelWidth: CGFloat = 56

    var showsArtworkDetailColumn: Bool {
        MusicCardArtChrome.showsDetailColumn(rowsEmpty: rows.isEmpty, hasAccessory: accessory != nil)
    }

    var hugsCoverWidth: Bool {
        artwork != nil
            && MusicCardArtChrome.hugsCoverColumn(
                rowsEmpty: rows.isEmpty,
                hasAccessory: accessory != nil
            )
    }

    var musicCoverPlacement: MusicCardArtChrome.CoverPlacement {
        MusicCardArtChrome.coverPlacement(rowsEmpty: rows.isEmpty, hasAccessory: accessory != nil)
    }

    var body: some View {
        if collapsed {
            collapsedSlice
        } else if hugsCoverWidth, let artwork {
            MusicCoverAloneCardLayout {
                coverAloneChrome(artwork)
            }
        } else {
            cardChrome
        }
    }

    @ViewBuilder var meterDotBadge: some View {
        if let meterDot {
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

    func coverAloneChrome(_ artwork: AnyView) -> some View {
        VStack(alignment: .leading, spacing: MusicCardArtChrome.stackSpacing) {
            cardHeader
            coverAloneBodySlot(artwork)
                .frame(maxWidth: .infinity, maxHeight: .infinity)
        }
        .padding(Self.padding)
        .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topLeading)
        .quantapChromeCard(cornerRadius: QuantapChrome.Radius.card)
        .clipShape(RoundedRectangle(cornerRadius: QuantapChrome.Radius.card))
        .background {
            HoverTrackingView { cardHovered = $0 }
        }
    }

    var cardChrome: some View {
        VStack(alignment: .leading, spacing: artwork == nil ? 8 : MusicCardArtChrome.stackSpacing) {
            if let artwork {
                cardHeader
                if showsRateDepth {
                    rateBlock
                }
                if showsArtworkDetailColumn {
                    HStack(alignment: .top, spacing: MusicCardArtChrome.detailSpacing) {
                        artworkSlot(artwork)
                        detailRows
                            .frame(maxWidth: .infinity, alignment: .topLeading)
                    }
                } else {
                    artworkSlot(artwork)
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
        .padding(Self.padding)
        .frame(
            minWidth: 0,
            maxWidth: .infinity,
            minHeight: Self.height,
            alignment: .topLeading
        )
        .quantapChromeCard(cornerRadius: QuantapChrome.Radius.card)
        .clipShape(RoundedRectangle(cornerRadius: QuantapChrome.Radius.card))
        .background {
            HoverTrackingView { cardHovered = $0 }
        }
    }

    func coverAloneBodySlot(_ artwork: AnyView) -> some View {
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

    func artworkSlot(_ artwork: AnyView) -> some View {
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
            if meter != nil || metersOn != nil {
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
                        .frame(width: 12, height: 12)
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
            if let headerAccessory {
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
