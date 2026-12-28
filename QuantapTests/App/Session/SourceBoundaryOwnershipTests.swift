import Foundation
@testable import Quantap
import Testing

@Suite(.serialized)
@MainActor
struct SourceBoundaryOwnershipTests {
    @Test func localFilePlaybackDoesNotMutateAppleMusicPlayingFlag() {
        let session = StreamSession(preview: .idle)
        let info = LocalAudioFileInfo(
            sampleRate: 44_100,
            bitsPerSample: 16,
            channels: 2,
            totalFrames: 44_100 * 10,
            codec: "FLAC"
        )
        session.localLibrary.queue = [
            LocalQueueItem(url: URL(fileURLWithPath: "/01.flac"), info: info, metadata: nil),
        ]
        session.localLibrary.currentIndex = 0
        session.setInputSource(.localFiles)
        session.music.setMusicPlaying(false)

        session.localLibrary.togglePlayPause()
        #expect(session.localLibrary.isPlaying)
        #expect(!session.localLibrary.isPaused)
        #expect(!session.music.musicPlaying)
        #expect(session.isSourcePlaying)

        session.localLibrary.togglePlayPause()
        #expect(session.localLibrary.isPaused)
        #expect(!session.music.musicPlaying)
        #expect(!session.isSourcePlaying)

        session.localLibrary.togglePlayPause()
        #expect(!session.localLibrary.isPaused)
        #expect(!session.music.musicPlaying)
        #expect(session.isSourcePlaying)
    }

    @Test func isSourcePlayingTracksActiveSourceWithoutCrossBleed() {
        let session = StreamSession(preview: .idle)
        session.music.setMusicPlaying(true)
        #expect(session.isSourcePlaying)

        session.setInputSource(.localFiles)
        session.music.setMusicPlaying(true)
        session.localLibrary.setPlaybackActive(playing: false, paused: false, config: nil)
        #expect(!session.isSourcePlaying)

        session.localLibrary.setPlaybackActive(playing: true, paused: false, config: nil)
        session.music.setMusicPlaying(false)
        #expect(session.isSourcePlaying)

        session.localLibrary.setPausedState(true)
        #expect(!session.isSourcePlaying)

        session.setInputSource(.appleMusic)
        session.music.setMusicPlaying(false)
        #expect(!session.isSourcePlaying)
        session.music.setMusicPlaying(true)
        #expect(session.isSourcePlaying)
    }

    @Test func loopbackAndProcessTapCapabilitiesAreFalseInLibraryMode() {
        let session = StreamSession(preview: .idle)
        session.devices.captureKind = .loopback
        #expect(session.playbackEngine.capturesFromLoopback)
        #expect(!session.playbackEngine.usesProcessTapCapture)
        #expect(session.usesLoopback)

        session.setInputSource(.localFiles)
        #expect(!session.playbackEngine.capturesFromLoopback)
        #expect(!session.playbackEngine.usesProcessTapCapture)
        #expect(!session.usesLoopback)
        #expect(!session.playbackEngine.usesHostPackedPipe)
        #expect(!session.playbackEngine.usesTapCapture)

        session.devices.captureKind = .processTap
        session.setInputSource(.appleMusic)
        #expect(!session.playbackEngine.capturesFromLoopback)
        #expect(session.playbackEngine.usesProcessTapCapture)
        #expect(session.playbackEngine.usesHostPackedPipe)
        #expect(session.playbackEngine.usesTapCapture)
    }
}
