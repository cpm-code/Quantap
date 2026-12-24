@testable import Quantap
import SwiftUI
import Testing

@MainActor
final class MusicCardChromeMusicCardArtTests {
    isolated deinit {
        MusicCardArtModel.coverHTTPFetch = nil
        MusicInsightMemory.reset()
    }
}

extension MusicCardChromeMusicCardArtTests {
    @Test func musicCardArtChromeSizeImageDrivenNormalAndOutliers() {
        let maxSide = MusicCardArtChrome.maxSide
        let outlier = CGSize(width: maxSide, height: maxSide)
        let sizeRows: [(CGSize, CGFloat?, CGSize)] = [
            (.zero, nil, outlier),
            (CGSize(width: -1, height: 100), nil, outlier),
            (CGSize(width: 100, height: 0), nil, outlier),
            (CGSize(width: CGFloat.nan, height: 100), nil, outlier),
            (CGSize(width: 100, height: CGFloat.infinity), nil, outlier),
            (.zero, 0, .zero),
            (CGSize(width: 100, height: 100), 0, .zero),
            (CGSize(width: 600, height: 600), nil, CGSize(width: maxSide, height: maxSide)),
            (CGSize(width: 800, height: 400), 200, CGSize(width: 200, height: 100)),
            (CGSize(width: 300, height: 600), 200, CGSize(width: 100, height: 200)),
            (CGSize(width: 50, height: 50), 200, CGSize(width: 200, height: 200)),
            (CGSize(width: 10, height: 10), 0, .zero),
        ]
        for (image, max, want) in sizeRows {
            let got = max.map { MusicCardArtChrome.size(imageSize: image, maxSide: $0) }
                ?? MusicCardArtChrome.size(imageSize: image)
            #expect(got == want, "image=\(image) max=\(String(describing: max))")
        }
        #expect(MusicCardArtChrome.fitsWithinMax(imageSize: CGSize(width: 600, height: 600)))
        #expect(MusicCardArtChrome.fitsWithinMax(imageSize: CGSize(width: 800, height: 400)))
        #expect(MusicCardArtChrome.fitsWithinMax(imageSize: .zero))
        #expect(MusicCardArtChrome.fitsWithinMax(imageSize: CGSize(width: 10, height: 10), maxSide: 0), "zero budget + empty fit is within (degenerate) max")
        #expect(MusicCardArtChrome.fitsWithinMax(imageSize: CGSize(width: 50, height: 25), maxSide: 100))
    }

    @Test func musicCardArtChromeRowFlagsNormalAndOutliers() {
        let flagRows: [(Bool, Bool, Bool, Bool, CGFloat)] = [
            // empty, accessory → showsDetail, hugsCover, hopWeight
            (true, false, false, true, MusicCardArtChrome.hugHopRowWeight),
            (true, true, true, false, MusicCardArtChrome.flexibleHopRowWeight),
            (false, false, true, false, MusicCardArtChrome.flexibleHopRowWeight),
            (false, true, true, false, MusicCardArtChrome.flexibleHopRowWeight),
        ]
        for (empty, accessory, detail, hug, weight) in flagRows {
            #expect(MusicCardArtChrome.showsDetailColumn(rowsEmpty: empty, hasAccessory: accessory) == detail, "detail empty=\(empty) accessory=\(accessory)")
            #expect(MusicCardArtChrome.hugsCoverColumn(rowsEmpty: empty, hasAccessory: accessory) == hug, "hug empty=\(empty) accessory=\(accessory)")
            #expect(MusicCardArtChrome.hopRowWeight(rowsEmpty: empty, hasAccessory: accessory) == weight, "weight empty=\(empty) accessory=\(accessory)")
        }
        #expect(MusicCardArtChrome.isHugHopRowWeight(0))
        #expect(MusicCardArtChrome.isHugHopRowWeight(-1))
        #expect(!(MusicCardArtChrome.isHugHopRowWeight(0.01)))
        #expect(!(MusicCardArtChrome.isHugHopRowWeight(1)))
        #expect(!(MusicCardArtChrome.isHugHopRowWeight(2)))
    }

    @Test func stageCardRowLayoutColumnWidthsEveryBranch() {
        #expect(StageCardRowLayout.columnWidths(totalWidth: 100, spacing: 8, weights: [], hugIdeals: []) == [])

        let equal = StageCardRowLayout.columnWidths(totalWidth: 412, spacing: 12, weights: [1, 2, 1], hugIdeals: [0, 0, 0])
        #expect(equal.count == 3)
        // gaps 24 → avail 388; 1:2:1 → 97 / 194 / 97
        #expect(abs(equal[0] - 97) <= 0.001)
        #expect(abs(equal[1] - 194) <= 0.001)
        #expect(abs(equal[2] - 97) <= 0.001)
        let equalSum = equal.reduce(0, +)
        #expect(abs((equalSum + 12 * 2) - 412) <= 0.001)

        // Cover-alone Music hugs; Source+DSP (2) and DAC (1) share leftover.
        let hug = MusicCardArtChrome.hugWidth
        let rowWidth: CGFloat = 1_180
        let field = StageCardRowLayout.columnWidths(totalWidth: rowWidth, spacing: 12, weights: [0, 2, 1], hugIdeals: [hug, 0, 0])
        let equalWide = StageCardRowLayout.columnWidths(totalWidth: rowWidth, spacing: 12, weights: [1, 2, 1], hugIdeals: [0, 0, 0])
        #expect(abs(field[0] - hug) <= 0.001)
        let leftover = rowWidth - 12 * 2 - hug
        #expect(abs(field[1] - (leftover * 2 / 3)) <= 0.001)
        #expect(abs(field[2] - (leftover / 3)) <= 0.001)
        #expect(field[0] < equalWide[0], "Music no longer takes equal ~25%")
        #expect(field[1] > equalWide[1], "Source/DSP expand when Music hugs")
        #expect(field[2] > equalWide[2], "DAC expands when Music hugs")

        // Negative weight is hug.
        let neg = StageCardRowLayout.columnWidths(totalWidth: 300, spacing: 10, weights: [-2, 1], hugIdeals: [80, 0])
        #expect(abs(neg[0] - 80) <= 0.001)
        #expect(abs(neg[1] - (300 - 10 - 80)) <= 0.001)

        // Hugs larger than available — scale hugs; flexible get 0.
        let overflow = StageCardRowLayout.columnWidths(totalWidth: 100, spacing: 10, weights: [0, 1], hugIdeals: [200, 0])
        #expect(abs(overflow[0] - 90) <= 0.001)
        #expect(abs(overflow[1] - 0) <= 0.001)

        // All hug — scale into avail.
        let allHug = StageCardRowLayout.columnWidths(totalWidth: 220, spacing: 20, weights: [0, 0], hugIdeals: [100, 300])
        #expect(abs((allHug[0] + allHug[1]) - 200) <= 0.001)
        #expect(abs(allHug[0] - 50) <= 0.001)
        #expect(abs(allHug[1] - 150) <= 0.001)

        // All hug with zero ideals — split evenly.
        let zeroHug = StageCardRowLayout.columnWidths(totalWidth: 100, spacing: 0, weights: [0, 0], hugIdeals: [0, 0])
        #expect(abs(zeroHug[0] - 50) <= 0.001)
        #expect(abs(zeroHug[1] - 50) <= 0.001)

        // Single flexible column.
        let one = StageCardRowLayout.columnWidths(totalWidth: 500, spacing: 8, weights: [1], hugIdeals: [0])
        #expect(one == [500])

        // Single hug column.
        let oneHug = StageCardRowLayout.columnWidths(totalWidth: 500, spacing: 8, weights: [0], hugIdeals: [260])
        #expect(abs(oneHug[0] - 260) <= 0.001)
    }

    @Test func hopCardSliceGroupWeightAndFreedWidth() {
        #expect(HopCardSlice.width == 36)
        #expect(HopCardSlice.hideHelp == "Hide card")
        #expect(HopCardSlice.showHelp == "Show card")

        #expect(HopCardSlice.groupWeight(shown: 0, collapsed: 0) == 1)
        #expect(HopCardSlice.groupWeight(shown: -1, collapsed: 0) == 1)
        #expect(HopCardSlice.groupWeight(shown: 2, collapsed: 0) == 2)
        #expect(HopCardSlice.groupWeight(shown: 2, collapsed: 1) == 1)
        #expect(HopCardSlice.groupWeight(shown: 2, collapsed: 2) == 0)
        #expect(HopCardSlice.groupWeight(shown: 2, collapsed: 9) == 0)
        #expect(HopCardSlice.groupWeight(shown: 3, collapsed: -4) == 3)
        #expect(HopCardSlice.groupWeight(shown: 1, collapsed: 0) == 1)

        #expect(HopCardSlot.decode(nil) == [])
        #expect(HopCardSlot.decode(["nope", ""]) == [])
        #expect(HopCardSlot.decode(HopCardSlot.allCases.map(\.rawValue)) == Set(HopCardSlot.allCases))
        #expect(HopCardSlot.encode([.dac, .music, .tap]) == ["dac", "music", "tap"])
        #expect(HopCardSlot.encode([]) == [])

        let slice = HopCardSlice.width
        let open = StageCardRowLayout.columnWidths(
            totalWidth: 1_180,
            spacing: 12,
            weights: [0, 2, 1],
            hugIdeals: [MusicCardArtChrome.hugWidth, 0, 0]
        )
        // Music and the process group are slices. Output takes the leftover.
        let hidden = StageCardRowLayout.columnWidths(
            totalWidth: 1_180,
            spacing: 12,
            weights: [0, 0, 1],
            hugIdeals: [slice, slice + 8 + slice, 0]
        )
        #expect(abs(hidden[0] - slice) <= 0.001)
        #expect(abs(hidden[1] - (slice + 8 + slice)) <= 0.001)
        #expect(hidden[2] > open[2])

        // One slice inside a group: the sibling in that group grows.
        let pair = StageCardRowLayout.columnWidths(totalWidth: 400, spacing: 8, weights: [0, 1], hugIdeals: [slice, 0])
        #expect(abs(pair[0] - slice) <= 0.001)
        #expect(abs(pair[1] - (400 - 8 - slice)) <= 0.001)
        #expect(pair[1] > (400 - 8) / 2)
    }
}

@MainActor
extension MusicCardChromeMusicCardArtTests {
    private final class FetchCounter: @unchecked Sendable {
        var value = 0
    }

    private var itunesBody: Data {
        Data(
            #"{"results":[{"artistName":"The Weeknd","trackName":"Echoes of Silence","collectionName":"Trilogy","artworkUrl100":"https://example.com/100x100bb.jpg"}]}"#.utf8
        )
    }

    private var adeleBody: Data {
        Data(
            #"{"results":[{"artistName":"Adele","trackName":"Hello","collectionName":"25","artworkUrl100":"https://example.com/adele-100x100bb.jpg"}]}"#.utf8
        )
    }

    private var daftPunkBody: Data {
        Data(
            #"{"results":[{"artistName":"Daft Punk","trackName":"Get Lucky","collectionName":"RAM","artworkUrl100":"https://example.com/daft-100x100bb.jpg"}]}"#.utf8
        )
    }

    private var emptyItunesBody: Data {
        Data(#"{"results":[]}"#.utf8)
    }

    private final class FetchGate: @unchecked Sendable {
        private var continuation: CheckedContinuation<Void, Never>?
        private var opened = false

        func wait() async {
            if opened { return }
            await withCheckedContinuation { continuation = $0 }
        }

        func open() {
            opened = true
            continuation?.resume()
            continuation = nil
        }
    }

    @Test func followFetchesCoverWhenMemoryReadyHasNilCoverURL() async throws {
        let query = MusicInsightQuery.Request(artist: "The Weeknd", title: "Echoes of Silence", album: "Trilogy")
        let key = MusicInsightQuery.cacheKey(query)
        let ready = MusicInsight(
            artist: query.artist, title: query.title, album: query.album, year: "", label: "", genre: "",
            style: "", mood: "", position: "", biography: "", albumNotes: "",
            coverURL: nil, fanartURL: nil, sources: [.musicBrainz]
        )
        MusicInsightMemory.insert(.ready(ready), key: key)
        let body = itunesBody
        let fetches = FetchCounter()
        MusicCardArtModel.coverHTTPFetch = { _ in
            fetches.value += 1
            return MusicInsightHTTP(status: 200, body: body)
        }
        let model = MusicCardArtModel()
        model.follow(artist: query.artist, title: query.title, cardLine: "", album: query.album)
        try await waitUntil { model.coverURL != nil }
        #expect(fetches.value == 1)
        #expect(model.coverURL?.absoluteString == "https://example.com/1000x1000bb.jpg")
    }

    @Test func followSkipsFetchWhenMemoryReadyHasCoverURL() async throws {
        let cover = try #require(URL(string: "https://example.com/memory-cover.jpg"))
        let query = MusicInsightQuery.Request(artist: "The Weeknd", title: "Echoes of Silence", album: "Trilogy")
        let key = MusicInsightQuery.cacheKey(query)
        let ready = MusicInsight(
            artist: query.artist, title: query.title, album: query.album, year: "", label: "", genre: "",
            style: "", mood: "", position: "", biography: "", albumNotes: "",
            coverURL: cover, fanartURL: nil, sources: [.itunes]
        )
        MusicInsightMemory.insert(.ready(ready), key: key)
        let fetches = FetchCounter()
        MusicCardArtModel.coverHTTPFetch = { _ in
            fetches.value += 1
            return .failed
        }
        let model = MusicCardArtModel()
        model.follow(artist: query.artist, title: query.title, cardLine: "", album: query.album)
        try await Task.sleep(nanoseconds: 50_000_000)
        #expect(model.coverURL == cover)
        #expect(fetches.value == 0)
    }

    @Test func followRetriesCoverWhenSameKeyStillNil() async throws {
        let query = MusicInsightQuery.Request(artist: "The Weeknd", title: "Echoes of Silence", album: "Trilogy")
        let body = itunesBody
        let fetches = FetchCounter()
        MusicCardArtModel.coverHTTPFetch = { _ in
            fetches.value += 1
            return MusicInsightHTTP(status: 200, body: body)
        }
        let model = MusicCardArtModel()
        model.follow(artist: query.artist, title: query.title, cardLine: "", album: query.album)
        model.follow(artist: query.artist, title: query.title, cardLine: "", album: query.album)
        try await waitUntil { model.coverURL != nil }
        #expect(fetches.value >= 1)
    }

    @Test func followLeavesNilWhenItunesMissesAfterFetch() async throws {
        let query = MusicInsightQuery.Request(artist: "The Weeknd", title: "Echoes of Silence", album: "Trilogy")
        let key = MusicInsightQuery.cacheKey(query)
        let ready = MusicInsight(
            artist: query.artist, title: query.title, album: query.album, year: "", label: "", genre: "",
            style: "", mood: "", position: "", biography: "", albumNotes: "",
            coverURL: nil, fanartURL: nil, sources: []
        )
        MusicInsightMemory.insert(.ready(ready), key: key)
        let fetches = FetchCounter()
        let empty = emptyItunesBody
        MusicCardArtModel.coverHTTPFetch = { _ in
            fetches.value += 1
            return MusicInsightHTTP(status: 200, body: empty)
        }
        let model = MusicCardArtModel()
        model.follow(artist: query.artist, title: query.title, cardLine: "", album: query.album)
        try await waitUntil { fetches.value >= 2 }
        try await Task.sleep(nanoseconds: 30_000_000)
        #expect(model.coverURL == nil)

        model.follow(artist: query.artist, title: query.title, cardLine: "", album: query.album)
        model.follow(artist: query.artist, title: query.title, cardLine: "", album: query.album)
        try await Task.sleep(nanoseconds: 30_000_000)
        #expect(fetches.value == 2)

        let lateCover = try #require(URL(string: "https://example.com/late-cover.jpg"))
        var updated = ready
        updated.coverURL = lateCover
        MusicInsightMemory.insert(.ready(updated), key: key)
        model.follow(artist: query.artist, title: query.title, cardLine: "", album: query.album)
        #expect(model.coverURL == lateCover)
        #expect(fetches.value == 2)
    }

    @Test func followRetriesCoverAfterLookupFailure() async throws {
        let query = MusicInsightQuery.Request(artist: "The Weeknd", title: "Echoes of Silence", album: "Trilogy")
        let fetches = FetchCounter()
        let body = itunesBody
        MusicCardArtModel.coverHTTPFetch = { _ in
            fetches.value += 1
            if fetches.value <= 2 { return .failed }
            return MusicInsightHTTP(status: 200, body: body)
        }
        let model = MusicCardArtModel()
        model.follow(artist: query.artist, title: query.title, cardLine: "", album: query.album)
        try await waitUntil { fetches.value >= 2 }
        #expect(model.coverURL == nil)
        model.follow(artist: query.artist, title: query.title, cardLine: "", album: query.album)
        try await waitUntil { model.coverURL != nil }
        #expect(fetches.value >= 3)
    }

    @Test func followKeepsCoverWhenAlbumChangesUntilTheNewFetchLands() async throws {
        let first = MusicInsightQuery.Request(artist: "The Weeknd", title: "Echoes of Silence", album: "Trilogy")
        let second = MusicInsightQuery.Request(artist: "Adele", title: "Hello", album: "25")
        let firstBody = itunesBody
        let secondBody = adeleBody
        let gate = FetchGate()
        MusicCardArtModel.coverHTTPFetch = { request in
            if request.url?.absoluteString.contains("Adele") == true {
                await gate.wait()
                return MusicInsightHTTP(status: 200, body: secondBody)
            }
            return MusicInsightHTTP(status: 200, body: firstBody)
        }
        let model = MusicCardArtModel()
        model.follow(artist: first.artist, title: first.title, cardLine: "", album: first.album)
        try await waitUntil { model.coverURL != nil }
        let held = model.coverURL
        model.follow(artist: second.artist, title: second.title, cardLine: "", album: second.album)
        #expect(model.coverURL == held)
        gate.open()
        try await waitUntil { model.coverURL != held }
        #expect(model.coverURL?.absoluteString == "https://example.com/adele-1000x1000bb.jpg")
    }

    @Test func followClearsCoverOnlyWhenTheNewTrackHasNone() async throws {
        let first = MusicInsightQuery.Request(artist: "The Weeknd", title: "Echoes of Silence", album: "Trilogy")
        let second = MusicInsightQuery.Request(artist: "Adele", title: "Hello", album: "25")
        let firstBody = itunesBody
        let empty = emptyItunesBody
        MusicCardArtModel.coverHTTPFetch = { request in
            if request.url?.absoluteString.contains("Adele") == true {
                return MusicInsightHTTP(status: 200, body: empty)
            }
            return MusicInsightHTTP(status: 200, body: firstBody)
        }
        let model = MusicCardArtModel()
        model.follow(artist: first.artist, title: first.title, cardLine: "", album: first.album)
        try await waitUntil { model.coverURL != nil }
        model.follow(artist: second.artist, title: second.title, cardLine: "", album: second.album)
        try await waitUntil { model.coverURL == nil }
        #expect(model.coverURL == nil)
    }

    @Test func followKeepsCoverWhenTheNewTrackFetchFails() async throws {
        let first = MusicInsightQuery.Request(artist: "The Weeknd", title: "Echoes of Silence", album: "Trilogy")
        let second = MusicInsightQuery.Request(artist: "Adele", title: "Hello", album: "25")
        let firstBody = itunesBody
        MusicCardArtModel.coverHTTPFetch = { request in
            if request.url?.absoluteString.contains("Adele") == true {
                return .failed
            }
            return MusicInsightHTTP(status: 200, body: firstBody)
        }
        let model = MusicCardArtModel()
        model.follow(artist: first.artist, title: first.title, cardLine: "", album: first.album)
        try await waitUntil { model.coverURL != nil }
        let held = model.coverURL
        model.follow(artist: second.artist, title: second.title, cardLine: "", album: second.album)
        try await Task.sleep(nanoseconds: 80_000_000)
        #expect(model.coverURL == held)
    }

    @Test func followRetriesAfterTransportFailureAndThenShowsCover() async throws {
        let query = MusicInsightQuery.Request(artist: "The Weeknd", title: "Echoes of Silence", album: "Trilogy")
        let body = itunesBody
        let fetches = FetchCounter()
        MusicCardArtModel.coverHTTPFetch = { _ in
            fetches.value += 1
            if fetches.value <= 2 { return .failed }
            return MusicInsightHTTP(status: 200, body: body)
        }
        let model = MusicCardArtModel()
        model.follow(artist: query.artist, title: query.title, cardLine: "", album: query.album)
        try await waitUntil { fetches.value >= 2 }
        try await Task.sleep(nanoseconds: 30_000_000)
        #expect(model.coverURL == nil)
        model.follow(artist: query.artist, title: query.title, cardLine: "", album: query.album)
        try await waitUntil { model.coverURL != nil }
        #expect(model.coverURL?.absoluteString == "https://example.com/1000x1000bb.jpg")
    }

    @Test func followKeepsCoverWhenTitleArrivesBeforeAlbum() async throws {
        let first = MusicInsightQuery.Request(artist: "The Weeknd", title: "Echoes of Silence", album: "Trilogy")
        let firstBody = itunesBody
        MusicCardArtModel.coverHTTPFetch = { _ in
            MusicInsightHTTP(status: 200, body: firstBody)
        }
        let model = MusicCardArtModel()
        model.follow(artist: first.artist, title: first.title, cardLine: "", album: first.album)
        try await waitUntil { model.coverURL != nil }
        let held = model.coverURL
        model.follow(artist: "Adele", title: "Hello", cardLine: "", album: first.album)
        #expect(model.coverURL == held)
        let secondBody = adeleBody
        MusicCardArtModel.coverHTTPFetch = { _ in
            MusicInsightHTTP(status: 200, body: secondBody)
        }
        model.follow(artist: "Adele", title: "Hello", cardLine: "", album: "25")
        try await waitUntil { model.coverURL != held }
        #expect(model.coverURL?.absoluteString == "https://example.com/adele-1000x1000bb.jpg")
    }

    @Test func followKeepsCoverAcrossSameAlbumTrackChange() async throws {
        let first = MusicInsightQuery.Request(artist: "The Weeknd", title: "Echoes of Silence", album: "Trilogy")
        let body = itunesBody
        let fetches = FetchCounter()
        MusicCardArtModel.coverHTTPFetch = { _ in
            fetches.value += 1
            return MusicInsightHTTP(status: 200, body: body)
        }
        let model = MusicCardArtModel()
        model.follow(artist: first.artist, title: first.title, cardLine: "", album: first.album)
        try await waitUntil { model.coverURL != nil }
        let held = model.coverURL
        let fetchesAfterFirst = fetches.value
        model.follow(artist: first.artist, title: "The Morning", cardLine: "", album: first.album)
        try await Task.sleep(nanoseconds: 40_000_000)
        #expect(model.coverURL == held)
        #expect(fetches.value == fetchesAfterFirst)
    }

    @Test func followClearsCoverWhenTheTrackQueryDisappears() async throws {
        let query = MusicInsightQuery.Request(artist: "The Weeknd", title: "Echoes of Silence", album: "Trilogy")
        let body = itunesBody
        MusicCardArtModel.coverHTTPFetch = { _ in
            MusicInsightHTTP(status: 200, body: body)
        }
        let model = MusicCardArtModel()
        model.follow(artist: query.artist, title: query.title, cardLine: "", album: query.album)
        try await waitUntil { model.coverURL != nil }
        model.follow(artist: "", title: "", cardLine: "", album: "")
        #expect(model.coverURL == nil)
    }

    @Test func staleCoverFetchDoesNotOverwriteTheCurrentTrack() async throws {
        let first = MusicInsightQuery.Request(artist: "The Weeknd", title: "Echoes of Silence", album: "Trilogy")
        let second = MusicInsightQuery.Request(artist: "Adele", title: "Hello", album: "25")
        let third = MusicInsightQuery.Request(artist: "Daft Punk", title: "Get Lucky", album: "RAM")
        let firstBody = itunesBody
        let secondBody = adeleBody
        let thirdBody = daftPunkBody
        let gate = FetchGate()
        MusicCardArtModel.coverHTTPFetch = { request in
            let url = request.url?.absoluteString ?? ""
            if url.contains("Adele") {
                await gate.wait()
                return MusicInsightHTTP(status: 200, body: secondBody)
            }
            if url.contains("Daft") {
                return MusicInsightHTTP(status: 200, body: thirdBody)
            }
            return MusicInsightHTTP(status: 200, body: firstBody)
        }
        let model = MusicCardArtModel()
        model.follow(artist: first.artist, title: first.title, cardLine: "", album: first.album)
        try await waitUntil { model.coverURL != nil }
        model.follow(artist: second.artist, title: second.title, cardLine: "", album: second.album)
        model.follow(artist: third.artist, title: third.title, cardLine: "", album: third.album)
        try await waitUntil { model.coverURL?.absoluteString == "https://example.com/daft-1000x1000bb.jpg" }
        gate.open()
        try await Task.sleep(nanoseconds: 50_000_000)
        #expect(model.coverURL?.absoluteString == "https://example.com/daft-1000x1000bb.jpg")
    }

    struct CoverLookupCase: Sendable, CustomTestStringConvertible {
        var label: String
        var song: MusicInsightHTTP
        var album: MusicInsightHTTP?
        var wantFound: String?
        var wantMissing: Bool
        var wantFailed: Bool

        var testDescription: String {
            label
        }
    }

    @Test(arguments: [
        CoverLookupCase(
            label: "found",
            song: MusicInsightHTTP(
                status: 200,
                body: Data(#"{"results":[{"artistName":"The Weeknd","trackName":"Echoes of Silence","collectionName":"Trilogy","artworkUrl100":"https://example.com/100x100bb.jpg"}]}"#.utf8)
            ),
            album: nil,
            wantFound: "https://example.com/1000x1000bb.jpg",
            wantMissing: false,
            wantFailed: false
        ),
        CoverLookupCase(
            label: "missing",
            song: MusicInsightHTTP(status: 200, body: Data(#"{"results":[]}"#.utf8)),
            album: MusicInsightHTTP(status: 200, body: Data(#"{"results":[]}"#.utf8)),
            wantFound: nil,
            wantMissing: true,
            wantFailed: false
        ),
        CoverLookupCase(
            label: "failed", song: .failed, album: nil, wantFound: nil, wantMissing: false, wantFailed: true
        ),
        CoverLookupCase(
            label: "album-failed",
            song: MusicInsightHTTP(status: 200, body: Data(#"{"results":[]}"#.utf8)),
            album: .failed,
            wantFound: nil,
            wantMissing: false,
            wantFailed: true
        ),
        CoverLookupCase(
            label: "no-art",
            song: MusicInsightHTTP(
                status: 200,
                body: Data(#"{"results":[{"artistName":"The Weeknd","trackName":"Echoes of Silence","collectionName":"Trilogy","artworkUrl100":""}]}"#.utf8)
            ),
            album: nil,
            wantFound: nil,
            wantMissing: true,
            wantFailed: false
        ),
    ])
    func coverLookupSeparatesFoundMissingAndFailed(_ c: CoverLookupCase) async {
        let query = MusicInsightQuery.Request(artist: "The Weeknd", title: "Echoes of Silence", album: "Trilogy")
        let fetches = FetchCounter()
        let lookup = await MusicInsightClient.cover(query, country: "US") { _ in
            fetches.value += 1
            if fetches.value == 1 { return c.song }
            return c.album ?? .failed
        }
        switch lookup {
        case .found(let url):
            #expect(url.absoluteString == c.wantFound, "\(c.label)")
        case .missing:
            #expect(c.wantMissing, "\(c.label)")
        case .failed:
            #expect(c.wantFailed, "\(c.label)")
        }
    }

    private func waitUntil(
        timeout: TimeInterval = 2,
        _ predicate: @escaping () -> Bool
    ) async throws {
        let deadline = Date().addingTimeInterval(timeout)
        while Date() < deadline {
            if predicate() { return }
            try await Task.sleep(nanoseconds: 5_000_000)
        }
        Issue.record("condition not met before timeout")
    }
}
