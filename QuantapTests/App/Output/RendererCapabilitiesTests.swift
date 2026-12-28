@testable import Quantap
import Testing

struct RendererCapabilitiesTests {
    private let dac24 = RendererCapabilities.make(rates: [StreamFormat.cdRate, StreamFormat.dvdRate, 88_200, 96_000, 176_400, 192_000, 352_800, 384_000])
    private let http192 = RendererCapabilities.make(rates: [StreamFormat.cdRate, StreamFormat.dvdRate, 88_200, 96_000, 176_400, 192_000])
    private let http16 = RendererCapabilities.make(bits: [16])
    private let http48Only = RendererCapabilities.make(rates: [StreamFormat.dvdRate])

    @Test func intersectIsSharedGrid() {
        let inter = dac24.intersect(http192)
        #expect(!(inter.noSharedModes))
        #expect(inter.containsRate(176_400))
        #expect(!(inter.containsRate(352_800)))
        #expect(inter.highestIntegerMultiplier(nativeRate: StreamFormat.cdRate, allowed: [2, 4, 8, 16]) == 4)
    }

    @Test func sixteenBitRendererForcesSixteenBitPipe() {
        let inter = dac24.intersect(http16)
        let pipe = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2).capped(to: inter)
        #expect(pipe.bitDepth == 16)
        #expect(pipe.matchesRate(StreamFormat.cdRate))
        #expect(inter.accepts(pipe))
        #expect(!(http16.accepts(StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2))))
    }

    @Test func fortyEightKHzDACCannotIntegerUpsample() {
        let dac48 = RendererCapabilities.make()
        let allowed = [2, 4, 8, 16]
        #expect(dac48.highestIntegerMultiplier(nativeRate: StreamFormat.cdRate, allowed: allowed) == 1)
        #expect(dac48.highestIntegerMultiplier(nativeRate: StreamFormat.dvdRate, allowed: allowed) == 1)
        #expect(!(dac48.dspPointless(nativeRate: StreamFormat.cdRate, allowed: allowed)))
        #expect(!(dac48.dspPointless(nativeRate: StreamFormat.dvdRate, allowed: allowed)))
        #expect(!(RendererCapabilities.unknown.dspPointless(nativeRate: StreamFormat.cdRate, allowed: allowed)))
    }

    @Test func oneNinetyTwoDACAllowsIntegerLOn441() {
        let dac192 = RendererCapabilities.make(rates: [StreamFormat.cdRate, StreamFormat.dvdRate, 88_200, 96_000, 176_400, 192_000])
        let allowed = [2, 4, 8, 16]
        #expect(dac192.highestIntegerMultiplier(nativeRate: StreamFormat.cdRate, allowed: allowed) == 4)
        #expect(!(dac192.dspPointless(nativeRate: StreamFormat.cdRate, allowed: allowed)))
        #expect(dac192.highestIntegerMultiplier(nativeRate: StreamFormat.dvdRate, allowed: allowed) == 4)
        #expect(!(dac192.dspPointless(nativeRate: StreamFormat.dvdRate, allowed: allowed)))
    }

    @Test func sixteenBitHighRateSinkCannotDSP() {
        let dac16 = RendererCapabilities.make(rates: [StreamFormat.cdRate, StreamFormat.dvdRate, 88_200, 96_000, 176_400, 192_000], bits: [16])
        let allowed = [2, 4, 8, 16]
        #expect(!(dac16.accepts24))
        #expect(!(dac16.accepts24(at: 88_200)))
        #expect(dac16.highestIntegerMultiplier(nativeRate: StreamFormat.cdRate, allowed: allowed) == 1)
        #expect(dac16.dspPointless(nativeRate: StreamFormat.cdRate, allowed: allowed))
        #expect(dac16.dspPointless(nativeRate: StreamFormat.dvdRate, allowed: allowed))
        var open16 = RendererCapabilities(rates: [], bitDepths: [16], channels: 2)
        open16.pcmRateOpen = true
        #expect(open16.dspPointless(nativeRate: StreamFormat.cdRate, allowed: allowed))
        #expect(!(RendererCapabilities.unknown.dspPointless(nativeRate: StreamFormat.cdRate, allowed: allowed)))
    }

    @Test func dSPNeeds24AtLeastTwoTimesTap() {
        let allowed = [2, 4, 8, 16]
        let tap24Only = RendererCapabilities.make()
        #expect(tap24Only.accepts24)
        #expect(!(tap24Only.dspPointless(nativeRate: StreamFormat.cdRate, allowed: allowed)))
        let twoX24 = RendererCapabilities.make(rates: [StreamFormat.cdRate, 88_200, 176_400], modes: [
            StreamFormat.live(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2),
            StreamFormat.live(sampleRate: 88_200, bitDepth: 24, channels: 2),
            StreamFormat.live(sampleRate: 176_400, bitDepth: 16, channels: 2),
        ])
        #expect(twoX24.accepts24(at: 88_200))
        #expect(!(twoX24.accepts24(at: 176_400)))
        #expect(twoX24.highestIntegerMultiplier(nativeRate: StreamFormat.cdRate, allowed: allowed) == 2)
        #expect(!(twoX24.dspPointless(nativeRate: StreamFormat.cdRate, allowed: allowed)))
        let fourX24 = RendererCapabilities.make(rates: [StreamFormat.cdRate, 88_200, 176_400], modes: [
            StreamFormat.live(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2),
            StreamFormat.live(sampleRate: 88_200, bitDepth: 16, channels: 2),
            StreamFormat.live(sampleRate: 176_400, bitDepth: 24, channels: 2),
        ])
        #expect(fourX24.highestIntegerMultiplier(nativeRate: StreamFormat.cdRate, allowed: allowed) == 4)
        #expect(!(fourX24.dspPointless(nativeRate: StreamFormat.cdRate, allowed: allowed)))
    }

    @Test func ninetySixNativeNotOnFortyEightOnlyHTTP() {
        let inter = dac24.intersect(http48Only)
        #expect(inter.containsRate(StreamFormat.dvdRate))
        #expect(!(inter.containsRate(96_000)))
        #expect(!(http48Only.accepts(StreamFormat(sampleRate: 96_000, bitDepth: 24, channels: 2))))
        #expect(dac24.accepts(StreamFormat(sampleRate: 96_000, bitDepth: 24, channels: 2)))
    }

    @Test func unknownIntersectReturnsOther() {
        #expect(RendererCapabilities.unknown.intersect(dac24).rates == dac24.rates)
        #expect(RendererCapabilities.unknown.isUnknown)
        #expect(!(RendererCapabilities.none.isUnknown))
        #expect(RendererCapabilities.none.noSharedModes)
        #expect(!(RendererCapabilities.none.accepts(StreamFormat.fallback)))
    }

    @Test func parseL32AndWAVDoesNotInvent32() {
        let l32 = RendererCapabilities.parse(sinkProtocolInfo: "http-get:*:audio/L32;rate=44100;channels=2:*")
        #expect(l32.bitDepths == [32])
        #expect(l32.accepts(StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 32, channels: 2)))
        let wav = RendererCapabilities.parse(sinkProtocolInfo: "http-get:*:audio/wav:*")
        #expect(wav.bitDepths.sorted() == [16, 24])
        #expect(!(wav.bitDepths.contains(32)))
        let l16 = RendererCapabilities.parse(sinkProtocolInfo: "http-get:*:audio/L16;rate=44100;channels=2:*")
        #expect(l16.bitDepths == [16])
    }

    @Test func concurrentDAC32AndLAN24KeepsPackedAt24() {
        let dac32 = RendererCapabilities.make(rates: [StreamFormat.cdRate, StreamFormat.dvdRate, 88_200, 96_000], bits: [16, 24, 32])
        let lan24 = RendererCapabilities.make(rates: [StreamFormat.cdRate, StreamFormat.dvdRate, 88_200, 96_000])
        let inter = dac32.intersect(lan24)
        #expect(inter.maxBitDepth(at: StreamFormat.cdRate) == 24)
        #expect(PackedPipe.packedDepth(musicBits: 16, dspOn: true, always24: false, rendererMax: 24, dspOutputBits: 32) == 32)
        #expect(PackedPipe.packedContentDepth(
            musicBits: 16, dspOn: true, always24: false, rendererMax: 24, dspOutputBits: 32
        ) == 24)
        #expect(dac32.accepts(StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 32, channels: 2)))
        #expect(!(lan24.accepts(StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 32, channels: 2))))
        #expect(!(inter.accepts(StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 32, channels: 2))))
    }

    @Test func outputRouterModes() {
        #expect(OutputMode.allCases.count == 3)

        let localDACOnly = OutputRouter(localMode: .localDAC, remoteSelected: false)
        #expect(localDACOnly.isLocalDACMode)
        #expect(!(localDACOnly.usesRemoteHTTP))
        #expect(!(localDACOnly.usesHTTPOut))
        #expect(!(localDACOnly.usesLocalRenderer))
        #expect(!(localDACOnly.needsFanout))

        let local = OutputRouter(localMode: .localRenderer, remoteSelected: false)
        #expect(local.usesLocalRenderer)
        #expect(!(local.needsFanout))
        #expect(local.usesHTTPOut)

        let concurrent = OutputRouter(localMode: .localDAC, remoteSelected: true)
        #expect(concurrent.isLocalDACMode)
        #expect(concurrent.usesRemoteHTTP)
        #expect(concurrent.usesHTTPOut)
        #expect(!(concurrent.usesLocalRenderer))
        #expect(concurrent.needsFanout)

        let remoteOnly = OutputRouter(localMode: .off, remoteSelected: true)
        #expect(!(remoteOnly.isLocalDACMode))
        #expect(!(remoteOnly.usesLocalDAC))
        #expect(remoteOnly.usesRemoteHTTP)
        #expect(OutputMode.localDAC.title == "Local DAC")
        #expect(OutputMode.localRenderer.title == "Test")
        #expect(OutputMode.remoteRenderer.title == "Renderer")
        #expect(OutputMode.localDAC.systemImage == "memorychip")
        #expect(OutputMode.localRenderer.systemImage == "dot.radiowaves.left.and.right")
        #expect(OutputMode.remoteRenderer.systemImage == "dot.radiowaves.up.forward")
        #expect(OutputMode.localDAC.caption == "Packed PCM straight to the Local DAC. No HTTP hop.")
        #expect(OutputMode.localRenderer.caption == "Local HTTP loopback renderer feeding the Local DAC for pipeline testing.")
        #expect(OutputMode.remoteRenderer.caption == "HTTP stream to a UPnP/DLNA renderer on this network. Local DAC can monitor locally.")
        #expect(LocalMonitorMode.allCases.count == 3)
        #expect(LocalMonitorMode.off.title == "Off")
        #expect(LocalMonitorMode.localDAC.title == "Local DAC")
        #expect(LocalMonitorMode.localRenderer.title == "Test")
        #expect(remoteOnly.usesHTTPOut)
        #expect(!(remoteOnly.needsFanout))
    }

    @Test func outputPolicyExclusivityAndLegacyRawValue() {
        #expect(!(OutputPolicy.mayCombineLocalDACAndLocalRenderer()))
        #expect(OutputPolicy.hogExclusive(.localDAC))
        #expect(OutputPolicy.hogExclusive(.localRenderer))
        #expect(!(OutputPolicy.hogExclusive(.off)))
        #expect(OutputPolicy.needsFanout(localMode: .localDAC, remoteSelected: true))
        #expect(!(OutputPolicy.needsFanout(localMode: .localRenderer, remoteSelected: true)))
        #expect(OutputPolicy.defaultVolumeIsSoftware())
        // Every current raw value round-trips; every retired one still opens.
        for mode in OutputMode.allCases {
            #expect(OutputMode(rawValue: mode.persistName) == mode)
        }
        for mode in LocalMonitorMode.allCases {
            #expect(LocalMonitorMode(rawValue: mode.persistName) == mode)
        }
        #expect(OutputMode.allCases.map(\.persistName) == ["localDAC", "localRenderer", "remoteRenderer"])
        #expect(LocalMonitorMode.allCases.map(\.persistName) == ["off", "localDAC", "localRenderer"])
        #expect(OutputMode(rawValue: "directDAC") == .localDAC)
        #expect(OutputMode(rawValue: "testDLNA") == .localRenderer)
        #expect(OutputMode(rawValue: "lan") == .remoteRenderer)
        #expect(OutputMode(rawValue: "internalRenderer") == nil)
        #expect(OutputMode(rawValue: "") == nil)
        #expect(LocalMonitorMode(rawValue: "directDAC") == .localDAC)
        #expect(LocalMonitorMode(rawValue: "testDLNA") == .localRenderer)
        #expect(LocalMonitorMode(rawValue: "lan") == nil, "remote is not a local monitor")
        #expect(LocalMonitorMode(rawValue: "") == nil)
        let fromLAN = OutputPolicy.router(mode: .remoteRenderer, lanMonitorEnabled: true, remoteSelected: true)
        #expect(fromLAN.isLocalDACMode)
        #expect(fromLAN.needsFanout)
        let localDACOnly = OutputPolicy.router(mode: .localDAC, lanMonitorEnabled: false, remoteSelected: false)
        let local = OutputPolicy.router(mode: .localRenderer, lanMonitorEnabled: false, remoteSelected: false)
        let remoteOnly = OutputPolicy.router(mode: .remoteRenderer, lanMonitorEnabled: false, remoteSelected: true)
        #expect(!(OutputPolicy.hogReleased(from: .localDAC, to: .localRenderer)))
        #expect(OutputPolicy.hogReleased(from: .localDAC, to: .off))
        #expect(OutputPolicy.hogReleased(from: .localRenderer, to: .off))
        #expect(!(OutputPolicy.hogReleased(from: .off, to: .localDAC)))
        #expect(OutputPolicy.fanoutStarts(from: localDACOnly, to: fromLAN))
        #expect(OutputPolicy.fanoutStops(from: fromLAN, to: local))
        #expect(OutputPolicy.fanoutStarts(from: remoteOnly, to: fromLAN))
        #expect(!(OutputPolicy.fanoutStarts(from: fromLAN, to: fromLAN)))
        #expect(!(remoteOnly.needsFanout))
        #expect(fromLAN.needsFanout)
        let remoteDeselected = OutputPolicy.router(mode: .remoteRenderer, lanMonitorEnabled: true, remoteSelected: false)
        #expect(remoteDeselected.localMode == .localDAC)
        #expect(!(remoteDeselected.usesRemoteHTTP))
        #expect(!(remoteDeselected.needsFanout))
        let remoteOff = OutputPolicy.router(mode: .remoteRenderer, lanMonitorEnabled: false, remoteSelected: false)
        #expect(remoteOff.localMode == .off)
        #expect(!(remoteOff.usesRemoteHTTP))
        #expect(!(remoteOff.needsFanout))
        for mode in OutputMode.allCases {
            for lan in [false, true] {
                for remote in [false, true] {
                    let router = OutputPolicy.router(mode: mode, lanMonitorEnabled: lan, remoteSelected: remote)
                    switch mode {
                    case .localDAC:
                        #expect(router.localMode == .localDAC, "\(mode)")
                        #expect(!(router.remoteSelected))
                    case .localRenderer:
                        #expect(router.localMode == .localRenderer, "\(mode)")
                        #expect(!(router.remoteSelected))
                    case .remoteRenderer:
                        #expect(router.localMode == (lan ? .localDAC : .off))
                        #expect(router.remoteSelected == remote)
                    @unknown default:
                        Issue.record("mode \(mode)")
                    }
                }
            }
        }
    }
}

// Test-only views on C bridge exports; production calls the bridges directly.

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
