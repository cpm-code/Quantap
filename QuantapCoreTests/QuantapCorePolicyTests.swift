import Foundation
@testable import QuantapCore
import Testing

@Suite
struct QuantapCorePolicyTests {
    @Test func testHostlessBundleRunsWithoutAppHost() {
        #expect(Bundle.main.object(forInfoDictionaryKey: "NSPrincipalClass") == nil)
    }

    @Test func testWAVUnknownLengthSizeConstantsMatchSpec() {
        #expect(QuantapCoreWAV.unknownLengthSize == UInt32.max)
        #expect(QuantapCoreWAV.finiteDataSize < QuantapCoreWAV.unknownLengthSize)
        #expect(QuantapCoreWAV.headerBytes == 44)
    }

    @Test func testFourCCEncodingIsBigEndianASCII() {
        #expect(QuantapCoreWAV.fourCC("RIFF") == 0x5249_4646)
        #expect(QuantapCoreWAV.fourCC("WAVE") == 0x5741_5645)
        #expect(QuantapCoreWAV.fourCC("fmt ") == 0x666D_7420)
        #expect(QuantapCoreWAV.fourCC("data") == 0x6461_7461)
    }

    @Test func testPanelOrderResolveMoveAndDrop() {
        let known = ["outputs", "dsp", "analyser", "diagnostics"]
        #expect(QuantapCorePanelOrder.resolve(nil, known: known) == known)
        #expect(QuantapCorePanelOrder.resolve([], known: known) == known)
        #expect(QuantapCorePanelOrder.resolve(["dsp", "bogus", "dsp", "outputs"], known: known) == ["dsp", "outputs", "analyser", "diagnostics"])
        #expect(QuantapCorePanelOrder.dropped(known, sourceRaw: "diagnostics", onto: "outputs", known: known) == ["diagnostics", "outputs", "dsp", "analyser"])
    }
}
