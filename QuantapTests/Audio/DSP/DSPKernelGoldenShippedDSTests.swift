@testable import Quantap
import XCTest

extension DSPKernelGoldenTests {
    func testShippedDSPPresetsAreSixDistinctSnapshotsWithMQTDefault() {
        let factory = DSPUserConfig.factory
        XCTAssertEqual(factory.count, 6)
        XCTAssertEqual(factory.map(\.name), [
            "MQT",
            "Tracks Music",
            "Transient bandwidth",
            "Linear-phase",
            "90% min-phase",
            "Gaussian",
        ])
        XCTAssertEqual(DSPUserConfig.defaultPreset.name, "MQT")
        XCTAssertEqual(DSPUserConfig.defaultPreset.id, factory[0].id)
        XCTAssertEqual(Set(factory.map(\.id)).count, 6)
        XCTAssertEqual(Set(factory.map { $0.name.lowercased() }).count, 6)
        for config in factory {
            XCTAssertEqual(DSPUserConfig.sanitizeName(config.name), config.name)
            XCTAssertTrue(DSPUserConfig.isFactoryName(config.name))
            XCTAssertTrue(config.isUpsamplingEnabled)
            XCTAssertEqual(config.upsampleMultiplierMode, .auto)
            XCTAssertEqual(config.taps, DSPSincKernel.TapLength.default)
            XCTAssertFalse(config.allowImaging)
            XCTAssertEqual(config.phaseMath, .soxLerp)
        }
        XCTAssertTrue(DSPUserConfig.isFactoryName("  tracks music  "))
        XCTAssertTrue(DSPUserConfig.isFactoryName(" mqt "))
        XCTAssertFalse(DSPUserConfig.isFactoryName("Night"))
        XCTAssertFalse(DSPUserConfig.isFactoryName(""))

        let mqt = factory[0]
        XCTAssertEqual(mqt.id, UUID(uuidString: "A1EA0010-0001-4000-8000-000000000006"))
        XCTAssertEqual(mqt.phase, .hybridTransient)
        XCTAssertEqual(mqt.passband, .brickWall)
        XCTAssertEqual(mqt.prototype, .kaiser)
        XCTAssertEqual(mqt.hybridSplit, .hpss)
        XCTAssertEqual(mqt.convolve, .spectralMix)
        XCTAssertTrue(
            mqt.matches(
                isUpsamplingEnabled: true,
                upsampleMultiplierMode: 0,
                taps: DSPSincKernel.TapLength.default,
                phase: .hybridTransient,
                passband: .brickWall,
                allowImaging: false,
                prototype: .kaiser,
                hybridSplit: .hpss,
                convolve: .spectralMix
            )
        )

        let tracks = factory[1]
        XCTAssertEqual(tracks.id, UUID(uuidString: "A1EA0010-0001-4000-8000-000000000001"))
        XCTAssertEqual(tracks.phase, .minimum)
        XCTAssertEqual(tracks.passband, .brickWall)
        XCTAssertEqual(tracks.prototype, .hann)
        XCTAssertEqual(tracks.hybridSplit, .complementary)
        XCTAssertEqual(tracks.convolve, .polyphase)
        XCTAssertTrue(
            tracks.matches(
                isUpsamplingEnabled: true,
                upsampleMultiplierMode: 0,
                taps: DSPSincKernel.TapLength.default,
                phase: .minimum,
                passband: .brickWall,
                allowImaging: false
            )
        )

        XCTAssertEqual(factory[2].convolve, .bandwidthMix)
        XCTAssertEqual(factory[2].phase, .minimum)
        XCTAssertEqual(factory[3].phase, .linear)
        XCTAssertEqual(factory[3].convolve, .polyphase)
        XCTAssertEqual(factory[4].phase, .minimum)
        XCTAssertEqual(factory[4].passband, .relaxed)
        XCTAssertEqual(factory[5].phase, .gaussian)

        for i in factory.indices {
            for j in factory.indices where i != j {
                let a = factory[i]
                let b = factory[j]
                XCTAssertFalse(
                    a.matches(
                        isUpsamplingEnabled: b.isUpsamplingEnabled,
                        upsampleMultiplierMode: b.upsampleMultiplierMode,
                        taps: b.taps,
                        phase: b.phase,
                        passband: b.passband,
                        allowImaging: b.allowImaging,
                        prototype: b.prototype,
                        phaseMath: b.phaseMath,
                        hybridSplit: b.hybridSplit,
                        convolve: b.convolve
                    ),
                    "\(a.name) vs \(b.name)"
                )
            }
        }
        let encoded = DSPUserConfig.encodeList(factory)
        XCTAssertEqual(DSPUserConfig.decodeList(from: encoded), factory)
    }

    func testDroppingFactoryNamesStripsMQTAndKeepsUserSaves() throws {
        XCTAssertEqual(DSPUserConfig.droppingFactoryNames([]).map(\.name), [])
        XCTAssertEqual(DSPUserConfig.droppingFactoryNames(DSPUserConfig.factory).map(\.name), [])
        let night = DSPUserConfig.make(mode: .auto, taps: DSPSincKernel.TapLength.default, passband: .brickWall)
        var mqt = DSPUserConfig.defaultPreset
        mqt.id = UUID()
        mqt.name = " mqt "
        let tracks = try XCTUnwrap(DSPUserConfig.factory.first { $0.name == "Tracks Music" })
        XCTAssertEqual(DSPUserConfig.droppingFactoryNames([night, mqt, tracks]).map(\.name), ["Night"])
        XCTAssertEqual(DSPUserConfig.droppingFactoryNames([night]).map(\.id), [night.id])
    }

    func testSavedUserPresetsDecodeTest2AndTest3() {
        let json = """
        [{"hybridSplit":"complementary","isUpsamplingEnabled":true,"upsampleMultiplierMode":0,"id":"A816E0DB-9AD1-4DC0-9D6C-EAA0DD0EAA3D","name":"Test","phase":"hybridTransient","passband":"brickWall","prototype":"hann","convolve":"polyphase","taps":1048576,"allowImaging":false,"phaseMath":"soxLerp"},{"hybridSplit":"hpss","isUpsamplingEnabled":true,"upsampleMultiplierMode":0,"id":"66DDED36-C273-4550-8B22-FFAFA254566C","name":"Test2","phase":"hybridTransient","passband":"brickWall","prototype":"hann","convolve":"spectralMix","taps":1048576,"allowImaging":false,"phaseMath":"soxLerp"},{"hybridSplit":"hpss","isUpsamplingEnabled":true,"upsampleMultiplierMode":0,"id":"E75A1123-AD24-4722-B7BB-C5566E97E6DC","name":"Test3","phase":"hybridTransient","passband":"brickWall","prototype":"kaiser","convolve":"spectralMix","taps":1048576,"allowImaging":false,"phaseMath":"soxLerp"}]
        """.data(using: .utf8)
        let list = DSPUserConfig.decodeList(from: json)
        XCTAssertEqual(list.map(\.name), ["Test", "Test2", "Test3"])
        XCTAssertEqual(list[1].phase, .hybridTransient)
        XCTAssertEqual(list[1].hybridSplit, .hpss)
        XCTAssertEqual(list[1].prototype, .hann)
        XCTAssertEqual(list[1].convolve, .spectralMix)
        XCTAssertEqual(list[2].prototype, .kaiser)
        XCTAssertEqual(list[2].convolve, .spectralMix)
        XCTAssertTrue(
            DSPSettings.default.applying(preset: DSPUserConfig.defaultPreset).matchesPreset(list[2]),
            "historical Test3 knobs are the MQT default"
        )
    }

    func testBrickWallPassbandIsTheUnqualifiedMake() {
        let n = 31
        let m = 2
        let a = DSPSincKernel.make(length: n, multiplier: m)
        let b = DSPSincKernel.make(length: n, multiplier: m, passband: .brickWall)
        XCTAssertEqual(a, b)
        XCTAssertEqual(DSPPassband.brickWall.nyquistFraction, 1.0, accuracy: 1e-15)
        XCTAssertEqual(DSPPassband.steep.nyquistFraction, 0.99, accuracy: 1e-15)
        XCTAssertEqual(DSPPassband.sox.nyquistFraction, 0.95, accuracy: 1e-15)
        XCTAssertEqual(DSPPassband.relaxed.nyquistFraction, 0.90, accuracy: 1e-15)
        XCTAssertEqual(DSPSincKernel.apodizingNyquistFraction, 0.90, accuracy: 1e-15)
    }

    func testRelaxedPassbandMatchesNamedApodizing() {
        let n = 31
        let m = 2
        let a = DSPSincKernel.makeApodizing(length: n, multiplier: m)
        let b = DSPSincKernel.make(length: n, multiplier: m, passband: .relaxed)
        XCTAssertEqual(a.count, b.count)
        for i in a.indices {
            XCTAssertEqual(a[i], b[i], accuracy: 1e-15, "tap \(i)")
        }
    }

    func testSoxPassbandAttenuatesNearOriginalNyquistMoreThanBrickWall() {
        let n = 255
        let m = 2
        let brick = DSPSincKernel.make(length: n, multiplier: m, passband: .brickWall)
        let sox = DSPSincKernel.make(length: n, multiplier: m, passband: .sox)
        let fftN = 2_048
        let fNyquist = 0.5 / Double(m)
        let k = Int((0.97 * fNyquist) * Double(fftN))
        let hBrick = dftMag(brick, k: k, fftN: fftN)
        let hSox = dftMag(sox, k: k, fftN: fftN)
        XCTAssertLessThan(hSox, hBrick, "95% SoX should be lower just below original Nyquist")
        XCTAssertGreaterThan(hBrick / hSox, 1.5)
        XCTAssertEqual(sox.reduce(0, +), brick.reduce(0, +), accuracy: 1e-9)
    }

    func testIntermediatePhasePeakSitsBetweenMinAndLinear() {
        let n = 255
        let m = 4
        let linear = DSPSincKernel.make(length: n, multiplier: m)
        let minp = DSPSincKernel.makeLive(length: n, multiplier: m)
        let mid = DSPSincKernel.makeIntermediate(length: n, multiplier: m)
        XCTAssertEqual(mid.reduce(0, +), linear.reduce(0, +), accuracy: 1e-9)
        let pLin = DSPSincKernel.peakIndex(linear)
        let pMin = DSPSincKernel.peakIndex(minp)
        let pMid = DSPSincKernel.peakIndex(mid)
        XCTAssertEqual(pLin, (n - 1) / 2)
        XCTAssertLessThan(pMid, pLin)
        XCTAssertGreaterThan(pMid, pMin)
        XCTAssertEqual(DSPSincKernel.peakIndex(DSPSincKernel.make(length: n, multiplier: m, phase: .intermediate)), pMid)
    }

    func testPassbandAppliesOnlyToSincFamily() {
        XCTAssertTrue(DSPPhase.linear.usesPassband)
        XCTAssertTrue(DSPPhase.minimum.usesPassband)
        XCTAssertTrue(DSPPhase.intermediate.usesPassband)
        XCTAssertTrue(DSPPhase.hybridTransient.usesPassband)
        XCTAssertTrue(DSPPhase.maximum.usesPassband)
        XCTAssertFalse(DSPPhase.apodizing.usesPassband)
        XCTAssertFalse(DSPPhase.mainLobe.usesPassband)
        XCTAssertFalse(DSPPhase.gaussian.usesPassband)
        let n = 31
        let m = 2
        let gBrick = DSPSincKernel.make(length: n, multiplier: m, phase: .gaussian, passband: .brickWall)
        let gSox = DSPSincKernel.make(length: n, multiplier: m, phase: .gaussian, passband: .sox)
        XCTAssertEqual(gBrick, gSox)
    }
}
