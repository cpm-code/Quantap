import CoreAudio
@testable import Quantap
import Testing

extension DomainTypingTests {
    @Test func tapDepthKindConfirmTokensAndDefault() {
        #expect(TapDepthKind.allCases == [.perfect16, .perfect24, .modified24])
        #expect(TapDepthKind.perfect16.confirmToken == "int16")
        #expect(TapDepthKind.perfect24.confirmToken == "int24")
        #expect(TapDepthKind.modified24.confirmToken == "modified24")
        #expect(TapDepthKind.perfect16.windowName == "16-bit bit-perfect")
        #expect(TapDepthKind.perfect24.windowName == "24-bit bit-direct")
        #expect(TapDepthKind.modified24.windowName == "modified")
        #expect(!(TapDepthKind.modified24.windowName.contains("bit")))
        #expect(TapDepthKind.perfect16.isBitPerfect)
        #expect(TapDepthKind.perfect24.isBitPerfect)
        #expect(!(TapDepthKind.modified24.isBitPerfect))
        for kind in TapDepthKind.allCases {
            #expect(kind.isBitPerfect == (kind != .modified24), "\(kind)")
            #expect(TapDepthKind.parseConfirm(kind.confirmToken) == kind, "\(kind.confirmToken)")
            #expect(TapDepthKind.parseConfirm(kind.windowName) == kind, "\(kind.windowName)")
            let code = QuantapLogPolicy.windowKind(kind)
            #expect(QuantapLogPolicy.tapDepth(from: code) == kind, "\(kind)")
            #expect(QuantapLogPolicy.windowKindName(code) == kind.windowName)
            #expect(QuantapLogPolicy.gridConfirmName(code) == kind.confirmToken)
            #expect(QuantapLogPolicy.windowKind(fromConfirm: kind.confirmToken) == code)
            #expect(QuantapLogPolicy.windowKind(fromConfirm: kind.windowName) == code)
        }
        let windowCodes = TapDepthKind.allCases.map { QuantapLogPolicy.windowKind($0) }
        #expect(Set(windowCodes).count == windowCodes.count)
        #expect(TapDepthKind.parseConfirm("int16") == .perfect16)
        #expect(TapDepthKind.parseConfirm("16-bit bit-perfect") == .perfect16)
        #expect(TapDepthKind.parseConfirm("modified24") == .modified24)
        #expect(TapDepthKind.parseConfirm("modified") == .modified24)
        #expect(TapDepthKind.parseConfirm("24-bit modified") == .modified24)
        #expect(TapDepthKind.parseConfirm("int24") == .perfect24)
        #expect(TapDepthKind.parseConfirm("24-bit bit-direct") == .perfect24)
        #expect(TapDepthKind.parseConfirm("24-bit bit-perfect") == .perfect24)
        #expect(TapDepthKind.parseConfirm("") == .perfect24)
        #expect(TapDepthKind.parseConfirm("nope") == .perfect24)
        #expect(TapDepthKind.parseConfirm("Source window") == .perfect24)
        #expect(QuantapLogPolicy.tapDepth(from: UInt8(quantapRTLogWindowNone)) == nil)
        #expect(QuantapLogPolicy.tapDepth(from: 255) == nil)
        #expect(QuantapLogPolicy.windowKindName(UInt8(quantapRTLogWindowNone)) == "Source window")
        #expect(QuantapLogPolicy.gridConfirmName(UInt8(quantapRTLogWindowNone)) == "grid")
        #expect(QuantapLogPolicy.windowKindName(255) == "Source window")
        #expect(QuantapLogPolicy.gridConfirmName(255) == "grid")
        #expect(QuantapLogPolicy.windowKind(fromConfirm: "nope") == QuantapLogPolicy.windowKind(.perfect24))
        #expect(QuantapLogPolicy.windowKind(fromConfirm: "grid") == QuantapLogPolicy.windowKind(.perfect24))
        #expect(QuantapLogPolicy.windowKind(fromConfirm: "Source window") == QuantapLogPolicy.windowKind(.perfect24))
    }

    @Test func multiplierModeResolvedOnGridCoversEveryBranch() {
        let full = DSPLive.allowedMultipliers
        #expect(DSPMultiplierMode.auto.resolved(onGrid: []) == 1, "empty grid is 1")
        #expect(DSPMultiplierMode.times8.resolved(onGrid: []) == 1)
        #expect(DSPMultiplierMode.auto.resolved(onGrid: full) == 16, "Auto is the grid max")
        #expect(DSPMultiplierMode.auto.resolved(onGrid: [8, 2]) == 8, "unsorted grid still max")
        for mode in DSPMultiplierMode.manualCases {
            #expect(mode.resolved(onGrid: full) == Int(mode.rawValue), "listed pick is itself \(mode)")
        }
        #expect(DSPMultiplierMode.times8.resolved(onGrid: [2, 4]) == 4, "nearest legal below")
        #expect(DSPMultiplierMode.times16.resolved(onGrid: [2]) == 2)
        #expect(DSPMultiplierMode.times2.resolved(onGrid: [4, 8, 16]) == 4, "nothing below → first above")
        #expect(DSPMultiplierMode.times4.resolved(onGrid: [2, 8]) == 2, "below wins over above")
        #expect(DSPMultiplierMode.times2.resolved(onGrid: [16]) == 16)
        #expect(DSPMultiplierMode.times4.resolved(onGrid: [1, 0, -2]) == 1, "sub-2× entries are not live L")
        #expect(DSPMultiplierMode.times4.resolved(onGrid: [1, 8]) == 8)
        #expect(DSPMultiplierMode.auto.resolved(onGrid: [1]) == 1)
    }

    /// Sparse and 24-bit-at-some-rates grids: the live resolver must never hand
    /// DSP an L whose Source×L the sink did not list — `cap(_:)` would move the
    /// pipe rate and the interpolator would run L× frames into a 1× pipe.
    @Test func resolvedMultiplierNeverLandsOnAnUnadvertisedRateAndAgreesWithTheParkedCopy() {
        let allowed = DSPLive.allowedMultipliers
        let natives: [Double] = [StreamFormat.cdRate, StreamFormat.dvdRate, 88_200, 96_000]
        var grids: [RendererCapabilities] = [
            RendererCapabilities(rates: [StreamFormat.cdRate, 176_400], bitDepths: [16, 24], channels: 2),
            RendererCapabilities(rates: [StreamFormat.cdRate, StreamFormat.dvdRate, 176_400, 192_000], bitDepths: [24], channels: 2),
            RendererCapabilities(rates: [StreamFormat.cdRate, 705_600], bitDepths: [24], channels: 2),
            RendererCapabilities(rates: [StreamFormat.cdRate, 88_200, 352_800], bitDepths: [16, 24], channels: 2),
            RendererCapabilities(rates: [StreamFormat.cdRate, StreamFormat.dvdRate, 88_200, 96_000, 176_400, 192_000], bitDepths: [16, 24], channels: 2),
            RendererCapabilities(rates: [StreamFormat.cdRate, StreamFormat.dvdRate], bitDepths: [16, 24], channels: 2),
            RendererCapabilities.make(rates: [StreamFormat.cdRate, 88_200, 176_400], modes: [
                StreamFormat.live(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2),
                StreamFormat.live(sampleRate: 88_200, bitDepth: 16, channels: 2),
                StreamFormat.live(sampleRate: 176_400, bitDepth: 24, channels: 2),
            ]),
        ]
        grids.append(RendererCapabilities(rates: [], bitDepths: [24], channels: 2))
        for caps in grids {
            for native in natives {
                let legal = caps.legalMultipliers(nativeRate: native, allowed: allowed)
                #expect(legal == legal.sorted(), "legal grid ascends")
                for l in legal {
                    #expect(caps.containsRate(native * Double(l)), "\(caps.rates) \(native)×\(l)")
                    #expect(caps.accepts24(at: native * Double(l)), "\(caps.rates) \(native)×\(l) 24-bit")
                }
                #expect(caps.highestIntegerMultiplier(nativeRate: native, allowed: allowed) == legal.last ?? 1)
                for mode in DSPMultiplierMode.allCases {
                    let l = caps.resolvedMultiplier(mode: mode, nativeRate: native, allowed: allowed)
                    if caps.rates.isEmpty {
                        #expect(l == mode.factor ?? 1, "rate-less grid keeps the user's manual pick")
                        continue
                    }
                    if mode == .times1 {
                        #expect(l == 1)
                        #expect(l == DSPComboSnapshot.effectiveMultiplier(enabled: false, mode: mode, applied: 1, allowed: legal))
                    } else if legal.isEmpty {
                        #expect(l == 1, "\(caps.rates) \(native) \(mode): no legal L is 1×")
                    } else {
                        #expect(legal.contains(l), "\(caps.rates) \(native) \(mode) → \(l) not in \(legal)")
                        #expect(l == DSPComboSnapshot.effectiveMultiplier(enabled: false, mode: mode, applied: 1, allowed: legal), "parked copy and live resolver disagree for \(caps.rates) \(native) \(mode)")
                    }
                    #expect(caps.resolvedMultiplier(mode: Int(mode.rawValue), nativeRate: native, allowed: allowed) == l, "Int wire of a legal token is the typed rule")
                }
            }
        }
        let sparse = grids[0]
        #expect(sparse.legalMultipliers(nativeRate: StreamFormat.cdRate, allowed: allowed) == [4])
        #expect(sparse.resolvedMultiplier(mode: .times2, nativeRate: StreamFormat.cdRate, allowed: allowed) == 4, "no 88.2 → 176.4")
        #expect(sparse.resolvedMultiplier(mode: .times16, nativeRate: StreamFormat.cdRate, allowed: allowed) == 4)
        #expect(sparse.resolvedMultiplier(mode: .auto, nativeRate: StreamFormat.cdRate, allowed: allowed) == 4)
        let sixteenAtTwoX = grids[6]
        #expect(sixteenAtTwoX.legalMultipliers(nativeRate: StreamFormat.cdRate, allowed: allowed) == [4], "88.2 is 16-bit only")
        #expect(sixteenAtTwoX.resolvedMultiplier(mode: .times2, nativeRate: StreamFormat.cdRate, allowed: allowed) == 4)
        let dsd = grids[2]
        #expect(dsd.legalMultipliers(nativeRate: StreamFormat.cdRate, allowed: allowed) == [16])
        #expect(dsd.resolvedMultiplier(mode: .times2, nativeRate: StreamFormat.cdRate, allowed: allowed) == 16, "only 705.6 is legal")
        #expect(RendererCapabilities.unknown.legalMultipliers(nativeRate: StreamFormat.cdRate, allowed: allowed) == [], "unknown caps do not invent a grid")
        var open = RendererCapabilities(rates: [StreamFormat.cdRate], bitDepths: [24], channels: 2)
        open.pcmRateOpen = true
        #expect(open.legalMultipliers(nativeRate: StreamFormat.cdRate, allowed: allowed) == [])
        #expect(open.resolvedMultiplier(mode: .times8, nativeRate: StreamFormat.cdRate, allowed: allowed) == 8)
        #expect(open.resolvedMultiplier(mode: .auto, nativeRate: StreamFormat.cdRate, allowed: allowed) == 1)
    }

    @Test func multiplierPickerRowsKeepTheStoredPickVisibleAndSayWhereItLands() {
        let legal: [DSPMultiplierMode] = [.times2, .times4]
        let auto = DSPMultiplierPickerRow.rows(current: .auto, allowed: legal, resolved: 4)
        #expect(auto.map(\.mode) == [.times2, .times4], "Auto is its own line, not a row")
        let allSatisfyKeyPath1 = auto.allSatisfy(\.isLegal)
        #expect(allSatisfyKeyPath1)
        #expect(auto.map(\.label) == ["2×", "4×"])
        #expect(auto.map(\.id) == [2, 4])

        let listed = DSPMultiplierPickerRow.rows(current: .times4, allowed: legal, resolved: 4)
        #expect(listed == auto, "a listed pick adds nothing")

        let above = DSPMultiplierPickerRow.rows(current: .times16, allowed: legal, resolved: 4)
        #expect(above.map(\.mode) == [.times2, .times4, .times16])
        #expect(above.last?.landsOn == 4)
        #expect(above.last?.label == "16× → 4×")
        #expect(!(above.last?.isLegal ?? true))

        let between = DSPMultiplierPickerRow.rows(current: .times4, allowed: [.times2, .times8], resolved: 2)
        #expect(between.map(\.mode) == [.times2, .times4, .times8], "stored pick sorts into place")
        #expect(between[1].label == "4× → 2×")

        let none = DSPMultiplierPickerRow.rows(current: .times2, allowed: [], resolved: 0)
        #expect(none.count == 1)
        #expect(none[0].landsOn == 1, "non-positive resolved L reads 1×")
        #expect(none[0].label == "2× → 1×")

        let unsortedWithAuto = DSPMultiplierPickerRow.rows(current: .auto, allowed: [.times8, .auto, .times2], resolved: 8)
        #expect(unsortedWithAuto.map(\.mode) == [.times2, .times8], "Auto in `allowed` is dropped; rows ascend")
        #expect(DSPMultiplierPickerRow.rows(current: .auto, allowed: [], resolved: 1) == [])
    }
}

extension DomainTypingTests {
    @Test func userConfigMatchesTypedAndIntOverloadsAndInvalidStoredInt() {
        let config = DSPUserConfig.make()
        #expect(config.matches(
            isUpsamplingEnabled: true,
            upsampleMultiplierMode: .times4,
            taps: 16_384,
            phase: .minimum,
            passband: .sox,
            allowImaging: false
        ))
        #expect(config.matches(
            isUpsamplingEnabled: true,
            upsampleMultiplierMode: 4,
            taps: 16_384,
            phase: .minimum,
            passband: .sox,
            allowImaging: false
        ))
        #expect(!(config.matches(
            isUpsamplingEnabled: true,
            upsampleMultiplierMode: 1,
            taps: 16_384,
            phase: .minimum,
            passband: .sox,
            allowImaging: false
        )))
        #expect(!(config.matches(
            isUpsamplingEnabled: true,
            upsampleMultiplierMode: .auto,
            taps: 16_384,
            phase: .minimum,
            passband: .sox,
            allowImaging: false
        )))
    }

    @Test func rendererProfileMissingMultiplierKeyDefaultsToAuto() throws {
        let decoded = try JSONDecoder().decode(
            RendererProfile.self,
            from: Data(#"{"key":"box","name":"Box","streamBody":"wav","wavUnknownLength":false,"adapterBSDName":"","dspEnabled":true,"always24BitPipe":false,"dspOutputBits":32,"dspLimitCeilingDb":-0.1,"lanMonitorEnabled":true}"#.utf8)
        )
        #expect(decoded.dspMultiplierMode == .auto)
    }

    @Test func hTTPMethodParseSafeReadAndPOST() {
        #expect(HTTPMethod.knownCases == [.get, .head, .post])
        #expect(HTTPMethod.parse("GET") == .get)
        #expect(HTTPMethod.parse("get") == .get)
        #expect(HTTPMethod.parse(" Get ") == .get)
        #expect(HTTPMethod.parse("HEAD") == .head)
        #expect(HTTPMethod.parse("head") == .head)
        #expect(HTTPMethod.parse("POST") == .post)
        #expect(HTTPMethod.parse("post") == .post)
        #expect(HTTPMethod.parse("") == .other(""))
        #expect(HTTPMethod.parse("  ") == .other("  "))
        #expect(HTTPMethod.parse("PUT") == .other("PUT"))
        #expect(HTTPMethod.parse(" put ") == .other("PUT"))
        #expect(HTTPMethod.parse("PATCH") == .other("PATCH"))
        #expect(HTTPMethod.parse("patch") == .other("PATCH"))
        for method in HTTPMethod.knownCases {
            #expect(HTTPMethod.parse(method.token) == method)
        }
        #expect(HTTPMethod.get.isSafeRead)
        #expect(HTTPMethod.head.isSafeRead)
        #expect(!(HTTPMethod.post.isSafeRead))
        #expect(!(HTTPMethod.other("GET").isSafeRead))
        #expect(!(HTTPMethod.other("HEAD").isSafeRead))
        #expect(HTTPMethod.post.isPost)
        #expect(!(HTTPMethod.get.isPost))
        #expect(!(HTTPMethod.head.isPost))
        #expect(!(HTTPMethod.other("POST").isPost))
        for method in HTTPMethod.knownCases {
            #expect(method.isSafeRead == (method == .get || method == .head), "\(method)")
            #expect(method.isPost == (method == .post), "\(method)")
            #expect(method.token.isEmpty == false, "\(method)")
        }
        #expect(HTTPMethod.parse("\tget\n") == .get)
        #expect(HTTPMethod.other("PUT").token == "PUT")
    }
}
