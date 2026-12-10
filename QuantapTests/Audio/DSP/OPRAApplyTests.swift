import os
@testable import Quantap
import XCTest

final class OPRAApplyTests: XCTestCase {
    func testKindMappingCoversSchema() {
        XCTAssertEqual(OPRAApply.kind(forOPRA: "peak_dip"), .peak)
        XCTAssertEqual(OPRAApply.kind(forOPRA: "low_shelf"), .lowShelf)
        XCTAssertEqual(OPRAApply.kind(forOPRA: "high_shelf"), .highShelf)
        XCTAssertEqual(OPRAApply.kind(forOPRA: "high_pass"), .lowCut)
        XCTAssertEqual(OPRAApply.kind(forOPRA: "low_pass"), .highCut)
        XCTAssertEqual(OPRAApply.kind(forOPRA: "band_pass"), .bandPass)
        XCTAssertEqual(OPRAApply.kind(forOPRA: "band_stop"), .bandStop)
        XCTAssertNil(OPRAApply.kind(forOPRA: "mystery"))
    }

    func testBandPassAndSteepSlopeApply() throws {
        let profile = OPRACatalog.EQProfile(
            id: "test-eq",
            productID: "p1",
            author: "oratory1990",
            details: nil,
            link: nil,
            gainDb: -5.2,
            bands: [
                .init(type: "peak_dip", frequency: 105, gainDb: -2.5, q: 0.7, slope: nil),
                .init(type: "high_pass", frequency: 20, gainDb: 0, q: 0.707, slope: 24),
                .init(type: "band_pass", frequency: 1_000, gainDb: 0, q: 2.0, slope: nil),
                .init(type: "band_stop", frequency: 8_000, gainDb: 0, q: 4.0, slope: nil),
            ]
        )
        let curve = try XCTUnwrap(OPRAApply.curve(from: profile).get())
        XCTAssertEqual(curve.trimDb, -5.2, accuracy: 0.01)
        XCTAssertTrue(curve.bands.contains { $0.kind == .bandPass && $0.enabled })
        XCTAssertTrue(curve.bands.contains { $0.kind == .bandStop && $0.enabled })
        let hp = try XCTUnwrap(curve.bands.first { $0.kind == .lowCut && $0.enabled })
        XCTAssertEqual(hp.slope, 24)
        XCTAssertEqual(hp.topology, .cookbook)
        // 24 dB/oct → two SOS stages
        let sos = DSPToneSOS.makeAll(band: hp, sampleRate: StreamFormat.cdRate)
        XCTAssertEqual(sos.count, 2)
    }

    func testPositivePreampAllowed() throws {
        let profile = OPRACatalog.EQProfile(
            id: "pos",
            productID: "p",
            author: "a",
            details: nil,
            link: nil,
            gainDb: 1.5,
            bands: [.init(type: "peak_dip", frequency: 1_000, gainDb: -3, q: 1, slope: nil)]
        )
        let curve = try XCTUnwrap(OPRAApply.curve(from: profile).get())
        XCTAssertEqual(curve.trimDb, 1.5, accuracy: 0.01)
        XCTAssertLessThanOrEqual(curve.trimDb, DSPToneCurve.maxTrimDb)
    }

    func testTrimToMinusPeakAndLevelMatch() {
        var curve = DSPToneCurve.default
        curve.on = true
        curve.trimDb = 0
        curve.bands[0].enabled = true
        curve.bands[0].kind = .peak
        curve.bands[0].frequency = 1_000
        curve.bands[0].gainDb = 6
        curve.bands[0].q = 1.4
        curve.bands[0].topology = .cookbook
        let trim = DSPToneCurve.trimToMinusPeak(curve: curve, sampleRate: StreamFormat.cdRate)
        XCTAssertEqual(trim, -6, accuracy: 0.15)
        var matched = curve
        matched.trimDb = trim
        let livePeak = DSPParametricEQ.peakMagnitude(matched, sampleRate: StreamFormat.cdRate, minHz: 20, maxHz: 20_000, count: 256).db
        XCTAssertEqual(livePeak, 0, accuracy: 0.15)
        let match = DSPToneCurve.bypassLevelMatchDb(curve: matched, sampleRate: StreamFormat.cdRate)
        XCTAssertEqual(match, livePeak, accuracy: 0.1)
    }

    func testUserConfigAttribution() {
        let vendor = OPRACatalog.Vendor(id: "senn", name: "Sennheiser")
        let product = OPRACatalog.Product(id: "hd6xx", vendorID: "senn", name: "HD 6XX", subtype: "over_the_ear", blurb: nil)
        let profile = OPRACatalog.EQProfile(
            id: "eq1", productID: "hd6xx", author: "oratory1990",
            details: nil, link: nil, gainDb: -6,
            bands: [.init(type: "peak_dip", frequency: 100, gainDb: -1, q: 0.7, slope: nil)]
        )
        guard case .applied(let config) = OPRAApply.userConfig(profile: profile, product: product, vendor: vendor) else {
            return XCTFail("apply failed")
        }
        XCTAssertEqual(config.author, "oratory1990")
        XCTAssertEqual(config.sourceKind, "opra")
        XCTAssertEqual(config.sourceID, "eq1")
        XCTAssertTrue(config.name.contains("oratory1990"))
        XCTAssertTrue(config.name.contains("HD 6XX"))
    }

    func testParseJSONLHeadphonesOnly() throws {
        let lines = [
            #"{"id":"v1","type":"vendor","data":{"name":"Sennheiser"}}"#,
            #"{"id":"p1","type":"product","data":{"vendor_id":"v1","name":"HD 6XX","type":"headphones"}}"#,
            #"{"id":"sp1","type":"product","data":{"vendor_id":"v1","name":"Speaker","type":"speakers"}}"#,
            #"{"id":"e1","type":"eq","data":{"product_id":"p1","author":"oratory1990","parameters":{"gain_db":-5,"bands":[{"type":"peak_dip","frequency":100,"gain_db":-2,"q":0.7}]}}}"#,
        ].joined(separator: "\n")
        let snap = try OPRACatalog.parseJSONL(Data(lines.utf8))
        XCTAssertEqual(snap.vendors.count, 1)
        XCTAssertEqual(snap.headphones.count, 1)
        XCTAssertEqual(snap.headphones[0].name, "HD 6XX")
        XCTAssertEqual(snap.eqs.count, 1)
        XCTAssertEqual(snap.eqs[0].author, "oratory1990")
    }

    private static let duplicateVendorLines = [
        #"{"id":"v1","type":"vendor","data":{"name":"Sennheiser"}}"#,
        #"{"id":"v1","type":"vendor","data":{"name":"Sennheiser GmbH"}}"#,
        #"{"id":"p1","type":"product","data":{"vendor_id":"v1","name":"HD 6XX","type":"headphones"}}"#,
    ].joined(separator: "\n")

    func testParseJSONLKeepsTheFirstRowForADuplicateVendorID() throws {
        let snap = try OPRACatalog.parseJSONL(Data(Self.duplicateVendorLines.utf8))
        XCTAssertEqual(snap.vendors.map(\.id), ["v1"])
        XCTAssertEqual(snap.vendors[0].name, "Sennheiser")
    }

    @MainActor
    func testSearchSurvivesADuplicateVendorIDInTheCache() async throws {
        let dir = FileManager.default.temporaryDirectory
            .appendingPathComponent("opra-dup-\(UUID().uuidString)", isDirectory: true)
        try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: dir) }
        try Data(Self.duplicateVendorLines.utf8).write(to: dir.appendingPathComponent("database_v1.jsonl"))
        let store = OPRACatalogStore(directory: dir)
        XCTAssertNil(store.snapshot)
        XCTAssertTrue(store.search(query: "").isEmpty)
        await store.loadCachedCatalog()
        let all = store.search(query: "")
        XCTAssertEqual(all.count, 1)
        XCTAssertEqual(all.first?.vendor?.name, "Sennheiser")
        XCTAssertEqual(store.search(query: "sennheiser").count, 1)
        XCTAssertTrue(store.isStale)
        XCTAssertFalse(store.isRefreshing)
    }

    @MainActor
    func testFreshCacheSkipsTheNetwork() async throws {
        let dir = try Self.makeOPRADir()
        defer { try? FileManager.default.removeItem(at: dir) }
        try Self.writeCache(Self.duplicateVendorLines, fetchedAt: Date(), in: dir)
        OPRAStubNetwork.reset(mode: .fail)
        let store = OPRACatalogStore(directory: dir, networkFetch: Self.stubFetch())
        await store.ensureCatalog()
        XCTAssertEqual(OPRAStubNetwork.hits, 0)
        XCTAssertEqual(store.snapshot?.vendors.first?.name, "Sennheiser")
        XCTAssertFalse(store.isStale)
        XCTAssertFalse(store.isOfflineUsingCache)
        XCTAssertFalse(store.isRefreshing)
    }

    @MainActor
    func testFailedRefreshKeepsTheCachedCatalog() async throws {
        let dir = try Self.makeOPRADir()
        defer { try? FileManager.default.removeItem(at: dir) }
        try Self.writeCache(Self.duplicateVendorLines, fetchedAt: .distantPast, in: dir)
        OPRAStubNetwork.reset(mode: .fail)
        let store = OPRACatalogStore(directory: dir, networkFetch: Self.stubFetch())
        await store.ensureCatalog()
        XCTAssertEqual(OPRAStubNetwork.hits, 1)
        XCTAssertEqual(store.snapshot?.headphones.count, 1)
        XCTAssertTrue(store.isOfflineUsingCache)
        XCTAssertTrue(store.isStale)
        XCTAssertNotNil(store.lastError)
        XCTAssertFalse(store.isRefreshing)
    }

    @MainActor
    func testRefreshWritesACacheAnotherStoreCanLoad() async throws {
        let dir = try Self.makeOPRADir()
        defer { try? FileManager.default.removeItem(at: dir) }
        OPRAStubNetwork.reset(mode: .succeed(Data(Self.duplicateVendorLines.utf8)))
        let store = OPRACatalogStore(directory: dir, networkFetch: Self.stubFetch())
        await store.refresh()
        XCTAssertEqual(OPRAStubNetwork.hits, 1)
        XCTAssertEqual(store.snapshot?.headphones.first?.name, "HD 6XX")
        XCTAssertFalse(store.isStale)
        XCTAssertFalse(store.isOfflineUsingCache)
        XCTAssertFalse(store.isRefreshing)
        let again = OPRACatalogStore(directory: dir)
        XCTAssertNil(again.snapshot)
        await again.loadCachedCatalog()
        XCTAssertEqual(again.snapshot?.headphones.first?.name, "HD 6XX")
        XCTAssertFalse(again.isStale)
    }

    func testBandStopKindCodeDistinct() {
        XCTAssertEqual(DSPToneSOS.kindCode(.notch), 5)
        XCTAssertEqual(DSPToneSOS.kindCode(.bandPass), 6)
        XCTAssertEqual(DSPToneSOS.kindCode(.bandStop), 7)
    }

    func testEmptyBrowseKeepsHeadphonesPastTheOldCap() {
        XCTAssertNotEqual(quantap_opra_search_keep("", "hd 800", "audeze", "p80", "over_the_ear", "", 80), 0)
        XCTAssertEqual(quantap_opra_search_keep("", "hd 800", "audeze", "p80", "over_the_ear", "", -1), 0)
        XCTAssertNotEqual(quantap_opra_search_keep("earbuds", "quiet", "sony", "wf", "earbuds", "", 120), 0)
        XCTAssertEqual(quantap_opra_search_keep("planar", "hd 800", "audeze", "p", "over_the_ear", "open", 0), 0)
    }

    @MainActor
    func testSearchFoldsDiacriticsSpacesAndSorts() async throws {
        let lines = [
            #"{"id":"b","type":"vendor","data":{"name":"Drop"}}"#,
            #"{"id":"a","type":"vendor","data":{"name":"Audeze"}}"#,
            #"{"id":"p800","type":"product","data":{"vendor_id":"a","name":"HD 800","type":"headphones","subtype":"over_the_ear","blurb":"open"}}"#,
            #"{"id":"p800","type":"product","data":{"vendor_id":"a","name":"HD 800 S","type":"headphones"}}"#,
            #"{"id":"p6","type":"product","data":{"vendor_id":"b","name":"Sénnheiser HD 6XX","type":"headphones","subtype":"over_the_ear"}}"#,
            #"{"id":"e2","type":"eq","data":{"product_id":"p6","author":"Zebra","parameters":{"gain_db":-1,"bands":[{"type":"peak_dip","frequency":100,"gain_db":-1,"q":1}]}}}"#,
            #"{"id":"e2","type":"eq","data":{"product_id":"p6","author":"Later","parameters":{"gain_db":-2,"bands":[{"type":"peak_dip","frequency":200,"gain_db":-1,"q":1}]}}}"#,
            #"{"id":"e1","type":"eq","data":{"product_id":"p6","author":"oratory1990","parameters":{"gain_db":-3,"bands":[{"type":"peak_dip","frequency":300,"gain_db":-1,"q":1}]}}}"#,
        ].joined(separator: "\n")
        let dir = try Self.makeOPRADir()
        defer { try? FileManager.default.removeItem(at: dir) }
        try Self.writeCache(lines, fetchedAt: Date(), in: dir)
        let store = OPRACatalogStore(directory: dir)
        await store.loadCachedCatalog()
        XCTAssertEqual(store.search(query: "").map(\.product.name), ["HD 800", "Sénnheiser HD 6XX"])
        XCTAssertEqual(store.search(query: "sennheiser").map(\.product.id), ["p6"])
        XCTAssertEqual(store.search(query: "hd  6xx").map(\.product.id), ["p6"])
        XCTAssertEqual(store.search(query: "open").map(\.product.id), ["p800"])
        XCTAssertEqual(store.eqs(forProductID: "p6").map(\.author), ["oratory1990", "Zebra"])
    }

    func testKeptSelectionDropsAHiddenHeadphone() {
        XCTAssertEqual(OPRABrowserChrome.keptSelection(selectedID: "p6", visibleIDs: ["p6", "p800"]), "p6")
        XCTAssertNil(OPRABrowserChrome.keptSelection(selectedID: "p6", visibleIDs: ["p800"]))
        XCTAssertNil(OPRABrowserChrome.keptSelection(selectedID: nil, visibleIDs: ["p800"]))
        XCTAssertEqual(OPRABrowserChrome.noMatches, "No headphones match.")
        XCTAssertEqual(OPRASearchText.normalized("  HD   6XX "), "hd 6xx")
    }

    @MainActor
    func testCatalogRequestNamesQuantap() {
        XCTAssertTrue(OPRACatalogStore.catalogRequestHeaders().hasPrefix("User-Agent: Quantap/"))
    }

    @MainActor
    func testRefreshShowsTheCatalogWhenTheCacheFileCannotBeWritten() async throws {
        let dir = try Self.makeOPRADir()
        defer { try? FileManager.default.removeItem(at: dir) }
        try FileManager.default.createDirectory(at: dir.appendingPathComponent("database_v1.jsonl"), withIntermediateDirectories: true)
        OPRAStubNetwork.reset(mode: .succeed(Data(Self.duplicateVendorLines.utf8)))
        let store = OPRACatalogStore(directory: dir, networkFetch: Self.stubFetch())
        await store.refresh()
        XCTAssertEqual(store.snapshot?.headphones.first?.name, "HD 6XX")
        XCTAssertFalse(store.isOfflineUsingCache)
        XCTAssertNotNil(store.lastError)
        XCTAssertFalse(store.isRefreshing)
    }

    func testSoloingKeepsOneBand() {
        var curve = DSPToneCurve.default
        curve.on = true
        for i in 0..<3 {
            curve.bands[i].enabled = true
            curve.bands[i].gainDb = Double(i + 1)
        }
        let solo = curve.soloing(band: 1)
        XCTAssertTrue(solo.bands[1].enabled)
        XCTAssertFalse(solo.bands[0].enabled)
        XCTAssertFalse(solo.bands[2].enabled)
    }
}

private extension OPRAApplyTests {
    static func makeOPRADir() throws -> URL {
        let dir = FileManager.default.temporaryDirectory
            .appendingPathComponent("opra-\(UUID().uuidString)", isDirectory: true)
        try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        return dir
    }

    static func writeCache(_ jsonl: String, fetchedAt: Date, in dir: URL) throws {
        try Data(jsonl.utf8).write(to: dir.appendingPathComponent("database_v1.jsonl"))
        let stamp = ISO8601DateFormatter().string(from: fetchedAt)
        let meta = try JSONSerialization.data(withJSONObject: ["fetchedAt": stamp])
        try meta.write(to: dir.appendingPathComponent("cache-meta.json"))
    }

    static func stubFetch() -> OPRACatalogStore.OPRACatalogNetworkFetch {
        { _ in
            let mode = OPRAStubNetwork.recordHitAndMode()
            switch mode {
            case .fail:
                throw URLError(.notConnectedToInternet)
            case .succeed(let body):
                return body
            }
        }
    }
}

private enum OPRAStubNetwork {
    enum Mode: Sendable {
        case fail
        case succeed(Data)
    }

    private struct State: Sendable {
        var mode: Mode = .fail
        var hits = 0
    }

    private static let state = OSAllocatedUnfairLock(initialState: State())

    static var hits: Int {
        state.withLock { $0.hits }
    }

    static func reset(mode: Mode) {
        state.withLock {
            $0.mode = mode
            $0.hits = 0
        }
    }

    static func recordHitAndMode() -> Mode {
        state.withLock { state in
            state.hits += 1
            return state.mode
        }
    }
}

private extension Result where Failure == OPRAApply.CurveError {
    func get() throws -> Success {
        switch self {
        case .success(let v): v
        case .failure(let e):
            throw NSError(domain: "OPRAApply", code: 1, userInfo: [NSLocalizedDescriptionKey: e.text])
        }
    }
}
