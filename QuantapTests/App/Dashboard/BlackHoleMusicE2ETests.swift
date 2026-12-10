import CoreAudio
@testable import Quantap
import XCTest

///
/// slice-2 status keys (`ownsLockRate`, `lockedHz`).
///
///
final class BlackHoleMusicE2ETests: XCTestCase {
    private var liveMusicE2E: Bool {
        ProcessInfo.processInfo.environment["QUANTAP_LIVE_MUSIC_E2E"] == "1"
    }

    @MainActor
    func testE2EStatusPayloadMatchesTheSessionAndSyncWritesWhenArmed() throws {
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
        XCTAssertFalse(FileManager.default.fileExists(atPath: sentinel.path))

        session.isStreaming = true
        session.gridLockedHz = 96_000
        session.dsp.isUpsamplingEnabled = false
        for phase in GridSessionPhase.allCases {
            session.gridHuntState = phase
            let payload = session.e2eStatusPayload()
            XCTAssertEqual(payload["gridPhase"] as? String, String(describing: phase), "\(phase)")
            XCTAssertEqual(payload["ownsLockRate"] as? Bool, GridSession.ownsLockRate(phase), "\(phase)")
            XCTAssertEqual(payload["lockedHz"] as? Double, 96_000, "\(phase)")
            XCTAssertEqual(payload["dspOn"] as? Bool, false, "\(phase)")
            XCTAssertEqual(payload["streaming"] as? Bool, true, "\(phase)")
            XCTAssertEqual(payload["pathHopIds"] as? [String], session.signalPathSnapshot.hopsList.map(\.hopID.rawValue), "\(phase)")
        }

        let url = FileManager.default.temporaryDirectory
            .appendingPathComponent("quantap-e2e-\(UUID().uuidString).json")
        defer { try? FileManager.default.removeItem(at: url) }
        StreamSession.e2eStatusPathOverride = "  \(url.path)  "
        session.gridHuntState = .playing
        session.syncCaptureUI()
        let written = try Self.waitForStatusJSON(at: url, phase: "playing")
        XCTAssertEqual(written["ownsLockRate"] as? Bool, true)
        XCTAssertEqual(written["lockedHz"] as? Double, 96_000)
        XCTAssertEqual(written["dspOn"] as? Bool, false)
        XCTAssertEqual(written["gridPhase"] as? String, "playing")
        XCTAssertNotNil(written["pathHopIds"] as? [String])

        session.gridHuntState = .hunting
        session.syncCaptureUI()
        let hunting = try Self.waitForStatusJSON(at: url, phase: "hunting")
        XCTAssertEqual(hunting["ownsLockRate"] as? Bool, false)
        XCTAssertEqual(hunting["gridPhase"] as? String, "hunting")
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
        XCTFail("status JSON did not reach phase \(phase)")
        return [:]
    }

    func testPauseUnpauseWhileLockedDoesNotRehunt() {
        let pause = GridSession.step(.playing, .pause)
        XCTAssertEqual(pause.phase, .playing)
        XCTAssertEqual(pause.playingMode, .pauseHold)
        XCTAssertFalse(pause.effects.contains(.rehunt))

        let ignore = GridSession.step(.playing, .rehuntArmed, mode: .pauseHold)
        XCTAssertEqual(ignore.phase, .playing)
        XCTAssertFalse(ignore.effects.contains(.rehunt), "pauseHold ignores rehunt arm")

        let unpause = GridSession.step(.playing, .unpause, mode: .pauseHold)
        XCTAssertEqual(unpause.phase, .playing)
        XCTAssertEqual(unpause.playingMode, .proven)
        XCTAssertFalse(unpause.effects.contains(.rehunt))
    }

    func testPreferredLoopbackIsBlackHoleClass() {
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
        XCTAssertTrue(bh2.isLoopbackDriver)
        XCTAssertTrue(bh2.isPreferredLoopback)
        XCTAssertTrue(bh16.isLoopbackDriver)
        XCTAssertFalse(bh16.isPreferredLoopback, "16ch is loopback driver but not preferred Mix dump")
        XCTAssertFalse(zoom.isLoopbackDriver)
        XCTAssertTrue(zoom.isExcludedLoopback)

        // Prefer 2ch BlackHole over 16ch even when 16ch is listed first.
        let picked = HALAudioDevice.pickLoopback(from: [bh16, zoom, bh2])
        XCTAssertEqual(picked?.uid, bh2.uid)
        XCTAssertEqual(HALAudioDevice.pickLoopback(from: [bh16])?.uid, bh16.uid, "sole BlackHole driver still wins when no 2ch")
        XCTAssertNil(HALAudioDevice.pickLoopback(from: [zoom].filter(\.isLoopbackDriver)), "Zoom must not be a loopback driver")
        XCTAssertEqual(HALAudioDevice.pickLoopback(from: [bh2, bh16], rate: 192_000)?.uid, bh2.uid)
        _ = HALAudioDevice.preferredLoopback()
        _ = HALAudioDevice.loopbacks()
    }

    func testLiveBlackHolePresent() throws {
        try XCTSkipUnless(liveMusicE2E, "set QUANTAP_LIVE_MUSIC_E2E=1 for live BlackHole / Music")
        let loop = HALAudioDevice.preferredLoopback()
        let found = HALAudioDevice.loopbacks().contains {
            $0.isPreferredLoopback || $0.name.localizedCaseInsensitiveContains("BlackHole")
        }
        XCTAssertTrue(loop != nil || found, "install BlackHole 2ch and set as Sound Output")
        if let loop {
            XCTAssertTrue(loop.isLoopbackDriver, "preferred loopback should be BlackHole-class (\(loop.name))")
        }
    }

    func testLiveMusicPlayPauseRoundTrip() throws {
        try XCTSkipUnless(liveMusicE2E, "set QUANTAP_LIVE_MUSIC_E2E=1 for live BlackHole / Music")
        // Off-main Automation probe (Apple: never on main for consent).
        let access = MusicAutomationProbe.queue.sync {
            MusicAutomationProbe.musicAutomationAccess(askUserIfNeeded: true)
        }
        try XCTSkipUnless(access == .granted, "grant Automation Quantap → Music (got \(access.name))")
        let before = MusicAutomationProbe.probe(automation: access)
        XCTAssertTrue(before.available)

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
        XCTAssertTrue(pauseOK, "Music pause")

        // Brief settle — playerInfo / AppleScript state.
        Thread.sleep(forTimeInterval: 0.5)
        let paused = MusicAutomationProbe.probe(automation: access)
        XCTAssertFalse(paused.isPlaying, "expected paused")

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
        XCTAssertTrue(playOK, "Music play")
        Thread.sleep(forTimeInterval: 0.5)
        let playing = MusicAutomationProbe.probe(automation: access)
        XCTAssertTrue(playing.isPlaying, "expected playing after unpause")
    }
}
