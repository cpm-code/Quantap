@testable import Quantap
import SwiftUI
import XCTest

@MainActor
final class MusicCardChromeMusicCardArtTests: XCTestCase {
    override func tearDown() {
        MainActor.assumeIsolated {
            MusicCardArtModel.coverHTTPFetch = nil
            MusicInsightMemory.reset()
        }
        super.tearDown()
    }
}

extension MusicCardChromeMusicCardArtTests {
    func testMusicCardArtChromeSizeImageDrivenNormalAndOutliers() {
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
            XCTAssertEqual(got, want, "image=\(image) max=\(String(describing: max))")
        }
        XCTAssertTrue(MusicCardArtChrome.fitsWithinMax(imageSize: CGSize(width: 600, height: 600)))
        XCTAssertTrue(MusicCardArtChrome.fitsWithinMax(imageSize: CGSize(width: 800, height: 400)))
        XCTAssertTrue(MusicCardArtChrome.fitsWithinMax(imageSize: .zero))
        XCTAssertTrue(
            MusicCardArtChrome.fitsWithinMax(imageSize: CGSize(width: 10, height: 10), maxSide: 0),
            "zero budget + empty fit is within (degenerate) max"
        )
        XCTAssertTrue(MusicCardArtChrome.fitsWithinMax(imageSize: CGSize(width: 50, height: 25), maxSide: 100))
    }

    func testMusicCardArtChromeRowFlagsNormalAndOutliers() {
        let flagRows: [(Bool, Bool, Bool, Bool, CGFloat)] = [
            // empty, accessory → showsDetail, hugsCover, hopWeight
            (true, false, false, true, MusicCardArtChrome.hugHopRowWeight),
            (true, true, true, false, MusicCardArtChrome.flexibleHopRowWeight),
            (false, false, true, false, MusicCardArtChrome.flexibleHopRowWeight),
            (false, true, true, false, MusicCardArtChrome.flexibleHopRowWeight),
        ]
        for (empty, accessory, detail, hug, weight) in flagRows {
            XCTAssertEqual(
                MusicCardArtChrome.showsDetailColumn(rowsEmpty: empty, hasAccessory: accessory),
                detail,
                "detail empty=\(empty) accessory=\(accessory)"
            )
            XCTAssertEqual(
                MusicCardArtChrome.hugsCoverColumn(rowsEmpty: empty, hasAccessory: accessory),
                hug,
                "hug empty=\(empty) accessory=\(accessory)"
            )
            XCTAssertEqual(
                MusicCardArtChrome.hopRowWeight(rowsEmpty: empty, hasAccessory: accessory),
                weight,
                "weight empty=\(empty) accessory=\(accessory)"
            )
        }
        XCTAssertTrue(MusicCardArtChrome.isHugHopRowWeight(0))
        XCTAssertTrue(MusicCardArtChrome.isHugHopRowWeight(-1))
        XCTAssertFalse(MusicCardArtChrome.isHugHopRowWeight(0.01))
        XCTAssertFalse(MusicCardArtChrome.isHugHopRowWeight(1))
        XCTAssertFalse(MusicCardArtChrome.isHugHopRowWeight(2))
    }

    func testStageCardRowLayoutColumnWidthsEveryBranch() {
        XCTAssertEqual(StageCardRowLayout.columnWidths(totalWidth: 100, spacing: 8, weights: [], hugIdeals: []), [])

        let equal = StageCardRowLayout.columnWidths(totalWidth: 412, spacing: 12, weights: [1, 2, 1], hugIdeals: [0, 0, 0])
        XCTAssertEqual(equal.count, 3)
        // gaps 24 → avail 388; 1:2:1 → 97 / 194 / 97
        XCTAssertEqual(equal[0], 97, accuracy: 0.001)
        XCTAssertEqual(equal[1], 194, accuracy: 0.001)
        XCTAssertEqual(equal[2], 97, accuracy: 0.001)
        XCTAssertEqual(equal.reduce(0, +) + 12 * 2, 412, accuracy: 0.001)

        // Cover-alone Music hugs; Source+DSP (2) and DAC (1) share leftover.
        let hug = MusicCardArtChrome.hugWidth
        let rowWidth: CGFloat = 1_180
        let field = StageCardRowLayout.columnWidths(totalWidth: rowWidth, spacing: 12, weights: [0, 2, 1], hugIdeals: [hug, 0, 0])
        let equalWide = StageCardRowLayout.columnWidths(totalWidth: rowWidth, spacing: 12, weights: [1, 2, 1], hugIdeals: [0, 0, 0])
        XCTAssertEqual(field[0], hug, accuracy: 0.001)
        let leftover = rowWidth - 12 * 2 - hug
        XCTAssertEqual(field[1], leftover * 2 / 3, accuracy: 0.001)
        XCTAssertEqual(field[2], leftover / 3, accuracy: 0.001)
        XCTAssertLessThan(field[0], equalWide[0], "Music no longer takes equal ~25%")
        XCTAssertGreaterThan(field[1], equalWide[1], "Source/DSP expand when Music hugs")
        XCTAssertGreaterThan(field[2], equalWide[2], "DAC expands when Music hugs")

        // Negative weight is hug.
        let neg = StageCardRowLayout.columnWidths(totalWidth: 300, spacing: 10, weights: [-2, 1], hugIdeals: [80, 0])
        XCTAssertEqual(neg[0], 80, accuracy: 0.001)
        XCTAssertEqual(neg[1], 300 - 10 - 80, accuracy: 0.001)

        // Hugs larger than available — scale hugs; flexible get 0.
        let overflow = StageCardRowLayout.columnWidths(totalWidth: 100, spacing: 10, weights: [0, 1], hugIdeals: [200, 0])
        XCTAssertEqual(overflow[0], 90, accuracy: 0.001)
        XCTAssertEqual(overflow[1], 0, accuracy: 0.001)

        // All hug — scale into avail.
        let allHug = StageCardRowLayout.columnWidths(totalWidth: 220, spacing: 20, weights: [0, 0], hugIdeals: [100, 300])
        XCTAssertEqual(allHug[0] + allHug[1], 200, accuracy: 0.001)
        XCTAssertEqual(allHug[0], 50, accuracy: 0.001)
        XCTAssertEqual(allHug[1], 150, accuracy: 0.001)

        // All hug with zero ideals — split evenly.
        let zeroHug = StageCardRowLayout.columnWidths(totalWidth: 100, spacing: 0, weights: [0, 0], hugIdeals: [0, 0])
        XCTAssertEqual(zeroHug[0], 50, accuracy: 0.001)
        XCTAssertEqual(zeroHug[1], 50, accuracy: 0.001)

        // Single flexible column.
        let one = StageCardRowLayout.columnWidths(totalWidth: 500, spacing: 8, weights: [1], hugIdeals: [0])
        XCTAssertEqual(one, [500])

        // Single hug column.
        let oneHug = StageCardRowLayout.columnWidths(totalWidth: 500, spacing: 8, weights: [0], hugIdeals: [260])
        XCTAssertEqual(oneHug[0], 260, accuracy: 0.001)
    }

    func testHopCardSliceGroupWeightAndFreedWidth() {
        XCTAssertEqual(HopCardSlice.width, 36)
        XCTAssertEqual(HopCardSlice.hideHelp, "Hide card")
        XCTAssertEqual(HopCardSlice.showHelp, "Show card")

        XCTAssertEqual(HopCardSlice.groupWeight(shown: 0, collapsed: 0), 1)
        XCTAssertEqual(HopCardSlice.groupWeight(shown: -1, collapsed: 0), 1)
        XCTAssertEqual(HopCardSlice.groupWeight(shown: 2, collapsed: 0), 2)
        XCTAssertEqual(HopCardSlice.groupWeight(shown: 2, collapsed: 1), 1)
        XCTAssertEqual(HopCardSlice.groupWeight(shown: 2, collapsed: 2), 0)
        XCTAssertEqual(HopCardSlice.groupWeight(shown: 2, collapsed: 9), 0)
        XCTAssertEqual(HopCardSlice.groupWeight(shown: 3, collapsed: -4), 3)
        XCTAssertEqual(HopCardSlice.groupWeight(shown: 1, collapsed: 0), 1)

        XCTAssertEqual(HopCardSlot.decode(nil), [])
        XCTAssertEqual(HopCardSlot.decode(["nope", ""]), [])
        XCTAssertEqual(HopCardSlot.decode(HopCardSlot.allCases.map(\.rawValue)), Set(HopCardSlot.allCases))
        XCTAssertEqual(HopCardSlot.encode([.dac, .music, .tap]), ["dac", "music", "tap"])
        XCTAssertEqual(HopCardSlot.encode([]), [])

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
        XCTAssertEqual(hidden[0], slice, accuracy: 0.001)
        XCTAssertEqual(hidden[1], slice + 8 + slice, accuracy: 0.001)
        XCTAssertGreaterThan(hidden[2], open[2])

        // One slice inside a group: the sibling in that group grows.
        let pair = StageCardRowLayout.columnWidths(totalWidth: 400, spacing: 8, weights: [0, 1], hugIdeals: [slice, 0])
        XCTAssertEqual(pair[0], slice, accuracy: 0.001)
        XCTAssertEqual(pair[1], 400 - 8 - slice, accuracy: 0.001)
        XCTAssertGreaterThan(pair[1], (400 - 8) / 2)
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

    func testFollowFetchesCoverWhenMemoryReadyHasNilCoverURL() async throws {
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
        XCTAssertEqual(fetches.value, 1)
        XCTAssertEqual(
            model.coverURL?.absoluteString,
            "https://example.com/1000x1000bb.jpg"
        )
    }

    func testFollowSkipsFetchWhenMemoryReadyHasCoverURL() async throws {
        let cover = try XCTUnwrap(URL(string: "https://example.com/memory-cover.jpg"))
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
        XCTAssertEqual(model.coverURL, cover)
        XCTAssertEqual(fetches.value, 0)
    }

    func testFollowRetriesCoverWhenSameKeyStillNil() async throws {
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
        XCTAssertGreaterThanOrEqual(fetches.value, 1)
    }

    func testFollowLeavesNilWhenItunesMissesAfterFetch() async throws {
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
        XCTAssertNil(model.coverURL)

        // Live-scroll end or repeated follow for the same missed key must not trigger an HTTP retry storm.
        model.follow(artist: query.artist, title: query.title, cardLine: "", album: query.album)
        model.follow(artist: query.artist, title: query.title, cardLine: "", album: query.album)
        try await Task.sleep(nanoseconds: 30_000_000)
        XCTAssertEqual(fetches.value, 1)

        // If Notes/MusicInsightMemory later populates a cover for the same key, follow adopts it immediately.
        let lateCover = try XCTUnwrap(URL(string: "https://example.com/late-cover.jpg"))
        var updated = ready
        updated.coverURL = lateCover
        MusicInsightMemory.insert(.ready(updated), key: key)
        model.follow(artist: query.artist, title: query.title, cardLine: "", album: query.album)
        XCTAssertEqual(model.coverURL, lateCover)
        XCTAssertEqual(fetches.value, 1)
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
        XCTFail("condition not met before timeout")
    }
}
