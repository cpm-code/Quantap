@testable import Quantap
import Testing

struct DashboardPanelOrderTests {
    @Test func topLevelAndNestedPartitionEveryCase() {
        let top = Set(DashboardPanelID.topLevel)
        #expect(DashboardPanelID.topLevel == [.profiles, .outputs, .dsp, .analyser, .diagnostics])
        for id in DashboardPanelID.allCases {
            #expect(id.isTopLevel == top.contains(id), "\(id.rawValue)")
            #expect(!(id.displayName.isEmpty), "\(id.rawValue)")
            #expect(id.storageKey == "dashboardPanelExpanded.\(id.rawValue)")
        }
    }

    @Test func displayNameEveryCase() {
        let expected: [DashboardPanelID: String] = [
            .dsp: "DSP",
            .abCompare: "A|B",
            .interpolator: "Interpolator",
            .tone: "PEQ",
            .loudness: "Loudness",
            .crossfeed: "Crossfeed",
            .dspOutput: "Output",
            .profiles: "Profiles",
            .outputs: "Outputs",
            .remoteRenderers: "Remote renderers",
            .outputsDoP: "DSD",
            .outputsSync: "Sync",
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
        #expect(Set(expected.keys) == Set(DashboardPanelID.allCases))
        for id in DashboardPanelID.allCases {
            #expect(id.displayName == expected[id], "\(id.rawValue)")
        }
        #expect(DashboardPanelID.abCompare.displayName == DSPABCopy.gateLabel)
        #expect(DashboardPanelID.abCompare.displayName == DSPABCopy.outlineTitle)
    }

    @Test func diagnosticsSectionsUseDistinctIcons() {
        let diagSections: [DashboardPanelID] = [
            .diagCapture, .diagChrome, .diagBitExact, .diagTrace,
            .diagLogging, .tapProbe,
        ]
        var seen = Set<String>()
        for id in diagSections {
            let symbol = id.diagnosticsSymbol
            #expect(symbol != nil, "\(id.rawValue)")
            #expect(seen.insert(symbol ?? "").inserted, "\(id.rawValue)")
        }
        #expect(DashboardPanelID.diagCapture.diagnosticsSymbol == "waveform")
        #expect(DashboardPanelID.diagBitExact.diagnosticsSymbol == "checkmark.seal")
        #expect(DashboardPanelID.diagTrace.diagnosticsSymbol == "list.number")
        #expect(DashboardPanelID.diagLogging.diagnosticsSymbol == "text.alignleft")
        #expect(DashboardPanelID.tapProbe.diagnosticsSymbol == "doc.text")
        for id in DashboardPanelID.allCases where !diagSections.contains(id) {
            #expect(id.diagnosticsSymbol == nil, "\(id.rawValue)")
        }
    }

    @Test func moveCasesAreExhaustive() {
        #expect(DashboardPanelMove.allCases == [.up, .down, .top, .bottom])
    }

    @Test func resolveNilEmptyUnknownNestedDuplicateAndPartial() {
        #expect(DashboardPanelOrder.resolve(nil) == DashboardPanelOrder.defaultOrder)
        #expect(DashboardPanelOrder.resolve([]) == DashboardPanelOrder.defaultOrder)
        #expect(DashboardPanelOrder.resolve(["not-a-panel", "interpolator", "tone", "abCompare", "musicLog"]) == DashboardPanelOrder.defaultOrder)
        #expect(DashboardPanelOrder.resolve(["analyser", "analyser", "outputs"]) == [.analyser, .outputs, .profiles, .dsp, .diagnostics])
        #expect(DashboardPanelOrder.resolve(["diagnostics", "dsp"]) == [.diagnostics, .dsp, .profiles, .outputs, .analyser])
        // A top-level musicLog is dropped; the remaining top-level order is kept.
        #expect(DashboardPanelOrder.resolve(["outputs", "musicLog", "dsp", "analyser", "diagnostics"]) == [.outputs, .dsp, .analyser, .diagnostics, .profiles])
        #expect(DashboardPanelOrder.resolve(
            ["outputs", "dsp", "analyser", "diagnostics", "tapProbe", "mixClockCases"]
        ) == [.outputs, .dsp, .analyser, .diagnostics, .profiles])
        let reversed = ["diagnostics", "analyser", "dsp", "musicLog", "outputs"]
        #expect(DashboardPanelOrder.resolve(reversed) == [.diagnostics, .analyser, .dsp, .outputs, .profiles])
    }

    @Test func encodeNormalizesAndDropsNested() {
        #expect(DashboardPanelOrder.encode([.tone, .outputs, .outputs, .dsp]) == ["outputs", "dsp", "profiles", "analyser", "diagnostics"])
        #expect(DashboardPanelOrder.encode([.abCompare, .interpolator, .outputs]) == ["outputs", "profiles", "dsp", "analyser", "diagnostics"])
        #expect(DashboardPanelOrder.resolve(["outputs", "musicLog", "dsp"]) == [.outputs, .dsp, .profiles, .analyser, .diagnostics])
        #expect(DashboardPanelOrder.encode(DashboardPanelOrder.defaultOrder) == DashboardPanelOrder.defaultOrder.map(\.rawValue))
    }

    @Test func loadSaveResetUsesSuiteDefaults() throws {
        try AudioTestHelpers.withEphemeralDefaults { defaults in
            #expect(DashboardPanelOrder.load(defaults: defaults) == DashboardPanelOrder.defaultOrder)

            let custom: [DashboardPanelID] = [.analyser, .outputs, .dsp, .diagnostics, .profiles]
            DashboardPanelOrder.save(custom, defaults: defaults)
            #expect(DashboardPanelOrder.load(defaults: defaults) == custom)
            #expect(defaults.stringArray(forKey: DashboardPanelOrder.storageKey) == custom.map(\.rawValue))

            DashboardPanelOrder.save([.tone, .analyser], defaults: defaults)
            #expect(DashboardPanelOrder.load(defaults: defaults) == [.analyser, .profiles, .outputs, .dsp, .diagnostics])

            DashboardPanelOrder.reset(defaults: defaults)
            #expect(defaults.stringArray(forKey: DashboardPanelOrder.storageKey) == nil)
            #expect(DashboardPanelOrder.load(defaults: defaults) == DashboardPanelOrder.defaultOrder)
        }
    }

    @Test func canMoveEveryActionAtEachEdge() {
        let order = DashboardPanelOrder.defaultOrder
        let first = order[0]
        let last = order[order.count - 1]
        let middle = order[1]
        #expect(!(DashboardPanelOrder.canMove(order, id: first, action: .up)))
        #expect(!(DashboardPanelOrder.canMove(order, id: first, action: .top)))
        #expect(DashboardPanelOrder.canMove(order, id: first, action: .down))
        #expect(DashboardPanelOrder.canMove(order, id: first, action: .bottom))
        #expect(!(DashboardPanelOrder.canMove(order, id: last, action: .down)))
        #expect(!(DashboardPanelOrder.canMove(order, id: last, action: .bottom)))
        #expect(DashboardPanelOrder.canMove(order, id: last, action: .up))
        #expect(DashboardPanelOrder.canMove(order, id: last, action: .top))
        for action in DashboardPanelMove.allCases {
            #expect(DashboardPanelOrder.canMove(order, id: middle, action: action), "\(action.rawValue)")
            for nested in DashboardPanelID.allCases where !nested.isTopLevel {
                #expect(!(DashboardPanelOrder.canMove(order, id: nested, action: action)), "\(nested.rawValue) \(action.rawValue)")
            }
            #expect(DashboardPanelOrder.canMove([], id: first, action: action) == DashboardPanelOrder.canMove(order, id: first, action: action), "\(action.rawValue)")
        }
        #expect(DashboardPanelOrder.destinationIndex(order, id: first, action: .up) == nil)
        #expect(DashboardPanelOrder.destinationIndex(order, id: first, action: .top) == nil)
        #expect(DashboardPanelOrder.destinationIndex(order, id: last, action: .down) == nil)
        #expect(DashboardPanelOrder.destinationIndex(order, id: last, action: .bottom) == nil)
        #expect(DashboardPanelOrder.destinationIndex(order, id: first, action: .down) == 1)
        #expect(DashboardPanelOrder.destinationIndex(order, id: first, action: .bottom) == order.count - 1)
        #expect(DashboardPanelOrder.destinationIndex(order, id: last, action: .up) == order.count - 2)
        #expect(DashboardPanelOrder.destinationIndex(order, id: last, action: .top) == 0)
        #expect(DashboardPanelOrder.destinationIndex(order, id: middle, action: .up) == 0)
        #expect(DashboardPanelOrder.destinationIndex(order, id: middle, action: .down) == 2)
        #expect(DashboardPanelOrder.destinationIndex(order, id: middle, action: .top) == 0)
        #expect(DashboardPanelOrder.destinationIndex(order, id: middle, action: .bottom) == order.count - 1)
    }

    @Test func movedActionEveryBranch() {
        let order = DashboardPanelOrder.defaultOrder
        #expect(DashboardPanelOrder.moved(order, id: .outputs, action: .down) == [.profiles, .dsp, .outputs, .analyser, .diagnostics])
        #expect(DashboardPanelOrder.moved(order, id: .outputs, action: .bottom) == [.profiles, .dsp, .analyser, .diagnostics, .outputs])
        #expect(DashboardPanelOrder.moved(order, id: .diagnostics, action: .up) == [.profiles, .outputs, .dsp, .diagnostics, .analyser])
        #expect(DashboardPanelOrder.moved(order, id: .diagnostics, action: .top) == [.diagnostics, .profiles, .outputs, .dsp, .analyser])
        #expect(DashboardPanelOrder.moved(order, id: .dsp, action: .up) == [.profiles, .dsp, .outputs, .analyser, .diagnostics])
        #expect(DashboardPanelOrder.moved(order, id: .dsp, action: .down) == [.profiles, .outputs, .analyser, .dsp, .diagnostics])
        #expect(DashboardPanelOrder.moved(order, id: .dsp, action: .top) == [.dsp, .profiles, .outputs, .analyser, .diagnostics])
        #expect(DashboardPanelOrder.moved(order, id: .dsp, action: .bottom) == [.profiles, .outputs, .analyser, .diagnostics, .dsp])
        #expect(DashboardPanelOrder.moved(order, id: .profiles, action: .up) == order)
        #expect(DashboardPanelOrder.moved(order, id: .profiles, action: .top) == order)
        #expect(DashboardPanelOrder.moved(order, id: .diagnostics, action: .down) == order)
        #expect(DashboardPanelOrder.moved(order, id: .diagnostics, action: .bottom) == order)
        #expect(DashboardPanelOrder.moved(order, id: .tone, action: .up) == order)
        #expect(DashboardPanelOrder.moved(order, id: .diagLogging, action: .down) == order)
        #expect(DashboardPanelOrder.moved(order, id: .tapProbe, action: .up) == order)
    }

    @Test func movedFromToBoundsAndIdentity() {
        let order = DashboardPanelOrder.defaultOrder
        #expect(DashboardPanelOrder.moved(order, from: 0, to: 0) == order)
        #expect(DashboardPanelOrder.moved(order, from: -1, to: 0) == order)
        #expect(DashboardPanelOrder.moved(order, from: 0, to: -1) == order)
        #expect(DashboardPanelOrder.moved(order, from: 99, to: 0) == order)
        #expect(DashboardPanelOrder.moved(order, from: 0, to: 99) == order)
        #expect(DashboardPanelOrder.moved(order, from: 0, to: 2) == [.outputs, .dsp, .profiles, .analyser, .diagnostics])
        #expect(DashboardPanelOrder.moved(order, from: 4, to: 0) == [.diagnostics, .profiles, .outputs, .dsp, .analyser])
        #expect(DashboardPanelOrder.moved(order, from: 1, to: 4) == [.profiles, .dsp, .analyser, .diagnostics, .outputs])
        #expect(DashboardPanelOrder.moved(order, from: 0, to: order.count) == [.outputs, .dsp, .analyser, .diagnostics, .profiles])
        #expect(DashboardPanelOrder.moved([.tone, .outputs], from: 0, to: 1) == [.profiles, .outputs, .dsp, .analyser, .diagnostics])
    }

    @Test func droppedEveryBranch() {
        let order = DashboardPanelOrder.defaultOrder
        #expect(DashboardPanelOrder.dropped(order, sourceRaw: nil, onto: .dsp) == order)
        #expect(DashboardPanelOrder.dropped(order, sourceRaw: "", onto: .dsp) == order)
        #expect(DashboardPanelOrder.dropped(order, sourceRaw: "tone", onto: .dsp) == order)
        #expect(DashboardPanelOrder.dropped(order, sourceRaw: "abCompare", onto: .dsp) == order)
        #expect(DashboardPanelOrder.dropped(order, sourceRaw: "musicLog", onto: .dsp) == order) // unknown nested
        #expect(DashboardPanelOrder.dropped(order, sourceRaw: "outputs", onto: .tone) == order)
        #expect(DashboardPanelOrder.dropped(order, sourceRaw: "outputs", onto: .diagLogging) == order)
        #expect(DashboardPanelOrder.dropped(order, sourceRaw: "outputs", onto: .abCompare) == order)
        #expect(DashboardPanelOrder.dropped(order, sourceRaw: "outputs", onto: .outputs) == order)
        #expect(DashboardPanelOrder.dropped(order, sourceRaw: "outputs", onto: .dsp) == [.profiles, .dsp, .outputs, .analyser, .diagnostics])
        #expect(DashboardPanelOrder.dropped(order, sourceRaw: "diagnostics", onto: .outputs) == [.profiles, .diagnostics, .outputs, .dsp, .analyser])
        #expect(DashboardPanelOrder.dropped([.analyser], sourceRaw: "outputs", onto: .analyser) == [.outputs, .analyser, .profiles, .dsp, .diagnostics])
    }
}
