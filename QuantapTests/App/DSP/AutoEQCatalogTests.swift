import Foundation
import Observation
@testable import Quantap
import Testing

struct AutoEQCatalogTests {
    @Test func parseIndexGroupsEntriesHandlesParensAndPrioritizesOratory() throws {
        let md = """
        # Index

        - [1MORE Aero (ANC Off)](./HypetheSonics/GRAS%20RA0045%20in-ear/1MORE%20Aero%20(ANC%20Off)) by HypetheSonics on GRAS RA0045
        - [1MORE Quad Driver](./crinacle/711%20in-ear/1MORE%20Quad%20Driver) by crinacle on 711
        - [1MORE Quad Driver](./oratory1990/in-ear/1MORE%20Quad%20Driver) by oratory1990
        - [Sennheiser HD 650](./Rtings/HMS%20II.3%20over-ear/Sennheiser%20HD%20650) by Rtings on HMS II.3
        """
        let snap = try AutoEQCatalog.parseIndex(Data(md.utf8), fetchedAt: Date(timeIntervalSince1970: 1_000))
        #expect(snap.totalEntries == 4)
        #expect(snap.groups.count == 3)

        let aero = try #require(snap.groups.first { $0.name == "1MORE Aero (ANC Off)" })
        #expect(aero.entries.count == 1)
        #expect(aero.entries[0].formFactor == "in-ear")
        #expect(
            aero.entries[0].graphicEQURL?.absoluteString
                == "https://raw.githubusercontent.com/jaakkopasanen/AutoEq/master/results/HypetheSonics/GRAS%20RA0045%20in-ear/1MORE%20Aero%20(ANC%20Off)/1MORE%20Aero%20(ANC%20Off)%20GraphicEQ.txt"
        )

        let quad = try #require(snap.groups.first { $0.name == "1MORE Quad Driver" })
        #expect(quad.entries.count == 2)
        #expect(quad.entries[0].source == "oratory1990")
        #expect(quad.entries[1].source == "crinacle on 711")

        let hd650 = try #require(snap.groups.first { $0.name == "Sennheiser HD 650" })
        #expect(hd650.entries[0].formFactor == "over-ear")
    }

    @Test func parseIndexThrowsOnEmptyInput() {
        #expect(throws: AutoEQCatalog.ParseError.empty) {
            try AutoEQCatalog.parseIndex(Data("# Index\n\nno entries here\n".utf8), fetchedAt: Date())
        }
    }

    @Test func userConfigBuildsGEQCurveWithHeadroomTrim() throws {
        let entry = AutoEQCatalog.Entry(
            name: "Sennheiser HD 650",
            relativePath: "oratory1990/over-ear/Sennheiser%20HD%20650",
            source: "oratory1990",
            formFactor: "over-ear"
        )
        let raw = "GraphicEQ: 20 3.2; 100 0.0; 1000 -1.5; 10000 1.0"
        let config = try AutoEQCatalog.userConfig(entry: entry, rawGraphicEQ: raw).get()
        #expect(config.sourceKind == "autoeq")
        #expect(config.sourceID == "autoeq:\(entry.id)")
        #expect(config.author == "oratory1990")
        #expect(config.name == "Sennheiser HD 650 (oratory1990) · GEQ")
        #expect(config.curve.usesGraphicEQ)
        #expect(config.curve.shortBadge == "GEQ")
        #expect(config.curve.sectionTitle == "EQ · Graphic")
        #expect(config.curve.trimDb == -3.2)
    }

    @Test func parseIndexAndGraphicEQURLRejectPathTraversalAndQueryInjection() throws {
        let md = """
        # Index
        - [Good](./oratory1990/over-ear/HD%20650) by oratory1990
        - [DotDot](./../../etc/passwd) by evil
        - [Query](./oratory1990/over-ear/HD650?token=1) by evil
        - [Fragment](./oratory1990/over-ear/HD650#frag) by evil
        - [Backslash](./oratory1990\\over-ear\\HD650) by evil
        """
        let snap = try AutoEQCatalog.parseIndex(Data(md.utf8), fetchedAt: Date())
        #expect(snap.totalEntries == 1)
        #expect(snap.groups.first?.name == "Good")

        let badTraversal = AutoEQCatalog.Entry(
            name: "Bad",
            relativePath: "../secret/file",
            source: "x",
            formFactor: ""
        )
        #expect(badTraversal.graphicEQURL == nil)

        let badQuery = AutoEQCatalog.Entry(
            name: "BadQ",
            relativePath: "oratory1990/over-ear/HD650?a=1",
            source: "x",
            formFactor: ""
        )
        #expect(badQuery.graphicEQURL == nil)

        // Malformed percent-encoding must fail closed rather than falling back to raw text.
        #expect(!AutoEQCatalog.Entry.isSafeRelativePath("oratory1990/over-ear/..%2f%ZZ"))
        #expect(!AutoEQCatalog.Entry.isSafeRelativePath("oratory1990/over-ear/HD%2"))
        let badPercent = AutoEQCatalog.Entry(
            name: "BadPct",
            relativePath: "oratory1990/over-ear/..%2f%ZZ",
            source: "x",
            formFactor: ""
        )
        #expect(badPercent.graphicEQURL == nil)
        let pctMD = """
        - [Good](./oratory1990/over-ear/HD%20650) by oratory1990
        - [BadPct](./oratory1990/over-ear/..%2f%ZZ) by evil
        """
        let pctSnap = try AutoEQCatalog.parseIndex(Data(pctMD.utf8), fetchedAt: Date())
        #expect(pctSnap.totalEntries == 1)
    }

    @Test @MainActor func applyAutoEQDeduplicatesBySourceID() throws {
        let session = StreamSession(preview: .idle)
        let entry = AutoEQCatalog.Entry(
            name: "Sennheiser HD 650",
            relativePath: "oratory1990/over-ear/Sennheiser%20HD%20650",
            source: "oratory1990",
            formFactor: "over-ear"
        )
        let raw = "GraphicEQ: 20 1.0; 1000 -1.0; 10000 0.5"
        let first = try AutoEQCatalog.userConfig(entry: entry, rawGraphicEQ: raw).get()
        let second = try AutoEQCatalog.userConfig(entry: entry, rawGraphicEQ: raw).get()
        let beforeCount = session.dsp.dspToneUserConfigs.count
        session.applyOPRAToneConfig(first)
        #expect(session.dsp.dspToneUserConfigs.count == beforeCount + 1)
        session.applyOPRAToneConfig(second)
        #expect(session.dsp.dspToneUserConfigs.count == beforeCount + 1)
    }

    @Test @MainActor func storeLoadsSearchesAndCachesGraphicEQ() async throws {
        let tmp = FileManager.default.temporaryDirectory.appendingPathComponent("autoeq-test-\(UUID().uuidString)")
        defer { try? FileManager.default.removeItem(at: tmp) }

        let indexMD = "- [HD 650](./oratory1990/over-ear/HD%20650) by oratory1990\n"
        let curveTxt = "GraphicEQ: 20 1.0; 1000 -1.0; 10000 0.5\n"
        let counter = FetchCounter()
        let store = AutoEQCatalogStore(directory: tmp) { url in
            await counter.increment()
            if url.lastPathComponent == "INDEX.md" {
                return Data(indexMD.utf8)
            }
            return Data(curveTxt.utf8)
        }

        await store.ensureCatalog()
        #expect(store.snapshot?.groups.count == 1)
        #expect(store.search(query: "hd 650").count == 1)
        #expect(store.search(query: "over-ear").count == 1)
        #expect(store.search(query: "nonexistent").isEmpty)

        let entry = try #require(store.snapshot?.groups.first?.entries.first)
        let first = try await store.fetchGraphicEQ(for: entry)
        let second = try await store.fetchGraphicEQ(for: entry)
        #expect(first == curveTxt)
        #expect(second == curveTxt)
        #expect(await counter.count == 2)

        // Fresh store pointed at the same directory must read the persisted curve from disk without fetching.
        let secondCounter = FetchCounter()
        let freshStore = AutoEQCatalogStore(directory: tmp) { _ in
            await secondCounter.increment()
            throw CatalogFetchError.httpStatus(503)
        }
        let persisted = try await freshStore.fetchGraphicEQ(for: entry)
        #expect(persisted == curveTxt)
        #expect(await secondCounter.count == 0)
    }

    @Test @MainActor func storeDoesNotDropRefreshWhileLoadingCacheAndReportsHTTPStatus() async {
        let tmp = FileManager.default.temporaryDirectory.appendingPathComponent("autoeq-refresh-\(UUID().uuidString)")
        defer { try? FileManager.default.removeItem(at: tmp) }

        let oldMD = "- [Old Model](./oratory1990/over-ear/Old%20Model) by oratory1990\n"
        let newMD = "- [New Model](./oratory1990/over-ear/New%20Model) by oratory1990\n"
        try? QuantapPaths.ensureDirectory(tmp)
        try? CatalogCacheIO.write(
            data: Data(oldMD.utf8),
            fetchedAt: Date(timeIntervalSinceNow: -86_400 * 10),
            fileURL: tmp.appendingPathComponent("INDEX.md"),
            metaURL: tmp.appendingPathComponent("cache-meta.json")
        )

        let counter = FetchCounter()
        let store = AutoEQCatalogStore(directory: tmp) { _ in
            await counter.increment()
            return Data(newMD.utf8)
        }
        let cacheTask = Task { await store.loadCachedCatalog() }
        await store.ensureCatalog(force: true)
        await cacheTask.value
        #expect(await counter.count == 1)
        #expect(store.snapshot?.groups.first?.name == "New Model")
        #expect(store.search(query: "new model").count == 1)
        #expect(store.search(query: "old model").isEmpty)

        // Verify OPRA store likewise does not drop forced refresh during cache load & reports HTTP status.
        let opraDir = tmp.appendingPathComponent("opra")
        try? QuantapPaths.ensureDirectory(opraDir)
        let oldJSONL = """
        {"type":"vendor","id":"v1","data":{"name":"OldVendor"}}
        {"type":"product","id":"p1","data":{"vendor_id":"v1","name":"OldPhone","type":"headphones"}}
        """
        let newJSONL = """
        {"type":"vendor","id":"v1","data":{"name":"NewVendor"}}
        {"type":"product","id":"p1","data":{"vendor_id":"v1","name":"NewPhone","type":"headphones"}}
        """
        try? CatalogCacheIO.write(
            data: Data(oldJSONL.utf8),
            fetchedAt: Date(timeIntervalSinceNow: -86_400 * 10),
            fileURL: opraDir.appendingPathComponent("database_v1.jsonl"),
            metaURL: opraDir.appendingPathComponent("cache-meta.json")
        )
        let opraCounter = FetchCounter()
        let opraStore = OPRACatalogStore(directory: opraDir) { _ in
            await opraCounter.increment()
            return Data(newJSONL.utf8)
        }
        let opraCacheTask = Task { await opraStore.loadCachedCatalog() }
        await opraStore.ensureCatalog(force: true)
        await opraCacheTask.value
        #expect(await opraCounter.count == 1)
        #expect(opraStore.snapshot?.products.first?.name == "NewPhone")

        let failingStore = AutoEQCatalogStore(directory: tmp.appendingPathComponent("fail")) { _ in
            throw CatalogFetchError.httpStatus(503)
        }
        await failingStore.refresh()
        #expect(failingStore.lastError?.contains("503") == true)
    }

    @Test @MainActor func rawCurveCacheRemainsBoundedAndOPRASearchMatchesPreNormalizedFields() async throws {
        let tmp = FileManager.default.temporaryDirectory.appendingPathComponent("autoeq-bounded-\(UUID().uuidString)")
        defer { try? FileManager.default.removeItem(at: tmp) }

        let fetches = FetchCounter()
        let store = AutoEQCatalogStore(directory: tmp) { url in
            await fetches.increment()
            return Data("GraphicEQ: 20 0.0; 1000 1.5; 20000 -1.0 # \(url.lastPathComponent)\n".utf8)
        }
        var entries: [AutoEQCatalog.Entry] = []
        for idx in 0..<70 {
            let e = AutoEQCatalog.Entry(
                name: "Model \(idx)",
                relativePath: "oratory1990/over-ear/Model_\(idx)",
                source: "oratory1990",
                formFactor: "over-ear"
            )
            entries.append(e)
            let txt = try await store.fetchGraphicEQ(for: e)
            #expect(txt.contains("GraphicEQ:"))
        }
        #expect(await fetches.count == 70)
        // Evicted from 64-entry RAM cache, entry 0 still hits disk cache without another network fetch.
        let reloaded = try await store.fetchGraphicEQ(for: entries[0])
        #expect(reloaded.contains("GraphicEQ:"))
        #expect(await fetches.count == 70)

        let opraDir = tmp.appendingPathComponent("opra")
        let jsonl = """
        {"type":"vendor","id":"v1","data":{"name":"Café Audio"}}
        {"type":"product","id":"prod_hd650","data":{"vendor_id":"v1","name":"HD 650","type":"headphones","subtype":"over_the_ear","blurb":"Warm reference"}}
        """
        let opraStore = OPRACatalogStore(directory: opraDir) { _ in Data(jsonl.utf8) }
        await opraStore.refresh()
        #expect(opraStore.search(query: "cafe").count == 1)
        #expect(opraStore.search(query: "  hd   650  ").count == 1)
        #expect(opraStore.search(query: "over_the_ear").count == 1)
        #expect(opraStore.search(query: "warm reference").count == 1)
        #expect(opraStore.search(query: "prod_hd650").count == 1)
        #expect(opraStore.search(query: "nonexistent").isEmpty)
    }

    @Test @MainActor func catalogStoreObservationTracksCoreMutations() async {
        let tmp = FileManager.default.temporaryDirectory.appendingPathComponent("catalog-obs-\(UUID().uuidString)")
        defer { try? FileManager.default.removeItem(at: tmp) }

        let autoEQStore = AutoEQCatalogStore(directory: tmp.appendingPathComponent("autoeq")) { _ in
            Data("- [HD 650](./oratory1990/over-ear/HD%20650) by oratory1990\n".utf8)
        }
        var autoEQSnapshotChanged = false
        var autoEQRefreshingChanged = false
        withObservationTracking {
            _ = autoEQStore.snapshot
        } onChange: {
            MainActor.assumeIsolated { autoEQSnapshotChanged = true }
        }
        withObservationTracking {
            _ = autoEQStore.isRefreshing
        } onChange: {
            MainActor.assumeIsolated { autoEQRefreshingChanged = true }
        }
        await autoEQStore.refresh()
        #expect(autoEQSnapshotChanged)
        #expect(autoEQRefreshingChanged)

        let opraStore = OPRACatalogStore(directory: tmp.appendingPathComponent("opra")) { _ in
            throw CatalogFetchError.httpStatus(503)
        }
        var opraErrorChanged = false
        withObservationTracking {
            _ = opraStore.lastError
        } onChange: {
            MainActor.assumeIsolated { opraErrorChanged = true }
        }
        await opraStore.refresh()
        #expect(opraErrorChanged)
        #expect(opraStore.lastError?.contains("503") == true)
    }
}

private actor FetchCounter {
    private(set) var count = 0
    func increment() {
        count += 1
    }
}
