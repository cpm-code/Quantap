import Foundation
@testable import Quantap
import Testing

@Suite("Session A/B Compare & Source Switch", .serialized)
@MainActor
struct SessionABCompareAndSourceSwitchTests {
    @Test func abCompareToneGenDetachesOnlyForPresetAndClearsOnLiveOrApply() {
        let priorCurve = AppSettingsStore.defaults.data(forKey: StreamSession.dspToneCurveKey)
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
            if let priorCurve {
                AppSettingsStore.defaults.set(priorCurve, forKey: StreamSession.dspToneCurveKey)
            } else {
                AppSettingsStore.defaults.removeObject(forKey: StreamSession.dspToneCurveKey)
            }
        }
        let preset = DSPToneUserConfig(
            id: UUID(),
            name: "Preset A",
            curve: DSPToneCurve.shippedTilt()
        )
        session.dsp.dspTone = .default
        session.dsp.dspToneUserConfigs = [preset]
        session.dsp.setIsUpsamplingEnabled(true)
        session.dspAB.abArmed = true
        session.dspAB.dspABInterpSlot = .live
        session.dspAB.dspABPEQSlot = .preset
        session.dspAB.dspABPEQPresetID = preset.id
        let intentA = CompareToneIntent(
            armed: true,
            slot: .preset,
            presetID: preset.id,
            curve: preset.curve,
            sampleRate: StreamFormat.dvdRate,
            replayGainDb: nil
        )
        session.dspAB.applyReconciledCompareTone(intent: intentA, bumpGen: true)
        let firstGen = session.dspAB.abCompareToneGen
        #expect(firstGen >= 1)

        var live = QuantapSourceToSinkLiveRun()
        session.dspAB.stageSourceToSinkControlAB(&live)
        #expect(live.compareToneGen == firstGen)

        // Switching to .live must emit compareToneGen = 0 even when abCompareToneGen was previously bumped.
        session.dspAB.dspABPEQSlot = .live
        session.dspAB.stageSourceToSinkControlAB(&live)
        #expect(live.compareToneGen == 0)

        // Applying the active A/B PEQ preset to Live switches slot to .live and clears compareToneGen.
        session.dspAB.dspABPEQSlot = .preset
        session.dspAB.dspABPEQPresetID = preset.id
        session.applyDSPToneUserConfig(preset)
        #expect(session.dspAB.dspABPEQSlot == .live)
        #expect(session.dspAB.dspABPEQPresetID == nil)
        session.dspAB.stageSourceToSinkControlAB(&live)
        #expect(live.compareToneGen == 0)

        // dropDSPABPEQPreset must also emit compareToneGen = 0.
        session.dspAB.dspABPEQSlot = .preset
        session.dspAB.dspABPEQPresetID = preset.id
        session.dspAB.applyReconciledCompareTone(intent: intentA, bumpGen: true)
        #expect(session.dspAB.abCompareToneGen > firstGen)
        session.dropDSPABPEQPreset(reason: "test drop")
        #expect(session.dspAB.dspABPEQSlot == .live)
        session.dspAB.stageSourceToSinkControlAB(&live)
        #expect(live.compareToneGen == 0)

        // resetABState must reset abCompareToneGen to 0.
        session.dspAB.applyReconciledCompareTone(intent: intentA, bumpGen: true)
        #expect(session.dspAB.abCompareToneGen > 0)
        session.dspAB.resetABState()
        #expect(session.dspAB.abCompareToneGen == 0)
    }

    @Test func switchingToLocalFilesCancelsAppleMusicTasks() {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }
        session.playbackEngine.switchSource(to: .appleMusic)
        let armTask = session.transitions.run(on: .armTap, session: session) { _, _ in
            _ = try? await Task.sleep(for: .seconds(10))
        }
        let loopbackTask = Task { _ = try? await Task.sleep(for: .seconds(10)) }
        let retargetTask = Task { _ = try? await Task.sleep(for: .seconds(10)) }
        session.teardownBag.replaceTask(loopbackTask, forKey: "selectLoopback")
        session.devices.dacRetargetTask = retargetTask

        session.playbackEngine.switchSource(to: .localFiles)

        #expect(armTask.isCancelled)
        #expect(loopbackTask.isCancelled)
        #expect(retargetTask.isCancelled)
        #expect(session.devices.dacRetargetTask == nil)
    }

    @Test func musicInsightFeedbackConcurrentLoadResetMutateIsConsistent() async throws {
        let saved = AppSettingsStore.defaults.data(forKey: MusicInsightFeedback.defaultsKey)
        MusicInsightFeedback.reset()
        defer {
            if let saved {
                AppSettingsStore.defaults.set(saved, forKey: MusicInsightFeedback.defaultsKey)
                _ = MusicInsightFeedback.load()
            } else {
                MusicInsightFeedback.reset()
            }
        }
        let query = try #require(MusicInsightQuery.request(
            artist: "Miles Davis",
            title: "So What",
            cardLine: "",
            album: "Kind of Blue"
        ))
        await withTaskGroup(of: Void.self) { group in
            for i in 0..<24 {
                group.addTask {
                    if i % 4 == 0 {
                        MusicInsightFeedback.reset()
                    } else if i % 4 == 1 {
                        _ = MusicInsightFeedback.load()
                    } else {
                        MusicInsightFeedback.markWrong(
                            query: query,
                            source: "s-\(i)",
                            itemID: "item-\(i)",
                            kind: .image
                        )
                    }
                }
            }
        }
        let post = MusicInsightFeedback.load()
        let raw = AppSettingsStore.defaults.data(forKey: MusicInsightFeedback.defaultsKey)
        if let raw {
            let decoded = QuantapJSON.decode(MusicInsightFeedback.Store.self, from: raw)
            #expect(decoded?.events.count == post.events.count)
        } else {
            #expect(post.events.isEmpty)
        }
    }

    @Test func staleStopHTTPControlURLDoesNotClobberSelectedRenderer() async throws {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }
        let location = try #require(URL(string: "http://127.0.0.1:1/desc.xml"))
        let activeControl = try #require(URL(string: "http://127.0.0.1:1/active"))
        let staleControl = try #require(URL(string: "http://127.0.0.1:1/stale"))
        let renderer = DLNARenderer(
            name: "Active Renderer",
            location: location,
            controlURL: activeControl,
            connectionManagerURL: nil,
            renderingControlURL: nil,
            kind: .remoteRenderer
        )
        session.lan.setOutputModeState(.remoteRenderer)
        session.lan.renderers = [renderer]
        session.lan.setSelectedRenderer(renderer)
        session.lan.setDLNAStatus(.playing)
        session.captureModel.status = "Playing"

        await session.output.stopHTTPControlURL(staleControl)

        #expect(session.lan.dlnaStatus == .playing)
        #expect(session.captureModel.status == "Playing")
    }

    @Test func convolutionIRFilesRemovedOnUndoEvictionAndDefaultsReload() throws {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }
        let idA = UUID()
        let idB = UUID()
        try DSPConvolutionStore.save(id: idA, sampleRate: 48_000, left: [1.0, 0.0], right: nil)
        try DSPConvolutionStore.save(id: idB, sampleRate: 48_000, left: [0.5, 0.5], right: nil)
        defer {
            DSPConvolutionStore.remove(id: idA)
            DSPConvolutionStore.remove(id: idB)
        }
        let irA = DSPToneConvolution(id: idA, name: "A", fileName: "a.wav", fileSampleRate: 48_000, channelCount: 1, tapCountAtFileRate: 2)
        let irB = DSPToneConvolution(id: idB, name: "B", fileName: "b.wav", fileSampleRate: 48_000, channelCount: 1, tapCountAtFileRate: 2)
        var curveA = DSPToneCurve.default
        curveA.convolution = irA
        var curveB = DSPToneCurve.default
        curveB.convolution = irB

        // Redo eviction via setToneOn releases idA when a new state is recorded after undo.
        session.dsp.dspTone = .default
        session.dsp.toneUndoStack = DSPToneUndoStack()
        _ = session.dsp.toneUndoStack.record(previous: .default, current: curveA)
        session.dsp.dspTone = curveA
        let undone = session.dsp.toneUndoStack.undo(current: curveA)
        #expect(undone == .default)
        session.dsp.dspTone = .default
        session.setToneOn(true)
        #expect(!FileManager.default.fileExists(atPath: DSPConvolutionStore.url(for: idA).path))
        #expect(FileManager.default.fileExists(atPath: DSPConvolutionStore.url(for: idB).path))

        // Defaults reload clears undo stack and removes idB when unreferenced by live/presets.
        session.dsp.toneUndoStack = DSPToneUndoStack()
        _ = session.dsp.toneUndoStack.record(previous: curveB, current: .default)
        session.dsp.dspTone = .default
        session.resetToneAndABForDefaultsReload()
        #expect(!FileManager.default.fileExists(atPath: DSPConvolutionStore.url(for: idB).path))
    }

    @Test func peripheryScriptAlwaysExitsZero() throws {
        let root = TestSourceLayout.repoRoot()
        let proc = Process()
        proc.executableURL = URL(fileURLWithPath: "/bin/bash")
        proc.arguments = ["scripts/periphery-report.sh"]
        proc.currentDirectoryURL = root
        var env = ProcessInfo.processInfo.environment
        env["PATH"] = "/usr/bin:/bin"
        env["PERIPHERY_REPORT"] = FileManager.default.temporaryDirectory
            .appendingPathComponent("quantap-periphery-test-\(UUID().uuidString).txt").path
        proc.environment = env
        proc.standardOutput = FileHandle.nullDevice
        proc.standardError = FileHandle.nullDevice
        try proc.run()
        proc.waitUntilExit()
        #expect(proc.terminationStatus == 0)
        if let path = env["PERIPHERY_REPORT"] {
            try? FileManager.default.removeItem(atPath: path)
        }
    }
}
