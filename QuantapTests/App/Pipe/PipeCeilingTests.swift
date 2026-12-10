@testable import Quantap
import XCTest

final class PipeCeilingTests: XCTestCase {
    private let dac192 = RendererCapabilities.make(rates: [StreamFormat.cdRate, StreamFormat.dvdRate, 88_200, 96_000, 176_400, 192_000])
    private let remote96 = RendererCapabilities.make(rates: [StreamFormat.cdRate, StreamFormat.dvdRate, 88_200, 96_000])
    private let remote16 = RendererCapabilities.make(rates: [StreamFormat.cdRate, StreamFormat.dvdRate, 88_200, 96_000], bits: [16])
    private let dac48 = RendererCapabilities.make()

    func testPublishParameterized() {
        struct Expect {
            let owners: PipeCeilingOwners
            let labelContains: String?
            let has192: Bool?
            let has96: Bool?
            let dspAllowed441: Bool
            let maxL441Auto: Int?
            let generation: UInt64
            let noShared: Bool
        }
        struct Case {
            let remote: RendererCapabilities
            let dac: RendererCapabilities
            let remoteArmed: Bool
            let localDACArmed: Bool
            let remoteName: String?
            let dacName: String?
            let previousGeneration: UInt64
            let expect: Expect
            let label: String
        }
        let cases: [Case] = [
            .init(remote: .unknown, dac: dac192, remoteArmed: false, localDACArmed: true,
                  remoteName: nil, dacName: "RME", previousGeneration: 0,
                  expect: .init(owners: .dac, labelContains: "RME", has192: true, has96: true,
                                dspAllowed441: true, maxL441Auto: 4, generation: 1, noShared: false),
                  label: "DAC only"),
            .init(remote: remote96, dac: dac192, remoteArmed: true, localDACArmed: false,
                  remoteName: "KEF LSX", dacName: "RME", previousGeneration: 3,
                  expect: .init(owners: .remote, labelContains: "KEF LSX", has192: false, has96: true,
                                dspAllowed441: true, maxL441Auto: 2, generation: 4, noShared: false),
                  label: "remote only"),
            .init(remote: remote96, dac: dac192, remoteArmed: true, localDACArmed: true,
                  remoteName: "KEF LSX", dacName: "RME", previousGeneration: 0,
                  expect: .init(owners: .dacAndRemote, labelContains: "∩", has192: false, has96: true,
                                dspAllowed441: true, maxL441Auto: 2, generation: 1, noShared: false),
                  label: "both ∩ drops DAC-only 192"),
            .init(remote: remote16, dac: dac192, remoteArmed: true, localDACArmed: true,
                  remoteName: "16-bit box", dacName: "RME", previousGeneration: 1,
                  expect: .init(owners: .dacAndRemote, labelContains: nil, has192: nil, has96: nil,
                                dspAllowed441: false, maxL441Auto: nil, generation: 2, noShared: false),
                  label: "16-bit ∩ blocks DSP"),
            .init(remote: RendererCapabilities(rates: [StreamFormat.dvdRate], bitDepths: [24], channels: 2),
                  dac: RendererCapabilities(rates: [StreamFormat.cdRate], bitDepths: [24], channels: 2),
                  remoteArmed: true, localDACArmed: true,
                  remoteName: "48-only", dacName: "44.1-only", previousGeneration: 0,
                  expect: .init(owners: .none, labelContains: "no shared mode", has192: nil, has96: nil,
                                dspAllowed441: false, maxL441Auto: nil, generation: 1, noShared: true),
                  label: "no shared rate → none"),
            .init(remote: remote96, dac: dac192, remoteArmed: false, localDACArmed: false,
                  remoteName: "X", dacName: "Y", previousGeneration: 9,
                  expect: .init(owners: .unknown, labelContains: nil, has192: nil, has96: nil,
                                dspAllowed441: true, maxL441Auto: nil, generation: 10, noShared: false),
                  label: "neither armed → unknown (does not lock DSP off)"),
            .init(remote: remote96, dac: dac48, remoteArmed: true, localDACArmed: true,
                  remoteName: "KEF", dacName: "Built-in", previousGeneration: 0,
                  expect: .init(owners: .dacAndRemote, labelContains: nil, has192: nil, has96: nil,
                                dspAllowed441: true, maxL441Auto: 1, generation: 1, noShared: false),
                  label: "48 kHz DAC ∩ remote → 1× DSP"),
        ]
        for c in cases {
            let pub = PipeCeiling.publish(
                remote: c.remote,
                dac: c.dac,
                remoteArmed: c.remoteArmed,
                localDACArmed: c.localDACArmed,
                remoteName: c.remoteName,
                dacName: c.dacName,
                previousGeneration: c.previousGeneration
            )
            XCTAssertEqual(pub.owners, c.expect.owners, c.label)
            XCTAssertEqual(pub.generation, c.expect.generation, c.label)
            XCTAssertEqual(pub.dspAllowed(nativeRate: StreamFormat.cdRate), c.expect.dspAllowed441, c.label)
            if let s = c.expect.labelContains {
                XCTAssertTrue(pub.ownerLabel.contains(s), "\(c.label): label \(pub.ownerLabel)")
            }
            if let v = c.expect.has192 {
                XCTAssertEqual(pub.caps.containsRate(192_000), v, "\(c.label) 192")
            }
            if let v = c.expect.has96 {
                XCTAssertEqual(pub.caps.containsRate(96_000), v, "\(c.label) 96")
            }
            if let L = c.expect.maxL441Auto {
                XCTAssertEqual(pub.maxL(mode: .auto, nativeRate: StreamFormat.cdRate), L, c.label)
            }
            if c.expect.noShared {
                XCTAssertTrue(pub.caps.noSharedModes, c.label)
            }
            if c.label.hasPrefix("16-bit") {
                XCTAssertTrue(pub.caps.dspPointless(nativeRate: StreamFormat.cdRate, allowed: DSPLive.allowedMultipliers), c.label)
            }
        }
    }
}
