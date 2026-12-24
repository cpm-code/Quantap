import Foundation
@testable import Quantap
import Testing

actor AlbumBadgeFetchStub {
    var songSearch = MusicInsightHTTP.failed
    var albumSearch = MusicInsightHTTP.failed
    var page = MusicInsightHTTP.failed
    var delayNanoseconds: UInt64 = 0
    private(set) var urls: [String] = []

    func setSongSearch(_ value: MusicInsightHTTP) {
        songSearch = value
    }

    func setAlbumSearch(_ value: MusicInsightHTTP) {
        albumSearch = value
    }

    func setPage(_ value: MusicInsightHTTP) {
        page = value
    }

    func setDelay(_ value: UInt64) {
        delayNanoseconds = value
    }

    func fetch(_ request: URLRequest) async -> MusicInsightHTTP {
        if delayNanoseconds > 0 {
            try? await Task.sleep(nanoseconds: delayNanoseconds)
        }
        let url = request.url?.absoluteString ?? ""
        urls.append(url)
        if url.contains("music.apple.com") { return page }
        if url.contains("itunes.apple.com") {
            if url.contains("limit=15") {
                return albumSearch
            }
            return songSearch
        }
        return .failed
    }

    func pageFetches() -> Int {
        urls.filter { $0.contains("music.apple.com") }.count
    }

    func itunesFetches() -> Int {
        urls.filter { $0.contains("itunes.apple.com") }.count
    }

    func albumFetches() -> Int {
        urls.filter { $0.contains("limit=15") }.count
    }
}

@Suite(.serialized)
struct AlbumBadgeLookupTests {
    private static let itunesHit = MusicInsightHTTP(
        status: 200,
        body: Data(#"""
        {"results":[{"artistName":"Pink Floyd","trackName":"Comfortably Numb","collectionName":"The Wall","collectionId":1065975633,"trackId":1065975634}]}
        """#.utf8)
    )
    private static let itunesSecondTrack = MusicInsightHTTP(
        status: 200,
        body: Data(#"""
        {"results":[{"artistName":"Pink Floyd","trackName":"Hey You","collectionName":"The Wall","collectionId":1065975633,"trackId":1065975635}]}
        """#.utf8)
    )
    private static let itunesEmpty = MusicInsightHTTP(status: 200, body: Data(#"{"results":[]}"#.utf8))
    private static let itunesNoCollection = MusicInsightHTTP(
        status: 200,
        body: Data(#"""
        {"results":[{"artistName":"Pink Floyd","trackName":"Comfortably Numb","collectionName":"The Wall","collectionId":0,"trackId":1065975634}]}
        """#.utf8)
    )
    private static let hiResJSON = MusicInsightHTTP(
        status: 200,
        body: Data(#"{"audioBadges":{"lossless":true,"hiResLossless":true,"dolbyAtmos":false}}"#.utf8)
    )
    private static let losslessJSON = MusicInsightHTTP(
        status: 200,
        body: Data(#"{"audioBadges":{"lossless":true,"hiResLossless":false}}"#.utf8)
    )
    private static let missingBadgesJSON = MusicInsightHTTP(
        status: 200,
        body: Data(#"{"editorialNotes":{"standard":"A long enough editorial paragraph for the album page."}}"#.utf8)
    )
    private static let hiResHTML = MusicInsightHTTP(
        status: 200,
        body: Data(#"""
        <html><script id="serialized-server-data">{"header":{"audioBadges":{"lossless":true,"hiResLossless":true}}}</script></html>
        """#.utf8)
    )

    struct ParseCase: Sendable {
        let payload: String
        let expected: AlbumBadgeHint
    }

    private static let parseCases: [ParseCase] = [
        ParseCase(payload: #"{"audioBadges":{"lossless":true,"hiResLossless":true}}"#, expected: .hiResLossless),
        ParseCase(payload: #"{"audioBadges":{"lossless":false,"hiResLossless":true}}"#, expected: .hiResLossless),
        ParseCase(payload: #"{"audioBadges":{"lossless":true,"hiResLossless":false}}"#, expected: .lossless),
        ParseCase(payload: #"{"audioBadges":{"lossless":true}}"#, expected: .lossless),
        ParseCase(payload: #"{"audioBadges":{"lossless":false,"hiResLossless":false}}"#, expected: .none),
        ParseCase(payload: #"{"audioBadges":{"dolbyAtmos":true}}"#, expected: .none),
        ParseCase(payload: #"{"editorialNotes":{"standard":"A long enough editorial paragraph for the album page."}}"#, expected: .none),
        ParseCase(payload: #"{"nested":{"audioBadges":{"hiResLossless":true}}}"#, expected: .hiResLossless),
        ParseCase(payload: #"[{"audioBadges":{"lossless":true,"hiResLossless":false}}]"#, expected: .lossless),
        ParseCase(payload: #"{"audioBadges":{"lossless":1,"hiResLossless":0}}"#, expected: .lossless),
        ParseCase(payload: #"{"audioBadges":{"hiResLossless":1}}"#, expected: .hiResLossless),
        ParseCase(payload: #"{"audioBadges":{"lossless":"true","hiResLossless":"false"}}"#, expected: .lossless),
        ParseCase(payload: #"{"audioBadges":{"lossless":"TRUE","hiResLossless":"1"}}"#, expected: .hiResLossless),
        ParseCase(payload: #"{"audioBadges":{"lossless":"0","hiResLossless":"false"}}"#, expected: .none),
        ParseCase(
            payload: #"<html><script id="serialized-server-data">{"header":{"audioBadges":{"lossless":true,"hiResLossless":true}}}</script></html>"#,
            expected: .hiResLossless
        ),
        ParseCase(
            payload: #"<html><script id="serialized-server-data">{"header":{"audioBadges":{"lossless":true,"hiResLossless":false}}}</script></html>"#,
            expected: .lossless
        ),
        ParseCase(payload: "", expected: .none),
        ParseCase(payload: "{", expected: .none),
        ParseCase(payload: "<html></html>", expected: .none),
    ]

    struct LookupCase: Sendable {
        let artist: String
        let title: String
        let album: String
        let country: String
        let songSearch: MusicInsightHTTP
        let albumSearch: MusicInsightHTTP
        let page: MusicInsightHTTP
        let expected: AlbumBadgeHint
        let pageFetches: Int
        let albumFetches: Int
    }

    private static let lookupCases: [LookupCase] = [
        LookupCase(
            artist: "Pink Floyd", title: "Comfortably Numb", album: "The Wall", country: "US",
            songSearch: itunesHit, albumSearch: .failed, page: hiResJSON,
            expected: .hiResLossless, pageFetches: 1, albumFetches: 0
        ),
        LookupCase(
            artist: "Pink Floyd", title: "Comfortably Numb", album: "The Wall", country: "GB",
            songSearch: itunesHit, albumSearch: .failed, page: losslessJSON,
            expected: .lossless, pageFetches: 1, albumFetches: 0
        ),
        LookupCase(
            artist: "Pink Floyd", title: "Comfortably Numb", album: "The Wall", country: "US",
            songSearch: itunesHit, albumSearch: .failed, page: hiResHTML,
            expected: .hiResLossless, pageFetches: 1, albumFetches: 0
        ),
        LookupCase(
            artist: "Pink Floyd", title: "Comfortably Numb", album: "The Wall", country: "US",
            songSearch: itunesHit, albumSearch: .failed, page: missingBadgesJSON,
            expected: .none, pageFetches: 1, albumFetches: 0
        ),
        LookupCase(
            artist: "Pink Floyd", title: "Comfortably Numb", album: "The Wall", country: "US",
            songSearch: .failed, albumSearch: .failed, page: hiResJSON,
            expected: .none, pageFetches: 0, albumFetches: 0
        ),
        LookupCase(
            artist: "Pink Floyd", title: "Comfortably Numb", album: "The Wall", country: "US",
            songSearch: MusicInsightHTTP(status: 500, body: Data("nope".utf8)),
            albumSearch: .failed, page: hiResJSON,
            expected: .none, pageFetches: 0, albumFetches: 0
        ),
        LookupCase(
            artist: "Pink Floyd", title: "Comfortably Numb", album: "The Wall", country: "US",
            songSearch: MusicInsightHTTP(status: 200, body: Data()),
            albumSearch: .failed, page: hiResJSON,
            expected: .none, pageFetches: 0, albumFetches: 0
        ),
        LookupCase(
            artist: "Pink Floyd", title: "Comfortably Numb", album: "The Wall", country: "US",
            songSearch: itunesEmpty, albumSearch: itunesHit, page: losslessJSON,
            expected: .lossless, pageFetches: 1, albumFetches: 1
        ),
        LookupCase(
            artist: "Pink Floyd", title: "Comfortably Numb", album: "The Wall", country: "US",
            songSearch: itunesEmpty, albumSearch: itunesEmpty, page: hiResJSON,
            expected: .none, pageFetches: 0, albumFetches: 1
        ),
        LookupCase(
            artist: "Pink Floyd", title: "Comfortably Numb", album: "The Wall", country: "US",
            songSearch: itunesEmpty, albumSearch: .failed, page: hiResJSON,
            expected: .none, pageFetches: 0, albumFetches: 2
        ),
        LookupCase(
            artist: "Pink Floyd", title: "Comfortably Numb", album: "The Wall", country: "US",
            songSearch: itunesNoCollection, albumSearch: .failed, page: hiResJSON,
            expected: .none, pageFetches: 0, albumFetches: 0
        ),
        LookupCase(
            artist: "Pink Floyd", title: "Comfortably Numb", album: "The Wall", country: "US",
            songSearch: itunesHit, albumSearch: .failed, page: .failed,
            expected: .none, pageFetches: 2, albumFetches: 0
        ),
        LookupCase(
            artist: "Pink Floyd", title: "Comfortably Numb", album: "The Wall", country: "US",
            songSearch: itunesHit, albumSearch: .failed,
            page: MusicInsightHTTP(status: 404, body: Data("missing".utf8)),
            expected: .none, pageFetches: 1, albumFetches: 0
        ),
        LookupCase(
            artist: "", title: "Comfortably Numb", album: "The Wall", country: "US",
            songSearch: itunesHit, albumSearch: .failed, page: hiResJSON,
            expected: .none, pageFetches: 0, albumFetches: 0
        ),
        LookupCase(
            artist: "Pink Floyd", title: "", album: "The Wall", country: "US",
            songSearch: itunesHit, albumSearch: .failed, page: hiResJSON,
            expected: .none, pageFetches: 0, albumFetches: 0
        ),
        LookupCase(
            artist: "apple music", title: "hi-res lossless preview", album: "", country: "US",
            songSearch: itunesHit, albumSearch: .failed, page: hiResJSON,
            expected: .none, pageFetches: 0, albumFetches: 0
        ),
        LookupCase(
            artist: "Pink Floyd", title: "Comfortably Numb", album: "", country: "US",
            songSearch: itunesEmpty, albumSearch: itunesHit, page: hiResJSON,
            expected: .none, pageFetches: 0, albumFetches: 0
        ),
    ]

    @Test(arguments: parseCases)
    func parseReadsBadgePayloads(_ c: ParseCase) {
        #expect(AlbumBadgeParse.hint(fromPage: Data(c.payload.utf8)) == c.expected)
    }

    @Test(arguments: lookupCases)
    func lookupMapsSearchAndPageOutcomes(_ c: LookupCase) async {
        await AlbumBadgeLookup.resetForTests()
        let stub = AlbumBadgeFetchStub()
        await stub.setSongSearch(c.songSearch)
        await stub.setAlbumSearch(c.albumSearch)
        await stub.setPage(c.page)
        let hint = await AlbumBadgeLookup.lookup(
            artist: c.artist,
            title: c.title,
            album: c.album,
            country: c.country,
            userAgent: "Quantap/test",
            fetch: { await stub.fetch($0) }
        )
        #expect(hint == c.expected)
        #expect(await stub.pageFetches() == c.pageFetches)
        #expect(await stub.albumFetches() == c.albumFetches)
        await AlbumBadgeLookup.resetForTests()
    }

    @Test(arguments: [
        (title: "Comfortably Numb", secondTitle: "Comfortably Numb"),
        (title: "Comfortably Numb", secondTitle: "Hey You"),
    ])
    func lookupDedupesQueryAndCollectionFetches(_ c: (title: String, secondTitle: String)) async {
        await AlbumBadgeLookup.resetForTests()
        let stub = AlbumBadgeFetchStub()
        await stub.setSongSearch(c.secondTitle == "Hey You" ? Self.itunesSecondTrack : Self.itunesHit)
        await stub.setPage(Self.hiResJSON)
        if c.secondTitle == "Hey You" {
            await stub.setSongSearch(Self.itunesHit)
            let first = await lookup(stub, title: "Comfortably Numb")
            await stub.setSongSearch(Self.itunesSecondTrack)
            let second = await lookup(stub, title: "Hey You")
            #expect(first == .hiResLossless)
            #expect(second == .hiResLossless)
        } else {
            let first = await lookup(stub, title: c.title)
            let second = await lookup(stub, title: c.secondTitle)
            #expect(first == .hiResLossless)
            #expect(second == .hiResLossless)
        }
        #expect(await stub.pageFetches() == 1)
        await AlbumBadgeLookup.resetForTests()
    }

    @Test func lookupRetriesAfterIncompleteSearchAndPage() async {
        await AlbumBadgeLookup.resetForTests()
        let stub = AlbumBadgeFetchStub()
        await stub.setSongSearch(.failed)
        await stub.setPage(Self.hiResJSON)
        #expect(await lookup(stub, title: "Comfortably Numb") == .none)
        #expect(
            await AlbumBadgeLookup.lookupOutcome(
                artist: "Pink Floyd",
                title: "Comfortably Numb",
                album: "The Wall",
                country: "US",
                userAgent: "Quantap/test",
                fetch: { await stub.fetch($0) }
            ) == .failed
        )
        await stub.setSongSearch(Self.itunesHit)
        #expect(await lookup(stub, title: "Comfortably Numb") == .hiResLossless)
        await AlbumBadgeLookup.resetForTests()

        await stub.setSongSearch(Self.itunesHit)
        await stub.setPage(.failed)
        #expect(await lookup(stub, title: "Comfortably Numb") == .none)
        #expect(
            await AlbumBadgeLookup.lookupOutcome(
                artist: "Pink Floyd",
                title: "Comfortably Numb",
                album: "The Wall",
                country: "US",
                userAgent: "Quantap/test",
                fetch: { await stub.fetch($0) }
            ) == .failed
        )
        await stub.setPage(Self.losslessJSON)
        #expect(await lookup(stub, title: "Comfortably Numb") == .lossless)
        await AlbumBadgeLookup.resetForTests()
    }

    @Test func lookupCoalescesInFlightFetches() async {
        await AlbumBadgeLookup.resetForTests()
        let stub = AlbumBadgeFetchStub()
        await stub.setSongSearch(Self.itunesHit)
        await stub.setPage(Self.hiResJSON)
        await stub.setDelay(30_000_000)
        async let first = lookup(stub, title: "Comfortably Numb")
        async let second = lookup(stub, title: "Comfortably Numb")
        let hints = await (first, second)
        #expect(hints.0 == .hiResLossless)
        #expect(hints.1 == .hiResLossless)
        #expect(await stub.pageFetches() == 1)
        #expect(await stub.itunesFetches() == 1)
        await AlbumBadgeLookup.resetForTests()
    }

    @Test func matchPrefersExactEditionAndDurationOverFirstHit() throws {
        let payload = Data(#"""
        {"results":[
          {"artistName":"Ozzy Osbourne","trackName":"Crazy Train","collectionName":"Blizzard of Ozz","collectionId":111,"trackId":1,"trackTimeMillis":290000},
          {"artistName":"Ozzy Osbourne","trackName":"Crazy Train (Live from Blizzard of Ozz Tour)","collectionName":"Blizzard of Ozz (40th Anniversary Expanded Edition)","collectionId":222,"trackId":2,"trackTimeMillis":328140},
          {"artistName":"Ozzy Osbourne","trackName":"Crazy Train","collectionName":"Blizzard of Ozz (40th Anniversary Expanded Edition)","collectionId":222,"trackId":3,"trackTimeMillis":293183}
        ]}
        """#.utf8)
        let songs = ITunesSearchParse.songs(from: payload)
        let query = MusicInsightQuery.Request(
            artist: "Ozzy Osbourne",
            title: "Crazy Train",
            album: "Blizzard of Ozz (40th Anniversary Expanded Edition)",
            durationMs: 293_000
        )
        let hit = ITunesSearchParse.match(songs, query: query)
        #expect(hit?.collectionID == 222)
        #expect(hit?.trackID == 3)
        #expect(try ITunesSearchParse.hasExactEditionMatch(#require(hit), query: query))
    }

    @Test func matchPrefersExactTitleEditionAndFallsBackToLooseAlbum() throws {
        let payload = Data(#"""
        {"results":[
          {"artistName":"Bryan Adams","trackName":"Summer of '69","collectionName":"Classic","collectionId":333,"trackId":10,"trackTimeMillis":216053},
          {"artistName":"Bryan Adams","trackName":"Summer of 69 (Classic Version)","collectionName":"Classic","collectionId":444,"trackId":11,"trackTimeMillis":248551}
        ]}
        """#.utf8)
        let songs = ITunesSearchParse.songs(from: payload)
        let classicQuery = MusicInsightQuery.Request(
            artist: "Bryan Adams",
            title: "Summer of 69 (Classic Version)",
            album: "Classic",
            durationMs: 248_000
        )
        let hit = ITunesSearchParse.match(songs, query: classicQuery)
        #expect(hit?.collectionID == 444)
        #expect(hit?.trackID == 11)

        // Loose fallback when only the non-edition album is returned
        let strippedOnly = Data(#"""
        {"results":[
          {"artistName":"Ozzy Osbourne","trackName":"Crazy Train","collectionName":"Blizzard of Ozz","collectionId":111,"trackId":1,"trackTimeMillis":290000}
        ]}
        """#.utf8)
        let editionQuery = MusicInsightQuery.Request(
            artist: "Ozzy Osbourne",
            title: "Crazy Train",
            album: "Blizzard of Ozz (40th Anniversary Expanded Edition)",
            durationMs: 293_000
        )
        let looseHit = ITunesSearchParse.match(ITunesSearchParse.songs(from: strippedOnly), query: editionQuery)
        #expect(looseHit?.collectionID == 111)
        #expect(try !ITunesSearchParse.hasExactEditionMatch(#require(looseHit), query: editionQuery))
    }

    @Test func lookupDoesNotCollideDistinctEditionsInCache() async {
        await AlbumBadgeLookup.resetForTests()
        let stub = AlbumBadgeFetchStub()
        let basePayload = MusicInsightHTTP(
            status: 200,
            body: Data(#"""
            {"results":[
              {"artistName":"Ozzy Osbourne","trackName":"Crazy Train","collectionName":"Blizzard of Ozz","collectionId":1001,"trackId":1,"trackTimeMillis":290000},
              {"artistName":"Ozzy Osbourne","trackName":"Crazy Train","collectionName":"Blizzard of Ozz (40th Anniversary Expanded Edition)","collectionId":2002,"trackId":2,"trackTimeMillis":293183}
            ]}
            """#.utf8)
        )
        await stub.setSongSearch(basePayload)
        await stub.setPage(Self.losslessJSON)
        let baseHint = await AlbumBadgeLookup.lookup(
            artist: "Ozzy Osbourne",
            title: "Crazy Train",
            album: "Blizzard of Ozz",
            durationMs: 290_000,
            country: "GB",
            userAgent: "Quantap/test",
            fetch: { await stub.fetch($0) }
        )
        await stub.setPage(Self.hiResJSON)
        let expandedHint = await AlbumBadgeLookup.lookup(
            artist: "Ozzy Osbourne",
            title: "Crazy Train",
            album: "Blizzard of Ozz (40th Anniversary Expanded Edition)",
            durationMs: 293_000,
            country: "GB",
            userAgent: "Quantap/test",
            fetch: { await stub.fetch($0) }
        )
        #expect(baseHint == .lossless)
        #expect(expandedHint == .hiResLossless)
        #expect(await stub.pageFetches() == 2)
        await AlbumBadgeLookup.resetForTests()
    }

    @Test func resolveItunesSongFallsBackToCollectionTracklistLookup() async {
        #expect(MusicInsightEndpoint.itunesAlbumLookup(collectionID: 0, country: "US") == nil)
        #expect(
            MusicInsightEndpoint.itunesAlbumLookup(collectionID: 1_065_973_699, country: "US")?.absoluteString
                == "https://itunes.apple.com/lookup?id=1065973699&entity=song&country=US"
        )
        let primaryData = Data(#"""
        {"results":[
          {"artistName":"Roger Waters","trackName":"Speak to Me","collectionName":"The Dark Side of the Moon Redux","collectionId":999,"trackId":9991,"artworkUrl100":"https://example.com/redux/100x100bb.jpg"}
        ]}
        """#.utf8)
        let albumSearchData = Data(#"""
        {"results":[
          {"artistName":"Pink Floyd","trackName":"Brain Damage","collectionName":"The Dark Side of the Moon (50th Anniversary) [Remastered]","collectionId":1665303755,"trackId":1665304200,"artworkUrl100":"https://example.com/50th/100x100bb.jpg"},
          {"artistName":"Pink Floyd","trackName":"Brain Damage","collectionName":"The Dark Side of the Moon","collectionId":1065973699,"trackId":1065973715,"artworkUrl100":"https://example.com/orig/100x100bb.jpg"}
        ]}
        """#.utf8)
        let collectionLookupData = Data(#"""
        {"results":[
          {"wrapperType":"collection","artistName":"Pink Floyd","collectionName":"The Dark Side of the Moon","collectionId":1065973699},
          {"wrapperType":"track","artistName":"Pink Floyd","trackName":"Speak to Me","collectionName":"The Dark Side of the Moon","collectionId":1065973699,"trackId":1065973702,"trackTimeMillis":64333,"artworkUrl100":"https://example.com/orig/100x100bb.jpg"}
        ]}
        """#.utf8)

        let query = MusicInsightQuery.Request(
            artist: "Pink Floyd",
            title: "Speak to Me",
            album: "The Dark Side of the Moon",
            durationMs: 64_333
        )
        let result = await MusicInsightClient.resolveItunesSong(
            query: query,
            country: "US",
            primaryData: primaryData
        ) { req in
            let url = req.url?.absoluteString ?? ""
            if url.contains("limit=15") {
                return MusicInsightHTTP(status: 200, body: albumSearchData)
            }
            if url.contains("/lookup?id=1065973699&entity=song") {
                return MusicInsightHTTP(status: 200, body: collectionLookupData)
            }
            return .failed
        }
        guard case .found(let song) = result else {
            Issue.record("expected tracklist lookup fallback to find Speak to Me")
            return
        }
        #expect(song.collectionID == 1_065_973_699)
        #expect(song.trackID == 1_065_973_702)
        #expect(song.title == "Speak to Me")
        #expect(song.artwork == "https://example.com/orig/100x100bb.jpg")
    }

    @Test func catalogCoordinatorUpgradesDurationBlindCacheAndSharesAlbumPage() async {
        await MusicCatalogCoordinator.shared.reset()
        let stub = AlbumBadgeFetchStub()
        let payload = MusicInsightHTTP(
            status: 200,
            body: Data(#"""
            {"results":[
              {"artistName":"Bryan Adams","trackName":"Summer of 69","collectionName":"Classic","collectionId":111,"trackId":1,"trackTimeMillis":216000},
              {"artistName":"Bryan Adams","trackName":"Summer of 69","collectionName":"Classic","collectionId":222,"trackId":2,"trackTimeMillis":248000}
            ]}
            """#.utf8)
        )
        await stub.setSongSearch(payload)
        let blindQuery = MusicInsightQuery.Request(artist: "Bryan Adams", title: "Summer of 69", album: "Classic", durationMs: 0)
        let blind = await MusicCatalogCoordinator.shared.resolveSong(query: blindQuery, country: "US") { await stub.fetch($0) }
        guard case .found(let blindSong) = blind else {
            Issue.record("expected blind hit")
            return
        }
        #expect(blindSong.collectionID == 111)

        let timedQuery = MusicInsightQuery.Request(artist: "Bryan Adams", title: "Summer of 69", album: "Classic", durationMs: 248_000)
        let timed = await MusicCatalogCoordinator.shared.resolveSong(query: timedQuery, country: "US") { await stub.fetch($0) }
        guard case .found(let timedSong) = timed else {
            Issue.record("expected timed hit")
            return
        }
        #expect(timedSong.collectionID == 222)

        let pagePayload = MusicInsightHTTP(
            status: 200,
            body: Data(#"""
            {"audioBadges":{"lossless":true,"hiResLossless":true},"editorialNotes":{"standard":"A classic 1984 rock anthem re-recorded in studio hi-res."}}
            """#.utf8)
        )
        await stub.setPage(pagePayload)
        let first = await MusicCatalogCoordinator.shared.resolveAlbumPage(
            collectionID: 222,
            country: "US",
            userAgent: "Quantap/test"
        ) { await stub.fetch($0) }
        let second = await MusicCatalogCoordinator.shared.resolveAlbumPage(
            collectionID: 222,
            country: "US",
            userAgent: "Quantap/test"
        ) { await stub.fetch($0) }
        #expect(first.completed && second.completed)
        #expect(first.page.hint == .hiResLossless)
        #expect(first.page.editorial.album.contains("1984 rock anthem"))
        #expect(second.page == first.page)
        #expect(await stub.pageFetches() == 1)
        await MusicCatalogCoordinator.shared.reset()
    }

    private func lookup(_ stub: AlbumBadgeFetchStub, title: String) async -> AlbumBadgeHint {
        await AlbumBadgeLookup.lookup(
            artist: "Pink Floyd",
            title: title,
            album: "The Wall",
            country: "US",
            userAgent: "Quantap/test",
            fetch: { await stub.fetch($0) }
        )
    }
}
