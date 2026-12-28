import AppKit
import Foundation
@testable import Quantap
import Testing

@MainActor
struct PlaybackEngineTests {
    @Test func offGridMeasurementOnlyEnabledForAppleMusic() {
        #expect(AudioSourceKind.appleMusic.supportsOffGridMeasurement)
        #expect(AudioSourceKind.appleMusic.usesMixerRateFeedback)
        #expect(!AudioSourceKind.localFiles.supportsOffGridMeasurement)
        #expect(!AudioSourceKind.localFiles.usesMixerRateFeedback)
        #expect(!AudioSourceKind.syntheticTest.supportsOffGridMeasurement)
        #expect(!AudioSourceKind.syntheticTest.usesMixerRateFeedback)
    }

    @Test func musicToLibraryToMusicClearsAllStaleDownstreamState() {
        let session = StreamSession(preview: .streaming)
        #expect(session.playbackEngine.activeSourceKind == .appleMusic)
        #expect(session.supportsOffGridMeasurement)
        #expect(session.meterStore.snapshot().tap.l > 0)

        session.setInputSource(.localFiles)
        #expect(session.playbackEngine.activeSourceKind == .localFiles)
        #expect(session.playbackEngine.preferredUserSource == .localFiles)
        #expect(session.inputSource == .localFiles)
        #expect(!session.isMusicSource)
        #expect(!session.supportsOffGridMeasurement)
        #expect(!session.isStreaming)
        #expect(!session.captureModel.tapIOStartArmed)
        #expect(!session.captureModel.signalPathDSPLiveAttached)
        #expect(session.captureModel.captureState == .idle)
        #expect(session.captureModel.tapPayloadKind == .unknown)
        #expect(!session.captureModel.tapLooksInteger)
        #expect(session.tapIOFormat == nil)
        #expect(session.devices.tapSampleRate == 0)
        #expect(session.gridHuntState == .idle)
        #expect(session.gridLockedHz == 0)
        #expect(session.telemetry.tapGridConfirm == 0)
        #expect(session.music.track == nil)
        #expect(!session.music.musicPlaying)
        #expect(session.meterStore.snapshot().tap.l == 0)
        #expect(session.meterStore.snapshot().dac.l == 0)

        session.setInputSource(.appleMusic)
        #expect(session.playbackEngine.activeSourceKind == .appleMusic)
        #expect(session.playbackEngine.preferredUserSource == .appleMusic)
        #expect(session.isMusicSource)
        #expect(session.supportsOffGridMeasurement)
        #expect(!session.isStreaming)
        #expect(!session.captureModel.signalPathDSPLiveAttached)
        #expect(session.music.track == nil)
    }

    @Test func libraryToMusicToLibraryRestoresTrackMetadataWithoutBleed() {
        let session = StreamSession(preview: .idle)
        let info = LocalAudioFileInfo(
            sampleRate: 192_000,
            bitsPerSample: 24,
            channels: 2,
            totalFrames: 192_000 * 60,
            codec: "FLAC"
        )
        let meta = LocalAudioTrackMetadata(
            title: "So What",
            artist: "Miles Davis",
            album: "Kind of Blue",
            albumArtist: "Miles Davis",
            year: "1959",
            genre: "Jazz",
            trackNumber: 1,
            trackTotal: 5,
            discNumber: 1,
            coverData: nil,
            coverMime: ""
        )
        session.localLibrary.queue = [
            LocalQueueItem(url: URL(fileURLWithPath: "/music/01-so-what.flac"), info: info, metadata: meta),
        ]
        session.localLibrary.currentIndex = 0

        session.setInputSource(.localFiles)
        #expect(session.music.musicTrackTitle == "Miles Davis — So What")
        #expect(session.music.musicAlbumName == "Kind of Blue")
        #expect(session.inputFormat?.sampleRate == 192_000)
        #expect(session.captureModel.status == "Library — So What")

        session.setInputSource(.appleMusic)
        #expect(session.music.musicTrackTitle.isEmpty)
        #expect(session.music.musicAlbumName.isEmpty)

        session.setInputSource(.localFiles)
        #expect(session.music.musicTrackTitle == "Miles Davis — So What")
        #expect(session.music.musicAlbumName == "Kind of Blue")
        #expect(session.captureModel.status == "Library — So What")
    }

    @Test func controlSessionRoutingIsolatesLibraryFromMusicControlLoop() {
        let session = StreamSession(preview: .idle)
        #expect(!session.playbackEngine.handleControlSession(op: Int32(quantapControlSessionSettings)))
        #expect(!session.playbackEngine.handleControlSession(op: Int32(quantapControlSessionStart)))
        #expect(!session.playbackEngine.handleControlSession(op: Int32(quantapControlSessionStop)))

        session.setInputSource(.localFiles)
        #expect(session.playbackEngine.handleControlSession(op: Int32(quantapControlSessionSettings)))
        #expect(session.playbackEngine.handleControlSession(op: Int32(quantapControlSessionStart)))
        #expect(session.playbackEngine.handleControlSession(op: Int32(quantapControlSessionStop)))
    }

    @Test func resolveFilePlaybackConfigUsesTrackRateNotStaleMusicRate() {
        let session = StreamSession(preview: .idle)
        session.devices.setSelectedMonitorID(2)
        session.devices.tapSampleRate = 96_000
        session.dsp.setIsUpsamplingEnabled(true)
        session.dsp.upsampleMultiplierMode = .auto
        session.dsp.always32BitPipe = true
        session.output.rendererCaps = RendererCapabilities(
            rates: [44_100, 48_000, 88_200, 96_000, 176_400, 192_000, 352_800, 384_000, 705_600, 768_000],
            bitDepths: [16, 24, 32],
            channels: 2
        )
        session.output.pipeCeiling = PipeCeiling.publish(
            remote: .unknown,
            dac: session.output.rendererCaps,
            remoteArmed: false,
            localDACArmed: true,
            remoteName: nil,
            dacName: "DAC",
            previousGeneration: session.output.pipeCeiling.generation
        )

        let cfg = session.playbackEngine.resolveFilePlaybackConfig(forSampleRate: 44_100)
        #expect(cfg.outputDevice == 2)
        #expect(cfg.endpointBits == 32)
        #expect(cfg.dspOn)
        #expect(cfg.multiplier == 16)
    }

    @Test func noteSourceStoppedClearsPlaybackAndPreservesLibraryStatus() {
        let session = StreamSession(preview: .idle)
        session.setInputSource(.localFiles)
        session.setIsStreaming(true)
        session.music.setMusicPlaying(true)
        session.captureModel.signalPathDSPLiveAttached = true

        session.playbackEngine.noteSourceStopped(.localFiles)
        #expect(!session.isStreaming)
        #expect(!session.music.musicPlaying)
        #expect(!session.captureModel.signalPathDSPLiveAttached)
        #expect(session.captureModel.status == "Open Library (⌘L)")
    }

    @Test func paintSourceChromeSkipsOffGridInLibraryMode() {
        let session = StreamSession(preview: .idle)
        session.setInputSource(.localFiles)
        let chrome = session.paintSourceToSinkSourceChrome()
        #expect(chrome == nil)
        #expect(session.gridHuntState == .idle)
    }

    @Test func resolveFilePlaybackConfigTracksDSPKernelChanges() {
        let session = StreamSession(preview: .idle)
        session.dsp.setIsUpsamplingEnabled(true)
        session.dsp.upsampleFilterLength = 16_384
        let before = session.playbackEngine.resolveFilePlaybackConfig(forSampleRate: 44_100)
        #expect(before.dspKernel != nil)

        session.dsp.upsampleFilterLength = 65_536
        let after = session.playbackEngine.resolveFilePlaybackConfig(forSampleRate: 44_100)
        #expect(before != after)

        session.dsp.setIsUpsamplingEnabled(false)
        let off = session.playbackEngine.resolveFilePlaybackConfig(forSampleRate: 44_100)
        #expect(off.dspKernel == nil)
    }

    @Test func hopCardStartStopRespectsLibrarySource() async {
        let session = StreamSession(preview: .idle)
        session.setInputSource(.localFiles)
        session.localLibrary.setPlaybackRunning(playing: true, paused: false)
        session.setIsStreaming(true)

        await session.output.stopStreaming()
        #expect(!session.localLibrary.isPlaying)
        #expect(!session.isStreaming)
        #expect(session.captureModel.status == "Open Library (⌘L)")

        await session.output.startStreaming()
        #expect(!session.isStreaming)
        #expect(session.captureModel.status == "Open Library (⌘L)")
    }

    @Test func sourceChromeDelegationMatchesActiveSource() {
        let session = StreamSession(preview: .idle)
        let engine = session.playbackEngine

        // Apple Music source chrome
        #expect(!engine.usesDirectSourceCard)
        #expect(!engine.showsLocalTransportAccessory)
        #expect(!engine.usesEmbeddedCoverArt)
        #expect(engine.showsSettingsConflictBadge)
        #expect(!engine.usesDirectPlaybackToggle)
        #expect(engine.sourceCardTitle == "Music")
        #expect(engine.liveStatusSourceName == "Music")
        #expect(engine.sourceStatusLabel(fallback: "Monitoring") == "Monitoring")
        #expect(engine.sourceStatusTone == .fallback)

        // Switch to Local Library source chrome
        let info = LocalAudioFileInfo(sampleRate: 96_000, bitsPerSample: 24, channels: 2, totalFrames: 96_000 * 30, codec: "ALAC")
        let meta = LocalAudioTrackMetadata(
            title: "Flamenco Sketches",
            artist: "Miles Davis",
            album: "Kind of Blue",
            albumArtist: "Miles Davis",
            year: "1959",
            genre: "Jazz",
            trackNumber: 5,
            trackTotal: 5,
            discNumber: 1,
            coverData: nil,
            coverMime: ""
        )
        session.localLibrary.queue = [LocalQueueItem(url: URL(fileURLWithPath: "/05.m4a"), info: info, metadata: meta)]
        session.localLibrary.currentIndex = 0
        session.setInputSource(.localFiles)

        #expect(engine.usesDirectSourceCard)
        #expect(engine.showsLocalTransportAccessory)
        #expect(engine.usesEmbeddedCoverArt)
        #expect(!engine.showsSettingsConflictBadge)
        #expect(engine.usesDirectPlaybackToggle)
        #expect(engine.sourceCardTitle == "ALAC")
        #expect(engine.liveStatusSourceName == "Library")
        #expect(engine.sourceStatusLabel(fallback: "Ignored") == "Stopped")
        #expect(engine.sourceStatusTone == .idle)
        #expect(engine.primaryTransportControl.title == "Play")
        #expect(engine.primaryTransportControl.isEnabled)
        #expect(engine.trackInsightInput.artist == "Miles Davis")
        #expect(engine.trackInsightInput.title == "Flamenco Sketches")

        session.localLibrary.setPlaybackActive(playing: true, paused: false, config: nil)
        #expect(engine.sourceStatusLabel(fallback: "Ignored") == "Playing")
        #expect(engine.sourceStatusTone == .active)
        #expect(engine.primaryTransportControl.title == "Pause")

        session.localLibrary.setPausedState(true)
        #expect(engine.sourceStatusLabel(fallback: "Ignored") == "Paused")
        #expect(engine.sourceStatusTone == .paused)
        #expect(engine.primaryTransportControl.title == "Play")
    }

    @Test func musicSwitcherButtonTracksRunningAppAndIcon() {
        #expect(!InputSourceMode.appleMusic.isEnabled(musicAppRunning: false))
        #expect(InputSourceMode.appleMusic.isEnabled(musicAppRunning: true))
        #expect(InputSourceMode.localFiles.isEnabled(musicAppRunning: false))
        #expect(InputSourceMode.localFiles.isEnabled(musicAppRunning: true))

        let session = StreamSession(preview: .idle)
        #expect(!session.music.isMusicAppRunning)
        #expect(session.music.musicAppIcon == nil)

        let icon = NSImage(size: NSSize(width: 16, height: 16))
        session.music.setMusicAppRunning(true, icon: icon)
        #expect(session.music.isMusicAppRunning)
        #expect(session.music.musicAppIcon === icon)

        session.music.setMusicAppRunning(false, icon: icon)
        #expect(!session.music.isMusicAppRunning)
        #expect(session.music.musicAppIcon == nil)
    }

    @Test func localFilesDSPToggleSkipsMusicPipeModeHop() {
        let session = StreamSession(preview: .idle)
        session.setInputSource(.localFiles)

        session.setUpsamplingEnabled(true, persist: false)
        #expect(session.dsp.isUpsamplingEnabled)
        #expect(session.pipeMode == .mixTimesLReady)
        #expect(session.pipeModeTask == nil)

        session.setUpsamplingEnabled(false, persist: false)
        #expect(!session.dsp.isUpsamplingEnabled)
        #expect(session.pipeMode == .mixReady)
        #expect(session.pipeModeTask == nil)

        session.setUpsamplingEnabled(true, persist: false)
        #expect(session.dsp.isUpsamplingEnabled)
        #expect(session.pipeMode == .mixTimesLReady)
        #expect(session.pipeModeTask == nil)
    }

    @Test func audioSourceStrictContractFormatRateProvenAndDIDL() {
        let session = StreamSession(preview: .idle)
        session.music.lastMusicFormat = StreamFormat(sampleRate: 44_100, bitDepth: 16, channels: 2)
        session.music.musicTrackTitle = "John Coltrane — Giant Steps"
        session.gridHuntState = .idle

        #expect(session.playbackEngine.activeSource.usesMixerRateFeedback)
        #expect(!session.playbackEngine.activeSource.isRateProven)
        #expect(session.playbackEngine.holdsEgressUntilProven)
        #expect(session.playbackEngine.activeSource.sourceFormat?.sampleRate == 44_100)
        #expect(session.playbackEngine.activeSource.didlMetadata.title == "Giant Steps")
        #expect(session.playbackEngine.activeSource.didlMetadata.artist == "John Coltrane")

        session.gridHuntState = .playing
        #expect(session.playbackEngine.activeSource.isRateProven)
        #expect(!session.playbackEngine.holdsEgressUntilProven)

        let info = LocalAudioFileInfo(
            sampleRate: 192_000,
            bitsPerSample: 24,
            channels: 2,
            totalFrames: 192_000 * 60,
            codec: "FLAC"
        )
        let meta = LocalAudioTrackMetadata(
            title: "Blue in Green",
            artist: "Miles Davis",
            album: "Kind of Blue",
            albumArtist: "Miles Davis",
            year: "1959",
            genre: "Jazz",
            trackNumber: 3,
            trackTotal: 5,
            discNumber: 1,
            coverData: nil,
            coverMime: ""
        )
        session.localLibrary.queue = [
            LocalQueueItem(url: URL(fileURLWithPath: "/03.flac"), info: info, metadata: meta),
        ]
        session.localLibrary.currentIndex = 0
        session.setInputSource(.localFiles)

        #expect(!session.playbackEngine.activeSource.usesMixerRateFeedback)
        #expect(session.playbackEngine.activeSource.isRateProven)
        #expect(!session.playbackEngine.holdsEgressUntilProven)
        #expect(!session.playbackEngine.holdsPipeReadyUSB)
        #expect(session.playbackEngine.activeSource.sourceFormat?.sampleRate == 192_000)
        #expect(session.playbackEngine.activeSource.sourceFormat?.bitDepth == 24)
        #expect(session.resolvedTapHz == 192_000)
        #expect(session.playbackEngine.activeSource.didlMetadata.title == "Blue in Green")
        #expect(session.playbackEngine.activeSource.didlMetadata.artist == "Miles Davis")
        #expect(session.reenterEgressProvenGate(label: "test"))
        #expect(session.reenterPipeReadyUSBGate(label: "test"))

        session.playbackEngine.applyDIDLFromActiveSource()
        #expect(session.http.didlTitle == "Blue in Green")
        #expect(session.http.didlArtist == "Miles Davis")

        // Stale Apple Music rate must not leak into Local Files endpoint cap or buffer target.
        session.output.rendererCaps = RendererCapabilities(rates: [44_100, 48_000, 96_000], bitDepths: [16, 24], channels: 2)
        #expect(session.endpointLimitsTapRate)
    }

    @Test func localFilesDownstreamChangesSkipAppleMusicPipeModeAndUpdatePipeFormat() {
        let session = StreamSession(preview: .idle)
        let info = LocalAudioFileInfo(
            sampleRate: 44_100,
            bitsPerSample: 16,
            channels: 2,
            totalFrames: 44_100 * 60,
            codec: "FLAC"
        )
        session.localLibrary.queue = [
            LocalQueueItem(url: URL(fileURLWithPath: "/01.flac"), info: info, metadata: nil),
        ]
        session.localLibrary.currentIndex = 0
        session.output.rendererCaps = RendererCapabilities(
            rates: [44_100, 48_000, 88_200, 96_000, 176_400, 192_000, 352_800, 384_000],
            bitDepths: [16, 24, 32],
            channels: 2
        )
        session.setInputSource(.localFiles)
        #expect(session.format.sampleRate == 44_100)
        #expect(session.format.bitDepth == 16)

        session.setAlways24BitPipe(true)
        #expect(session.dsp.always24BitPipe)
        #expect(session.format.bitDepth == 24)
        #expect(session.lan.dlnaFormat?.bitDepth == 24)
        #expect(session.pipeModeTask == nil)

        session.setAlways32BitPipe(true)
        #expect(session.dsp.always32BitPipe)
        #expect(!session.dsp.always24BitPipe)
        #expect(session.format.bitDepth == 32)
        #expect(session.lan.dlnaFormat?.bitDepth == 32)
        #expect(session.pipeModeTask == nil)

        session.setUpsampleMultiplierMode(4)
        session.setUpsamplingEnabled(true, persist: false)
        #expect(session.format.sampleRate == 176_400)
        #expect(session.lan.dlnaFormat?.sampleRate == 176_400)
        #expect(session.pipeMode == .mixTimesLReady)
        #expect(session.pipeModeTask == nil)

        // applyRememberedMusicChain must be a no-op in Local Files mode.
        session.music.lastMusicFormat = StreamFormat(sampleRate: 48_000, bitDepth: 16, channels: 2)
        session.applyRememberedMusicChain()
        #expect(session.inputFormat?.sampleRate == 44_100)
        #expect(session.format.sampleRate == 176_400)
    }

    @Test func downstreamPlaybackConfigTracksOutputModeAndLocalDAC() {
        let session = StreamSession(preview: .idle)
        session.lan.setOutputModeState(.localDAC)
        let dacCfg = session.playbackEngine.resolveFilePlaybackConfig(forSampleRate: 44_100)
        #expect(dacCfg.outputMode == .localDAC)
        #expect(dacCfg.usesLocalDAC)

        session.lan.setOutputModeState(.localRenderer)
        let localRendererCfg = session.playbackEngine.resolveFilePlaybackConfig(forSampleRate: 44_100)
        #expect(localRendererCfg.outputMode == .localRenderer)
        #expect(localRendererCfg.usesLocalDAC)
        #expect(dacCfg != localRendererCfg)

        session.lan.setOutputModeState(.remoteRenderer)
        session.lan.setLANMonitorEnabledState(false)
        let remoteCfg = session.playbackEngine.resolveFilePlaybackConfig(forSampleRate: 44_100)
        #expect(remoteCfg.outputMode == .remoteRenderer)
        #expect(!remoteCfg.usesLocalDAC)
        #expect(localRendererCfg != remoteCfg)
    }

    @Test func localFilesSleepAndDACRetargetPreserveStateAndStopCleanly() async {
        let session = StreamSession(preview: .idle)
        let info = LocalAudioFileInfo(
            sampleRate: 96_000,
            bitsPerSample: 24,
            channels: 2,
            totalFrames: 96_000 * 120,
            codec: "FLAC"
        )
        session.localLibrary.queue = [
            LocalQueueItem(url: URL(fileURLWithPath: "/01.flac"), info: info, metadata: nil),
        ]
        session.localLibrary.currentIndex = 0
        session.setInputSource(.localFiles)

        session.localLibrary.startQueueItem(at: 0, resumeSeconds: 42.0)
        session.setIsStreaming(true)
        #expect(session.localLibrary.isPlaying)

        // Device-change stop saves position and paused state; resumeAfterDeviceChange restarts.
        await session.devices.stopStreamingForDACChange()
        #expect(!session.localLibrary.isPlaying)
        #expect(session.localLibrary.pendingResumeSeconds == 42.0)

        session.localLibrary.resumeAfterDeviceChange()
        #expect(session.localLibrary.isPlaying)
        #expect(session.localLibrary.currentSeconds == 42.0)

        // Sleep stop cleanly stops Local Files playback via quantapControlSessionStop.
        session.setIsStreaming(true)
        #expect(session.restoreSessionAfterSleep())
        #expect(!session.localLibrary.isPlaying)
        #expect(!session.isStreaming)
    }

    @Test func localFilesActivePlaybackReconfiguresOnAlways24AndRemoteRendererSwitch() throws {
        let session = StreamSession(preview: .idle)
        let info = LocalAudioFileInfo(
            sampleRate: 44_100,
            bitsPerSample: 16,
            channels: 2,
            totalFrames: 44_100 * 60,
            codec: "FLAC"
        )
        session.localLibrary.queue = [
            LocalQueueItem(url: URL(fileURLWithPath: "/01.flac"), info: info, metadata: nil),
        ]
        session.localLibrary.currentIndex = 0
        session.output.rendererCaps = RendererCapabilities(
            rates: [44_100, 48_000, 88_200, 96_000, 176_400, 192_000],
            bitDepths: [16, 24],
            channels: 2
        )
        session.setInputSource(.localFiles)
        session.localLibrary.startQueueItem(at: 0)
        #expect(session.localLibrary.isPlaying)
        #expect(session.localLibrary.activeConfig != nil)
        #expect(session.format.bitDepth == 16)

        // Toggling Always 24-bit while playing on a 24-bit DAC must change DownstreamPlaybackConfig and update format.
        session.setAlways24BitPipe(true)
        #expect(session.localLibrary.activeConfig?.always24BitPipe == true)
        #expect(session.format.bitDepth == 24)
        #expect(session.lan.dlnaFormat?.bitDepth == 24)

        session.setAlways32BitPipe(true)
        #expect(session.localLibrary.activeConfig?.always32BitPipe == true)
        #expect(session.format.bitDepth == 32)
        #expect(session.lan.dlnaFormat?.bitDepth == 32)

        // Switching between two remote renderers must produce distinct configs.
        session.lan.setOutputModeState(.remoteRenderer)
        session.lan.setLANMonitorEnabledState(false)
        let rendererA = try DLNARenderer(name: "Renderer A", location: #require(URL(string: "http://192.168.1.10:8080/desc.xml")))
        let rendererB = try DLNARenderer(name: "Renderer B", location: #require(URL(string: "http://192.168.1.11:8080/desc.xml")))
        session.lan.setSelectedRenderer(rendererA)
        let cfgA = session.playbackEngine.resolveFilePlaybackConfig(forSampleRate: 44_100)
        session.lan.setSelectedRenderer(rendererB)
        let cfgB = session.playbackEngine.resolveFilePlaybackConfig(forSampleRate: 44_100)
        #expect(cfgA.remoteRendererID == rendererA.id)
        #expect(cfgB.remoteRendererID == rendererB.id)
        #expect(cfgA != cfgB)
    }

    @Test func localFilesPresentationDoesNotLeakStaleAppleMusicFormat() {
        let session = StreamSession(preview: .idle)
        session.music.lastMusicFormat = StreamFormat(sampleRate: 44_100, bitDepth: 16, channels: 2)
        let info = LocalAudioFileInfo(
            sampleRate: 96_000,
            bitsPerSample: 24,
            channels: 2,
            totalFrames: 96_000 * 60,
            codec: "FLAC"
        )
        session.localLibrary.queue = [
            LocalQueueItem(url: URL(fileURLWithPath: "/02.flac"), info: info, metadata: nil),
        ]
        session.localLibrary.currentIndex = 0
        session.setInputSource(.localFiles)

        let chrome = session.captureChromeSnapshot(musicIO: false)
        #expect(session.menuBarSampleRate(chrome: chrome) == 96_000)
        #expect(session.dspOutputFormat.sampleRate == 96_000)
        #expect(session.bitExactExportSampleRate == 96_000)
    }

    @Test func polymorphicAudioSourceHooksIsolateLocalFilesFromAppleMusicOrchestration() {
        let session = StreamSession(preview: .idle)
        let info = LocalAudioFileInfo(
            sampleRate: 44_100,
            bitsPerSample: 24,
            channels: 2,
            totalFrames: 44_100 * 120,
            codec: "FLAC"
        )
        session.localLibrary.queue = [
            LocalQueueItem(url: URL(fileURLWithPath: "/03.flac"), info: info, metadata: nil),
        ]
        session.localLibrary.currentIndex = 0
        session.output.rendererCaps = RendererCapabilities(
            rates: [44_100, 48_000, 88_200, 96_000, 176_400, 192_000],
            bitDepths: [16, 24, 32],
            channels: 2
        )
        session.output.pipeCeiling = PipeCeiling.publish(
            remote: .unknown,
            dac: session.output.rendererCaps,
            remoteArmed: false,
            localDACArmed: true,
            remoteName: nil,
            dacName: "DAC",
            previousGeneration: session.output.pipeCeiling.generation
        )

        session.setInputSource(.localFiles)
        session.localLibrary.startQueueItem(at: 0, resumeSeconds: 25.0)
        #expect(session.localLibrary.isPlaying)
        #expect(session.localLibrary.currentSeconds == 25.0)
        #expect(session.localLibrary.liveReconfigureCount == 0)

        // Toggle DSP on via polymorphic hook: must live-reconfigure without resetting position or spawning Apple Music pipeModeTask.
        session.setUpsamplingEnabled(true, persist: false)
        #expect(session.dsp.isUpsamplingEnabled)
        #expect(session.pipeMode == .mixTimesLReady)
        #expect(session.pipeModeTask == nil)
        #expect(session.localLibrary.liveReconfigureCount == 1)
        #expect(session.localLibrary.currentSeconds == 25.0)
        #expect(session.localLibrary.activeConfig?.dspOn == true)

        // Change multiplier mode: must live-reconfigure without resetting position.
        session.setUpsampleMultiplierMode(2)
        #expect(session.localLibrary.liveReconfigureCount == 2)
        #expect(session.localLibrary.currentSeconds == 25.0)
        #expect(session.localLibrary.activeConfig?.multiplier == 2)
        #expect(session.format.sampleRate == 88_200)

        // Toggle DSP off via polymorphic hook: must live-reconfigure cleanly back to native rate.
        session.setUpsamplingEnabled(false, persist: false)
        #expect(!session.dsp.isUpsamplingEnabled)
        #expect(session.pipeMode == .mixReady)
        #expect(session.pipeModeTask == nil)
        #expect(session.localLibrary.liveReconfigureCount == 3)
        #expect(session.localLibrary.currentSeconds == 25.0)
        #expect(session.localLibrary.activeConfig?.dspOn == false)
        #expect(session.format.sampleRate == 44_100)

        // Ready log message and live status line reflect active source polymorphically.
        #expect(session.playbackEngine.activeSource.readyLogMessage(in: session.playbackEngine) == "Outputs ready — Library ready")
        #expect(session.playbackEngine.activeSource.liveStatusLine(sinkName: "DAC", in: session.playbackEngine) == "Streaming — Library → DAC")

        session.setInputSource(.appleMusic)
        #expect(session.playbackEngine.activeSource.readyLogMessage(in: session.playbackEngine).contains("Music monitoring"))
        #expect(session.playbackEngine.activeSource.liveStatusLine(sinkName: "DAC", in: session.playbackEngine).contains("Streaming "))
    }

    @Test func startupLifecycleWatchersObserveMusicAvailabilityInLocalFilesMode() {
        let session = StreamSession(preview: .idle)
        session.setInputSource(.localFiles)
        #expect(!session.isMusicSource)
        #expect(!session.music.isWatchingMusicLifecycle)

        session.playbackEngine.startLifecycleWatchers()
        #expect(session.music.isWatchingMusicLifecycle)
    }

    @Test func switchSourceDuringBitExactDiagnosticRestoresSnapshotAndClearsState() {
        let session = StreamSession(preview: .idle)
        let snapshot = EngineDiagnosticSnapshot(
            dspEnabled: true,
            toneABBypass: false,
            toneShaping: false,
            outputVolume: 0.35,
            allowAboveSafety: false,
            outputMuted: false,
            always24BitPipe: true,
            always32BitPipe: false
        )
        session.diagnostics.bitExactDiagnosticSnapshot = snapshot
        session.diagnostics.bitExactDiagnosticPipeFormat = StreamFormat(sampleRate: 96_000, bitDepth: 24, channels: 2)
        session.diagnostics.setBitExactDiagnosticActive(true)
        session.volume.outputVolume = 1.0
        session.volume.outputMuted = false
        session.dsp.setIsUpsamplingEnabled(false)
        session.dsp.always24BitPipe = false
        session.dspAB.dspToneABBypass = true

        session.playbackEngine.switchSource(to: .localFiles)

        #expect(session.playbackEngine.activeSourceKind == .localFiles)
        #expect(!session.diagnostics.bitExactDiagnosticActive)
        #expect(session.diagnostics.bitExactDiagnosticSnapshot == nil)
        #expect(session.diagnostics.bitExactDiagnosticPipeFormat == nil)
        #expect(session.volume.outputVolume == 0.35)
        #expect(!session.volume.outputMuted)
        #expect(session.dsp.isUpsamplingEnabled)
        #expect(session.dsp.always24BitPipe)
        #expect(!session.dspAB.dspToneABBypass)
    }

    @Test func panicMuteDuringBitExactDiagnosticAbortsRestoresAndMutes() {
        let session = StreamSession(preview: .idle)
        session.lan.setOutputModeState(.localDAC)
        let snapshot = EngineDiagnosticSnapshot(
            dspEnabled: true,
            toneABBypass: false,
            toneShaping: false,
            outputVolume: 0.4,
            allowAboveSafety: false,
            outputMuted: false,
            always24BitPipe: true,
            always32BitPipe: false
        )
        session.diagnostics.bitExactDiagnosticSnapshot = snapshot
        session.diagnostics.bitExactDiagnosticPipeFormat = StreamFormat(sampleRate: 44_100, bitDepth: 24, channels: 2)
        session.diagnostics.setBitExactDiagnosticActive(true)
        session.volume.outputVolume = 1.0
        session.volume.outputMuted = false
        session.dsp.setIsUpsamplingEnabled(false)
        session.dsp.always24BitPipe = false

        #expect(BitExactChrome.panicMuteEnabled(showsVolume: true))
        session.volume.triggerPanicMute()

        #expect(!session.diagnostics.bitExactDiagnosticActive)
        #expect(session.diagnostics.bitExactDiagnosticSnapshot == nil)
        #expect(session.diagnostics.bitExactDiagnosticPipeFormat == nil)
        #expect(session.volume.outputVolume == 0.4)
        #expect(session.volume.outputMuted)
        #expect(session.dsp.isUpsamplingEnabled)
        #expect(session.dsp.always24BitPipe)
    }

    @Test func deviceChangeDoesNotStartIdleLocalLibraryOrSyntheticTest() async {
        let session = StreamSession(preview: .idle)
        let info = LocalAudioFileInfo(
            sampleRate: 44_100,
            bitsPerSample: 16,
            channels: 2,
            totalFrames: 44_100 * 30,
            codec: "FLAC"
        )
        session.localLibrary.queue = [
            LocalQueueItem(url: URL(fileURLWithPath: "/idle.flac"), info: info, metadata: nil),
        ]
        session.localLibrary.currentIndex = 0
        session.setInputSource(.localFiles)
        #expect(!session.localLibrary.isPlaying)

        await session.devices.stopStreamingForDACChange()
        #expect(!session.localLibrary.wasPlayingBeforeDeviceChange)
        session.localLibrary.resumeAfterDeviceChange()
        #expect(!session.localLibrary.isPlaying)
    }

    @Test func restoreDSPCrossfeedForOutputPushesLiveAndZeroesOffLocalDAC() throws {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        let savedData = AppSettingsStore.defaults.data(forKey: StreamSession.localDACEndpointByUIDKey)
        defer {
            if let savedData {
                AppSettingsStore.defaults.set(savedData, forKey: StreamSession.localDACEndpointByUIDKey)
            } else {
                AppSettingsStore.defaults.removeObject(forKey: StreamSession.localDACEndpointByUIDKey)
            }
        }

        let uid = "test-dac-\(UUID().uuidString)"
        let dev = HALAudioDevice(id: 77, name: "Test DAC", uid: uid, inputChannels: 0, outputChannels: 2)
        session.devices.monitorDevices = [dev]
        session.devices.setSelectedMonitorID(dev.id)
        session.lan.setOutputModeState(.localDAC)
        session.persistLocalDACEndpointPrefs(LocalDACEndpointRecord(crossfeedCode: 2))

        var pushed: [Int32] = []
        session.restoreDSPCrossfeedForOutput { pushed.append($0) }
        #expect(session.dsp.dspCrossfeed == 2)
        #expect(pushed == [2])

        session.lan.setOutputModeState(.remoteRenderer)
        session.lan.setLANMonitorEnabledState(false)
        try session.lan.setSelectedRenderer(DLNARenderer(
            name: "Remote",
            location: #require(URL(string: "http://192.168.1.10:8080/desc.xml"))
        ))
        #expect(!session.usesLocalDAC)
        session.restoreDSPCrossfeedForOutput { pushed.append($0) }
        #expect(session.dsp.dspCrossfeed == 0)
        #expect(pushed == [2, 0])
    }

    @Test func restoreSavedSourceLocalFilesPublishesMetadataAndIdleStatus() {
        let session = StreamSession(preview: .idle)
        let info = LocalAudioFileInfo(
            sampleRate: 192_000,
            bitsPerSample: 24,
            channels: 2,
            totalFrames: 192_000 * 60,
            codec: "FLAC"
        )
        let meta = LocalAudioTrackMetadata(
            title: "So What",
            artist: "Miles Davis",
            album: "Kind of Blue",
            albumArtist: "Miles Davis",
            year: "1959",
            genre: "Jazz",
            trackNumber: 1,
            trackTotal: 5,
            discNumber: 1,
            coverData: nil,
            coverMime: ""
        )
        session.localLibrary.queue = [
            LocalQueueItem(url: URL(fileURLWithPath: "/music/01-so-what.flac"), info: info, metadata: meta),
        ]
        session.localLibrary.currentIndex = 0

        session.playbackEngine.restoreSavedSource(.localFiles)
        #expect(session.inputSource == .localFiles)
        #expect(session.playbackEngine.activeSourceKind == .localFiles)
        #expect(session.music.musicTrackTitle == "Miles Davis — So What")
        #expect(session.music.musicAlbumName == "Kind of Blue")
        #expect(!session.music.musicPlaying)
        #expect(session.inputFormat?.sampleRate == 192_000)
        #expect(session.captureModel.status == "Library — So What")

        session.localLibrary.queue = []
        session.localLibrary.currentIndex = nil
        session.playbackEngine.restoreSavedSource(.localFiles)
        #expect(session.captureModel.status == "Open Library (⌘L)")
    }
}
