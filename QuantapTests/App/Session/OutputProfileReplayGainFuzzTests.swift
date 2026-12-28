import Foundation
@testable import Quantap
import Testing

@Suite("Output Profile, ReplayGain & DoP Fuzz", .serialized)
@MainActor
struct OutputProfileReplayGainFuzzTests {
    private struct SplitMix64 {
        private var state: UInt64

        init(seed: UInt64) {
            state = seed
        }

        mutating func next() -> UInt64 {
            state &+= 0x9E37_79B9_7F4A_7C15
            var z = state
            z = (z ^ (z >> 30)) &* 0xBF58_476D_1CE4_E5B9
            z = (z ^ (z >> 27)) &* 0x94D0_49BB_1331_11EB
            return z ^ (z >> 31)
        }

        mutating func nextBool() -> Bool {
            (next() & 1) == 1
        }

        mutating func nextInt(upperBound: Int) -> Int {
            guard upperBound > 1 else { return 0 }
            return Int(next() % UInt64(upperBound))
        }
    }

    private enum EndpointPick: CaseIterable {
        case dacA
        case dacB
        case remoteA
        case remoteB
    }

    private enum FuzzAction: CustomStringConvertible {
        case switchEndpoint(EndpointPick)
        case saveProfile(String, Bool)
        case updateActiveProfile
        case duplicateProfile(String, Bool)
        case renameProfile(String)
        case selectProfile(Int)
        case deleteProfile(Int)
        case retargetProfiles
        case setDSPEnabled(Bool)
        case setMultiplierMode(DSPMultiplierMode)
        case setOutputBits(DSPOutputPick)
        case setToneOn(Bool)
        case setCrossfeed(Int32)
        case setLoudness(Bool)
        case setABGate(Bool)
        case cycleABBank(DSPABBank)
        case setABPEQPreset(Int)
        case setABListen(DSPABListenTarget)
        case sweepReplayGainAndDoP

        var description: String {
            switch self {
            case .switchEndpoint(let ep): "switchEndpoint(\(ep))"
            case .saveProfile(let name, let bind): "save(\(name), bind=\(bind))"
            case .updateActiveProfile: "updateActive"
            case .duplicateProfile(let name, let bind): "duplicate(\(name), bind=\(bind))"
            case .renameProfile(let name): "rename(\(name))"
            case .selectProfile(let idx): "select(\(idx))"
            case .deleteProfile(let idx): "delete(\(idx))"
            case .retargetProfiles: "retarget"
            case .setDSPEnabled(let on): "setDSP(\(on))"
            case .setMultiplierMode(let mode): "setMult(\(mode))"
            case .setOutputBits(let bits): "setBits(\(bits))"
            case .setToneOn(let on): "setTone(\(on))"
            case .setCrossfeed(let code): "setCrossfeed(\(code))"
            case .setLoudness(let on): "setLoudness(\(on))"
            case .setABGate(let on): "setABGate(\(on))"
            case .cycleABBank(let bank): "cycleABBank(\(bank.rawValue))"
            case .setABPEQPreset(let idx): "setABPEQ(\(idx))"
            case .setABListen(let target): "setABListen(\(target.rawValue))"
            case .sweepReplayGainAndDoP: "sweepReplayGainAndDoP"
            }
        }
    }

    private func makeIsolatedDefaults() throws -> (UserDefaults, String) {
        let suite = "com.quantap.tests.profile-rg-fuzz.\(UUID().uuidString)"
        let defaults = try #require(UserDefaults(suiteName: suite))
        defaults.removePersistentDomain(forName: suite)
        return (defaults, suite)
    }

    private func makeRenderer(name: String, udn: String, port: Int) throws -> DLNARenderer {
        try DLNARenderer(
            name: name,
            location: #require(URL(string: "http://127.0.0.1:\(port)/desc.xml")),
            controlURL: URL(string: "quantap://\(udn)/AVTransport"),
            connectionManagerURL: nil,
            renderingControlURL: nil,
            kind: .remoteRenderer,
            udn: udn
        )
    }

    private func nextAction(rng: inout SplitMix64) -> FuzzAction {
        let names = [
            "Studio",
            "studio",
            "Reference",
            String(repeating: "L", count: OutputProfile.maxNameLength + 12),
            "Night Listen",
        ]
        let multModes: [DSPMultiplierMode] = [.auto, .times2, .times4, .times8]
        let bitPicks: [DSPOutputPick] = [.follow, .bits24, .bits32]
        let crossfeeds: [Int32] = [0, 1, 2, 3]
        switch rng.nextInt(upperBound: 19) {
        case 0: return .switchEndpoint(EndpointPick.allCases[rng.nextInt(upperBound: EndpointPick.allCases.count)])
        case 1: return .saveProfile(names[rng.nextInt(upperBound: names.count)], rng.nextBool())
        case 2: return .updateActiveProfile
        case 3: return .duplicateProfile(names[rng.nextInt(upperBound: names.count)], rng.nextBool())
        case 4: return .renameProfile(names[rng.nextInt(upperBound: names.count)])
        case 5: return .selectProfile(rng.nextInt(upperBound: 8))
        case 6: return .deleteProfile(rng.nextInt(upperBound: 8))
        case 7: return .retargetProfiles
        case 8: return .setDSPEnabled(rng.nextBool())
        case 9: return .setMultiplierMode(multModes[rng.nextInt(upperBound: multModes.count)])
        case 10: return .setOutputBits(bitPicks[rng.nextInt(upperBound: bitPicks.count)])
        case 11: return .setToneOn(rng.nextBool())
        case 12: return .setCrossfeed(crossfeeds[rng.nextInt(upperBound: crossfeeds.count)])
        case 13: return .setLoudness(rng.nextBool())
        case 14: return .setABGate(rng.nextBool())
        case 15: return .cycleABBank(rng.nextBool() ? .interpolator : .peq)
        case 16: return .setABPEQPreset(rng.nextInt(upperBound: 3))
        case 17: return .setABListen(DSPABListenTarget.allCases[rng.nextInt(upperBound: DSPABListenTarget.allCases.count)])
        default: return .sweepReplayGainAndDoP
        }
    }

    private func assertInvariants(_ session: StreamSession, context: String) {
        let validIDs = Set(session.dsp.outputProfiles.map(\.id))
        for (key, activeID) in session.dsp.activeOutputProfileByEndpoint {
            #expect(validIDs.contains(activeID), "\(context): active profile \(activeID) for \(key) missing from list")
        }
        var seenByEndpoint: [String?: Set<String>] = [:]
        for profile in session.dsp.outputProfiles {
            #expect(!profile.name.isEmpty, "\(context): empty profile name")
            #expect(profile.name.count <= OutputProfile.maxNameLength, "\(context): profile name exceeded max length")
            let folded = profile.name.lowercased()
            let inserted = seenByEndpoint[profile.endpointKey, default: []].insert(folded).inserted
            #expect(inserted, "\(context): duplicate case-insensitive name '\(profile.name)' for endpoint \(String(describing: profile.endpointKey))")
        }
        #expect(!session.dsp.applyingOutputProfile, "\(context): applyingOutputProfile wedged true")
        if !session.dsp.isUpsamplingEnabled {
            #expect(!session.dspAB.abArmed, "\(context): A/B remained armed while DSP disabled")
        }
    }

    private func sweepReplayGainAndDoPInvariants(rng: inout SplitMix64, context: String) {
        let tags = ReplayGainTags(
            trackGainDb: Double(rng.nextInt(upperBound: 30) - 15),
            albumGainDb: Double(rng.nextInt(upperBound: 30) - 15),
            trackPeak: rng.nextBool() ? 1.25 : 0.85,
            albumPeak: rng.nextBool() ? 1.15 : 0.90
        )
        let shuffle = rng.nextBool()
        let adjacent = rng.nextBool()
        let preventClip = rng.nextBool()
        let preamp = Double(rng.nextInt(upperBound: 25) - 12)

        for mode in ReplayGainMode.allCases {
            let resolved = ReplayGainMath.resolvedMode(
                mode: mode,
                shuffleEnabled: shuffle,
                adjacentSameAlbum: adjacent
            )
            if mode == .auto {
                let expected: ReplayGainMode = (!shuffle && adjacent) ? .album : .track
                #expect(resolved == expected, "\(context): ReplayGain .auto resolved \(resolved), expected \(expected)")
            }
            if let db = ReplayGainMath.effectiveGainDb(
                mode: mode,
                preventClipping: preventClip,
                preampDb: preamp,
                shuffleEnabled: shuffle,
                adjacentSameAlbum: adjacent,
                tags: tags
            ) {
                #expect(db.isFinite, "\(context): non-finite ReplayGain dB")
                #expect(db >= ReplayGainMath.minGainDb && db <= ReplayGainMath.maxGainDb, "\(context): out-of-range RG dB \(db)")
                if preventClip {
                    let peak = (resolved == .album ? tags.albumPeak : tags.trackPeak) ?? 0
                    if peak > 0 {
                        let ceiling = -20.0 * log10(peak)
                        #expect(db <= ceiling + 1e-9, "\(context): RG gain \(db) exceeded clip ceiling \(ceiling)")
                    }
                }
            }
        }

        let caps = RendererCapabilities(
            rates: [44_100, 88_200, 176_400, 192_000, 352_800, 384_000, 705_600],
            bitDepths: [16, 24, 32],
            channels: 2
        )
        let codecs = ["FLAC", "ALAC", "DSD64", "DSD128", "DSD256"]
        let rates: [Double] = [44_100, 48_000, 176_400, 352_800]
        for codec in codecs {
            for rate in rates {
                let dspBlocked = DoPPolicy.isEligible(
                    usesLocalDAC: true,
                    dspOn: true,
                    dacDoPEnabled: true,
                    codec: codec,
                    sampleRate: rate,
                    caps: caps,
                    fallbackMaxBitDepth: 24
                )
                #expect(!dspBlocked, "\(context): DoP must never be eligible while DSP is enabled")
                let remoteBlocked = DoPPolicy.isEligible(
                    usesLocalDAC: false,
                    dspOn: false,
                    dacDoPEnabled: true,
                    codec: codec,
                    sampleRate: rate,
                    caps: caps,
                    fallbackMaxBitDepth: 24
                )
                #expect(!remoteBlocked, "\(context): DoP must never be eligible on remote renderers")
            }
        }
    }

    @Test func retargetOutputProfilesDeduplicatesCollidingNamesOnDestinationEndpoint() throws {
        let (defaults, suite) = try makeIsolatedDefaults()
        defer { defaults.removePersistentDomain(forName: suite) }
        let dacA = HALAudioDevice(id: 211, name: "DAC A", uid: "uid:retarget-a", inputChannels: 0, outputChannels: 2)
        let dacB = HALAudioDevice(id: 212, name: "DAC B", uid: "uid:retarget-b", inputChannels: 0, outputChannels: 2)
        let session = StreamSession(preview: .idle)
        defer { session.localLibrary.stop() }
        session.devices.monitorDevices = [dacA, dacB]
        session.lan.setOutputModeState(.localDAC)
        session.lan.selectRenderer(.localDAC)
        session.dsp.setOutputProfiles([])
        session.dsp.setActiveOutputProfileByEndpoint([:])

        session.devices.setSelectedMonitorID(dacA.id)
        let onA = try #require(session.saveCurrentAsOutputProfile(name: "Studio", bindToCurrentOutput: true, defaults: defaults))
        session.devices.setSelectedMonitorID(dacB.id)
        let onB = try #require(session.saveCurrentAsOutputProfile(name: "Studio", bindToCurrentOutput: true, defaults: defaults))

        session.retargetOutputProfiles(
            fromEndpointKey: OutputProfile.dacEndpointKey(uid: dacA.uid),
            toEndpointKey: OutputProfile.dacEndpointKey(uid: dacB.uid),
            defaults: defaults
        )

        let keyB = OutputProfile.dacEndpointKey(uid: dacB.uid)
        let moved = try #require(session.dsp.outputProfiles.first { $0.id == onA.id })
        let existing = try #require(session.dsp.outputProfiles.first { $0.id == onB.id })
        #expect(moved.endpointKey == keyB)
        #expect(existing.endpointKey == keyB)
        #expect(Set([existing.name, moved.name]) == Set(["Studio", "Studio (2)"]))
    }

    @Test func randomizedOutputProfilesReplayGainAndDoPPreserveInvariants() throws {
        let (defaults, suite) = try makeIsolatedDefaults()
        defer { defaults.removePersistentDomain(forName: suite) }
        let remoteA = try makeRenderer(name: "Remote A", udn: "uuid:fuzz-prof-a", port: 19_993)
        let remoteB = try makeRenderer(name: "Remote B", udn: "uuid:fuzz-prof-b", port: 19_994)
        let dacA = HALAudioDevice(id: 201, name: "DAC A", uid: "uid:fuzz-dac-a", inputChannels: 0, outputChannels: 2)
        let dacB = HALAudioDevice(id: 202, name: "DAC B", uid: "uid:fuzz-dac-b", inputChannels: 0, outputChannels: 2)

        let seeds: [UInt64] = [0x3111, 0x3222, 0x3333, 0x3444, 0x3555, 0x3666]
        for seed in seeds {
            let session = StreamSession(preview: .idle)
            defer {
                session.clearDSPAB()
                session.setUpsamplingEnabled(false, persist: false)
                session.output.armRendererURITask.cancel()
                session.output.playRemoteHTTPTask.cancel()
                session.output.cancelBindTask()
                session.localLibrary.stop()
                session.http.stop()
                if SessionExecutionControl.shared.isManual {
                    _ = SessionExecutionControl.sharedLoop.pump()
                    SessionExecutionControl.shared.drainCompletions()
                }
            }

            session.devices.monitorDevices = [dacA, dacB]
            session.devices.setSelectedMonitorID(dacA.id)
            session.devices.monitorOutputName = dacA.name
            session.devices.dacCaps = RendererCapabilities(
                rates: [44_100, 88_200, 176_400, 192_000, 352_800, 705_600],
                bitDepths: [16, 24, 32],
                channels: 2
            )
            session.output.rendererCaps = session.devices.dacCaps
            session.lan.renderers = [.localDAC, remoteA, remoteB]
            session.lan.setOutputModeState(.localDAC)
            session.lan.selectRenderer(.localDAC)
            session.dsp.setOutputProfiles([])
            session.dsp.setActiveOutputProfileByEndpoint([:])

            let toneA = DSPToneUserConfig(
                id: UUID(),
                name: "Fuzz Tone A",
                curve: DSPToneCurve(on: true, trimDb: 0, bands: [
                    DSPToneBand(enabled: true, kind: .peak, frequency: 1_000, gainDb: 1.5, q: 1.0),
                ])
            )
            let toneB = DSPToneUserConfig(
                id: UUID(),
                name: "Fuzz Tone B",
                curve: DSPToneCurve.shippedSmallRoom()
            )
            session.dsp.dspToneUserConfigs = [toneA, toneB]
            session.dsp.dspTone = toneA.curve

            var rng = SplitMix64(seed: seed)
            for step in 0..<120 {
                let action = nextAction(rng: &rng)
                let ctx = "seed=\(seed) step=\(step) action=\(action)"
                switch action {
                case .switchEndpoint(let ep):
                    switch ep {
                    case .dacA:
                        session.lan.selectRenderer(.localDAC)
                        session.devices.setSelectedMonitorID(dacA.id)
                        session.devices.monitorOutputName = dacA.name
                    case .dacB:
                        session.lan.selectRenderer(.localDAC)
                        session.devices.setSelectedMonitorID(dacB.id)
                        session.devices.monitorOutputName = dacB.name
                    case .remoteA:
                        session.lan.selectRenderer(remoteA)
                    case .remoteB:
                        session.lan.selectRenderer(remoteB)
                    }
                case .saveProfile(let name, let bind):
                    _ = session.saveCurrentAsOutputProfile(name: name, bindToCurrentOutput: bind, defaults: defaults)
                case .updateActiveProfile:
                    let activeID = session.activeOutputProfile?.id
                    let expectedDSP = session.dsp.isUpsamplingEnabled
                    session.updateActiveOutputProfileFromLive(defaults: defaults)
                    if let activeID {
                        #expect(session.activeOutputProfile?.id == activeID, "\(ctx): active profile ID changed on update")
                        #expect(session.dsp.isUpsamplingEnabled == expectedDSP, "\(ctx): DSP enabled drifted on update")
                    }
                case .duplicateProfile(let name, let bind):
                    if let first = session.dsp.outputProfiles.first {
                        _ = session.duplicateOutputProfile(id: first.id, as: name, bindToCurrentOutput: bind, defaults: defaults)
                    }
                case .renameProfile(let name):
                    if let first = session.dsp.outputProfiles.first {
                        session.renameOutputProfile(id: first.id, to: name, defaults: defaults)
                    }
                case .selectProfile(let idx):
                    if !session.dsp.outputProfiles.isEmpty {
                        let profile = session.dsp.outputProfiles[idx % session.dsp.outputProfiles.count]
                        session.selectOutputProfile(profile, defaults: defaults)
                        if session.activeOutputEndpointKey != nil {
                            #expect(session.activeOutputProfile?.id == profile.id, "\(ctx): selectOutputProfile did not activate target")
                            #expect(session.dsp.isUpsamplingEnabled == profile.dspEnabled, "\(ctx): DSP enabled mismatch after select")
                        }
                    }
                case .deleteProfile(let idx):
                    if !session.dsp.outputProfiles.isEmpty {
                        let profile = session.dsp.outputProfiles[idx % session.dsp.outputProfiles.count]
                        session.deleteOutputProfile(id: profile.id, defaults: defaults)
                    }
                case .retargetProfiles:
                    session.retargetOutputProfiles(
                        fromEndpointKey: OutputProfile.dacEndpointKey(uid: dacA.uid),
                        toEndpointKey: OutputProfile.dacEndpointKey(uid: dacB.uid),
                        defaults: defaults
                    )
                case .setDSPEnabled(let on):
                    session.setUpsamplingEnabled(on, persist: false)
                case .setMultiplierMode(let mode):
                    session.setUpsampleMultiplierMode(mode)
                case .setOutputBits(let bits):
                    session.setDSPOutputBits(bits.storedInt)
                case .setToneOn(let on):
                    session.setToneOn(on)
                case .setCrossfeed(let code):
                    session.setDSPCrossfeed(code)
                case .setLoudness(let on):
                    session.setDSPLoudness(enabled: on)
                case .setABGate(let on):
                    session.setDSPABGate(on)
                case .cycleABBank(let bank):
                    session.cycleDSPABBank(bank)
                case .setABPEQPreset(let idx):
                    let ids = [toneA.id, toneB.id]
                    session.setDSPABBankPreset(.peq, ids[idx % ids.count])
                case .setABListen(let target):
                    session.setDSPABListen(target)
                case .sweepReplayGainAndDoP:
                    sweepReplayGainAndDoPInvariants(rng: &rng, context: ctx)
                }
                assertInvariants(session, context: ctx)
            }
        }
    }
}
