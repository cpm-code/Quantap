@testable import Quantap
import Testing

extension DSPKernelGoldenTests {
    @Test func shippedDSPPresetsAreSevenDistinctSnapshotsWithMQTDefault() {
        let factory = DSPUserConfig.factory
        #expect(factory.count == 7)
        #expect(factory.map(\.name) == [
            "MQT",
            "Tracks Source",
            "Transient bandwidth",
            "Linear-phase",
            "90% min-phase",
            "Gaussian",
            "Bypass",
        ])
        #expect(DSPUserConfig.defaultPreset.name == "MQT")
        #expect(DSPUserConfig.defaultPreset.id == factory[0].id)
        #expect(Set(factory.map(\.id)).count == 7)
        #expect(Set(factory.map { $0.name.lowercased() }).count == 7)
        for config in factory {
            #expect(DSPUserConfig.sanitizeName(config.name) == config.name)
            #expect(DSPUserConfig.isFactoryName(config.name))
            #expect(config.isUpsamplingEnabled)
            #expect(config.upsampleMultiplierMode == (config.name == "Bypass" ? .times1 : .auto))
            #expect(config.taps == DSPSincKernel.TapLength.default)
            #expect(!(config.allowImaging))
            #expect(config.phaseMath == .soxLerp)
        }
        #expect(DSPUserConfig.isFactoryName("  tracks source  "))
        #expect(DSPUserConfig.isFactoryName(" mqt "))
        #expect(DSPUserConfig.isFactoryName("  bypass  "))
        #expect(!(DSPUserConfig.isFactoryName("Night")))
        #expect(!(DSPUserConfig.isFactoryName("")))

        let mqt = factory[0]
        #expect(mqt.id == UUID(uuidString: "A1EA0010-0001-4000-8000-000000000006"))
        #expect(mqt.phase == .hybridTransient)
        #expect(mqt.passband == .brickWall)
        #expect(mqt.prototype == .kaiser)
        #expect(mqt.hybridSplit == .hpss)
        #expect(mqt.convolve == .spectralMix)
        #expect(mqt.matches(
            isUpsamplingEnabled: true,
            upsampleMultiplierMode: 0,
            taps: DSPSincKernel.TapLength.default,
            phase: .hybridTransient,
            passband: .brickWall,
            allowImaging: false,
            prototype: .kaiser,
            hybridSplit: .hpss,
            convolve: .spectralMix
        ))

        let tracks = factory[1]
        #expect(tracks.id == UUID(uuidString: "A1EA0010-0001-4000-8000-000000000001"))
        #expect(tracks.phase == .minimum)
        #expect(tracks.passband == .brickWall)
        #expect(tracks.prototype == .hann)
        #expect(tracks.hybridSplit == .complementary)
        #expect(tracks.convolve == .polyphase)
        #expect(tracks.matches(
            isUpsamplingEnabled: true,
            upsampleMultiplierMode: 0,
            taps: DSPSincKernel.TapLength.default,
            phase: .minimum,
            passband: .brickWall,
            allowImaging: false
        ))

        #expect(factory[2].convolve == .bandwidthMix)
        #expect(factory[2].phase == .minimum)
        #expect(factory[3].phase == .linear)
        #expect(factory[3].convolve == .polyphase)
        #expect(factory[4].phase == .minimum)
        #expect(factory[4].passband == .relaxed)
        #expect(factory[5].phase == .gaussian)

        for i in factory.indices {
            for j in factory.indices where i != j {
                let a = factory[i]
                let b = factory[j]
                #expect(!(a.matches(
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
                )), "\(a.name) vs \(b.name)")
            }
        }
        let encoded = DSPUserConfig.encodeList(factory)
        #expect(DSPUserConfig.decodeList(from: encoded) == factory)
    }

    @Test func droppingFactoryNamesStripsMQTAndKeepsUserSaves() throws {
        #expect(DSPUserConfig.droppingFactoryNames([]).map(\.name) == [])
        #expect(DSPUserConfig.droppingFactoryNames(DSPUserConfig.factory).map(\.name) == [])
        let night = DSPUserConfig.make(mode: .auto, taps: DSPSincKernel.TapLength.default, passband: .brickWall)
        var mqt = DSPUserConfig.defaultPreset
        mqt.id = UUID()
        mqt.name = " mqt "
        let tracks = try #require(DSPUserConfig.factory.first { $0.name == "Tracks Source" })
        #expect(DSPUserConfig.droppingFactoryNames([night, mqt, tracks]).map(\.name) == ["Night"])
        #expect(DSPUserConfig.droppingFactoryNames([night]).map(\.id) == [night.id])
    }

    @Test func savedUserPresetsDecodeTest2AndTest3() {
        let json = """
        [{"hybridSplit":"complementary","isUpsamplingEnabled":true,"upsampleMultiplierMode":0,"id":"A816E0DB-9AD1-4DC0-9D6C-EAA0DD0EAA3D","name":"Test","phase":"hybridTransient","passband":"brickWall","prototype":"hann","convolve":"polyphase","taps":1048576,"allowImaging":false,"phaseMath":"soxLerp"},{"hybridSplit":"hpss","isUpsamplingEnabled":true,"upsampleMultiplierMode":0,"id":"66DDED36-C273-4550-8B22-FFAFA254566C","name":"Test2","phase":"hybridTransient","passband":"brickWall","prototype":"hann","convolve":"spectralMix","taps":1048576,"allowImaging":false,"phaseMath":"soxLerp"},{"hybridSplit":"hpss","isUpsamplingEnabled":true,"upsampleMultiplierMode":0,"id":"E75A1123-AD24-4722-B7BB-C5566E97E6DC","name":"Test3","phase":"hybridTransient","passband":"brickWall","prototype":"kaiser","convolve":"spectralMix","taps":1048576,"allowImaging":false,"phaseMath":"soxLerp"}]
        """.data(using: .utf8)
        let list = DSPUserConfig.decodeList(from: json)
        #expect(list.map(\.name) == ["Test", "Test2", "Test3"])
        #expect(list[1].phase == .hybridTransient)
        #expect(list[1].hybridSplit == .hpss)
        #expect(list[1].prototype == .hann)
        #expect(list[1].convolve == .spectralMix)
        #expect(list[2].prototype == .kaiser)
        #expect(list[2].convolve == .spectralMix)
        #expect(DSPSettings.default.applying(preset: DSPUserConfig.defaultPreset).matchesPreset(list[2]), "historical Test3 parameters are the MQT default")
    }

    @Test func brickWallPassbandIsTheUnqualifiedMake() {
        let n = 31
        let m = 2
        let a = DSPSincKernel.make(length: n, multiplier: m)
        let b = DSPSincKernel.make(length: n, multiplier: m, passband: .brickWall)
        #expect(a == b)
        #expect(abs((DSPPassband.brickWall.nyquistFraction) - 1.0) <= 1e-15)
        #expect(abs((DSPPassband.steep.nyquistFraction) - 0.99) <= 1e-15)
        #expect(abs((DSPPassband.sox.nyquistFraction) - 0.95) <= 1e-15)
        #expect(abs((DSPPassband.relaxed.nyquistFraction) - 0.90) <= 1e-15)
        #expect(abs((DSPSincKernel.apodizingNyquistFraction) - ((20.0 / 22.05 + 1.0) * 0.5)) <= 1e-15)
    }

    @Test func namedApodizingMatchesPhaseApodizingAndIgnoresPassband() {
        let n = 31
        let m = 2
        let a = DSPSincKernel.makeApodizing(length: n, multiplier: m)
        let b = DSPSincKernel.make(length: n, multiplier: m, phase: .apodizing, passband: .brickWall, allowImaging: true, prototype: .remez)
        #expect(a.count == b.count)
        for i in a.indices {
            #expect(abs(a[i] - b[i]) <= 1e-15, "tap \(i)")
        }
    }

    @Test func soxPassbandAttenuatesNearOriginalNyquistMoreThanBrickWall() {
        let n = 255
        let m = 2
        let brick = DSPSincKernel.make(length: n, multiplier: m, passband: .brickWall)
        let sox = DSPSincKernel.make(length: n, multiplier: m, passband: .sox)
        let fftN = 2_048
        let fNyquist = 0.5 / Double(m)
        let k = Int((0.97 * fNyquist) * Double(fftN))
        let hBrick = dftMag(brick, k: k, fftN: fftN)
        let hSox = dftMag(sox, k: k, fftN: fftN)
        #expect(hSox < hBrick, "95% SoX should be lower just below original Nyquist")
        #expect(hBrick / hSox > 1.5)
        #expect(abs((sox.reduce(0, +)) - (brick.reduce(0, +))) <= 1e-9)
    }

    @Test func intermediatePhasePeakSitsBetweenMinAndLinear() {
        let n = 255
        let m = 4
        let linear = DSPSincKernel.make(length: n, multiplier: m)
        let minp = DSPSincKernel.makeLive(length: n, multiplier: m)
        let mid = DSPSincKernel.makeIntermediate(length: n, multiplier: m)
        #expect(abs((mid.reduce(0, +)) - (linear.reduce(0, +))) <= 1e-9)
        let pLin = DSPSincKernel.peakIndex(linear)
        let pMin = DSPSincKernel.peakIndex(minp)
        let pMid = DSPSincKernel.peakIndex(mid)
        #expect(pLin == (n - 1) / 2)
        #expect(pMid < pLin)
        #expect(pMid > pMin)
        #expect(DSPSincKernel.peakIndex(DSPSincKernel.make(length: n, multiplier: m, phase: .intermediate)) == pMid)
    }

    @Test func passbandAppliesOnlyToSincFamily() {
        #expect(DSPPhase.linear.usesPassband)
        #expect(DSPPhase.minimum.usesPassband)
        #expect(DSPPhase.intermediate.usesPassband)
        #expect(DSPPhase.hybridTransient.usesPassband)
        #expect(DSPPhase.maximum.usesPassband)
        #expect(!(DSPPhase.apodizing.usesPassband))
        #expect(!(DSPPhase.mainLobe.usesPassband))
        #expect(!(DSPPhase.gaussian.usesPassband))
        let n = 31
        let m = 2
        let gBrick = DSPSincKernel.make(length: n, multiplier: m, phase: .gaussian, passband: .brickWall)
        let gSox = DSPSincKernel.make(length: n, multiplier: m, phase: .gaussian, passband: .sox)
        #expect(gBrick == gSox)
    }
}
