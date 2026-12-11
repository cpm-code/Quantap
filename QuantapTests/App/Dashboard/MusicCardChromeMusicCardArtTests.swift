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
        MusicCardArtModel.coverHTTPFetch = { _ in
            fetches.value += 1
            return .failed
        }
        let model = MusicCardArtModel()
        model.follow(artist: query.artist, title: query.title, cardLine: "", album: query.album)
        try await waitUntil { fetches.value == 1 }
        try await Task.sleep(nanoseconds: 30_000_000)
        #expect(model.coverURL == nil)

        // Live-scroll end or repeated follow for the same missed key must not trigger an HTTP retry storm.
        model.follow(artist: query.artist, title: query.title, cardLine: "", album: query.album)
        model.follow(artist: query.artist, title: query.title, cardLine: "", album: query.album)
        try await Task.sleep(nanoseconds: 30_000_000)
        #expect(fetches.value == 1)

        // If Notes/MusicInsightMemory later populates a cover for the same key, follow adopts it immediately.
        let lateCover = try #require(URL(string: "https://example.com/late-cover.jpg"))
        var updated = ready
        updated.coverURL = lateCover
        MusicInsightMemory.insert(.ready(updated), key: key)
        model.follow(artist: query.artist, title: query.title, cardLine: "", album: query.album)
        #expect(model.coverURL == lateCover)
        #expect(fetches.value == 1)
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
