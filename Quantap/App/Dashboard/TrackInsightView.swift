import SwiftUI

struct TrackInsightView: View {
    var session: StreamSession
    @State var model = TrackInsightModel()
    @State var selectedURL: URL?
    @State var heroZoom: CGFloat = 1
    @State var heroZoomBase: CGFloat = 1
    @State var heroPan: CGSize = .zero
    @State var heroPanBase: CGSize = .zero
    @State var albumStripWidth: CGFloat = 672
    @State var feedbackTick: Int = 0
    @State private var isWindowVisible = false

    var body: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 20) {
                header
                bodyCopy
                noteBlock
            }
            .padding(24)
            .frame(maxWidth: .infinity, alignment: .leading)
            .trackInsightTextSelection()
        }
        .background(backdrop)
        .quantapChromeRoot()
        .frame(minWidth: 720, minHeight: 560)
        .onAppear {
            isWindowVisible = true
            follow()
        }
        .onDisappear {
            isWindowVisible = false
            model.cancelInFlight()
        }
        .onChange(of: session.musicCardTrackName) { _, _ in follow() }
        .onChange(of: session.music.musicTrackTitle) { _, _ in follow() }
        .onChange(of: session.music.musicAlbumName) { _, _ in follow() }
        .onChange(of: session.music.track) { _, _ in follow() }
        .onChange(of: session.inputSource) { _, _ in follow() }
        .onChange(of: session.localLibrary.currentTrack?.id) { _, _ in follow() }
        .onChange(of: model.phase) { _, phase in
            if case .ready(let insight) = phase {
                selectedURL = TrackInsightAlbumChrome.initialSelection(in: TrackInsightAlbumChrome.images(for: insight))
            } else {
                selectedURL = nil
            }
            resetHeroZoom()
        }
        .onChange(of: selectedURL) { _, _ in
            resetHeroZoom()
        }
    }

    func follow() {
        guard isWindowVisible else { return }
        model.follow(session: session)
    }

    @ViewBuilder
    var header: some View {
        switch model.phase {
        case .idle:
            placeholder(TrackInsightAlbumChrome.idleCopy)
        case .loading(let query):
            VStack(alignment: .leading, spacing: 16) {
                albumHero(nil)
                VStack(alignment: .leading, spacing: 6) {
                    Text(query.title).font(.title2.weight(.semibold))
                    Text(query.artist).font(.title3).foregroundStyle(.secondary)
                    HStack(spacing: 8) {
                        ProgressView().controlSize(.small)
                        Text(TrackInsightAlbumChrome.loadingCopy).font(.callout).foregroundStyle(.secondary)
                    }
                }
            }
        case .unavailable(let artist, let title):
            VStack(alignment: .leading, spacing: 6) {
                Text(title).font(.title2.weight(.semibold))
                Text(artist).font(.title3).foregroundStyle(.secondary)
                Text(TrackInsightAlbumChrome.unavailableCopy).font(.callout).foregroundStyle(.secondary)
            }
        case .ready(let insight):
            let frames = TrackInsightAlbumChrome.images(for: insight)
            let shown = selectedURL.flatMap { url in frames.first(where: { $0.url == url }) } ?? frames.first
            VStack(alignment: .leading, spacing: 16) {
                if !frames.isEmpty {
                    Text(TrackInsightAlbumChrome.sectionTitle)
                        .font(.headline)
                    albumHero(shown?.url)
                    if frames.count > 1 {
                        albumStrip(frames)
                    }
                    if let shown {
                        HStack(alignment: .firstTextBaseline, spacing: 10) {
                            Text(TrackInsightAlbumChrome.caption(for: shown))
                                .font(.caption)
                                .foregroundStyle(.tertiary)
                            feedbackButtons(
                                query: insightQuery(insight),
                                source: shown.source.rawValue,
                                itemID: shown.id,
                                kind: .image
                            )
                        }
                        .id(feedbackTick)
                    }
                } else {
                    Text(TrackInsightAlbumChrome.emptyArtworkCopy)
                        .font(.callout)
                        .foregroundStyle(.secondary)
                }
                let query = insightQuery(insight)
                if MusicInsightFeedback.hasWrongFeedback(query: query) {
                    clearWrongButton(query: query)
                        .id(feedbackTick)
                }
                VStack(alignment: .leading, spacing: 6) {
                    Text(insight.title).font(.title2.weight(.semibold))
                    Text(insight.artist).font(.title3).foregroundStyle(.secondary)
                    ForEach(TrackInsightHeaderChrome.lines(for: insight), id: \.role) { line in
                        let row = HStack(alignment: .firstTextBaseline, spacing: 4) {
                            Text(line.role.label)
                                .font(.callout)
                                .foregroundStyle(.secondary)
                                .frame(width: TrackInsightHeaderChrome.labelWidth, alignment: .leading)
                            Text(line.text)
                                .font(line.role == .album ? .body : .callout)
                                .foregroundStyle(line.role == .album ? .primary : .secondary)
                                .frame(maxWidth: .infinity, alignment: .leading)
                        }
                        row.infoHover(line.role.help, title: line.role.label)
                    }
                    let credits = TrackNoteCopy.credit(insight.sources, noteShown: noteShown)
                    if !credits.isEmpty {
                        Text(credits)
                            .font(.caption)
                            .foregroundStyle(.tertiary)
                    }
                }
            }
        }
    }

    @ViewBuilder
    var bodyCopy: some View {
        if case .ready(let insight) = model.phase {
            let query = insightQuery(insight)
            if !insight.editorialNotes.isEmpty {
                section(
                    AppleMusicEditorialChrome.albumHeading(insight.album),
                    insight.editorialNotes,
                    sectionID: MusicInsightFeedback.SectionID.editorialAlbum,
                    source: MusicInsightSource.itunes.rawValue,
                    query: query
                )
            }
            if !insight.trackEditorial.isEmpty {
                section(
                    AppleMusicEditorialChrome.trackSectionTitle,
                    insight.trackEditorial,
                    sectionID: MusicInsightFeedback.SectionID.editorialTrack,
                    source: MusicInsightSource.itunes.rawValue,
                    query: query
                )
            }
            if !insight.creditLines.isEmpty {
                section(
                    MusicInsightCreditsChrome.sectionTitle,
                    insight.creditsText,
                    sectionID: MusicInsightFeedback.SectionID.credits,
                    source: MusicInsightSource.musicBrainz.rawValue,
                    query: query
                )
            }
            if !insight.background.isEmpty, insight.background != insight.trackEditorial {
                backgroundSection(insight)
            }
            if !insight.albumNotes.isEmpty, insight.albumNotes != insight.editorialNotes {
                let heading = insight.editorialNotes.isEmpty
                    ? AppleMusicEditorialChrome.albumHeading(insight.album)
                    : "Album notes · AudioDB"
                section(
                    heading,
                    insight.albumNotes,
                    sectionID: MusicInsightFeedback.SectionID.albumNotes,
                    source: MusicInsightSource.audioDB.rawValue,
                    query: query
                )
            }
            if !insight.biography.isEmpty {
                section(
                    "Artist",
                    insight.biography,
                    sectionID: MusicInsightFeedback.SectionID.artist,
                    source: MusicInsightSource.audioDB.rawValue,
                    query: query
                )
            }
        }
    }

    /// Apple Intelligence is a source credit only when the note has real track details.
    /// The decline sentence, including that sentence plus a genre, is not a credit.
    var noteShown: Bool {
        guard case .note(let text) = model.note else { return false }
        let body = text.trimmingCharacters(in: .whitespacesAndNewlines)
        return !body.isEmpty && !body.hasPrefix(TrackNoteCopy.uncertain)
    }

    @ViewBuilder
    var noteBlock: some View {
        switch model.note {
        case .idle:
            EmptyView()
        case .loading:
            VStack(alignment: .leading, spacing: 6) {
                Text(TrackNoteCopy.sectionTitle).font(.headline)
                HStack(spacing: 8) {
                    ProgressView().controlSize(.small)
                    Text(TrackNoteCopy.line(for: .loading) ?? TrackNoteCopy.loading)
                        .font(.body)
                        .foregroundStyle(.secondary)
                }
            }
        case .unavailable, .missed:
            VStack(alignment: .leading, spacing: 6) {
                Text(TrackNoteCopy.sectionTitle).font(.headline)
                Text(TrackNoteCopy.line(for: model.note.chrome) ?? "")
                    .font(.body)
                    .foregroundStyle(.secondary)
            }
        case .saveFailed(let text):
            VStack(alignment: .leading, spacing: 6) {
                Text(TrackNoteCopy.sectionTitle).font(.headline)
                Text(text.isEmpty ? (TrackNoteCopy.line(for: .saveFailed) ?? TrackNoteCopy.saveFailed) : text)
                    .font(.body)
                    .foregroundStyle(.secondary)
            }
        case .note(let text):
            if case .ready(let insight) = model.phase {
                section(
                    TrackNoteCopy.sectionTitle,
                    text,
                    sectionID: "onDeviceNote",
                    source: MusicInsightSource.onDevice.rawValue,
                    query: insightQuery(insight)
                )
            } else {
                VStack(alignment: .leading, spacing: 6) {
                    Text(TrackNoteCopy.sectionTitle).font(.headline)
                    proseBody(text)
                }
            }
        }
    }

    @ViewBuilder
    func section(
        _ title: String,
        _ text: String,
        sectionID: String,
        source: String,
        query: MusicInsightQuery.Request,
        kind: MusicInsightFeedback.Kind = .section
    ) -> some View {
        if !MusicInsightFeedback.isSectionHidden(query: query, section: sectionID) {
            VStack(alignment: .leading, spacing: 6) {
                HStack(alignment: .firstTextBaseline, spacing: 10) {
                    Text(title).font(.headline)
                    feedbackButtons(query: query, source: source, itemID: sectionID, kind: kind)
                }
                proseBody(text)
            }
            .id(feedbackTick)
        }
    }

    func backgroundSection(_ insight: MusicInsight) -> some View {
        let query = insightQuery(insight)
        let sectionID = MusicInsightFeedback.SectionID.background
        return Group {
            if !MusicInsightFeedback.isSectionHidden(query: query, section: sectionID) {
                VStack(alignment: .leading, spacing: 6) {
                    HStack(alignment: .firstTextBaseline, spacing: 10) {
                        Text(MusicInsightBackgroundChrome.sectionTitle).font(.headline)
                        feedbackButtons(
                            query: query,
                            source: insight.backgroundSource?.rawValue ?? MusicInsightSource.wikipedia.rawValue,
                            itemID: sectionID,
                            kind: .section
                        )
                    }
                    if let source = insight.backgroundSource {
                        Text(MusicInsightBackgroundChrome.sourceCaption(source))
                            .font(.caption)
                            .foregroundStyle(.tertiary)
                    }
                    proseBody(insight.background)
                }
                .id(feedbackTick)
            }
        }
    }

    func insightQuery(_ insight: MusicInsight) -> MusicInsightQuery.Request {
        MusicInsightQuery.Request(artist: insight.artist, title: insight.title, album: insight.album)
    }
}
