import SwiftUI

extension TrackInsightView {
    func feedbackButtons(
        query: MusicInsightQuery.Request,
        source: String,
        itemID: String,
        kind: MusicInsightFeedback.Kind
    ) -> some View {
        HStack(spacing: 8) {
            Button(MusicInsightFeedback.wrongLabel) {
                MusicInsightFeedback.markWrong(query: query, source: source, itemID: itemID, kind: kind)
                feedbackTick &+= 1
                if case .ready(let insight) = model.phase, kind == .image {
                    selectedURL = TrackInsightAlbumChrome.initialSelection(
                        in: TrackInsightAlbumChrome.images(for: insight)
                    )
                }
            }
            .buttonStyle(.plain)
            .font(.caption2)
            .foregroundStyle(.tertiary)
            .infoHover(MusicInsightFeedback.wrongHelp, title: MusicInsightFeedback.wrongLabel)

            Button(MusicInsightFeedback.rightLabel) {
                MusicInsightFeedback.markRight(query: query, source: source, itemID: itemID, kind: kind)
                feedbackTick &+= 1
            }
            .buttonStyle(.plain)
            .font(.caption2)
            .foregroundStyle(.quaternary)
            .infoHover(MusicInsightFeedback.rightHelp, title: MusicInsightFeedback.rightLabel)
        }
        .accessibilityElement(children: .contain)
    }

    func clearWrongButton(query: MusicInsightQuery.Request) -> some View {
        Button(MusicInsightFeedback.clearWrongLabel) {
            MusicInsightFeedback.clearWrong(for: query)
            feedbackTick &+= 1
            if case .ready(let insight) = model.phase {
                selectedURL = TrackInsightAlbumChrome.initialSelection(
                    in: TrackInsightAlbumChrome.images(for: insight)
                )
            }
        }
        .buttonStyle(.plain)
        .font(.caption2)
        .foregroundStyle(.tertiary)
        .infoHover(MusicInsightFeedback.clearWrongHelp, title: MusicInsightFeedback.clearWrongLabel)
    }

    @ViewBuilder
    func proseBody(_ text: String) -> some View {
        let blocks = MusicInsightProseChrome.blocks(from: text)
        let body = VStack(alignment: .leading, spacing: MusicInsightProseChrome.blockSpacing) {
            ForEach(Array(blocks.enumerated()), id: \.offset) { _, block in
                proseBlock(block)
            }
        }
        .trackInsightTextSelection()
        .frame(maxWidth: .infinity, alignment: .leading)
        if MusicInsightBackgroundChrome.needsProseScroll(text) {
            ScrollView {
                body
            }
            .frame(maxHeight: MusicInsightBackgroundChrome.proseScrollMaxHeight)
        } else {
            body
        }
    }

    @ViewBuilder
    func proseBlock(_ block: MusicInsightProseChrome.Block) -> some View {
        switch block {
        case .heading(let title):
            Text(title)
                .font(.subheadline.weight(.semibold))
                .foregroundStyle(.primary)
                .frame(maxWidth: .infinity, alignment: .leading)
                .padding(.top, 4)
        case .paragraph(let body):
            Text(body)
                .font(.body)
                .frame(maxWidth: .infinity, alignment: .leading)
                .fixedSize(horizontal: false, vertical: true)
        case .bullet(let item):
            HStack(alignment: .firstTextBaseline, spacing: 8) {
                Text("•").font(.body)
                Text(item)
                    .font(.body)
                    .frame(maxWidth: .infinity, alignment: .leading)
                    .fixedSize(horizontal: false, vertical: true)
            }
        }
    }

    func placeholder(_ text: String) -> some View {
        Text(text).font(.title3).foregroundStyle(.secondary)
    }

    func albumHero(_ url: URL?) -> some View {
        AsyncImage(url: url) { phase in
            switch phase {
            case .success(let image):
                albumHeroFitted(image)
            case .failure:
                ZStack {
                    RoundedRectangle(cornerRadius: TrackInsightAlbumChrome.heroCornerRadius).fill(.quaternary)
                    Text(TrackInsightAlbumChrome.imageLoadFailedCopy)
                        .font(.callout)
                        .foregroundStyle(.secondary)
                        .multilineTextAlignment(.center)
                        .padding(16)
                }
            default:
                RoundedRectangle(cornerRadius: TrackInsightAlbumChrome.heroCornerRadius).fill(.quaternary)
            }
        }
        .frame(maxWidth: .infinity)
        .frame(height: TrackInsightAlbumChrome.heroSide)
        .clipShape(RoundedRectangle(cornerRadius: TrackInsightAlbumChrome.heroCornerRadius))
        .contentShape(Rectangle())
        .gesture(heroZoomPanGesture)
        .onTapGesture(count: 2, perform: resetHeroZoom)
        .accessibilityLabel(TrackInsightAlbumChrome.sectionTitle)
        .accessibilityHint(TrackInsightAlbumChrome.heroZoomHint)
    }

    var heroZoomPanGesture: some Gesture {
        SimultaneousGesture(
            MagnificationGesture()
                .onChanged { value in
                    heroZoom = TrackInsightAlbumChrome.clampedHeroZoom(heroZoomBase * value)
                    heroPan = TrackInsightAlbumChrome.clampedHeroPan(heroPan, zoom: heroZoom)
                }
                .onEnded { _ in
                    heroZoomBase = heroZoom
                    if heroZoom <= TrackInsightAlbumChrome.heroZoomMin + 0.01 {
                        heroPan = .zero
                        heroPanBase = .zero
                    } else {
                        heroPanBase = heroPan
                    }
                },
            DragGesture()
                .onChanged { value in
                    guard heroZoom > TrackInsightAlbumChrome.heroZoomMin + 0.01 else { return }
                    let next = CGSize(
                        width: heroPanBase.width + value.translation.width,
                        height: heroPanBase.height + value.translation.height
                    )
                    heroPan = TrackInsightAlbumChrome.clampedHeroPan(next, zoom: heroZoom)
                }
                .onEnded { _ in
                    heroPanBase = heroPan
                }
        )
    }

    func resetHeroZoom() {
        heroZoom = 1
        heroZoomBase = 1
        heroPan = .zero
        heroPanBase = .zero
    }

    func albumHeroFitted(_ image: Image) -> some View {
        Color.clear
            .overlay {
                image
                    .resizable()
                    .scaledToFit()
                    .scaleEffect(TrackInsightAlbumChrome.heroFillScale)
                    .blur(radius: TrackInsightAlbumChrome.heroFillBlur)
                    .saturation(TrackInsightAlbumChrome.heroFillSaturation)
                    .opacity(TrackInsightAlbumChrome.heroFillOpacity)
                    .frame(maxWidth: .infinity, maxHeight: .infinity)
                    .clipped()
                    .allowsHitTesting(false)
            }
            .overlay {
                Color.black.opacity(TrackInsightAlbumChrome.heroFillDimOpacity)
                    .allowsHitTesting(false)
            }
            .overlay {
                image
                    .resizable()
                    .scaledToFit()
                    .scaleEffect(heroZoom)
                    .offset(heroPan)
                    .frame(maxWidth: .infinity, maxHeight: .infinity)
                    .allowsHitTesting(false)
            }
            .frame(maxWidth: .infinity, maxHeight: .infinity)
    }

    func albumStrip(_ frames: [MusicInsightImage]) -> some View {
        let layout = TrackInsightAlbumChrome.stripLayout(count: frames.count, cardWidth: albumStripWidth)
        let row = LazyHStack(spacing: layout.spacing) {
            if layout.leadingInset > 0 {
                Color.clear.frame(width: layout.leadingInset)
            }
            ForEach(frames) { frame in
                Button {
                    selectedURL = frame.url
                } label: {
                    AsyncImage(url: frame.url) { phase in
                        switch phase {
                        case .success(let image):
                            image.resizable().scaledToFill()
                        case .failure:
                            ZStack {
                                RoundedRectangle(cornerRadius: TrackInsightAlbumChrome.thumbCornerRadius)
                                    .fill(.quaternary)
                                Image(systemName: "exclamationmark.triangle")
                                    .font(.caption2)
                                    .foregroundStyle(.secondary)
                            }
                            .accessibilityLabel(TrackInsightAlbumChrome.imageLoadFailedCopy)
                        default:
                            RoundedRectangle(cornerRadius: TrackInsightAlbumChrome.thumbCornerRadius)
                                .fill(.quaternary)
                        }
                    }
                    .frame(width: layout.thumbSide, height: layout.thumbSide)
                    .clipShape(RoundedRectangle(cornerRadius: TrackInsightAlbumChrome.thumbCornerRadius))
                    .overlay {
                        RoundedRectangle(cornerRadius: TrackInsightAlbumChrome.thumbCornerRadius)
                            .strokeBorder(
                                selectedURL == frame.url ? Color.accentColor : Color.clear,
                                lineWidth: 2
                            )
                    }
                }
                .buttonStyle(.plain)
                .accessibilityLabel(TrackInsightAlbumChrome.caption(for: frame))
                .infoHover(
                    TrackInsightAlbumChrome.sourceHover(for: frame),
                    title: frame.role.label
                )
            }
            if layout.trailingInset > 0 {
                Color.clear.frame(width: layout.trailingInset)
            }
        }
        return Group {
            if layout.scrolls {
                ScrollView(.horizontal, showsIndicators: false) {
                    row
                }
            } else {
                row.frame(maxWidth: .infinity, alignment: .leading)
            }
        }
        .frame(height: layout.thumbSide)
        .background {
            GeometryReader { geo in
                Color.clear
                    .onAppear { albumStripWidth = geo.size.width }
                    .onChange(of: geo.size.width) { _, width in
                        albumStripWidth = width
                    }
            }
        }
        .accessibilityElement(children: .contain)
        .accessibilityLabel(TrackInsightAlbumChrome.stripAccessibility)
    }

    @ViewBuilder
    var backdrop: some View {
        if case .ready(let insight) = model.phase, let fanart = insight.fanartURL {
            AsyncImage(url: fanart) { phase in
                if case .success(let image) = phase {
                    image.resizable().scaledToFill().opacity(0.18)
                } else {
                    Color.clear
                }
            }
            .ignoresSafeArea()
            .allowsHitTesting(false)
        } else {
            Color.clear
                .allowsHitTesting(false)
        }
    }
}
