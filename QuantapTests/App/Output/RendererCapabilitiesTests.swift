@testable import Quantap
import XCTest

final class RendererCapabilitiesTests: XCTestCase {
    private let dac24 = RendererCapabilities.make(rates: [StreamFormat.cdRate, StreamFormat.dvdRate, 88_200, 96_000, 176_400, 192_000, 352_800, 384_000])
    private let http192 = RendererCapabilities.make(rates: [StreamFormat.cdRate, StreamFormat.dvdRate, 88_200, 96_000, 176_400, 192_000])
    private let http16 = RendererCapabilities.make(bits: [16])
    private let http48Only = RendererCapabilities.make(rates: [StreamFormat.dvdRate])

    func testIntersectIsSharedGrid() {
        let inter = dac24.intersect(http192)
        XCTAssertFalse(inter.noSharedModes)
        XCTAssertTrue(inter.containsRate(176_400))
        XCTAssertFalse(inter.containsRate(352_800))
        XCTAssertEqual(inter.highestIntegerMultiplier(nativeRate: StreamFormat.cdRate, allowed: [2, 4, 8, 16]), 4)
    }

    func testSixteenBitRendererForcesSixteenBitPipe() {
        let inter = dac24.intersect(http16)
        let pipe = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2).capped(to: inter)
        XCTAssertEqual(pipe.bitDepth, 16)
        XCTAssertTrue(pipe.matchesRate(StreamFormat.cdRate))
        XCTAssertTrue(inter.accepts(pipe))
        XCTAssertFalse(http16.accepts(StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2)))
    }

    func testFortyEightKHzDACCannotIntegerUpsample() {
        let dac48 = RendererCapabilities.make()
        let allowed = [2, 4, 8, 16]
        XCTAssertEqual(dac48.highestIntegerMultiplier(nativeRate: StreamFormat.cdRate, allowed: allowed), 1)
        XCTAssertEqual(dac48.highestIntegerMultiplier(nativeRate: StreamFormat.dvdRate, allowed: allowed), 1)
        XCTAssertFalse(dac48.dspPointless(nativeRate: StreamFormat.cdRate, allowed: allowed))
        XCTAssertFalse(dac48.dspPointless(nativeRate: StreamFormat.dvdRate, allowed: allowed))
        XCTAssertFalse(RendererCapabilities.unknown.dspPointless(nativeRate: StreamFormat.cdRate, allowed: allowed))
    }

    func testOneNinetyTwoDACAllowsIntegerLOn441() {
        let dac192 = RendererCapabilities.make(rates: [StreamFormat.cdRate, StreamFormat.dvdRate, 88_200, 96_000, 176_400, 192_000])
        let allowed = [2, 4, 8, 16]
        XCTAssertEqual(dac192.highestIntegerMultiplier(nativeRate: StreamFormat.cdRate, allowed: allowed), 4)
        XCTAssertFalse(dac192.dspPointless(nativeRate: StreamFormat.cdRate, allowed: allowed))
        XCTAssertEqual(dac192.highestIntegerMultiplier(nativeRate: StreamFormat.dvdRate, allowed: allowed), 4)
        XCTAssertFalse(dac192.dspPointless(nativeRate: StreamFormat.dvdRate, allowed: allowed))
    }

    func testSixteenBitHighRateSinkCannotDSP() {
        let dac16 = RendererCapabilities.make(rates: [StreamFormat.cdRate, StreamFormat.dvdRate, 88_200, 96_000, 176_400, 192_000], bits: [16])
        let allowed = [2, 4, 8, 16]
        XCTAssertFalse(dac16.accepts24)
        XCTAssertFalse(dac16.accepts24(at: 88_200))
        XCTAssertEqual(dac16.highestIntegerMultiplier(nativeRate: StreamFormat.cdRate, allowed: allowed), 1)
        XCTAssertTrue(dac16.dspPointless(nativeRate: StreamFormat.cdRate, allowed: allowed))
        XCTAssertTrue(dac16.dspPointless(nativeRate: StreamFormat.dvdRate, allowed: allowed))
        var open16 = RendererCapabilities(rates: [], bitDepths: [16], channels: 2)
        open16.pcmRateOpen = true
        XCTAssertTrue(open16.dspPointless(nativeRate: StreamFormat.cdRate, allowed: allowed))
        XCTAssertFalse(RendererCapabilities.unknown.dspPointless(nativeRate: StreamFormat.cdRate, allowed: allowed))
    }

    func testDSPNeeds24AtLeastTwoTimesTap() {
        let allowed = [2, 4, 8, 16]
        let tap24Only = RendererCapabilities.make()
        XCTAssertTrue(tap24Only.accepts24)
        XCTAssertFalse(tap24Only.dspPointless(nativeRate: StreamFormat.cdRate, allowed: allowed))
        let twoX24 = RendererCapabilities.make(rates: [StreamFormat.cdRate, 88_200, 176_400], modes: [
            StreamFormat.live(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2),
            StreamFormat.live(sampleRate: 88_200, bitDepth: 24, channels: 2),
            StreamFormat.live(sampleRate: 176_400, bitDepth: 16, channels: 2),
        ])
        XCTAssertTrue(twoX24.accepts24(at: 88_200))
        XCTAssertFalse(twoX24.accepts24(at: 176_400))
        XCTAssertEqual(twoX24.highestIntegerMultiplier(nativeRate: StreamFormat.cdRate, allowed: allowed), 2)
        XCTAssertFalse(twoX24.dspPointless(nativeRate: StreamFormat.cdRate, allowed: allowed))
        let fourX24 = RendererCapabilities.make(rates: [StreamFormat.cdRate, 88_200, 176_400], modes: [
            StreamFormat.live(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2),
            StreamFormat.live(sampleRate: 88_200, bitDepth: 16, channels: 2),
            StreamFormat.live(sampleRate: 176_400, bitDepth: 24, channels: 2),
        ])
        XCTAssertEqual(fourX24.highestIntegerMultiplier(nativeRate: StreamFormat.cdRate, allowed: allowed), 4)
        XCTAssertFalse(fourX24.dspPointless(nativeRate: StreamFormat.cdRate, allowed: allowed))
    }

    func testNinetySixNativeNotOnFortyEightOnlyHTTP() {
        let inter = dac24.intersect(http48Only)
        XCTAssertTrue(inter.containsRate(StreamFormat.dvdRate))
        XCTAssertFalse(inter.containsRate(96_000))
        XCTAssertFalse(http48Only.accepts(StreamFormat(sampleRate: 96_000, bitDepth: 24, channels: 2)))
        XCTAssertTrue(dac24.accepts(StreamFormat(sampleRate: 96_000, bitDepth: 24, channels: 2)))
    }

    func testUnknownIntersectReturnsOther() {
        XCTAssertEqual(RendererCapabilities.unknown.intersect(dac24).rates, dac24.rates)
        XCTAssertTrue(RendererCapabilities.unknown.isUnknown)
        XCTAssertFalse(RendererCapabilities.none.isUnknown)
        XCTAssertTrue(RendererCapabilities.none.noSharedModes)
        XCTAssertFalse(RendererCapabilities.none.accepts(StreamFormat.fallback))
    }

    func testParseL32AndWAVDoesNotInvent32() {
        let l32 = RendererCapabilities.parse(sinkProtocolInfo: "http-get:*:audio/L32;rate=44100;channels=2:*")
        XCTAssertEqual(l32.bitDepths, [32])
        XCTAssertTrue(l32.accepts(StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 32, channels: 2)))
        let wav = RendererCapabilities.parse(sinkProtocolInfo: "http-get:*:audio/wav:*")
        XCTAssertEqual(wav.bitDepths.sorted(), [16, 24])
        XCTAssertFalse(wav.bitDepths.contains(32))
        let l16 = RendererCapabilities.parse(sinkProtocolInfo: "http-get:*:audio/L16;rate=44100;channels=2:*")
        XCTAssertEqual(l16.bitDepths, [16])
    }

    func testConcurrentDAC32AndLAN24KeepsPackedAt24() {
        let dac32 = RendererCapabilities.make(rates: [StreamFormat.cdRate, StreamFormat.dvdRate, 88_200, 96_000], bits: [16, 24, 32])
        let lan24 = RendererCapabilities.make(rates: [StreamFormat.cdRate, StreamFormat.dvdRate, 88_200, 96_000])
        let inter = dac32.intersect(lan24)
        XCTAssertEqual(inter.maxBitDepth(at: StreamFormat.cdRate), 24)
        XCTAssertEqual(PackedPipe.packedDepth(musicBits: 16, dspOn: true, always24: false, rendererMax: 24, dspOutputBits: 32), 32)
        XCTAssertEqual(
            PackedPipe.packedContentDepth(
                musicBits: 16, dspOn: true, always24: false, rendererMax: 24, dspOutputBits: 32
            ),
            24
        )
        XCTAssertTrue(dac32.accepts(StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 32, channels: 2)))
        XCTAssertFalse(lan24.accepts(StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 32, channels: 2)))
        XCTAssertFalse(inter.accepts(StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 32, channels: 2)))
    }

    func testOutputRouterModes() {
        XCTAssertEqual(OutputMode.allCases.count, 3)

        let localDACOnly = OutputRouter(localMode: .localDAC, remoteSelected: false)
        XCTAssertTrue(localDACOnly.isLocalDACMode)
        XCTAssertFalse(localDACOnly.usesRemoteHTTP)
        XCTAssertFalse(localDACOnly.usesHTTPOut)
        XCTAssertFalse(localDACOnly.usesLocalRenderer)
        XCTAssertFalse(localDACOnly.needsFanout)

        let local = OutputRouter(localMode: .localRenderer, remoteSelected: false)
        XCTAssertTrue(local.usesLocalRenderer)
        XCTAssertFalse(local.needsFanout)
        XCTAssertTrue(local.usesHTTPOut)

        let concurrent = OutputRouter(localMode: .localDAC, remoteSelected: true)
        XCTAssertTrue(concurrent.isLocalDACMode)
        XCTAssertTrue(concurrent.usesRemoteHTTP)
        XCTAssertTrue(concurrent.usesHTTPOut)
        XCTAssertFalse(concurrent.usesLocalRenderer)
        XCTAssertTrue(concurrent.needsFanout)

        let remoteOnly = OutputRouter(localMode: .off, remoteSelected: true)
        XCTAssertFalse(remoteOnly.isLocalDACMode)
        XCTAssertFalse(remoteOnly.usesLocalDAC)
        XCTAssertTrue(remoteOnly.usesRemoteHTTP)
        XCTAssertEqual(OutputMode.localDAC.title, "Local DAC")
        XCTAssertEqual(OutputMode.localRenderer.title, "Local renderer")
        XCTAssertEqual(OutputMode.remoteRenderer.title, "Remote renderer")
        XCTAssertEqual(OutputMode.localDAC.systemImage, "memorychip")
        XCTAssertEqual(OutputMode.localRenderer.systemImage, "dot.radiowaves.left.and.right")
        XCTAssertEqual(OutputMode.remoteRenderer.systemImage, "dot.radiowaves.up.forward")
        XCTAssertEqual(OutputMode.localDAC.caption, "Packed PCM straight to the Local DAC. No HTTP hop.")
        XCTAssertEqual(OutputMode.localRenderer.caption, "This Mac GETs Quantap’s stream, then drives the same DAC.")
        XCTAssertEqual(OutputMode.remoteRenderer.caption, "HTTP to a box on this network. The Local DAC can monitor locally.")
        XCTAssertEqual(LocalMonitorMode.allCases.count, 3)
        XCTAssertEqual(LocalMonitorMode.off.title, "Off")
        XCTAssertEqual(LocalMonitorMode.localDAC.title, "Local DAC")
        XCTAssertEqual(LocalMonitorMode.localRenderer.title, "Local renderer")
        XCTAssertTrue(remoteOnly.usesHTTPOut)
        XCTAssertFalse(remoteOnly.needsFanout)
    }

    func testOutputPolicyExclusivityAndLegacyRawValue() {
        XCTAssertFalse(OutputPolicy.mayCombineLocalDACAndLocalRenderer())
        XCTAssertTrue(OutputPolicy.hogExclusive(.localDAC))
        XCTAssertTrue(OutputPolicy.hogExclusive(.localRenderer))
        XCTAssertFalse(OutputPolicy.hogExclusive(.off))
        XCTAssertTrue(OutputPolicy.needsFanout(localMode: .localDAC, remoteSelected: true))
        XCTAssertFalse(OutputPolicy.needsFanout(localMode: .localRenderer, remoteSelected: true))
        XCTAssertTrue(OutputPolicy.defaultVolumeIsSoftware())
        // Every current raw value round-trips; every retired one still opens.
        for mode in OutputMode.allCases {
            XCTAssertEqual(OutputMode(rawValue: mode.persistName), mode)
        }
        for mode in LocalMonitorMode.allCases {
            XCTAssertEqual(LocalMonitorMode(rawValue: mode.persistName), mode)
        }
        XCTAssertEqual(OutputMode.allCases.map(\.persistName), ["localDAC", "localRenderer", "remoteRenderer"])
        XCTAssertEqual(LocalMonitorMode.allCases.map(\.persistName), ["off", "localDAC", "localRenderer"])
        XCTAssertEqual(OutputMode(rawValue: "directDAC"), .localDAC)
        XCTAssertEqual(OutputMode(rawValue: "testDLNA"), .localRenderer)
        XCTAssertEqual(OutputMode(rawValue: "lan"), .remoteRenderer)
        XCTAssertNil(OutputMode(rawValue: "internalRenderer"))
        XCTAssertNil(OutputMode(rawValue: ""))
        XCTAssertEqual(LocalMonitorMode(rawValue: "directDAC"), .localDAC)
        XCTAssertEqual(LocalMonitorMode(rawValue: "testDLNA"), .localRenderer)
        XCTAssertNil(LocalMonitorMode(rawValue: "lan"), "remote is not a local monitor")
        XCTAssertNil(LocalMonitorMode(rawValue: ""))
        let fromLAN = OutputPolicy.router(mode: .remoteRenderer, lanMonitorEnabled: true, remoteSelected: true)
        XCTAssertTrue(fromLAN.isLocalDACMode)
        XCTAssertTrue(fromLAN.needsFanout)
        let localDACOnly = OutputPolicy.router(mode: .localDAC, lanMonitorEnabled: false, remoteSelected: false)
        let local = OutputPolicy.router(mode: .localRenderer, lanMonitorEnabled: false, remoteSelected: false)
        let remoteOnly = OutputPolicy.router(mode: .remoteRenderer, lanMonitorEnabled: false, remoteSelected: true)
        XCTAssertFalse(OutputPolicy.hogReleased(from: .localDAC, to: .localRenderer))
        XCTAssertTrue(OutputPolicy.hogReleased(from: .localDAC, to: .off))
        XCTAssertTrue(OutputPolicy.hogReleased(from: .localRenderer, to: .off))
        XCTAssertFalse(OutputPolicy.hogReleased(from: .off, to: .localDAC))
        XCTAssertTrue(OutputPolicy.fanoutStarts(from: localDACOnly, to: fromLAN))
        XCTAssertTrue(OutputPolicy.fanoutStops(from: fromLAN, to: local))
        XCTAssertTrue(OutputPolicy.fanoutStarts(from: remoteOnly, to: fromLAN))
        XCTAssertFalse(OutputPolicy.fanoutStarts(from: fromLAN, to: fromLAN))
        XCTAssertFalse(remoteOnly.needsFanout)
        XCTAssertTrue(fromLAN.needsFanout)
        let remoteDeselected = OutputPolicy.router(mode: .remoteRenderer, lanMonitorEnabled: true, remoteSelected: false)
        XCTAssertEqual(remoteDeselected.localMode, .localDAC)
        XCTAssertFalse(remoteDeselected.usesRemoteHTTP)
        XCTAssertFalse(remoteDeselected.needsFanout)
        let remoteOff = OutputPolicy.router(mode: .remoteRenderer, lanMonitorEnabled: false, remoteSelected: false)
        XCTAssertEqual(remoteOff.localMode, .off)
        XCTAssertFalse(remoteOff.usesRemoteHTTP)
        XCTAssertFalse(remoteOff.needsFanout)
        for mode in OutputMode.allCases {
            for lan in [false, true] {
                for remote in [false, true] {
                    let router = OutputPolicy.router(mode: mode, lanMonitorEnabled: lan, remoteSelected: remote)
                    switch mode {
                    case .localDAC:
                        XCTAssertEqual(router.localMode, .localDAC, "\(mode)")
                        XCTAssertFalse(router.remoteSelected)
                    case .localRenderer:
                        XCTAssertEqual(router.localMode, .localRenderer, "\(mode)")
                        XCTAssertFalse(router.remoteSelected)
                    case .remoteRenderer:
                        XCTAssertEqual(router.localMode, lan ? .localDAC : .off)
                        XCTAssertEqual(router.remoteSelected, remote)
                    @unknown default:
                        XCTFail("mode \(mode)")
                    }
                }
            }
        }
    }
}

// Test-only views on C door exports; production calls the doors directly.

extension RendererCapabilities {
    func intersect(_ other: RendererCapabilities) -> RendererCapabilities {
        var outRates = [Double](repeating: 0, count: max(rates.count + other.rates.count, 16))
        var outDepths = [Int32](repeating: 0, count: max(bitDepths.count + other.bitDepths.count, 8))
        var outModes = [QuantapStreamMode](repeating: QuantapStreamMode(), count: max(modes.count + other.modes.count, rates.count * bitDepths.count + 32))
        var outChannels: Int32 = 2
        var outRateCount: Int32 = 0
        var outDepthCount: Int32 = 0
        var outModeCount: Int32 = 0
        let ok: Int32 = formatArrays { aRates, aRateCount, aModeRates, aModeDepths, aModeCount, aDepths, aDepthCount in
            other.formatArrays { bRates, bRateCount, bModeRates, bModeDepths, bModeCount, bDepths, bDepthCount in
                outRates.withUnsafeMutableBufferPointer { rateBuf in
                    outDepths.withUnsafeMutableBufferPointer { depthBuf in
                        outModes.withUnsafeMutableBufferPointer { modeBuf in
                            quantap_renderer_intersect(isUnknown ? 1 : 0, noSharedModes ? 1 : 0, pcmRateOpen ? 1 : 0, pipeInt(channels), aRates, aRateCount, aDepths, aDepthCount, aModeRates, aModeDepths, aModeCount, other.isUnknown ? 1 : 0, other.noSharedModes ? 1 : 0, other.pcmRateOpen ? 1 : 0, pipeInt(other.channels), bRates, bRateCount, bDepths, bDepthCount, bModeRates, bModeDepths, bModeCount, &outChannels, rateBuf.baseAddress, Int32(rateBuf.count), &outRateCount, depthBuf.baseAddress, Int32(depthBuf.count), &outDepthCount, modeBuf.baseAddress, Int32(modeBuf.count), &outModeCount)
                        }
                    }
                }
            }
        }
        guard ok != 0 else { return .none }
        return RendererCapabilities(rates: (0..<Int(outRateCount)).map { outRates[$0] }, bitDepths: (0..<Int(outDepthCount)).map { Int(outDepths[$0]) }, channels: Int(outChannels), modes: (0..<Int(outModeCount)).map { StreamFormat.live(sampleRate: outModes[$0].sampleRate, bitDepth: Int(outModes[$0].bitDepth), channels: Int(outModes[$0].channels)) })
    }

    func highestIntegerMultiplier(nativeRate: Double, allowed: [Int]) -> Int {
        legalMultipliers(nativeRate: nativeRate, allowed: allowed).last ?? 1
    }
}
