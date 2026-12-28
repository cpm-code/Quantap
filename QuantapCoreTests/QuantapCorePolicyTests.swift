import Foundation
@testable import QuantapCore
import Testing

@Suite
struct QuantapCorePolicyTests {
    @Test func testHostlessBundleRunsWithoutAppHost() {
        #expect(Bundle.main.object(forInfoDictionaryKey: "NSPrincipalClass") == nil)
    }

    @Test func testPanelOrderResolveMoveAndDrop() {
        let known = ["outputs", "dsp", "analyser", "diagnostics"]
        #expect(QuantapCorePanelOrder.resolve(nil, known: known) == known)
        #expect(QuantapCorePanelOrder.resolve([], known: known) == known)
        #expect(QuantapCorePanelOrder.resolve(["dsp", "bogus", "dsp", "outputs"], known: known) == ["dsp", "outputs", "analyser", "diagnostics"])
        #expect(QuantapCorePanelOrder.dropped(known, sourceRaw: "diagnostics", onto: "outputs", known: known) == ["diagnostics", "outputs", "dsp", "analyser"])
    }
}
