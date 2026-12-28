import CoreAudio
import Foundation
@testable import Quantap
import Testing

@Suite("Session Transition Fuzz", .serialized)
@MainActor
struct SessionTransitionFuzzTests {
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

    private enum RendererPick: String, CaseIterable {
        case localDAC
        case remoteA
        case remoteB
    }

    private enum FuzzAction: CustomStringConvertible {
        case switchSource(InputSourceMode)
        case selectRenderer(RendererPick)
        case leaveRemoteRendererUnpicked
        case setLANMonitorEnabled(Bool)
        case selectMonitorDevice(AudioObjectID)
        case setDSPEnabled(Bool)
        case setDSPABGate(Bool)
        case cycleDSPABBank(DSPABBank)
        case setDSPABPEQPreset(Int)
        case setDSPABListen(DSPABListenTarget)
        case setDSPABMode(DSPABMode)
        case applyOPRA(Int)
        case captureOPRASnapshot
        case restoreOPRASnapshot
        case saveTonePreset(String)
        case deleteTonePreset
        case addLibraryRoot
        case removeLibraryRoot

        var description: String {
            switch self {
            case .switchSource(let mode): "switchSource(\(mode.rawValue))"
            case .selectRenderer(let pick): "selectRenderer(\(pick.rawValue))"
            case .leaveRemoteRendererUnpicked: "leaveRemoteRendererUnpicked"
            case .setLANMonitorEnabled(let on): "setLANMonitorEnabled(\(on))"
            case .selectMonitorDevice(let id): "selectMonitorDevice(\(id))"
            case .setDSPEnabled(let on): "setDSPEnabled(\(on))"
            case .setDSPABGate(let on): "setDSPABGate(\(on))"
            case .cycleDSPABBank(let bank): "cycleDSPABBank(\(bank.rawValue))"
            case .setDSPABPEQPreset(let idx): "setDSPABPEQPreset(\(idx))"
            case .setDSPABListen(let target): "setDSPABListen(\(target.rawValue))"
            case .setDSPABMode(let mode): "setDSPABMode(\(mode.rawValue))"
            case .applyOPRA(let idx): "applyOPRA(\(idx))"
            case .captureOPRASnapshot: "captureOPRASnapshot"
            case .restoreOPRASnapshot: "restoreOPRASnapshot"
            case .saveTonePreset(let name): "saveTonePreset(\(name))"
            case .deleteTonePreset: "deleteTonePreset"
            case .addLibraryRoot: "addLibraryRoot"
            case .removeLibraryRoot: "removeLibraryRoot"
            }
        }
    }

    private struct Fixtures {
        let remoteA: DLNARenderer
        let remoteB: DLNARenderer
        let curveA: DSPToneCurve
        let curveB: DSPToneCurve
        let opraConfigs: [DSPToneUserConfig]
        let presetNames = ["FuzzAlpha", "FuzzBeta", "fuzzalpha"]
        let deviceIDs: [AudioObjectID] = [0, 101, 102]
    }

    private static let isolatedDefaultKeys = [
        StreamSession.dspToneCurveKey,
        StreamSession.dspToneUserConfigsKey,
        StreamSession.dspUserConfigsKey,
        StreamSession.isUpsamplingEnabledKey,
        StreamSession.inputSourceKey,
        StreamSession.rendererProfilesKey,
        StreamSession.lastRemoteRendererProfileKey,
        StreamSession.lanMonitorEnabledKey,
    ]

    private func makeFixtures() throws -> Fixtures {
        let remoteAURL = try #require(URL(string: "http://127.0.0.1:19991/desc.xml"))
        let remoteBURL = try #require(URL(string: "http://127.0.0.1:19992/desc.xml"))
        // quantap:// control URLs and nil connectionManagerURL prevent network calls if async tasks tick.
        let remoteA = DLNARenderer(
            name: "Fuzz Renderer A",
            location: remoteAURL,
            controlURL: URL(string: "quantap://fuzz-remote-a/AVTransport"),
            connectionManagerURL: nil,
            renderingControlURL: nil,
            kind: .remoteRenderer,
            udn: "uuid:fuzz-remote-a"
        )
        let remoteB = DLNARenderer(
            name: "Fuzz Renderer B",
            location: remoteBURL,
            controlURL: URL(string: "quantap://fuzz-remote-b/AVTransport"),
            connectionManagerURL: nil,
            renderingControlURL: nil,
            kind: .remoteRenderer,
            udn: "uuid:fuzz-remote-b"
        )
        let curveA = DSPToneCurve(on: true, trimDb: 0, bands: [
            DSPToneBand(enabled: true, kind: .peak, frequency: 1_000, gainDb: 2.0, q: 1.0),
        ])
        let curveB = DSPToneCurve(on: true, trimDb: -1.0, bands: [
            DSPToneBand(enabled: true, kind: .peak, frequency: 2_500, gainDb: 3.5, q: 1.4),
        ])
        let opraConfigs = [
            DSPToneUserConfig(
                id: UUID(),
                name: "Fuzz OPRA Room",
                curve: DSPToneCurve.shippedSmallRoom(),
                author: "Fuzzer",
                sourceID: "opra-fuzz-room",
                sourceKind: "opra"
            ),
            DSPToneUserConfig(
                id: UUID(),
                name: "Fuzz OPRA Tilt",
                curve: DSPToneCurve.shippedTilt(),
                author: "Fuzzer",
                sourceID: "opra-fuzz-room",
                sourceKind: "opra"
            ),
        ]
        return Fixtures(
            remoteA: remoteA,
            remoteB: remoteB,
            curveA: curveA,
            curveB: curveB,
            opraConfigs: opraConfigs
        )
    }

    private func withIsolatedDefaults(_ body: () throws -> Void) rethrows {
        let defaults = AppSettingsStore.defaults
        var saved: [String: Any?] = [:]
        for key in Self.isolatedDefaultKeys {
            saved[key] = defaults.object(forKey: key)
        }
        defer {
            for (key, value) in saved {
                if let value {
                    defaults.set(value, forKey: key)
                } else {
                    defaults.removeObject(forKey: key)
                }
            }
        }
        try body()
    }

    private func nextAction(rng: inout SplitMix64, fixtures: Fixtures) -> FuzzAction {
        switch rng.nextInt(upperBound: 17) {
        case 0:
            .switchSource(rng.nextBool() ? .appleMusic : .localFiles)
        case 1:
            .selectRenderer(RendererPick.allCases[rng.nextInt(upperBound: RendererPick.allCases.count)])
        case 2:
            .leaveRemoteRendererUnpicked
        case 3:
            .setLANMonitorEnabled(rng.nextBool())
        case 4:
            .selectMonitorDevice(fixtures.deviceIDs[rng.nextInt(upperBound: fixtures.deviceIDs.count)])
        case 5:
            .setDSPEnabled(rng.nextBool())
        case 6:
            .setDSPABGate(rng.nextBool())
        case 7:
            .cycleDSPABBank(rng.nextBool() ? .interpolator : .peq)
        case 8:
            .setDSPABPEQPreset(rng.nextInt(upperBound: 4))
        case 9:
            .setDSPABListen(DSPABListenTarget.allCases[rng.nextInt(upperBound: DSPABListenTarget.allCases.count)])
        case 10:
            .setDSPABMode(rng.nextBool() ? .ab : .abx)
        case 11:
            .applyOPRA(rng.nextInt(upperBound: fixtures.opraConfigs.count))
        case 12:
            .captureOPRASnapshot
        case 13:
            .restoreOPRASnapshot
        case 14:
            .saveTonePreset(fixtures.presetNames[rng.nextInt(upperBound: fixtures.presetNames.count)])
        case 15:
            .deleteTonePreset
        default:
            rng.nextBool() ? .addLibraryRoot : .removeLibraryRoot
        }
    }

    private func makeSyntheticTrack(rootID: UUID, index: Int) -> LocalIndexedTrack {
        LocalIndexedTrack(
            path: "/fuzz/\(rootID.uuidString)/track-\(index).flac",
            rootID: rootID,
            mtime: Double(1_700_000_000 + index),
            size: Int64(1_024 + index),
            info: LocalAudioFileInfo(
                sampleRate: StreamFormat.cdRate,
                bitsPerSample: 24,
                channels: 2,
                totalFrames: 44_100,
                codec: "FLAC"
            ),
            metadata: LocalAudioTrackMetadata(
                title: "Fuzz Track \(index)",
                artist: "Fuzz Artist",
                album: "Fuzz Album",
                albumArtist: "Fuzz Artist",
                year: "2026",
                genre: "Test",
                trackNumber: index,
                trackTotal: 1,
                discNumber: 1,
                coverData: nil,
                coverMime: ""
            )
        )
    }

    private func runSeed(_ seed: UInt64, steps: Int, fixtures: Fixtures) {
        withIsolatedDefaults {
            // Use .idle so preview starts with Local DAC stopped/selected rather than .playing.
            let session = StreamSession(preview: .idle)
            let libraryStore = LocalLibraryStore(url: URL(fileURLWithPath: ":memory:"))
            #expect(libraryStore.isReady, "seed=\(seed) expected in-memory LocalLibraryStore ready")
            defer {
                session.clearDSPAB()
                session.setUpsamplingEnabled(false, persist: false)
                session.output.armRendererURITask.cancel()
                session.output.playRemoteHTTPTask.cancel()
                session.output.cancelBindTask()
                session.localLibrary.stop()
                session.http.stop()
                quantap_source_to_sink_test_clear_slots()
            }

            session.lan.renderers = [.localDAC, fixtures.remoteA, fixtures.remoteB]
            session.dsp.dspTone = fixtures.curveA
            let initialPresetA = DSPToneUserConfig(id: UUID(), name: "FuzzSeedA", curve: fixtures.curveA)
            let initialPresetB = DSPToneUserConfig(id: UUID(), name: "FuzzSeedB", curve: fixtures.curveB)
            session.dsp.dspToneUserConfigs = [initialPresetA, initialPresetB]

            var rng = SplitMix64(seed: seed)
            var previousEpoch = session.captureAsyncEpoch()
            var opraSnapshot: OPRASheetSnapshot?
            var selectedBand = 0
            var activeRootIDs: [UUID] = []
            var nextTrackIndex = 1

            for step in 0..<steps {
                let action = nextAction(rng: &rng, fixtures: fixtures)
                applyAction(
                    action,
                    session: session,
                    libraryStore: libraryStore,
                    fixtures: fixtures,
                    fallbackPresetIDs: [initialPresetA.id, initialPresetB.id],
                    opraSnapshot: &opraSnapshot,
                    selectedBand: &selectedBand,
                    activeRootIDs: &activeRootIDs,
                    nextTrackIndex: &nextTrackIndex
                )

                let nextEpoch = session.captureAsyncEpoch()
                assertInvariants(
                    session: session,
                    libraryStore: libraryStore,
                    expectedTrackCount: activeRootIDs.count,
                    previousEpoch: previousEpoch,
                    nextEpoch: nextEpoch,
                    context: "seed=\(seed) step=\(step) action=\(action)"
                )
                previousEpoch = nextEpoch
            }
        }
    }

    private func applyAction(
        _ action: FuzzAction,
        session: StreamSession,
        libraryStore: LocalLibraryStore,
        fixtures: Fixtures,
        fallbackPresetIDs: [UUID],
        opraSnapshot: inout OPRASheetSnapshot?,
        selectedBand: inout Int,
        activeRootIDs: inout [UUID],
        nextTrackIndex: inout Int
    ) {
        switch action {
        case .switchSource(let mode):
            session.setInputSource(mode)
        case .selectRenderer(let pick):
            switch pick {
            case .localDAC: session.lan.selectRenderer(.localDAC)
            case .remoteA: session.lan.selectRenderer(fixtures.remoteA)
            case .remoteB: session.lan.selectRenderer(fixtures.remoteB)
            }
        case .leaveRemoteRendererUnpicked:
            session.lan.leaveRemoteRendererUnpicked(previous: session.lan.selectedRenderer)
        case .setLANMonitorEnabled(let on):
            session.lan.setLANMonitorEnabled(on)
        case .selectMonitorDevice(let id):
            session.devices.setSelectedMonitorID(id)
        case .setDSPEnabled(let on):
            session.setUpsamplingEnabled(on, persist: false)
        case .setDSPABGate(let on):
            session.setDSPABGate(on)
        case .cycleDSPABBank(let bank):
            session.cycleDSPABBank(bank)
        case .setDSPABPEQPreset(let idx):
            let candidates = session.dsp.dspToneUserConfigs.map(\.id) + fallbackPresetIDs
            let targetID = candidates[idx % candidates.count]
            session.setDSPABBankPreset(.peq, targetID)
        case .setDSPABListen(let target):
            session.setDSPABListen(target)
        case .setDSPABMode(let mode):
            session.setDSPABMode(mode)
        case .applyOPRA(let idx):
            session.applyOPRAToneConfig(fixtures.opraConfigs[idx])
        case .captureOPRASnapshot:
            opraSnapshot = OPRASheetSnapshot.capture(session: session, selectedBand: selectedBand)
        case .restoreOPRASnapshot:
            opraSnapshot?.restore(session: session, selectedBand: &selectedBand)
        case .saveTonePreset(let name):
            session.dsp.dspTone = name.lowercased() == "fuzzbeta" ? fixtures.curveB : fixtures.curveA
            _ = session.saveDSPToneUserConfig(named: name)
        case .deleteTonePreset:
            if let last = session.dsp.dspToneUserConfigs.last {
                session.deleteDSPToneUserConfig(last)
            }
        case .addLibraryRoot:
            let rootID = UUID()
            let track = makeSyntheticTrack(rootID: rootID, index: nextTrackIndex)
            nextTrackIndex += 1
            if libraryStore.upsertTracks([track]) {
                activeRootIDs.append(rootID)
            }
        case .removeLibraryRoot:
            if let rootID = activeRootIDs.popLast() {
                _ = libraryStore.deleteRoot(rootID: rootID)
            }
        }
    }

    private func assertInvariants(
        session: StreamSession,
        libraryStore: LocalLibraryStore,
        expectedTrackCount: Int,
        previousEpoch: SessionAsyncEpoch,
        nextEpoch: SessionAsyncEpoch,
        context: String
    ) {
        if !session.dsp.isUpsamplingEnabled {
            #expect(!session.dspAB.abArmed, "\(context): A/B stayed armed while DSP is off")
        }
        if session.dspAB.abArmed,
           session.dspAB.dspABPEQSlot == .preset,
           session.dspAB.dspABPEQPresetID != nil {
            #expect(session.dspAB.abCompareToneGen >= 1, "\(context): armed .preset compare tone gen must be >= 1")
            #expect(session.dspAB.lastStagedCompareIntent?.armed == true, "\(context): expected staged intent armed")
            #expect(session.dspAB.lastStagedCompareIntent?.slot == .preset, "\(context): expected staged intent .preset")
        }
        #expect(
            session.inputSource.audioSourceKind == session.playbackEngine.activeSource.kind,
            "\(context): inputSource kind drifted from activeSource.kind"
        )
        #expect(
            session.inputSource == session.playbackEngine.preferredUserSource,
            "\(context): inputSource drifted from preferredUserSource"
        )
        #expect(nextEpoch.sourceEpoch >= previousEpoch.sourceEpoch, "\(context): sourceEpoch regressed")
        #expect(nextEpoch.rendererEpoch >= previousEpoch.rendererEpoch, "\(context): rendererEpoch regressed")
        #expect(nextEpoch.deviceEpoch >= previousEpoch.deviceEpoch, "\(context): deviceEpoch regressed")
        #expect(session.matchesAsyncEpoch(nextEpoch), "\(context): current epoch must match captured epoch")
        if nextEpoch != previousEpoch {
            #expect(!session.matchesAsyncEpoch(previousEpoch), "\(context): stale epoch must not match after bump")
        }
        if session.lan.selectedRenderer?.isLocalDAC == true {
            #expect(session.lan.dlnaStatus != .playing, "\(context): local DAC reported dlnaStatus == .playing")
        }
        #expect(
            libraryStore.totalTrackCount() == expectedTrackCount,
            "\(context): in-memory LocalLibraryStore track count leaked across transitions"
        )
    }

    @Test func randomizedSessionTransitionsPreserveInvariants() throws {
        let fixtures = try makeFixtures()
        let seeds: [UInt64] = [0x1111, 0x2222, 0x3333, 0x4444, 0x5555, 0x6666]
        for seed in seeds {
            runSeed(seed, steps: 100, fixtures: fixtures)
        }
    }
}
