import Foundation
@testable import Quantap
import Testing

@Suite("Systemic Guardrails", .serialized)
@MainActor
struct SystemicGuardrailsTests {
    private final class PipeDataBox: @unchecked Sendable {
        var data = Data()
    }

    private func runPythonSelfTest(scriptRelativePath: String) -> (status: Int32, out: String, err: String) {
        let root = TestSourceLayout.repoRoot()
        let process = Process()
        process.executableURL = URL(fileURLWithPath: "/usr/bin/env")
        process.arguments = ["python3", scriptRelativePath, "--self-test"]
        process.currentDirectoryURL = root
        let outPipe = Pipe()
        let errPipe = Pipe()
        process.standardOutput = outPipe
        process.standardError = errPipe
        do {
            try process.run()
        } catch {
            return (-1, "", "\(error)")
        }
        let outRead = outPipe.fileHandleForReading
        let errRead = errPipe.fileHandleForReading
        let outBox = PipeDataBox()
        let errBox = PipeDataBox()
        let group = DispatchGroup()
        group.enter()
        DispatchQueue.global(qos: .userInitiated).async {
            outBox.data = outRead.readDataToEndOfFile()
            group.leave()
        }
        group.enter()
        DispatchQueue.global(qos: .userInitiated).async {
            errBox.data = errRead.readDataToEndOfFile()
            group.leave()
        }
        group.wait()
        process.waitUntilExit()
        return (
            process.terminationStatus,
            String(data: outBox.data, encoding: .utf8) ?? "",
            String(data: errBox.data, encoding: .utf8) ?? ""
        )
    }

    private func withRestoredToneDefaults(_ body: () -> Void) {
        let defaults = AppSettingsStore.defaults
        let priorCurve = defaults.data(forKey: StreamSession.dspToneCurveKey)
        let priorConfigs = defaults.data(forKey: StreamSession.dspToneUserConfigsKey)
        defer {
            if let priorCurve {
                defaults.set(priorCurve, forKey: StreamSession.dspToneCurveKey)
            } else {
                defaults.removeObject(forKey: StreamSession.dspToneCurveKey)
            }
            if let priorConfigs {
                defaults.set(priorConfigs, forKey: StreamSession.dspToneUserConfigsKey)
            } else {
                defaults.removeObject(forKey: StreamSession.dspToneUserConfigsKey)
            }
        }
        body()
    }

    @Test func reconcileCompareToneIsIdempotentAndDetectsIntentChanges() {
        withRestoredToneDefaults {
            let session = StreamSession(liveRuntimeWithoutHAL: true)
            defer {
                session.localLibrary.stop()
                session.http.stop()
                quantap_source_to_sink_test_clear_slots()
            }

            let presetID = UUID()
            let curveA = DSPToneCurve(on: true, trimDb: 0, bands: [
                DSPToneBand(enabled: true, kind: .peak, frequency: 1_000, gainDb: 2.0, q: 1.0),
            ])
            let curveB = DSPToneCurve(on: true, trimDb: -1.0, bands: [
                DSPToneBand(enabled: true, kind: .peak, frequency: 2_000, gainDb: 4.0, q: 1.4),
            ])
            session.dsp.setIsUpsamplingEnabled(true)
            session.dsp.dspTone = .default
            session.dsp.dspToneUserConfigs = [
                DSPToneUserConfig(id: presetID, name: "Compare", curve: curveA, sourceID: "opra-guardrail", sourceKind: "opra"),
            ]
            session.dspAB.abArmed = true
            session.dspAB.dspABPEQSlot = .preset
            session.dspAB.dspABPEQPresetID = presetID

            session.reconcileCompareTone()
            let gen1 = session.dspAB.abCompareToneGen
            #expect(session.dspAB.lastStagedCompareIntent?.curve == curveA)

            // Idempotent when intent is unchanged.
            session.reconcileCompareTone()
            #expect(session.dspAB.abCompareToneGen == gen1)

            // Preset curve edit bumps generation.
            session.dsp.dspToneUserConfigs[0].curve = curveB
            session.reconcileCompareTone()
            let gen2 = session.dspAB.abCompareToneGen
            #expect(gen2 == gen1 &+ 1)
            #expect(session.dspAB.lastStagedCompareIntent?.curve == curveB)

            // Forced stale restage bumps even when intent matches.
            session.reconcileCompareTone(rate: session.dsp.toneSampleRate, forceRestage: true)
            let gen3 = session.dspAB.abCompareToneGen
            #expect(gen3 == gen2 &+ 1)

            // Slot switch bumps generation.
            session.setDSPABBankSlot(.peq, .live)
            let gen4 = session.dspAB.abCompareToneGen
            #expect(gen4 == gen3 &+ 1)
            session.setDSPABBankSlot(.peq, .preset)
            let gen5 = session.dspAB.abCompareToneGen
            #expect(gen5 == gen4 &+ 1)

            // OPRA apply and restore each reconcile and bump generation.
            var selectedBand = 0
            let snapshot = OPRASheetSnapshot.capture(session: session, selectedBand: selectedBand)
            let opraUpdate = DSPToneUserConfig(
                id: UUID(),
                name: "Compare OPRA",
                curve: DSPToneCurve.shippedSmallRoom(),
                author: "Tester",
                sourceID: "opra-guardrail",
                sourceKind: "opra"
            )
            session.applyOPRAToneConfig(opraUpdate)
            let gen6 = session.dspAB.abCompareToneGen
            #expect(gen6 == gen5 &+ 1)

            snapshot.restore(session: session, selectedBand: &selectedBand)
            let gen7 = session.dspAB.abCompareToneGen
            #expect(gen7 == gen6 &+ 1)

            // Save overwrite of active compare preset bumps generation.
            session.dsp.dspTone = curveA
            #expect(session.saveDSPToneUserConfig(named: "OverwriteB"))
            if let savedID = session.dsp.dspToneUserConfigs.first(where: { $0.name == "OverwriteB" })?.id {
                session.dspAB.dspABPEQSlot = .preset
                session.dspAB.dspABPEQPresetID = savedID
                session.reconcileCompareTone()
                let genBeforeSave = session.dspAB.abCompareToneGen
                session.dsp.dspTone = curveB
                #expect(session.saveDSPToneUserConfig(named: "overwriteb"))
                #expect(session.dspAB.abCompareToneGen == genBeforeSave &+ 1)
            } else {
                Issue.record("Expected saved preset OverwriteB")
            }
        }
    }

    @Test func runDetachedCancellablePropagatesCancellationForBothVariants() async {
        let nonThrowingCancelled = await withTaskGroup(of: Bool.self) { group in
            group.addTask {
                await runDetachedCancellable(priority: .utility) {
                    while !Task.isCancelled {
                        Thread.sleep(forTimeInterval: 0.005)
                    }
                    return Task.isCancelled
                }
            }
            try? await Task.sleep(for: .milliseconds(25))
            group.cancelAll()
            return await group.next() ?? false
        }
        #expect(nonThrowingCancelled)

        let throwingCancelled = await withTaskGroup(of: Bool.self) { group in
            group.addTask {
                do {
                    return try await runDetachedCancellableThrowing(priority: .utility) {
                        while !Task.isCancelled {
                            Thread.sleep(forTimeInterval: 0.005)
                        }
                        try Task.checkCancellation()
                        return false
                    }
                } catch is CancellationError {
                    return true
                } catch {
                    return false
                }
            }
            try? await Task.sleep(for: .milliseconds(25))
            group.cancelAll()
            return await group.next() ?? false
        }
        #expect(throwingCancelled)
    }

    @Test func sessionAsyncEpochDetectsSourceRendererAndDeviceBumpsIndependently() {
        let session = StreamSession(preview: .streaming)
        let baseline = session.captureAsyncEpoch()
        #expect(session.matchesAsyncEpoch(baseline))

        session.bumpSourceEpoch()
        #expect(!session.matchesAsyncEpoch(baseline))
        let afterSource = session.captureAsyncEpoch()
        #expect(afterSource.sourceEpoch == baseline.sourceEpoch &+ 1)
        #expect(afterSource.rendererEpoch == baseline.rendererEpoch)
        #expect(afterSource.deviceEpoch == baseline.deviceEpoch)
        #expect(session.matchesAsyncEpoch(afterSource))

        session.bumpRendererEpoch()
        #expect(!session.matchesAsyncEpoch(afterSource))
        let afterRenderer = session.captureAsyncEpoch()
        #expect(afterRenderer.sourceEpoch == afterSource.sourceEpoch)
        #expect(afterRenderer.rendererEpoch == afterSource.rendererEpoch &+ 1)
        #expect(afterRenderer.deviceEpoch == afterSource.deviceEpoch)
        #expect(session.matchesAsyncEpoch(afterRenderer))

        let priorDeviceID = session.devices.selectedMonitorID
        session.devices.setSelectedMonitorID(priorDeviceID == 101 ? 102 : 101)
        #expect(!session.matchesAsyncEpoch(afterRenderer))
        let afterDevice = session.captureAsyncEpoch()
        #expect(afterDevice.sourceEpoch == afterRenderer.sourceEpoch)
        #expect(afterDevice.rendererEpoch == afterRenderer.rendererEpoch)
        #expect(afterDevice.deviceEpoch == afterRenderer.deviceEpoch &+ 1)
        #expect(session.matchesAsyncEpoch(afterDevice))

        // Assigning the same device ID must not bump deviceEpoch.
        session.devices.setSelectedMonitorID(session.devices.selectedMonitorID)
        #expect(session.matchesAsyncEpoch(afterDevice))
    }

    @Test(arguments: [
        "scripts/check-signed-cap-casts.py",
        "scripts/check-detached-task-hygiene.py",
        "scripts/check-native-pointer-identity.py",
    ])
    func guardScriptSelfTestPasses(_ script: String) {
        let result = runPythonSelfTest(scriptRelativePath: script)
        #expect(result.status == 0, "\(script) failed: \(result.out)\n\(result.err)")
    }
}
