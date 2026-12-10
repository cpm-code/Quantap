import Foundation

enum MusicInsightMerge {
    static func insight(
        query: MusicInsightQuery.Request,
        itunes: ITunesSong?,
        track: AudioDBTrack?,
        artist: AudioDBArtist?,
        album: AudioDBAlbum?,
        recording: MusicBrainzHit?,
        archiveCover: URL?,
        archiveImages: [MusicInsightImage] = [],
        background: String = "",
        grokipedia: String = "",
        albumBackground: String = "",
        wikipediaImages: [MusicInsightImage] = [],
        editorial: AppleMusicEditorial = .empty,
        creditLines: [MusicInsightCreditLine] = [],
        deezerImages: [MusicInsightImage] = []
    ) -> MusicInsightLoad {
        let itunesCover = itunes.flatMap { MusicInsightArtwork.itunesDisplayURL($0.artwork) }
        let audioImages = AudioDBParse.images(track: track, artist: artist, album: album, queryAlbum: query.album)
        let audioCover = audioImages.first(where: { $0.role == .cover })?.url
        var archive = archiveImages
        if archive.isEmpty, let archiveCover {
            archive = [MusicInsightImage(url: archiveCover, role: .cover, source: .musicBrainz)]
        }
        let images = MusicInsightArtwork.gallery(
            itunes: itunesCover,
            archive: archive,
            audioDB: audioImages,
            wikipedia: wikipediaImages,
            deezer: deezerImages,
            queryAlbum: query.album.isEmpty ? query.lookupAlbum : query.album
        )
        let cover = MusicInsightArtwork.preferredCover(from: images)
            ?? MusicInsightArtwork.cover(itunes: itunesCover, archive: archiveCover, audioDB: audioCover)
        let fanart = MusicInsightArtwork.preferredFanart(from: images)
            ?? MusicInsightArtwork.httpURL(artist?.fanart ?? "")
        let year = firstYear(itunes?.releaseDate, album?.year, recording?.date)
        let genre = firstText(itunes?.genre, album?.genre, artist?.genre)
        let editorialAlbum = AppleMusicEditorialParse.text(editorial.album)
        let editorialTrack = AppleMusicEditorialParse.distinct(AppleMusicEditorialParse.text(editorial.track), from: editorialAlbum)
        // Grokipedia / Wikipedia / TheAudioDB track prose only — Apple track editorial paints separately.
        let trackText = firstText(grokipedia, background, track?.description)
        let backgroundSource = MusicInsightBackgroundChrome.source(
            for: MusicInsightBackgroundChrome.branch(
                grokipedia: grokipedia,
                wikiExtract: background,
                audioDBDescription: track?.description ?? ""
            )
        )
        let catalogNotes = query.album.isEmpty || MusicInsightQuery.same(track?.album ?? "", query.album)
            ? (album?.description ?? "")
            : ""
        // Apple Music editorial wins the Album section; Wikipedia / TheAudioDB fill gaps.
        let albumText = distinct(firstText(editorialAlbum, albumBackground, catalogNotes), from: firstText(editorialTrack, trackText))
        let hasGrokipediaText = !grokipedia.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty
        let hasWikipediaText = !background.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty
            || !albumBackground.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty
        let made = MusicInsight(
            artist: query.artist,
            title: query.title,
            album: firstText(query.album, itunes?.album, recording?.album, track?.album),
            year: year,
            label: firstText(recording?.label, album?.label),
            genre: genre,
            style: firstText(album?.style, artist?.style),
            mood: firstText(album?.mood, artist?.mood),
            position: position(number: itunes?.trackNumber ?? 0, count: itunes?.trackCount ?? 0),
            biography: artist?.biography ?? "",
            albumNotes: albumText,
            background: trackText,
            backgroundSource: backgroundSource,
            editorialNotes: editorialAlbum,
            trackEditorial: editorialTrack,
            disambiguation: recording?.disambiguation ?? "",
            creditLines: creditLines,
            coverURL: cover,
            fanartURL: fanart,
            images: images,
            sources: sources(
                itunes: itunes,
                track: track,
                artist: artist,
                album: album,
                recording: recording,
                grokipedia: hasGrokipediaText,
                wikipedia: hasWikipediaText || !wikipediaImages.isEmpty,
                editorial: editorial.hasBody,
                deezer: !deezerImages.isEmpty
            )
        )
        if !made.hasBody { return .unavailable(artist: query.artist, title: query.title) }
        return .ready(made)
    }

    /// Hide an album write-up that repeats the track page word for word.
    static func distinct(_ text: String, from other: String) -> String {
        AppleMusicEditorialParse.distinct(text, from: other)
    }

    static func position(number: Int, count: Int) -> String {
        guard number > 0 else { return "" }
        return count > 0 ? "\(number) of \(count)" : "\(number)"
    }

    static func year(from raw: String?) -> String {
        guard let raw else { return "" }
        let digits = raw.prefix { $0.isASCII && $0.isNumber }.prefix(4)
        guard digits.count == 4, let value = Int(digits), (1_000...9_999).contains(value) else { return "" }
        return String(digits)
    }

    static func firstText(_ parts: String?...) -> String {
        for part in parts {
            guard let trimmed = part?.trimmingCharacters(in: .whitespacesAndNewlines), !trimmed.isEmpty else {
                continue
            }
            return trimmed
        }
        return ""
    }

    static func firstYear(_ parts: String?...) -> String {
        for part in parts {
            let y = year(from: part)
            if !y.isEmpty { return y }
        }
        return ""
    }

    static func sources(
        itunes: ITunesSong?,
        track: AudioDBTrack?,
        artist: AudioDBArtist?,
        album: AudioDBAlbum?,
        recording: MusicBrainzHit?,
        grokipedia: Bool = false,
        wikipedia: Bool = false,
        editorial: Bool = false,
        deezer: Bool = false
    ) -> [MusicInsightSource] {
        var result: [MusicInsightSource] = []
        if itunes != nil || editorial { result.append(.itunes) }
        if track != nil || artist != nil || album != nil { result.append(.audioDB) }
        if recording != nil { result.append(.musicBrainz) }
        if grokipedia { result.append(.grokipedia) }
        if wikipedia { result.append(.wikipedia) }
        if deezer { result.append(.deezer) }
        return result
    }
}

enum MusicInsightCreditMerge {
    /// Apple song-page names first, then MusicBrainz; same kind de-dupes folded names.
    static func lines(
        apple: [(MusicInsightCreditKind, String)] = [],
        brainz: [(MusicInsightCreditKind, String)] = [],
        pairs: [(MusicInsightCreditKind, String)] = []
    ) -> [MusicInsightCreditLine] {
        var names: [MusicInsightCreditKind: [String]] = [:]
        var seen: [MusicInsightCreditKind: Set<String>] = [:]
        for (kind, raw) in apple + brainz + pairs {
            let name = raw.trimmingCharacters(in: .whitespacesAndNewlines)
            let key = MusicInsightQuery.normalized(name)
            guard !name.isEmpty, !key.isEmpty, seen[kind, default: []].insert(key).inserted else { continue }
            names[kind, default: []].append(name)
        }
        return MusicInsightCreditKind.allCases.compactMap { kind in
            guard let people = names[kind], !people.isEmpty else { return nil }
            return MusicInsightCreditLine(kind: kind, names: people)
        }
    }

    static func pairs(from lines: [MusicInsightCreditLine]) -> [(MusicInsightCreditKind, String)] {
        lines.flatMap { line in line.names.map { (line.kind, $0) } }
    }

    static func hasWriting(_ lines: [MusicInsightCreditLine]) -> Bool {
        lines.contains { $0.kind.isWriting }
    }
}

struct MusicInsightCreditLine: Equatable, Sendable {
    var kind: MusicInsightCreditKind
    var names: [String]

    var line: String {
        let people = names.map { $0.trimmingCharacters(in: .whitespacesAndNewlines) }.filter { !$0.isEmpty }
        if people.isEmpty { return "" }
        return "\(kind.label) \u{2014} \(people.joined(separator: ", "))"
    }
}

enum MusicInsightCreditKind: String, CaseIterable, Equatable, Sendable {
    case songwriter
    case composer
    case lyricist
    case producer
    case engineer
    case mixing
    case vocals

    var label: String {
        switch self {
        case .songwriter: "Songwriter"
        case .composer: "Composer"
        case .lyricist: "Lyricist"
        case .producer: "Producer"
        case .engineer: "Engineer"
        case .mixing: "Mixing"
        case .vocals: "Vocals"
        }
    }

    var isWriting: Bool {
        switch self {
        case .songwriter, .composer, .lyricist: true
        case .producer, .engineer, .mixing, .vocals: false
        }
    }

    /// Map Apple `roleNames` / MusicBrainz relation `type` onto a Credits kind.
    /// More specific tokens win (`mixing engineer` is Mixing, not Engineer).
    static func parse(_ raw: String) -> MusicInsightCreditKind? {
        let role = MusicInsightQuery.asciiLowered(MusicInsightQuery.asciiTrimmed(raw))
        guard !role.isEmpty else { return nil }
        func has(_ token: String) -> Bool {
            role.range(of: token, options: .literal) != nil
        }
        if has("remix") || has("master") { return nil }
        if has("songwriter") || has("song writer") || role == "writer" || has("written by") { return .songwriter }
        if has("lyric") || has("librett") { return .lyricist }
        if has("compos") { return .composer }
        if has("produc") { return .producer }
        if has("mix") { return .mixing }
        if has("vocal") { return .vocals }
        if has("engineer") || role == "recording" || has("recorded by") { return .engineer }
        return nil
    }
}
