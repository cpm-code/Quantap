import AppKit
import Foundation
import Observation
@testable import Quantap
import QuantapCore
import Synchronization
import Testing

@Suite("Setup OPRA, Shell Focus & Version Scripts", .serialized)
@MainActor
struct SetupOPRAShellAndVersionScriptTests {
    private final class PipeDataBox: @unchecked Sendable {
        var data = Data()
    }

    private func runShell(_ command: String, cwd: URL) -> (status: Int32, out: String, err: String) {
        let process = Process()
        process.executableURL = URL(fileURLWithPath: "/bin/bash")
        process.arguments = ["-c", command]
        process.currentDirectoryURL = cwd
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
        let out = String(data: outBox.data, encoding: .utf8) ?? ""
        let err = String(data: errBox.data, encoding: .utf8) ?? ""
        return (process.terminationStatus, out, err)
    }

    @Test func opraCancelRestoresConfigsGhostUndoAndSelectedBand() {
        let defaults = AppSettingsStore.defaults
        let priorCurve = defaults.data(forKey: StreamSession.dspToneCurveKey)
        let priorData = defaults.data(forKey: StreamSession.dspToneUserConfigsKey)
        defer {
            if let priorCurve {
                defaults.set(priorCurve, forKey: StreamSession.dspToneCurveKey)
            } else {
                defaults.removeObject(forKey: StreamSession.dspToneCurveKey)
            }
            if let priorData {
                defaults.set(priorData, forKey: StreamSession.dspToneUserConfigsKey)
            } else {
                defaults.removeObject(forKey: StreamSession.dspToneUserConfigsKey)
            }
        }

        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }
        let originalCurve = DSPToneCurve.shippedTilt()
        let priorGhost = DSPToneCurve.shippedHeadphones()
        let existingConfig = DSPToneUserConfig(
            id: UUID(),
            name: "Existing",
            curve: originalCurve,
            author: "Tester",
            sourceID: "existing-opra-id",
            sourceKind: "opra"
        )
        session.dsp.dspTone = originalCurve
        session.dsp.dspToneUserConfigs = [existingConfig]
        session.dsp.lastOPRAGhostCurve = priorGhost
        session.dsp.toneUndoStack = DSPToneUndoStack()
        session.dsp.toneUndoStack.record(previous: .default, current: originalCurve)
        let priorUndoStack = session.dsp.toneUndoStack
        var selectedBand = 3

        session.dsp.setIsUpsamplingEnabled(true)
        session.dspAB.abArmed = true
        session.dspAB.dspABPEQSlot = .preset
        session.dspAB.dspABPEQPresetID = existingConfig.id
        let priorABGen = session.dspAB.abCompareToneGen

        let snapshot = OPRASheetSnapshot.capture(session: session, selectedBand: selectedBand)

        let opraConfig = DSPToneUserConfig(
            id: UUID(),
            name: "Applied OPRA",
            curve: DSPToneCurve.shippedSmallRoom(),
            author: "Oratory",
            sourceID: "existing-opra-id",
            sourceKind: "opra"
        )
        session.applyOPRAToneConfig(opraConfig)
        selectedBand = 0

        #expect(session.dsp.dspToneUserConfigs != snapshot.userConfigs)
        #expect(session.dsp.lastOPRAGhostCurve != priorGhost)
        #expect(session.dsp.toneUndoStack != priorUndoStack)
        #expect(session.dspAB.abCompareToneGen == priorABGen &+ 1)
        #expect(selectedBand == 0)

        snapshot.restore(session: session, selectedBand: &selectedBand)

        #expect(session.dsp.dspToneUserConfigs == [existingConfig])
        #expect(session.dsp.lastOPRAGhostCurve == priorGhost)
        #expect(session.dsp.toneUndoStack == priorUndoStack)
        #expect(session.dspAB.abCompareToneGen == priorABGen &+ 2)
        #expect(selectedBand == 3)
        #expect(session.dsp.toneSoloBandIndex == nil)
        let persisted = DSPToneUserConfig.decodeList(from: defaults.data(forKey: StreamSession.dspToneUserConfigsKey))
        #expect(persisted == [existingConfig])
    }

    @Test func appSettingsDefaultsIsIsolatedFromLiveStandardDefaultsUnderXCTest() {
        let key = "quantap.xctest.isolation.sentinel"
        defer { AppSettingsStore.defaults.removeObject(forKey: key) }
        #expect(AppSettingsStore.defaults !== UserDefaults.standard)
        AppSettingsStore.defaults.set("isolated", forKey: key)
        #expect(AppSettingsStore.defaults.string(forKey: key) == "isolated")
        #expect(UserDefaults.standard.object(forKey: key) == nil)
    }

    @Test func textEntryFocusPublishesAppKitTextEditingOnNotifications() {
        let focus = TextEntryFocus()
        focus.install()
        defer { focus.uninstall() }

        let window = NSWindow(
            contentRect: NSRect(x: 0, y: 0, width: 240, height: 120),
            styleMask: [.titled, .closable],
            backing: .buffered,
            defer: false
        )
        let textView = NSTextView(frame: NSRect(x: 0, y: 0, width: 200, height: 40))
        window.contentView?.addSubview(textView)

        let beginObserved = Mutex(false)
        withObservationTracking {
            _ = focus.appKitTextEditing
        } onChange: {
            beginObserved.withLock { $0 = true }
        }
        NotificationCenter.default.post(name: NSText.didBeginEditingNotification, object: textView)
        RunLoop.main.run(until: Date(timeIntervalSinceNow: 0.05))
        #expect(beginObserved.withLock { $0 })
        #expect(focus.appKitTextEditing)
        #expect(focus.isTyping)

        let endObserved = Mutex(false)
        withObservationTracking {
            _ = focus.appKitTextEditing
        } onChange: {
            endObserved.withLock { $0 = true }
        }
        NotificationCenter.default.post(name: NSText.didEndEditingNotification, object: textView)
        RunLoop.main.run(until: Date(timeIntervalSinceNow: 0.05))
        #expect(endObserved.withLock { $0 })
        #expect(!focus.appKitTextEditing)
    }

    @Test func showTestOutputFallbackAndPanicMuteWithoutDiagnosticHold() throws {
        let session = StreamSession(preview: .streaming)
        session.lan.setOutputModeState(.localRenderer)
        AppSettingsStore.enforceTestOutputVisibility(showTestOutput: true, session: session)
        #expect(session.lan.outputMode == .localRenderer)

        AppSettingsStore.enforceTestOutputVisibility(showTestOutput: false, session: session)
        #expect(session.lan.outputMode == .localDAC)

        let suite = "com.quantap.tests.settings.\(UUID().uuidString)"
        let defaults = try #require(UserDefaults(suiteName: suite))
        defer { defaults.removePersistentDomain(forName: suite) }
        let store = AppSettingsStore(defaults: defaults)
        var disabledCount = 0
        store.onShowTestOutputDisabled = { disabledCount += 1 }
        store.showTestOutput = true
        #expect(disabledCount == 0)
        store.resetUIState()
        #expect(disabledCount == 1)

        #expect(BitExactChrome.panicMuteEnabled(showsVolume: true))
        #expect(!BitExactChrome.panicMuteEnabled(showsVolume: false))
    }

    @Test func dashboardPanelOrderDelegationMatchesQuantapCore() {
        let known = DashboardPanelOrder.defaultOrder.map(\.rawValue)
        let stored = ["diagnostics", "bogus", "tone", "diagnostics", "outputs"]
        #expect(
            DashboardPanelOrder.resolve(stored).map(\.rawValue)
                == QuantapCorePanelOrder.resolve(stored, known: known)
        )

        let base = DashboardPanelOrder.defaultOrder
        #expect(
            DashboardPanelOrder.moved(base, from: 0, to: 2).map(\.rawValue)
                == QuantapCorePanelOrder.moved(known, from: 0, to: 2, known: known)
        )
        #expect(
            DashboardPanelOrder.dropped(base, sourceRaw: DashboardPanelID.diagnostics.rawValue, onto: .outputs).map(\.rawValue)
                == QuantapCorePanelOrder.dropped(known, sourceRaw: DashboardPanelID.diagnostics.rawValue, onto: DashboardPanelID.outputs.rawValue, known: known)
        )
    }

    @Test func runningBundlePathForMissingPIDReturnsEmptyExitZero() {
        let root = TestSourceLayout.repoRoot()
        let result = runShell(
            "set -euo pipefail; source scripts/quantap-running-bundle.sh; quantap_bundle_path_for_pid 99999999",
            cwd: root
        )
        #expect(result.status == 0, "\(result.err)")
        #expect(result.out.isEmpty)
    }

    @Test func readVersionXcconfigValidatesAndParsesCurrentVersion() throws {
        let root = TestSourceLayout.repoRoot()
        let ok = runShell(
            "set -euo pipefail; source scripts/lib/release-version.sh; read_version_xcconfig Quantap/Version.xcconfig",
            cwd: root
        )
        #expect(ok.status == 0, "\(ok.err)")
        let fields = ok.out.trimmingCharacters(in: .whitespacesAndNewlines).split(separator: " ")
        #expect(fields.count == 5)

        let tempDir = FileManager.default.temporaryDirectory.appendingPathComponent("quantap-ver-\(UUID().uuidString)")
        try FileManager.default.createDirectory(at: tempDir, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: tempDir) }

        let leadingZero = tempDir.appendingPathComponent("leading.xcconfig")
        try """
        QUANTAP_MAJOR = 01
        QUANTAP_MINOR = 0
        QUANTAP_REVISION = 1
        QUANTAP_MATURITY = alpha
        """.write(to: leadingZero, atomically: true, encoding: .utf8)
        let badZero = runShell(
            "set -euo pipefail; source scripts/lib/release-version.sh; read_version_xcconfig '\(leadingZero.path)'",
            cwd: root
        )
        #expect(badZero.status != 0)
        #expect(badZero.err.contains("leading zero"), "\(badZero.err)")

        let overflow = tempDir.appendingPathComponent("overflow.xcconfig")
        try """
        QUANTAP_MAJOR = 1000000000
        QUANTAP_MINOR = 0
        QUANTAP_REVISION = 1
        QUANTAP_MATURITY = alpha
        """.write(to: overflow, atomically: true, encoding: .utf8)
        let badMax = runShell(
            "set -euo pipefail; source scripts/lib/release-version.sh; read_version_xcconfig '\(overflow.path)'",
            cwd: root
        )
        #expect(badMax.status != 0)
        #expect(badMax.err.contains("out of range"), "\(badMax.err)")

        let large = runShell("head -c 131072 /dev/zero | tr '\\0' 'x'", cwd: root)
        #expect(large.status == 0)
        #expect(large.out.count == 131_072)
    }
}
