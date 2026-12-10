import Foundation
@testable import QuantapCore
import XCTest

final class QuantapCorePolicyTests: XCTestCase {
    func testHostlessBundleRunsWithoutAppHost() {
        XCTAssertNil(Bundle.main.object(forInfoDictionaryKey: "NSPrincipalClass"))
    }

    func testWAVUnknownLengthSizeConstantsMatchSpec() {
        XCTAssertEqual(QuantapCoreWAV.unknownLengthSize, UInt32.max)
        XCTAssertLessThan(QuantapCoreWAV.finiteDataSize, QuantapCoreWAV.unknownLengthSize)
        XCTAssertEqual(QuantapCoreWAV.headerBytes, 44)
    }

    func testFourCCEncodingIsBigEndianASCII() {
        XCTAssertEqual(QuantapCoreWAV.fourCC("RIFF"), 0x5249_4646)
        XCTAssertEqual(QuantapCoreWAV.fourCC("WAVE"), 0x5741_5645)
        XCTAssertEqual(QuantapCoreWAV.fourCC("fmt "), 0x666D_7420)
        XCTAssertEqual(QuantapCoreWAV.fourCC("data"), 0x6461_7461)
    }

    func testPanelOrderResolveMoveAndDrop() {
        let known = ["outputs", "dsp", "analyser", "diagnostics"]
        XCTAssertEqual(QuantapCorePanelOrder.resolve(nil, known: known), known)
        XCTAssertEqual(QuantapCorePanelOrder.resolve([], known: known), known)
        XCTAssertEqual(
            QuantapCorePanelOrder.resolve(["dsp", "bogus", "dsp", "outputs"], known: known),
            ["dsp", "outputs", "analyser", "diagnostics"]
        )
        XCTAssertEqual(
            QuantapCorePanelOrder.dropped(known, sourceRaw: "diagnostics", onto: "outputs", known: known),
            ["diagnostics", "outputs", "dsp", "analyser"]
        )
    }
}
