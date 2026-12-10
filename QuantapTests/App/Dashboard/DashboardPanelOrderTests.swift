@testable import Quantap
import XCTest

final class DashboardPanelOrderTests: XCTestCase {
    func testTopLevelAndNestedPartitionEveryCase() {
        let nested = Set(
            DashboardPanelID.dspNested
                + DashboardPanelID.outputsNested
                + DashboardPanelID.diagnosticsNested
                + DashboardPanelID.analyserNested
        )
        let top = Set(DashboardPanelID.topLevel)
        XCTAssertTrue(nested.isDisjoint(with: top))
        XCTAssertTrue(Set(DashboardPanelID.dspNested).isDisjoint(with: Set(DashboardPanelID.diagnosticsNested)))
        XCTAssertTrue(Set(DashboardPanelID.outputsNested).isDisjoint(with: Set(DashboardPanelID.dspNested)))
        XCTAssertTrue(Set(DashboardPanelID.outputsNested).isDisjoint(with: Set(DashboardPanelID.diagnosticsNested)))
        XCTAssertTrue(Set(DashboardPanelID.analyserNested).isDisjoint(with: Set(DashboardPanelID.dspNested)))
        XCTAssertTrue(Set(DashboardPanelID.analyserNested).isDisjoint(with: Set(DashboardPanelID.diagnosticsNested)))
        XCTAssertTrue(Set(DashboardPanelID.analyserNested).isDisjoint(with: Set(DashboardPanelID.outputsNested)))
        XCTAssertEqual(Set(DashboardPanelID.allCases), top.union(nested))
        XCTAssertEqual(
            DashboardPanelID.allCases.count,
            DashboardPanelID.topLevel.count
                + DashboardPanelID.dspNested.count
                + DashboardPanelID.outputsNested.count
                + DashboardPanelID.diagnosticsNested.count
                + DashboardPanelID.analyserNested.count
        )
        XCTAssertEqual(DashboardPanelID.dspNested, [.tone, .crossfeed, .interpolator, .abCompare, .dspOutput])
        XCTAssertEqual(DashboardPanelID.outputsNested, [.remoteRenderers])
        XCTAssertEqual(
            DashboardPanelID.diagnosticsNested,
            [
                .diagCapture, .diagChrome, .diagBitExact, .diagTrace,
                .diagLogging, .tapProbe,
            ]
        )
        XCTAssertEqual(DashboardPanelID.analyserNested, [.analyserCompare])
        XCTAssertEqual(DashboardPanelID.topLevel, [.outputs, .dsp, .analyser, .diagnostics])
        for id in DashboardPanelID.allCases {
            XCTAssertEqual(id.isTopLevel, top.contains(id), id.rawValue)
            XCTAssertFalse(id.displayName.isEmpty, id.rawValue)
            XCTAssertEqual(id.storageKey, "dashboardPanelExpanded.\(id.rawValue)")
        }
    }

    func testDisplayNameEveryCase() {
        let expected: [DashboardPanelID: String] = [
            .dsp: "DSP",
            .abCompare: "A|B",
            .interpolator: "Interpolator",
            .tone: "PEQ",
            .crossfeed: "Crossfeed",
            .dspOutput: "Output",
            .outputs: "Outputs",
            .remoteRenderers: "Remote renderers",
            .diagnostics: "Diagnostics",
            .tapProbe: "Tap probe",
            .diagCapture: "Audio path",
            .diagChrome: "UI",
            .diagBitExact: "Bit tests",
            .diagTrace: "PCM trace",
            .diagLogging: "Logging",
            .analyser: "Analyser",
            .analyserCompare: "Compare",
        ]
        XCTAssertEqual(Set(expected.keys), Set(DashboardPanelID.allCases))
        for id in DashboardPanelID.allCases {
            XCTAssertEqual(id.displayName, expected[id], id.rawValue)
        }
        XCTAssertEqual(DashboardPanelID.abCompare.displayName, DSPABCopy.gateLabel)
        XCTAssertEqual(DashboardPanelID.abCompare.displayName, DSPABCopy.outlineTitle)
    }

    func testDiagnosticsSectionsUseDistinctIcons() {
        var seen = Set<String>()
        for id in DashboardPanelID.diagnosticsNested {
            let symbol = id.diagnosticsSymbol
            XCTAssertNotNil(symbol, id.rawValue)
            XCTAssertTrue(seen.insert(symbol ?? "").inserted, id.rawValue)
        }
        XCTAssertEqual(DashboardPanelID.diagCapture.diagnosticsSymbol, "waveform")
        XCTAssertEqual(DashboardPanelID.diagBitExact.diagnosticsSymbol, "checkmark.seal")
        XCTAssertEqual(DashboardPanelID.diagTrace.diagnosticsSymbol, "list.number")
        XCTAssertEqual(DashboardPanelID.diagLogging.diagnosticsSymbol, "text.alignleft")
        XCTAssertEqual(DashboardPanelID.tapProbe.diagnosticsSymbol, "doc.text")
        for id in DashboardPanelID.allCases where !DashboardPanelID.diagnosticsNested.contains(id) {
            XCTAssertNil(id.diagnosticsSymbol, id.rawValue)
        }
    }

    func testMoveCasesAreExhaustive() {
        XCTAssertEqual(DashboardPanelMove.allCases, [.up, .down, .top, .bottom])
    }

    func testResolveNilEmptyUnknownNestedDuplicateAndPartial() {
        XCTAssertEqual(DashboardPanelOrder.resolve(nil), DashboardPanelOrder.defaultOrder)
        XCTAssertEqual(DashboardPanelOrder.resolve([]), DashboardPanelOrder.defaultOrder)
        XCTAssertEqual(
            DashboardPanelOrder.resolve(["not-a-panel", "interpolator", "tone", "abCompare", "musicLog"]),
            DashboardPanelOrder.defaultOrder
        )
        XCTAssertEqual(DashboardPanelOrder.resolve(["analyser", "analyser", "outputs"]), [.analyser, .outputs, .dsp, .diagnostics])
        XCTAssertEqual(DashboardPanelOrder.resolve(["diagnostics", "dsp"]), [.diagnostics, .dsp, .outputs, .analyser])
        // A top-level musicLog is dropped; the remaining top-level order is kept.
        XCTAssertEqual(
            DashboardPanelOrder.resolve(["outputs", "musicLog", "dsp", "analyser", "diagnostics"]),
            DashboardPanelOrder.defaultOrder
        )
        XCTAssertEqual(
            DashboardPanelOrder.resolve(
                ["outputs", "dsp", "analyser", "diagnostics", "tapProbe", "mixClockCases"]
            ),
            DashboardPanelOrder.defaultOrder
        )
        let reversed = ["diagnostics", "analyser", "dsp", "musicLog", "outputs"]
        XCTAssertEqual(DashboardPanelOrder.resolve(reversed), [.diagnostics, .analyser, .dsp, .outputs])
    }

    func testEncodeNormalizesAndDropsNested() {
        XCTAssertEqual(DashboardPanelOrder.encode([.tone, .outputs, .outputs, .dsp]), ["outputs", "dsp", "analyser", "diagnostics"])
        XCTAssertEqual(
            DashboardPanelOrder.encode([.abCompare, .interpolator, .outputs]),
            ["outputs", "dsp", "analyser", "diagnostics"]
        )
        XCTAssertEqual(DashboardPanelOrder.resolve(["outputs", "musicLog", "dsp"]), [.outputs, .dsp, .analyser, .diagnostics])
        XCTAssertEqual(DashboardPanelOrder.encode(DashboardPanelOrder.defaultOrder), DashboardPanelOrder.defaultOrder.map(\.rawValue))
    }

    func testLoadSaveResetUsesSuiteDefaults() throws {
        let defaults = try XCTUnwrap(UserDefaults(suiteName: "quantap.tests.dashboardPanelOrder"))
        defaults.removePersistentDomain(forName: "quantap.tests.dashboardPanelOrder")
        XCTAssertEqual(DashboardPanelOrder.load(defaults: defaults), DashboardPanelOrder.defaultOrder)

        let custom: [DashboardPanelID] = [.analyser, .outputs, .dsp, .diagnostics]
        DashboardPanelOrder.save(custom, defaults: defaults)
        XCTAssertEqual(DashboardPanelOrder.load(defaults: defaults), custom)
        XCTAssertEqual(defaults.stringArray(forKey: DashboardPanelOrder.storageKey), custom.map(\.rawValue))

        DashboardPanelOrder.save([.tone, .analyser], defaults: defaults)
        XCTAssertEqual(DashboardPanelOrder.load(defaults: defaults), [.analyser, .outputs, .dsp, .diagnostics])

        DashboardPanelOrder.reset(defaults: defaults)
        XCTAssertNil(defaults.stringArray(forKey: DashboardPanelOrder.storageKey))
        XCTAssertEqual(DashboardPanelOrder.load(defaults: defaults), DashboardPanelOrder.defaultOrder)
    }

    func testCanMoveEveryActionAtEachEdge() {
        let order = DashboardPanelOrder.defaultOrder
        let first = order[0]
        let last = order[order.count - 1]
        let middle = order[1]
        XCTAssertFalse(DashboardPanelOrder.canMove(order, id: first, action: .up))
        XCTAssertFalse(DashboardPanelOrder.canMove(order, id: first, action: .top))
        XCTAssertTrue(DashboardPanelOrder.canMove(order, id: first, action: .down))
        XCTAssertTrue(DashboardPanelOrder.canMove(order, id: first, action: .bottom))
        XCTAssertFalse(DashboardPanelOrder.canMove(order, id: last, action: .down))
        XCTAssertFalse(DashboardPanelOrder.canMove(order, id: last, action: .bottom))
        XCTAssertTrue(DashboardPanelOrder.canMove(order, id: last, action: .up))
        XCTAssertTrue(DashboardPanelOrder.canMove(order, id: last, action: .top))
        for action in DashboardPanelMove.allCases {
            XCTAssertTrue(DashboardPanelOrder.canMove(order, id: middle, action: action), action.rawValue)
            for nested in DashboardPanelID.dspNested + DashboardPanelID.outputsNested + DashboardPanelID.diagnosticsNested {
                XCTAssertFalse(DashboardPanelOrder.canMove(order, id: nested, action: action), "\(nested.rawValue) \(action.rawValue)")
            }
            XCTAssertEqual(
                DashboardPanelOrder.canMove([], id: first, action: action),
                DashboardPanelOrder.canMove(order, id: first, action: action),
                action.rawValue
            )
        }
        XCTAssertEqual(DashboardPanelOrder.destinationIndex(order, id: first, action: .up), nil)
        XCTAssertEqual(DashboardPanelOrder.destinationIndex(order, id: first, action: .top), nil)
        XCTAssertEqual(DashboardPanelOrder.destinationIndex(order, id: last, action: .down), nil)
        XCTAssertEqual(DashboardPanelOrder.destinationIndex(order, id: last, action: .bottom), nil)
        XCTAssertEqual(DashboardPanelOrder.destinationIndex(order, id: first, action: .down), 1)
        XCTAssertEqual(DashboardPanelOrder.destinationIndex(order, id: first, action: .bottom), order.count - 1)
        XCTAssertEqual(DashboardPanelOrder.destinationIndex(order, id: last, action: .up), order.count - 2)
        XCTAssertEqual(DashboardPanelOrder.destinationIndex(order, id: last, action: .top), 0)
        XCTAssertEqual(DashboardPanelOrder.destinationIndex(order, id: middle, action: .up), 0)
        XCTAssertEqual(DashboardPanelOrder.destinationIndex(order, id: middle, action: .down), 2)
        XCTAssertEqual(DashboardPanelOrder.destinationIndex(order, id: middle, action: .top), 0)
        XCTAssertEqual(DashboardPanelOrder.destinationIndex(order, id: middle, action: .bottom), order.count - 1)
    }

    func testMovedActionEveryBranch() {
        let order = DashboardPanelOrder.defaultOrder
        XCTAssertEqual(DashboardPanelOrder.moved(order, id: .outputs, action: .down), [.dsp, .outputs, .analyser, .diagnostics])
        XCTAssertEqual(DashboardPanelOrder.moved(order, id: .outputs, action: .bottom), [.dsp, .analyser, .diagnostics, .outputs])
        XCTAssertEqual(DashboardPanelOrder.moved(order, id: .diagnostics, action: .up), [.outputs, .dsp, .diagnostics, .analyser])
        XCTAssertEqual(DashboardPanelOrder.moved(order, id: .diagnostics, action: .top), [.diagnostics, .outputs, .dsp, .analyser])
        XCTAssertEqual(DashboardPanelOrder.moved(order, id: .dsp, action: .up), [.dsp, .outputs, .analyser, .diagnostics])
        XCTAssertEqual(DashboardPanelOrder.moved(order, id: .dsp, action: .down), [.outputs, .analyser, .dsp, .diagnostics])
        XCTAssertEqual(DashboardPanelOrder.moved(order, id: .dsp, action: .top), [.dsp, .outputs, .analyser, .diagnostics])
        XCTAssertEqual(DashboardPanelOrder.moved(order, id: .dsp, action: .bottom), [.outputs, .analyser, .diagnostics, .dsp])
        XCTAssertEqual(DashboardPanelOrder.moved(order, id: .outputs, action: .up), order)
        XCTAssertEqual(DashboardPanelOrder.moved(order, id: .outputs, action: .top), order)
        XCTAssertEqual(DashboardPanelOrder.moved(order, id: .diagnostics, action: .down), order)
        XCTAssertEqual(DashboardPanelOrder.moved(order, id: .diagnostics, action: .bottom), order)
        XCTAssertEqual(DashboardPanelOrder.moved(order, id: .tone, action: .up), order)
        XCTAssertEqual(DashboardPanelOrder.moved(order, id: .diagLogging, action: .down), order)
        XCTAssertEqual(DashboardPanelOrder.moved(order, id: .tapProbe, action: .up), order)
    }

    func testMovedFromToBoundsAndIdentity() {
        let order = DashboardPanelOrder.defaultOrder
        XCTAssertEqual(DashboardPanelOrder.moved(order, from: 0, to: 0), order)
        XCTAssertEqual(DashboardPanelOrder.moved(order, from: -1, to: 0), order)
        XCTAssertEqual(DashboardPanelOrder.moved(order, from: 0, to: -1), order)
        XCTAssertEqual(DashboardPanelOrder.moved(order, from: 99, to: 0), order)
        XCTAssertEqual(DashboardPanelOrder.moved(order, from: 0, to: 99), order)
        XCTAssertEqual(DashboardPanelOrder.moved(order, from: 0, to: 2), [.dsp, .analyser, .outputs, .diagnostics])
        XCTAssertEqual(DashboardPanelOrder.moved(order, from: 3, to: 0), [.diagnostics, .outputs, .dsp, .analyser])
        XCTAssertEqual(DashboardPanelOrder.moved(order, from: 1, to: 3), [.outputs, .analyser, .diagnostics, .dsp])
        XCTAssertEqual(DashboardPanelOrder.moved(order, from: 0, to: order.count), [.dsp, .analyser, .diagnostics, .outputs])
        XCTAssertEqual(DashboardPanelOrder.moved([.tone, .outputs], from: 0, to: 1), [.dsp, .outputs, .analyser, .diagnostics])
    }

    func testDroppedEveryBranch() {
        let order = DashboardPanelOrder.defaultOrder
        XCTAssertEqual(DashboardPanelOrder.dropped(order, sourceRaw: nil, onto: .dsp), order)
        XCTAssertEqual(DashboardPanelOrder.dropped(order, sourceRaw: "", onto: .dsp), order)
        XCTAssertEqual(DashboardPanelOrder.dropped(order, sourceRaw: "tone", onto: .dsp), order)
        XCTAssertEqual(DashboardPanelOrder.dropped(order, sourceRaw: "abCompare", onto: .dsp), order)
        XCTAssertEqual(DashboardPanelOrder.dropped(order, sourceRaw: "musicLog", onto: .dsp), order) // unknown nested
        XCTAssertEqual(DashboardPanelOrder.dropped(order, sourceRaw: "outputs", onto: .tone), order)
        XCTAssertEqual(DashboardPanelOrder.dropped(order, sourceRaw: "outputs", onto: .diagLogging), order)
        XCTAssertEqual(DashboardPanelOrder.dropped(order, sourceRaw: "outputs", onto: .abCompare), order)
        XCTAssertEqual(DashboardPanelOrder.dropped(order, sourceRaw: "outputs", onto: .outputs), order)
        XCTAssertEqual(DashboardPanelOrder.dropped(order, sourceRaw: "outputs", onto: .dsp), [.dsp, .outputs, .analyser, .diagnostics])
        XCTAssertEqual(
            DashboardPanelOrder.dropped(order, sourceRaw: "diagnostics", onto: .outputs),
            [.diagnostics, .outputs, .dsp, .analyser]
        )
        XCTAssertEqual(
            DashboardPanelOrder.dropped([.analyser], sourceRaw: "outputs", onto: .analyser),
            [.outputs, .analyser, .dsp, .diagnostics]
        )
    }
}
