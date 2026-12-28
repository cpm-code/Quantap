import Foundation
@testable import Quantap
import Synchronization
import Testing

@Suite("Library Queue Lifecycle E2E", .serialized)
@MainActor
struct LibraryQueueLifecycleE2ETests {
    @Test func queueAdvanceFormatSwitchPauseResumeSleepWakeAndIdleRemove() async {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }

        let lib = session.localLibrary
        lib.persistsQueueState = false

        let state = Mutex<(active: Bool, paused: Bool, formatSwitchPending: Bool, sr: Double, bits: Int)>((false, false, false, 44_100, 16))
        lib.fileBridge = FilePlaybackControlBridge(
            start: { _, _, _, _, _, _, _, _, _, _, _, _ in
                state.withLock { $0.active = true; $0.paused = false }
                return true
            },
            stop: {
                state.withLock { $0.active = false; $0.paused = false }
            },
            setPaused: { paused in
                state.withLock { $0.paused = paused }
            },
            seek: { _ in true },
            reconfigure: { _, _, _, _, _ in true },
            advanceFormatSwitch: { _, _, _ in
                state.withLock {
                    $0.formatSwitchPending = false
                    $0.sr = 96_000
                    $0.bits = 24
                }
                return true
            },
            setNext: { _, _, _, _ in true },
            status: {
                let s = state.withLock { $0 }
                return LocalFilePlaybackStatus(
                    active: s.active,
                    paused: s.paused,
                    formatSwitchPending: s.formatSwitchPending,
                    reachedEOF: false,
                    sampleRate: s.sr,
                    currentFrame: 0,
                    totalFrames: 44_100 * 10,
                    transitionGen: 1
                )
            }
        )

        session.devices.setSelectedMonitorID(42)
        session.playbackEngine.switchSource(to: .localFiles)

        let info44 = LocalAudioFileInfo(sampleRate: 44_100, bitsPerSample: 16, channels: 2, totalFrames: 44_100 * 10, codec: "FLAC")
        let info96 = LocalAudioFileInfo(sampleRate: 96_000, bitsPerSample: 24, channels: 2, totalFrames: 96_000 * 10, codec: "WAV")
        let track1 = LocalQueueItem(url: URL(fileURLWithPath: "/music/first-44.flac"), info: info44, metadata: nil)
        let track2 = LocalQueueItem(url: URL(fileURLWithPath: "/music/second-96.wav"), info: info96, metadata: nil)
        lib.queue = [track1, track2]
        lib.currentIndex = 0

        lib.togglePlayPause()
        let startDeadline = Date().addingTimeInterval(2.0)
        while !lib.isPlaying, Date() < startDeadline {
            try? await Task.sleep(for: .milliseconds(10))
        }
        #expect(lib.isPlaying)
        #expect(!lib.isPaused)
        #expect(lib.currentIndex == 0)

        lib.togglePlayPause()
        #expect(lib.isPaused)
        lib.togglePlayPause()
        #expect(!lib.isPaused)

        session.lan.handleSystemDidWake()
        #expect(lib.isPlaying)
        #expect(lib.currentIndex == 0)

        state.withLock { $0.formatSwitchPending = true }
        lib.pollPlaybackStatus()
        let switchDeadline = Date().addingTimeInterval(2.0)
        while lib.currentIndex != 1, Date() < switchDeadline {
            try? await Task.sleep(for: .milliseconds(10))
        }
        await lib.formatSwitchTask?.value
        #expect(lib.currentIndex == 1)
        #expect(lib.currentTrack?.info?.sampleRate == 96_000)
        #expect(lib.currentTrack?.info?.bitsPerSample == 24)

        lib.stop()
        await lib.stopTask?.value
        #expect(!lib.isPlaying)
        lib.removeFromQueue(at: 1)
        #expect(!lib.isPlaying)
        #expect(lib.queue.count == 1)
        #expect(lib.queue[0].url == track1.url)
        #expect(lib.currentIndex == 0)
    }
}
