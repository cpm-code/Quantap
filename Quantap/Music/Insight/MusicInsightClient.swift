import Foundation

enum MusicInsightClient {
    static func load(
        _ query: MusicInsightQuery.Request,
        country: String,
        userAgent: String,
        fetch: @escaping @Sendable (URLRequest) async -> MusicInsightHTTP
    ) async -> MusicInsightLoad {
        let itunesOriginURL = MusicInsightEndpoint.itunesSearch(query, country: country)
        let trackOriginURL = MusicInsightEndpoint.audioDBTrack(query)
        let artistOriginURL = MusicInsightEndpoint.audioDBArtist(query)
        guard MusicInsightLoadDoor.primaryURLsReady(
                  hasItunes: itunesOriginURL != nil,
                  hasTrack: trackOriginURL != nil,
                  hasArtist: artistOriginURL != nil
              ),
              let itunesURL = itunesOriginURL,
              let trackURL = trackOriginURL,
              let artistURL = artistOriginURL else {
            return .transport(artist: query.artist, title: query.title)
        }
        let checkedFetch: @Sendable (URLRequest) async -> MusicInsightHTTP = { request in
            guard !Task.isCancelled else { return .failed }
            return await fetch(request)
        }
        async let itunesHTTP = checkedFetch(URLRequest(url: itunesURL))
        async let trackHTTP = checkedFetch(URLRequest(url: trackURL))
        async let artistHTTP = checkedFetch(URLRequest(url: artistURL))
        async let grokipediaTask = grokipediaExtract(query: query, userAgent: userAgent, fetch: checkedFetch)
        let brainRequest = MusicInsightEndpoint.musicBrainzRequest(query, userAgent: userAgent)
        async let brainHTTP: MusicInsightHTTP = {
            guard let brainRequest else { return .failed }
            return await checkedFetch(brainRequest)
        }()
        let itunesBody = await itunesHTTP
        let trackBody = await trackHTTP
        let artistBody = await artistHTTP
        let brainBody = await brainHTTP
        if Task.isCancelled {
            return .transport(artist: query.artist, title: query.title)
        }
        let song = ITunesSearchParse.match(ITunesSearchParse.songs(from: itunesBody.ok ?? Data()), query: query)
        let audioTrack = AudioDBParse.track(from: trackBody.ok ?? Data())
        let audioArtist = AudioDBParse.artist(from: artistBody.ok ?? Data())
        let recording = MusicBrainzParse.hit(from: brainBody.ok ?? Data(), query: query)
        if Task.isCancelled {
            return .transport(artist: query.artist, title: query.title)
        }
        let itunesCover = song.flatMap { MusicInsightArtwork.itunesDisplayURL($0.artwork) }
        let albumName = MusicInsightMerge.firstText(query.album, song?.album, recording?.album, audioTrack?.album)
        async let audioAlbumTask: AudioDBAlbum? = {
            guard let albumURL = MusicInsightEndpoint.audioDBAlbum(id: audioTrack?.albumID ?? "") else { return nil }
            let albumHTTP = await checkedFetch(URLRequest(url: albumURL))
            return AudioDBParse.album(from: albumHTTP.ok ?? Data())
        }()
        async let archivePackTask = archiveArtwork(
            releaseGroupID: recording?.releaseGroupID ?? "",
            releaseAlbum: query.album,
            needFrontProbe: itunesCover == nil,
            fetch: checkedFetch
        )
        async let wikiAlbumTask = wikipediaAlbumPage(
            artist: query.artist,
            album: albumName,
            releaseGroupID: recording?.releaseGroupID ?? "",
            userAgent: userAgent,
            fetch: checkedFetch
        )
        async let editorialTask = appleMusicEditorial(
            collectionID: song?.collectionID ?? 0,
            country: country,
            userAgent: userAgent,
            fetch: checkedFetch
        )
        async let songCreditsTask = appleMusicSongCredits(
            trackID: song?.trackID ?? 0,
            country: country,
            userAgent: userAgent,
            fetch: checkedFetch
        )
        async let relationsTask = musicBrainzRecordingRelations(
            recordingID: recording?.id ?? "",
            userAgent: userAgent,
            fetch: checkedFetch
        )
        async let deezerTask = MusicInsightFanartDeezerClient.deezerImages(
            query: query,
            userAgent: userAgent,
            fetch: checkedFetch
        )
        let relations = await relationsTask
        let wikiTrack = await wikipediaPage(
            query: query,
            recordingID: "",
            wikipediaTitle: relations.wikipediaTitle,
            userAgent: userAgent,
            fetch: checkedFetch
        )
        let audioAlbum = await audioAlbumTask
        let archivePack = await archivePackTask
        let wikiAlbum = await wikiAlbumTask
        let grokipedia = await grokipediaTask
        let editorial = await editorialTask
        let appleCredits = await songCreditsTask
        let deezer = await deezerTask
        if Task.isCancelled {
            return .transport(artist: query.artist, title: query.title)
        }
        // Credits: Apple only when iTunes song is album-same (match already gates);
        // MB only when recording notes identity is solid. Empty beats wrong-cut merge.
        let applePairs: [(MusicInsightCreditKind, String)] =
            MusicInsightLoadDoor.useAppleCredits(hasItunesSong: song != nil)
                ? MusicInsightCreditMerge.pairs(from: appleCredits)
                : []
        let brainzPairs: [(MusicInsightCreditKind, String)] =
            MusicInsightLoadDoor.useBrainzCredits(notesIdentitySolid: recording?.notesIdentitySolid == true)
                ? MusicInsightCreditMerge.pairs(from: relations.credits)
                : []
        let creditLines = MusicInsightCreditMerge.lines(apple: applePairs, brainz: brainzPairs)
        let wikiImages = wikiTrack.images + wikiAlbum.images
        let merged = MusicInsightMerge.insight(
            query: query,
            itunes: song,
            track: audioTrack,
            artist: audioArtist,
            album: audioAlbum,
            recording: recording,
            archiveCover: archivePack.front,
            archiveImages: archivePack.images,
            background: wikiTrack.extract,
            grokipedia: grokipedia,
            albumBackground: wikiAlbum.extract,
            wikipediaImages: wikiImages,
            editorial: editorial,
            creditLines: creditLines,
            deezerImages: deezer
        )
        if case .unavailable = merged,
           !MusicInsightLoadDoor.cachesCompletedMiss([itunesBody, trackBody, artistBody]) {
            return .transport(artist: query.artist, title: query.title)
        }
        return merged
    }
}
