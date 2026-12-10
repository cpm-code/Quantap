import CoreAudio
@testable import Quantap
import XCTest

extension DomainTypingTests {
    func testTapDepthKindConfirmTokensAndDefault() {
        XCTAssertEqual(TapDepthKind.allCases, [.perfect16, .perfect24, .modified24])
        XCTAssertEqual(TapDepthKind.perfect16.confirmToken, "int16")
        XCTAssertEqual(TapDepthKind.perfect24.confirmToken, "int24")
        XCTAssertEqual(TapDepthKind.modified24.confirmToken, "modified24")
        XCTAssertEqual(TapDepthKind.perfect16.windowName, "16-bit bit-perfect")
        XCTAssertEqual(TapDepthKind.perfect24.windowName, "24-bit bit-direct")
        XCTAssertEqual(TapDepthKind.modified24.windowName, "modified")
        XCTAssertFalse(TapDepthKind.modified24.windowName.contains("bit"))
        XCTAssertTrue(TapDepthKind.perfect16.isBitPerfect)
        XCTAssertTrue(TapDepthKind.perfect24.isBitPerfect)
        XCTAssertFalse(TapDepthKind.modified24.isBitPerfect)
        for kind in TapDepthKind.allCases {
            XCTAssertEqual(kind.isBitPerfect, kind != .modified24, "\(kind)")
            XCTAssertEqual(TapDepthKind.parseConfirm(kind.confirmToken), kind, kind.confirmToken)
            XCTAssertEqual(TapDepthKind.parseConfirm(kind.windowName), kind, kind.windowName)
            let code = QuantapLogPolicy.windowKind(kind)
            XCTAssertEqual(QuantapLogPolicy.tapDepth(from: code), kind, "\(kind)")
            XCTAssertEqual(QuantapLogPolicy.windowKindName(code), kind.windowName)
            XCTAssertEqual(QuantapLogPolicy.gridConfirmName(code), kind.confirmToken)
            XCTAssertEqual(QuantapLogPolicy.windowKind(fromConfirm: kind.confirmToken), code)
            XCTAssertEqual(QuantapLogPolicy.windowKind(fromConfirm: kind.windowName), code)
        }
        let windowCodes = TapDepthKind.allCases.map { QuantapLogPolicy.windowKind($0) }
        XCTAssertEqual(Set(windowCodes).count, windowCodes.count)
        XCTAssertEqual(TapDepthKind.parseConfirm("int16"), .perfect16)
        XCTAssertEqual(TapDepthKind.parseConfirm("16-bit bit-perfect"), .perfect16)
        XCTAssertEqual(TapDepthKind.parseConfirm("modified24"), .modified24)
        XCTAssertEqual(TapDepthKind.parseConfirm("modified"), .modified24)
        XCTAssertEqual(TapDepthKind.parseConfirm("24-bit modified"), .modified24)
        XCTAssertEqual(TapDepthKind.parseConfirm("int24"), .perfect24)
        XCTAssertEqual(TapDepthKind.parseConfirm("24-bit bit-direct"), .perfect24)
        XCTAssertEqual(TapDepthKind.parseConfirm("24-bit bit-perfect"), .perfect24)
        XCTAssertEqual(TapDepthKind.parseConfirm(""), .perfect24)
        XCTAssertEqual(TapDepthKind.parseConfirm("nope"), .perfect24)
        XCTAssertEqual(TapDepthKind.parseConfirm("Source window"), .perfect24)
        XCTAssertNil(QuantapLogPolicy.tapDepth(from: UInt8(quantapRTLogWindowNone)))
        XCTAssertNil(QuantapLogPolicy.tapDepth(from: 255))
        XCTAssertEqual(QuantapLogPolicy.windowKindName(UInt8(quantapRTLogWindowNone)), "Source window")
        XCTAssertEqual(QuantapLogPolicy.gridConfirmName(UInt8(quantapRTLogWindowNone)), "grid")
        XCTAssertEqual(QuantapLogPolicy.windowKindName(255), "Source window")
        XCTAssertEqual(QuantapLogPolicy.gridConfirmName(255), "grid")
        XCTAssertEqual(QuantapLogPolicy.windowKind(fromConfirm: "nope"), QuantapLogPolicy.windowKind(.perfect24))
        XCTAssertEqual(QuantapLogPolicy.windowKind(fromConfirm: "grid"), QuantapLogPolicy.windowKind(.perfect24))
        XCTAssertEqual(QuantapLogPolicy.windowKind(fromConfirm: "Source window"), QuantapLogPolicy.windowKind(.perfect24))
    }

    func testMultiplierModeResolvedOnGridCoversEveryBranch() {
        let full = DSPLive.allowedMultipliers
        XCTAssertEqual(DSPMultiplierMode.auto.resolved(onGrid: []), 1, "empty grid is 1")
        XCTAssertEqual(DSPMultiplierMode.times8.resolved(onGrid: []), 1)
        XCTAssertEqual(DSPMultiplierMode.auto.resolved(onGrid: full), 16, "Auto is the grid max")
        XCTAssertEqual(DSPMultiplierMode.auto.resolved(onGrid: [8, 2]), 8, "unsorted grid still max")
        for mode in DSPMultiplierMode.manualCases {
            XCTAssertEqual(mode.resolved(onGrid: full), Int(mode.rawValue), "listed pick is itself \(mode)")
        }
        XCTAssertEqual(DSPMultiplierMode.times8.resolved(onGrid: [2, 4]), 4, "nearest legal below")
        XCTAssertEqual(DSPMultiplierMode.times16.resolved(onGrid: [2]), 2)
        XCTAssertEqual(DSPMultiplierMode.times2.resolved(onGrid: [4, 8, 16]), 4, "nothing below → first above")
        XCTAssertEqual(DSPMultiplierMode.times4.resolved(onGrid: [2, 8]), 2, "below wins over above")
        XCTAssertEqual(DSPMultiplierMode.times2.resolved(onGrid: [16]), 16)
        XCTAssertEqual(DSPMultiplierMode.times4.resolved(onGrid: [1, 0, -2]), 1, "sub-2× entries are not live L")
        XCTAssertEqual(DSPMultiplierMode.times4.resolved(onGrid: [1, 8]), 8)
        XCTAssertEqual(DSPMultiplierMode.auto.resolved(onGrid: [1]), 1)
    }

    /// Sparse and 24-bit-at-some-rates grids: the live resolver must never hand
    /// DSP an L whose Source×L the sink did not list — `cap(_:)` would move the
    /// pipe rate and the interpolator would run L× frames into a 1× pipe.
    func testResolvedMultiplierNeverLandsOnAnUnadvertisedRateAndAgreesWithTheParkedCopy() {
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
                XCTAssertEqual(legal, legal.sorted(), "legal grid ascends")
                for l in legal {
                    XCTAssertTrue(caps.containsRate(native * Double(l)), "\(caps.rates) \(native)×\(l)")
                    XCTAssertTrue(caps.accepts24(at: native * Double(l)), "\(caps.rates) \(native)×\(l) 24-bit")
                }
                XCTAssertEqual(caps.highestIntegerMultiplier(nativeRate: native, allowed: allowed), legal.last ?? 1)
                for mode in DSPMultiplierMode.allCases {
                    let l = caps.resolvedMultiplier(mode: mode, nativeRate: native, allowed: allowed)
                    if caps.rates.isEmpty {
                        XCTAssertEqual(l, mode.factor ?? 1, "rate-less grid keeps the user's manual pick")
                        continue
                    }
                    if legal.isEmpty {
                        XCTAssertEqual(l, 1, "\(caps.rates) \(native) \(mode): no legal L is 1×")
                    } else {
                        XCTAssertTrue(legal.contains(l), "\(caps.rates) \(native) \(mode) → \(l) not in \(legal)")
                        XCTAssertEqual(
                            l,
                            DSPComboSnapshot.effectiveMultiplier(enabled: false, mode: mode, applied: 1, allowed: legal),
                            "parked copy and live resolver disagree for \(caps.rates) \(native) \(mode)"
                        )
                    }
                    XCTAssertEqual(
                        caps.resolvedMultiplier(mode: Int(mode.rawValue), nativeRate: native, allowed: allowed),
                        l,
                        "Int wire of a legal token is the typed rule"
                    )
                }
            }
        }
        let sparse = grids[0]
        XCTAssertEqual(sparse.legalMultipliers(nativeRate: StreamFormat.cdRate, allowed: allowed), [4])
        XCTAssertEqual(sparse.resolvedMultiplier(mode: .times2, nativeRate: StreamFormat.cdRate, allowed: allowed), 4, "no 88.2 → 176.4")
        XCTAssertEqual(sparse.resolvedMultiplier(mode: .times16, nativeRate: StreamFormat.cdRate, allowed: allowed), 4)
        XCTAssertEqual(sparse.resolvedMultiplier(mode: .auto, nativeRate: StreamFormat.cdRate, allowed: allowed), 4)
        let sixteenAtTwoX = grids[6]
        XCTAssertEqual(sixteenAtTwoX.legalMultipliers(nativeRate: StreamFormat.cdRate, allowed: allowed), [4], "88.2 is 16-bit only")
        XCTAssertEqual(sixteenAtTwoX.resolvedMultiplier(mode: .times2, nativeRate: StreamFormat.cdRate, allowed: allowed), 4)
        let dsd = grids[2]
        XCTAssertEqual(dsd.legalMultipliers(nativeRate: StreamFormat.cdRate, allowed: allowed), [16])
        XCTAssertEqual(dsd.resolvedMultiplier(mode: .times2, nativeRate: StreamFormat.cdRate, allowed: allowed), 16, "only 705.6 is legal")
        XCTAssertEqual(
            RendererCapabilities.unknown.legalMultipliers(nativeRate: StreamFormat.cdRate, allowed: allowed),
            [],
            "unknown caps do not invent a grid"
        )
        var open = RendererCapabilities(rates: [StreamFormat.cdRate], bitDepths: [24], channels: 2)
        open.pcmRateOpen = true
        XCTAssertEqual(open.legalMultipliers(nativeRate: StreamFormat.cdRate, allowed: allowed), [])
        XCTAssertEqual(open.resolvedMultiplier(mode: .times8, nativeRate: StreamFormat.cdRate, allowed: allowed), 8)
        XCTAssertEqual(open.resolvedMultiplier(mode: .auto, nativeRate: StreamFormat.cdRate, allowed: allowed), 1)
    }

    func testMultiplierPickerRowsKeepTheStoredPickVisibleAndSayWhereItLands() {
        let legal: [DSPMultiplierMode] = [.times2, .times4]
        let auto = DSPMultiplierPickerRow.rows(current: .auto, allowed: legal, resolved: 4)
        XCTAssertEqual(auto.map(\.mode), [.times2, .times4], "Auto is its own line, not a row")
        XCTAssertTrue(auto.allSatisfy(\.isLegal))
        XCTAssertEqual(auto.map(\.label), ["2×", "4×"])
        XCTAssertEqual(auto.map(\.id), [2, 4])

        let listed = DSPMultiplierPickerRow.rows(current: .times4, allowed: legal, resolved: 4)
        XCTAssertEqual(listed, auto, "a listed pick adds nothing")

        let above = DSPMultiplierPickerRow.rows(current: .times16, allowed: legal, resolved: 4)
        XCTAssertEqual(above.map(\.mode), [.times2, .times4, .times16])
        XCTAssertEqual(above.last?.landsOn, 4)
        XCTAssertEqual(above.last?.label, "16× → 4×")
        XCTAssertFalse(above.last?.isLegal ?? true)

        let between = DSPMultiplierPickerRow.rows(current: .times4, allowed: [.times2, .times8], resolved: 2)
        XCTAssertEqual(between.map(\.mode), [.times2, .times4, .times8], "stored pick sorts into place")
        XCTAssertEqual(between[1].label, "4× → 2×")

        let none = DSPMultiplierPickerRow.rows(current: .times2, allowed: [], resolved: 0)
        XCTAssertEqual(none.count, 1)
        XCTAssertEqual(none[0].landsOn, 1, "non-positive resolved L reads 1×")
        XCTAssertEqual(none[0].label, "2× → 1×")

        let unsortedWithAuto = DSPMultiplierPickerRow.rows(current: .auto, allowed: [.times8, .auto, .times2], resolved: 8)
        XCTAssertEqual(unsortedWithAuto.map(\.mode), [.times2, .times8], "Auto in `allowed` is dropped; rows ascend")
        XCTAssertEqual(DSPMultiplierPickerRow.rows(current: .auto, allowed: [], resolved: 1), [])
    }
}

extension DomainTypingTests {
    func testUserConfigMatchesTypedAndIntOverloadsAndInvalidStoredInt() {
        let config = DSPUserConfig.make()
        XCTAssertTrue(
            config.matches(
                isUpsamplingEnabled: true,
                upsampleMultiplierMode: .times4,
                taps: 16_384,
                phase: .minimum,
                passband: .sox,
                allowImaging: false
            )
        )
        XCTAssertTrue(
            config.matches(
                isUpsamplingEnabled: true,
                upsampleMultiplierMode: 4,
                taps: 16_384,
                phase: .minimum,
                passband: .sox,
                allowImaging: false
            )
        )
        XCTAssertFalse(
            config.matches(
                isUpsamplingEnabled: true,
                upsampleMultiplierMode: 1,
                taps: 16_384,
                phase: .minimum,
                passband: .sox,
                allowImaging: false
            )
        )
        XCTAssertFalse(
            config.matches(
                isUpsamplingEnabled: true,
                upsampleMultiplierMode: .auto,
                taps: 16_384,
                phase: .minimum,
                passband: .sox,
                allowImaging: false
            )
        )
    }

    func testRendererProfileMissingMultiplierKeyDefaultsToAuto() throws {
        let decoded = try JSONDecoder().decode(
            RendererProfile.self,
            from: Data(#"{"key":"box","name":"Box","streamBody":"wav","wavUnknownLength":false,"adapterBSDName":"","dspEnabled":true,"always24BitPipe":false,"dspOutputBits":32,"dspLimitCeilingDb":-0.1,"lanMonitorEnabled":true}"#.utf8)
        )
        XCTAssertEqual(decoded.dspMultiplierMode, .auto)
    }

    func testHTTPMethodParseSafeReadAndPOST() {
        XCTAssertEqual(HTTPMethod.knownCases, [.get, .head, .post])
        XCTAssertEqual(HTTPMethod.parse("GET"), .get)
        XCTAssertEqual(HTTPMethod.parse("get"), .get)
        XCTAssertEqual(HTTPMethod.parse(" Get "), .get)
        XCTAssertEqual(HTTPMethod.parse("HEAD"), .head)
        XCTAssertEqual(HTTPMethod.parse("head"), .head)
        XCTAssertEqual(HTTPMethod.parse("POST"), .post)
        XCTAssertEqual(HTTPMethod.parse("post"), .post)
        XCTAssertEqual(HTTPMethod.parse(""), .other(""))
        XCTAssertEqual(HTTPMethod.parse("  "), .other("  "))
        XCTAssertEqual(HTTPMethod.parse("PUT"), .other("PUT"))
        XCTAssertEqual(HTTPMethod.parse(" put "), .other("PUT"))
        XCTAssertEqual(HTTPMethod.parse("PATCH"), .other("PATCH"))
        XCTAssertEqual(HTTPMethod.parse("patch"), .other("PATCH"))
        for method in HTTPMethod.knownCases {
            XCTAssertEqual(HTTPMethod.parse(method.token), method)
        }
        XCTAssertTrue(HTTPMethod.get.isSafeRead)
        XCTAssertTrue(HTTPMethod.head.isSafeRead)
        XCTAssertFalse(HTTPMethod.post.isSafeRead)
        XCTAssertFalse(HTTPMethod.other("GET").isSafeRead)
        XCTAssertFalse(HTTPMethod.other("HEAD").isSafeRead)
        XCTAssertTrue(HTTPMethod.post.isPost)
        XCTAssertFalse(HTTPMethod.get.isPost)
        XCTAssertFalse(HTTPMethod.head.isPost)
        XCTAssertFalse(HTTPMethod.other("POST").isPost)
        for method in HTTPMethod.knownCases {
            XCTAssertEqual(method.isSafeRead, method == .get || method == .head, "\(method)")
            XCTAssertEqual(method.isPost, method == .post, "\(method)")
            XCTAssertEqual(method.token.isEmpty, false, "\(method)")
        }
        XCTAssertEqual(HTTPMethod.parse("\tget\n"), .get)
        XCTAssertEqual(HTTPMethod.other("PUT").token, "PUT")
    }
}
