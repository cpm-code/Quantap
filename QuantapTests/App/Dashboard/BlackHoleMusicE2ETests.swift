import CoreAudio
@testable import Quantap
import Testing

///
/// slice-2 status keys (`ownsLockRate`, `lockedHz`).
///
///
struct BlackHoleMusicE2ETests {
    private static var liveMusicE2E: Bool {
        ProcessInfo.processInfo.environment["QUANTAP_LIVE_MUSIC_E2E"] == "1"
    }

    /// XCTest skipped the round trip when the off-main Automation probe was not granted. Swift Testing has
    /// no in-body skip, so the same gate runs as a trait before the body; the body still probes for access.
    private static var liveMusicAutomationGranted: Bool {
        guard liveMusicE2E else { return false }
        let access = MusicAutomationProbe.queue.sync {
            MusicAutomationProbe.musicAutomationAccess(askUserIfNeeded: true)
        }
        return access == .granted
    }

    @MainActor
    @Test func e2EStatusPayloadMatchesTheSessionAndSyncWritesWhenArmed() throws {
        let session = StreamSession(preview: .idle)
        defer {
            StreamSession.e2eStatusPathOverride = nil
            session.http.stop()
            session.isStreaming = false
        }
        let sentinel = FileManager.default.temporaryDirectory
            .appendingPathComponent("quantap-e2e-unarmed-\(UUID().uuidString).json")
        StreamSession.e2eStatusPathOverride = nil
        session.writeE2EStatusIfArmed()
        #expect(!(FileManager.default.fileExists(atPath: sentinel.path)))

        session.isStreaming = true
        session.gridLockedHz = 96_000
        session.dsp.isUpsamplingEnabled = false
        for phase in GridSessionPhase.allCases {
            session.gridHuntState = phase
            let payload = session.e2eStatusPayload()
            #expect(payload["gridPhase"] as? String == String(describing: phase), "\(phase)")
            #expect(payload["ownsLockRate"] as? Bool == GridSession.ownsLockRate(phase), "\(phase)")
            #expect(payload["lockedHz"] as? Double == 96_000, "\(phase)")
            #expect(payload["dspOn"] as? Bool == false, "\(phase)")
            #expect(payload["streaming"] as? Bool == true, "\(phase)")
            #expect(payload["pathHopIds"] as? [String] == session.signalPathSnapshot.hopsList.map(\.hopID.rawValue), "\(phase)")
            #expect(payload["tapOverloads"] as? Int == 0, "\(phase)")
            #expect(payload["dacOverloads"] as? Int == 0, "\(phase)")
            #expect(payload["renderUnderruns"] as? Int == 0, "\(phase)")
            #expect(payload["abnormalStops"] as? Int == 0, "\(phase)")
            #expect(payload["tapDrops"] as? Int == 0, "\(phase)")
        }

        let url = FileManager.default.temporaryDirectory
            .appendingPathComponent("quantap-e2e-\(UUID().uuidString).json")
        defer { try? FileManager.default.removeItem(at: url) }
        StreamSession.e2eStatusPathOverride = "  \(url.path)  "
        session.gridHuntState = .playing
        session.syncCaptureUI()
        let written = try Self.waitForStatusJSON(at: url, phase: "playing")
        #expect(written["ownsLockRate"] as? Bool == true)
        #expect(written["lockedHz"] as? Double == 96_000)
        #expect(written["dspOn"] as? Bool == false)
        #expect(written["gridPhase"] as? String == "playing")
        #expect(written["pathHopIds"] as? [String] != nil)
        #expect(written["dacOverloads"] as? Int == 0)

        session.telemetry.halHealth.outputOverloads = 1
        session.writeE2EStatusIfArmed()
        let overloaded = try Self.waitForStatusJSON(at: url, key: "dacOverloads", intValue: 1)
        #expect(overloaded["dacOverloads"] as? Int == 1)

        session.gridHuntState = .hunting
        session.syncCaptureUI()
        let hunting = try Self.waitForStatusJSON(at: url, phase: "hunting")
        #expect(hunting["ownsLockRate"] as? Bool == false)
        #expect(hunting["gridPhase"] as? String == "hunting")
    }

    private static func waitForStatusJSON(at url: URL, key: String, intValue: Int) throws -> [String: Any] {
        let deadline = Date().addingTimeInterval(2)
        while Date() < deadline {
            if let data = try? Data(contentsOf: url),
               let object = try? JSONSerialization.jsonObject(with: data) as? [String: Any],
               object[key] as? Int == intValue {
                return object
            }
            Thread.sleep(forTimeInterval: 0.02)
        }
        Issue.record("Timed out waiting for \(key)=\(intValue) in \(url.path)")
        return [:]
    }

    private static func waitForStatusJSON(at url: URL, phase: String) throws -> [String: Any] {
        let deadline = Date().addingTimeInterval(2)
        while Date() < deadline {
            if let data = try? Data(contentsOf: url),
               let object = try? JSONSerialization.jsonObject(with: data) as? [String: Any],
               object["gridPhase"] as? String == phase {
                return object
            }
            Thread.sleep(forTimeInterval: 0.02)
        }
        Issue.record("status JSON did not reach phase \(phase)")
        return [:]
    }

    @Test func pauseUnpauseWhileLockedDoesNotRehunt() {
        let pause = GridSession.step(.playing, .pause)
        #expect(pause.phase == .playing)
        #expect(pause.playingMode == .pauseHold)
        #expect(!(pause.effects.contains(.rehunt)))

        let ignore = GridSession.step(.playing, .rehuntArmed, mode: .pauseHold)
        #expect(ignore.phase == .playing)
        #expect(!(ignore.effects.contains(.rehunt)), "pauseHold ignores rehunt arm")

        let unpause = GridSession.step(.playing, .unpause, mode: .pauseHold)
        #expect(unpause.phase == .playing)
        #expect(unpause.playingMode == .proven)
        #expect(!(unpause.effects.contains(.rehunt)))
    }

    @Test func preferredLoopbackIsBlackHoleClass() {
        let rates = [StreamFormat.cdRate, 96_000.0, 192_000.0]
        let bh2 = HALAudioDevice(
            previewID: 101,
            name: "BlackHole 2ch",
            uid: "BlackHole2ch_UID",
            inputChannels: 2,
            outputChannels: 2,
            availableRates: rates
        )
        let bh16 = HALAudioDevice(
            previewID: 102,
            name: "BlackHole 16ch",
            uid: "BlackHole16ch_UID",
            inputChannels: 16,
            outputChannels: 16,
            availableRates: rates
        )
        let zoom = HALAudioDevice(
            previewID: 103,
            name: "ZoomAudioDevice",
            uid: "ZoomAudioDevice",
            inputChannels: 2,
            outputChannels: 2,
            availableRates: rates
        )
        #expect(bh2.isLoopbackDriver)
        #expect(bh2.isPreferredLoopback)
        #expect(bh16.isLoopbackDriver)
        #expect(!(bh16.isPreferredLoopback), "16ch is loopback driver but not preferred Mix dump")
        #expect(!(zoom.isLoopbackDriver))
        #expect(zoom.isExcludedLoopback)

        // Prefer 2ch BlackHole over 16ch even when 16ch is listed first.
        let picked = HALAudioDevice.pickLoopback(from: [bh16, zoom, bh2])
        #expect(picked?.uid == bh2.uid)
        #expect(HALAudioDevice.pickLoopback(from: [bh16])?.uid == bh16.uid, "sole BlackHole driver still wins when no 2ch")
        #expect(HALAudioDevice.pickLoopback(from: [zoom].filter(\.isLoopbackDriver)) == nil, "Zoom must not be a loopback driver")
        #expect(HALAudioDevice.pickLoopback(from: [bh2, bh16], rate: 192_000)?.uid == bh2.uid)
        _ = HALAudioDevice.preferredLoopback()
        _ = HALAudioDevice.loopbacks()
    }

    @Test(.enabled(if: liveMusicE2E, "set QUANTAP_LIVE_MUSIC_E2E=1 for live BlackHole / Music"))
    func liveBlackHolePresent() {
        let loop = HALAudioDevice.preferredLoopback()
        let found = HALAudioDevice.loopbacks().contains {
            $0.isPreferredLoopback || $0.name.localizedCaseInsensitiveContains("BlackHole")
        }
        #expect(loop != nil || found, "install BlackHole 2ch and set as Sound Output")
        if let loop {
            #expect(loop.isLoopbackDriver, "preferred loopback should be BlackHole-class (\(loop.name))")
        }
    }

    @Test(.enabled(if: liveMusicAutomationGranted, "needs QUANTAP_LIVE_MUSIC_E2E=1 and Automation Quantap → Music granted"))
    func liveMusicPlayPauseRoundTrip() {
        // Off-main Automation probe (Apple: never on main for consent).
        let access = MusicAutomationProbe.queue.sync {
            MusicAutomationProbe.musicAutomationAccess(askUserIfNeeded: true)
        }
        let before = MusicAutomationProbe.probe(automation: access)
        #expect(before.available)

        let pauseOK = MusicAutomationProbe.run("""
        tell application "Music"
          try
            if player state is playing then pause
            return "ok"
          on error
            return "fail"
          end try
        end tell
        """) == "ok"
        #expect(pauseOK, "Music pause")

        // Brief settle — playerInfo / AppleScript state.
        Thread.sleep(forTimeInterval: 0.5)
        let paused = MusicAutomationProbe.probe(automation: access)
        #expect(!(paused.isPlaying), "expected paused")

        let playOK = MusicAutomationProbe.run("""
        tell application "Music"
          try
            if player state is not playing then play
            return "ok"
          on error
            return "fail"
          end try
        end tell
        """) == "ok"
        #expect(playOK, "Music play")
        Thread.sleep(forTimeInterval: 0.5)
        let playing = MusicAutomationProbe.probe(automation: access)
        #expect(playing.isPlaying, "expected playing after unpause")
    }
}
