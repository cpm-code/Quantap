import Foundation
@testable import Quantap
import Synchronization
import Testing

@Suite("Session Ownership & Transition Coordinator", .serialized)
@MainActor
struct SessionOwnershipAndTransitionCoordinatorTests {
    @Test func domainMutatorsBumpEpochsOnRealTransitionsAndStayIdempotentOnNoOp() throws {
        let session = StreamSession(preview: .idle)
        let remote = try DLNARenderer(
            name: "Living Room",
            location: #require(URL(string: "http://192.168.1.50:49152/desc.xml")),
            controlURL: URL(string: "http://192.168.1.50:49152/AVT"),
            connectionManagerURL: URL(string: "http://192.168.1.50:49152/CM"),
            udn: "uuid:living-room"
        )

        let r0 = session.rendererEpoch
        session.lan.setOutputModeState(session.lan.outputMode)
        #expect(session.rendererEpoch == r0)
        session.lan.setOutputModeState(.remoteRenderer)
        #expect(session.rendererEpoch == r0 &+ 1)

        let r1 = session.rendererEpoch
        session.lan.setSelectedRenderer(remote)
        #expect(session.rendererEpoch == r1 &+ 1)
        session.lan.setSelectedRenderer(remote)
        #expect(session.rendererEpoch == r1 &+ 1)

        // mergeRenderers clearing a vanished remote renderer must bump rendererEpoch.
        let r2 = session.rendererEpoch
        session.lan.mergeRenderers([], localDevice: nil)
        #expect(session.lan.selectedRenderer == nil)
        #expect(session.rendererEpoch == r2 &+ 1)

        // Defaults reset toggling lanMonitorEnabled back to true must bump rendererEpoch.
        session.lan.setLANMonitorEnabledState(false)
        let r3 = session.rendererEpoch
        session.reloadListeningDefaultsFromStore()
        #expect(session.lan.lanMonitorEnabled)
        #expect(session.rendererEpoch == r3 &+ 1)

        let r4 = session.rendererEpoch
        session.reloadListeningDefaultsFromStore()
        #expect(session.rendererEpoch == r4)

        let d0 = session.deviceEpoch
        let nextDevice = session.devices.selectedMonitorID == 42 ? UInt32(43) : UInt32(42)
        session.devices.setSelectedMonitorID(session.devices.selectedMonitorID)
        #expect(session.deviceEpoch == d0)
        session.devices.setSelectedMonitorID(nextDevice)
        #expect(session.deviceEpoch == d0 &+ 1)

        let s0 = session.sourceEpoch
        session.applyInputSourceMode(session.inputSource)
        #expect(session.sourceEpoch == s0)
        session.applyInputSourceMode(.localFiles)
        #expect(session.sourceEpoch == s0 &+ 1)
        session.applyInputSourceMode(.localFiles)
        #expect(session.sourceEpoch == s0 &+ 1)
    }

    @Test func compareToneMutatorTracksIntentAndResetClearsState() {
        let session = StreamSession(preview: .idle)
        let presetID = UUID()
        let intent = CompareToneIntent(
            armed: true,
            slot: .preset,
            presetID: presetID,
            curve: .default,
            sampleRate: StreamFormat.dvdRate,
            replayGainDb: nil
        )
        #expect(session.dspAB.abCompareToneGen == 0)
        #expect(session.dspAB.lastStagedCompareIntent == nil)

        session.dspAB.applyReconciledCompareTone(intent: intent, bumpGen: false)
        #expect(session.dspAB.lastStagedCompareIntent == intent)
        #expect(session.dspAB.abCompareToneGen == 0)

        session.dspAB.applyReconciledCompareTone(intent: intent, bumpGen: true)
        #expect(session.dspAB.abCompareToneGen == 1)

        session.dspAB.resetABState()
        #expect(session.dspAB.abCompareToneGen == 0)
        #expect(session.dspAB.lastStagedCompareIntent == nil)
    }

    @Test func transitionCoordinatorCancelAndReplaceAndLaneIsolation() async {
        let session = StreamSession(preview: .idle)
        let coordinator = session.transitions
        let committed = Mutex<[String]>([])
        let gate = AsyncStream<Void>.makeStream()

        let first = coordinator.run(on: .outputPipeline, session: session) { _, token in
            var iterator = gate.stream.makeAsyncIterator()
            _ = await iterator.next()
            guard coordinator.isCurrent(lane: .outputPipeline, token: token) else { return }
            committed.withLock { $0.append("first") }
        }
        let firstToken = coordinator.currentToken(for: .outputPipeline)

        let second = coordinator.run(on: .outputPipeline, session: session) { _, token in
            guard coordinator.isCurrent(lane: .outputPipeline, token: token) else { return }
            committed.withLock { $0.append("second") }
        }
        let secondToken = coordinator.currentToken(for: .outputPipeline)

        #expect(first.isCancelled)
        #expect(secondToken == firstToken &+ 1)
        #expect(!coordinator.isCurrent(lane: .outputPipeline, token: firstToken))

        // An independent lane must not cancel outputPipeline or be cancelled by it.
        let remoteTask = coordinator.run(on: .remoteTransport, session: session) { _, token in
            guard coordinator.isCurrent(lane: .remoteTransport, token: token) else { return }
            committed.withLock { $0.append("remote") }
        }
        #expect(!second.isCancelled)
        #expect(!remoteTask.isCancelled)

        gate.continuation.yield()
        gate.continuation.finish()
        await first.value
        await second.value
        await remoteTask.value

        let results = committed.withLock { $0 }
        #expect(results.contains("second"))
        #expect(results.contains("remote"))
        #expect(!results.contains("first"))

        let cancelledTask = coordinator.run(on: .dacReopen, session: session) { _, _ in
            try? await Task.sleep(for: .seconds(5))
        }
        coordinator.cancel(lane: .dacReopen)
        #expect(cancelledTask.isCancelled)
        await cancelledTask.value
    }

    @Test func engineIntentVersioningAndCoalescingAndPreviewSnapshot() {
        let session = StreamSession(preview: .streaming)
        let initialIntent = session.currentEngineIntent()
        #expect(initialIntent.intentVersion == 0)

        let firstPost = session.noteEngineIntentPosted(coalesceIfUnchanged: true)
        #expect(firstPost.posted)
        #expect(firstPost.version == 1)

        let duplicatePost = session.noteEngineIntentPosted(coalesceIfUnchanged: true)
        #expect(!duplicatePost.posted)
        #expect(duplicatePost.version == 1)

        let forcedPost = session.noteEngineIntentPosted(coalesceIfUnchanged: false)
        #expect(forcedPost.posted)
        #expect(forcedPost.version == 2)

        session.applyInputSourceMode(.localFiles)
        let nextIntent = session.currentEngineIntent()
        #expect(!nextIntent.matchesDesiredState(of: initialIntent))

        let changedPost = session.noteEngineIntentPosted(coalesceIfUnchanged: true)
        #expect(changedPost.posted)
        #expect(changedPost.version == 3)

        let snapshot = session.readEngineSnapshot()
        #expect(snapshot.appliedIntentVersion == 3)
        #expect(snapshot.enginePlaying == session.isStreaming)
        #expect(snapshot.activeOutputDevice == session.devices.selectedMonitorID)
        #expect(snapshot.activeUpstreamSource == Int32(quantapUpstreamSourceFile.rawValue))
    }

    @Test func ownershipGateScriptSelfTestPasses() throws {
        let script = URL(fileURLWithPath: #filePath)
            .deletingLastPathComponent()
            .deletingLastPathComponent()
            .deletingLastPathComponent()
            .deletingLastPathComponent()
            .appendingPathComponent("scripts/check-session-ownership.py")
        try #require(FileManager.default.isExecutableFile(atPath: script.path))
        let process = Process()
        process.executableURL = URL(fileURLWithPath: "/usr/bin/env")
        process.arguments = ["python3", script.path, "--self-test"]
        let pipe = Pipe()
        process.standardOutput = pipe
        process.standardError = pipe
        try process.run()
        process.waitUntilExit()
        #expect(process.terminationStatus == 0)
    }
}
