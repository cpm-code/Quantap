import Foundation
@testable import Quantap
import Synchronization
import Testing

@Suite("ReplayGain", .serialized)
struct ReplayGainTests {
    @Test func effectiveGainOffAndMissingTagsReturnNil() {
        let tags = ReplayGainTags(trackGainDb: -6.5, albumGainDb: -4.2, trackPeak: 0.98, albumPeak: 1.0)
        #expect(ReplayGainMath.effectiveGainDb(mode: .off, preventClipping: true, tags: tags) == nil)
        #expect(ReplayGainMath.effectiveGainDb(mode: .track, preventClipping: true, tags: nil) == nil)
        #expect(ReplayGainMath.effectiveGainDb(mode: .album, preventClipping: true, tags: ReplayGainTags()) == nil)
    }

    @Test func effectiveGainModeSelectionAndFallback() throws {
        let both = ReplayGainTags(trackGainDb: -7.0, albumGainDb: -4.5, trackPeak: 0.8, albumPeak: 0.85)
        #expect(try abs(#require(ReplayGainMath.effectiveGainDb(mode: .album, preventClipping: false, tags: both)) - -4.5) < 1e-9)
        #expect(try abs(#require(ReplayGainMath.effectiveGainDb(mode: .track, preventClipping: false, tags: both)) - -7.0) < 1e-9)

        let trackOnly = ReplayGainTags(trackGainDb: -6.0, albumGainDb: nil, trackPeak: 0.9, albumPeak: nil)
        #expect(try abs(#require(ReplayGainMath.effectiveGainDb(mode: .album, preventClipping: false, tags: trackOnly)) - -6.0) < 1e-9)

        let albumOnly = ReplayGainTags(trackGainDb: nil, albumGainDb: -3.5, trackPeak: nil, albumPeak: 0.9)
        #expect(try abs(#require(ReplayGainMath.effectiveGainDb(mode: .track, preventClipping: false, tags: albumOnly)) - -3.5) < 1e-9)
    }

    @Test func preventClippingAndClamping() throws {
        let positiveWithPeak = ReplayGainTags(trackGainDb: 5.0, albumGainDb: nil, trackPeak: 0.9, albumPeak: nil)
        let expectedCap = -20.0 * log10(0.9)
        let capped = try #require(ReplayGainMath.effectiveGainDb(mode: .track, preventClipping: true, tags: positiveWithPeak))
        #expect(abs(capped - expectedCap) < 1e-9)

        let uncapped = try #require(ReplayGainMath.effectiveGainDb(mode: .track, preventClipping: false, tags: positiveWithPeak))
        #expect(abs(uncapped - 5.0) < 1e-9)

        let extremeLow = ReplayGainTags(trackGainDb: -40.0, albumGainDb: nil, trackPeak: nil, albumPeak: nil)
        #expect(try abs(#require(ReplayGainMath.effectiveGainDb(mode: .track, preventClipping: true, tags: extremeLow)) - -24.0) < 1e-9)

        let extremeHigh = ReplayGainTags(trackGainDb: 12.0, albumGainDb: nil, trackPeak: nil, albumPeak: nil)
        #expect(try abs(#require(ReplayGainMath.effectiveGainDb(mode: .track, preventClipping: false, tags: extremeHigh)) - 6.0) < 1e-9)
    }

    @Test func badgeText() {
        #expect(ReplayGainMath.badgeText(appliedDb: nil) == nil)
        #expect(ReplayGainMath.badgeText(appliedDb: -6.24) == "RG -6.2 dB")
        #expect(ReplayGainMath.badgeText(appliedDb: 2.5) == "RG +2.5 dB")
        #expect(ReplayGainMath.badgeText(appliedDb: -0.01) == "RG +0.0 dB")
    }

    @Test @MainActor
    func liveToneCurveForDSPOffAndOnWithoutMutatingStoredCurve() {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        session.playbackEngine.switchSource(to: .localFiles)
        session.dsp.setIsUpsamplingEnabled(true)
        session.dsp.setActiveReplayGainDb(-6.0)

        #expect(!session.dsp.dspTone.on)
        #expect(abs(session.dsp.dspTone.trimDb) < 1e-9)

        let flatCurve = session.liveToneCurveForDSP
        #expect(flatCurve.on)
        #expect(abs(flatCurve.trimDb - -6.0) < 1e-9)
        #expect(!session.dsp.dspTone.on)
        #expect(abs(session.dsp.dspTone.trimDb) < 1e-9)

        var custom = DSPToneCurve.default
        custom.on = true
        custom.trimDb = -2.0
        session.dsp.dspTone = custom

        let combined = session.liveToneCurveForDSP
        #expect(combined.on)
        #expect(abs(combined.trimDb - -8.0) < 1e-9)
        #expect(abs(session.dsp.dspTone.trimDb - -2.0) < 1e-9)
    }

    @Test @MainActor
    func bitPerfectBypassWhenDSPOffOrAppleMusicSource() {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        session.playbackEngine.switchSource(to: .localFiles)
        session.dsp.setActiveReplayGainDb(-5.0)
        session.dsp.setIsUpsamplingEnabled(false)

        #expect(session.liveToneCurveForDSP == session.dsp.dspTone)

        session.dsp.setIsUpsamplingEnabled(true)
        session.playbackEngine.switchSource(to: .appleMusic)
        #expect(session.liveToneCurveForDSP == session.dsp.dspTone)
    }

    @Test @MainActor
    func compareLaneBPreservesActiveReplayGain() {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        session.playbackEngine.switchSource(to: .localFiles)
        session.dsp.setIsUpsamplingEnabled(true)
        session.dsp.setActiveReplayGainDb(-4.5)

        let bypassLane = session.applyingActiveReplayGain(to: .default)
        #expect(bypassLane.on)
        #expect(abs(bypassLane.trimDb - -4.5) < 1e-9)

        var presetCurve = DSPToneCurve.default
        presetCurve.on = true
        presetCurve.trimDb = 1.0
        let presetLane = session.applyingActiveReplayGain(to: presetCurve)
        #expect(presetLane.on)
        #expect(abs(presetLane.trimDb - -3.5) < 1e-9)
    }

    @Test @MainActor
    func applyPipeModeChangeAndExplicitNilSyncReplayGain() throws {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        session.playbackEngine.switchSource(to: .localFiles)
        session.setReplayGainMode(.track)

        let tags = ReplayGainTags(trackGainDb: -5.2, albumGainDb: -3.0, trackPeak: 0.9, albumPeak: 0.95)
        session.dsp.setIsUpsamplingEnabled(true)
        session.syncReplayGain(tags: tags)
        #expect(try abs(#require(session.dsp.activeReplayGainDb) - -5.2) < 1e-9)

        session.syncReplayGain(tags: nil)
        #expect(session.dsp.activeReplayGainDb == nil)

        session.syncReplayGain(tags: tags)
        #expect(session.dsp.activeReplayGainDb != nil)
        session.playbackEngine.applyPipeModeChange(dspOn: false, reason: "test bypass", persist: false)
        #expect(session.dsp.activeReplayGainDb == nil)
    }

    @Test @MainActor
    func compareToneIntentTracksReplayGainWithoutSpuriousRebuilds() {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        session.playbackEngine.switchSource(to: .localFiles)
        session.dsp.setIsUpsamplingEnabled(true)
        session.dspAB.abArmed = true
        session.dspAB.dspABPEQSlot = .bypass
        session.dsp.setActiveReplayGainDb(-3.0)

        session.reconcileCompareTone(rate: 48_000)
        let firstIntent = session.dspAB.lastStagedCompareIntent
        let firstGen = session.dspAB.abCompareToneGen
        #expect(firstIntent?.replayGainDb == -3.0)
        #expect(firstGen >= 1)

        var liveBefore = QuantapSourceToSinkLiveRun()
        session.dspAB.stageSourceToSinkControlAB(&liveBefore)

        session.dsp.setActiveReplayGainDb(-6.0)
        session.reconcileCompareTone(rate: 48_000)
        let secondIntent = session.dspAB.lastStagedCompareIntent
        #expect(secondIntent != firstIntent)
        #expect(secondIntent?.replayGainDb == -6.0)
        #expect(session.dspAB.abCompareToneGen == firstGen)

        var liveAfter = QuantapSourceToSinkLiveRun()
        session.dspAB.stageSourceToSinkControlAB(&liveAfter)
        #expect(liveAfter.abKind == liveBefore.abKind)
        #expect(liveAfter.abToneBypass == liveBefore.abToneBypass)
        #expect(liveAfter.compareToneGen == liveBefore.compareToneGen)

        // Transitioning -6.0 dB -> nil -> -4.0 dB on .bypass also avoids bumping abCompareToneGen.
        session.dsp.setActiveReplayGainDb(nil)
        session.reconcileCompareTone(rate: 48_000)
        #expect(session.dspAB.lastStagedCompareIntent?.replayGainDb == nil)
        #expect(session.dspAB.abCompareToneGen == firstGen)

        session.dsp.setActiveReplayGainDb(-4.0)
        session.reconcileCompareTone(rate: 48_000)
        #expect(session.dspAB.lastStagedCompareIntent?.replayGainDb == -4.0)
        #expect(session.dspAB.abCompareToneGen == firstGen)

        // Switching to a compare preset bumps gen once; subsequent RG changes on .preset do not rebuild.
        let presetA = DSPToneUserConfig(
            id: UUID(),
            name: "Preset A",
            curve: DSPToneCurve(on: true, trimDb: -1.0, bands: [], graphicNodes: [], convolution: nil)
        )
        let presetB = DSPToneUserConfig(
            id: UUID(),
            name: "Preset B",
            curve: DSPToneCurve(on: true, trimDb: -2.5, bands: [], graphicNodes: [], convolution: nil)
        )
        session.dsp.dspToneUserConfigs = [presetA, presetB]
        session.dspAB.dspABPEQSlot = .preset
        session.dspAB.dspABPEQPresetID = presetA.id
        session.reconcileCompareTone(rate: 48_000)
        let presetGen = session.dspAB.abCompareToneGen
        #expect(presetGen == firstGen &+ 1)

        session.dsp.setActiveReplayGainDb(nil)
        session.reconcileCompareTone(rate: 48_000)
        #expect(session.dspAB.lastStagedCompareIntent?.replayGainDb == nil)
        #expect(session.dspAB.abCompareToneGen == presetGen)

        session.dsp.setActiveReplayGainDb(-4.5)
        session.reconcileCompareTone(rate: 48_000)
        #expect(session.dspAB.lastStagedCompareIntent?.replayGainDb == -4.5)
        #expect(session.dspAB.abCompareToneGen == presetGen)

        // Changing compare preset or editing its curve must still bump gen and rebuild lane B.
        session.dspAB.dspABPEQPresetID = presetB.id
        session.reconcileCompareTone(rate: 48_000)
        #expect(session.dspAB.abCompareToneGen == presetGen &+ 1)

        session.dsp.dspToneUserConfigs[1].curve.trimDb = -3.5
        session.reconcileCompareTone(rate: 48_000)
        #expect(session.dspAB.abCompareToneGen == presetGen &+ 2)
    }

    @Test @MainActor
    func stageSourceToSinkControlABKeepsReplayGainActiveOnPEQBypass() {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        session.playbackEngine.switchSource(to: .localFiles)
        session.dsp.setIsUpsamplingEnabled(true)
        session.dspAB.abArmed = true
        session.dspAB.dspABInterpSlot = .live
        session.dspAB.dspABPEQSlot = .bypass
        session.dsp.setActiveReplayGainDb(-4.5)

        var liveWithRG = QuantapSourceToSinkLiveRun()
        session.dspAB.stageSourceToSinkControlAB(&liveWithRG)
        #expect(liveWithRG.abKind == Int32(quantapDSPABKindPEQCurve))
        #expect(liveWithRG.abToneBypass == 0)
        #expect(liveWithRG.compareToneGen >= 1)

        session.dsp.setActiveReplayGainDb(nil)
        var liveNoRG = QuantapSourceToSinkLiveRun()
        session.dspAB.stageSourceToSinkControlAB(&liveNoRG)
        #expect(liveNoRG.abKind == Int32(quantapDSPABKindPEQOff))
        #expect(liveNoRG.abToneBypass == 1)
        #expect(liveNoRG.compareToneGen == 0)
    }

    @Test @MainActor
    func compareToneIntentBumpsGenOnRateChangeForPEQBypassWithReplayGain() {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        session.playbackEngine.switchSource(to: .localFiles)
        session.dsp.setIsUpsamplingEnabled(true)
        session.dspAB.abArmed = true
        session.dspAB.dspABPEQSlot = .bypass
        session.dsp.setActiveReplayGainDb(-4.0)

        session.reconcileCompareTone(rate: 44_100)
        let firstGen = session.dspAB.abCompareToneGen
        #expect(session.dspAB.lastStagedCompareIntent?.sampleRate == 44_100)

        session.reconcileCompareTone(rate: 96_000)
        #expect(session.dspAB.lastStagedCompareIntent?.sampleRate == 96_000)
        #expect(session.dspAB.abCompareToneGen == firstGen &+ 1)
    }

    @Test func autoModeResolutionAndFallback() throws {
        let both = ReplayGainTags(trackGainDb: -7.0, albumGainDb: -4.5, trackPeak: 0.8, albumPeak: 0.85)
        #expect(ReplayGainMath.resolvedMode(mode: .auto, shuffleEnabled: false, adjacentSameAlbum: true) == .album)
        #expect(ReplayGainMath.resolvedMode(mode: .auto, shuffleEnabled: true, adjacentSameAlbum: true) == .track)
        #expect(ReplayGainMath.resolvedMode(mode: .auto, shuffleEnabled: false, adjacentSameAlbum: false) == .track)
        #expect(ReplayGainMath.resolvedMode(mode: .album, shuffleEnabled: true, adjacentSameAlbum: false) == .album)
        #expect(ReplayGainMath.resolvedMode(mode: .track, shuffleEnabled: false, adjacentSameAlbum: true) == .track)
        #expect(ReplayGainMath.resolvedMode(mode: .off, shuffleEnabled: false, adjacentSameAlbum: true) == .off)

        #expect(try abs(#require(ReplayGainMath.effectiveGainDb(mode: .auto, preventClipping: false, shuffleEnabled: false, adjacentSameAlbum: true, tags: both)) - -4.5) < 1e-9)
        #expect(try abs(#require(ReplayGainMath.effectiveGainDb(mode: .auto, preventClipping: false, shuffleEnabled: true, adjacentSameAlbum: true, tags: both)) - -7.0) < 1e-9)
        #expect(try abs(#require(ReplayGainMath.effectiveGainDb(mode: .auto, preventClipping: false, shuffleEnabled: false, adjacentSameAlbum: false, tags: both)) - -7.0) < 1e-9)

        let trackOnly = ReplayGainTags(trackGainDb: -6.0, albumGainDb: nil, trackPeak: 0.9, albumPeak: nil)
        #expect(try abs(#require(ReplayGainMath.effectiveGainDb(mode: .auto, preventClipping: false, shuffleEnabled: false, adjacentSameAlbum: true, tags: trackOnly)) - -6.0) < 1e-9)
        #expect(ReplayGainMode.auto.displayLabel == "Auto (Album / Track)")
        #expect(ReplayGainMode.auto.shortLabel == "Auto")
    }

    @Test @MainActor
    func albumSequenceDetectionAndLiveShuffleReactivity() throws {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        session.playbackEngine.switchSource(to: .localFiles)
        session.dsp.setIsUpsamplingEnabled(true)
        session.setReplayGainMode(.auto)
        let lib = session.localLibrary
        lib.persistsQueueState = false

        func makeItem(path: String, album: String, rg: ReplayGainTags, cueStart: Double? = nil) -> LocalQueueItem {
            let meta = LocalAudioTrackMetadata(
                title: "Track", artist: "Artist", album: album, albumArtist: "Artist",
                year: "2025", genre: "", trackNumber: 1, trackTotal: 2, discNumber: 1,
                coverData: nil, coverMime: "", replayGain: rg
            )
            let info = LocalAudioFileInfo(sampleRate: 44_100, bitsPerSample: 16, channels: 2, totalFrames: 44_100 * 60, codec: "FLAC")
            return LocalQueueItem(url: URL(fileURLWithPath: path), info: info, metadata: meta, cueStartSeconds: cueStart)
        }

        let rg = ReplayGainTags(trackGainDb: -7.0, albumGainDb: -4.5, trackPeak: 0.8, albumPeak: 0.85)
        let sameA = makeItem(path: "/a1.flac", album: " Kind of Blue ", rg: rg)
        let sameB = makeItem(path: "/a2.flac", album: "kind of blue", rg: rg)
        let other = makeItem(path: "/b1.flac", album: "Other Album", rg: rg)

        lib.queue = [sameA, sameB]
        lib.currentIndex = 0
        #expect(lib.isTrackInAlbumSequence(at: 0))
        #expect(lib.isTrackInAlbumSequence(at: 1))
        session.syncReplayGainForActiveTrack()
        #expect(try abs(#require(session.dsp.activeReplayGainDb) - -4.5) < 1e-9)

        lib.setShuffleEnabled(true)
        #expect(try abs(#require(session.dsp.activeReplayGainDb) - -7.0) < 1e-9)

        lib.setShuffleEnabled(false)
        #expect(try abs(#require(session.dsp.activeReplayGainDb) - -4.5) < 1e-9)

        lib.queue = [sameA, other]
        lib.currentIndex = 0
        #expect(!lib.isTrackInAlbumSequence(at: 0))
        #expect(!lib.isTrackInAlbumSequence(at: 1))
        session.syncReplayGainForActiveTrack()
        #expect(try abs(#require(session.dsp.activeReplayGainDb) - -7.0) < 1e-9)

        lib.queue = [
            makeItem(path: "/live.flac", album: "", rg: rg, cueStart: 0),
            makeItem(path: "/live.flac", album: "", rg: rg, cueStart: 120),
        ]
        #expect(lib.isTrackInAlbumSequence(at: 0))
        #expect(lib.isTrackInAlbumSequence(at: 1))

        lib.queue = [sameA]
        lib.currentIndex = 0
        #expect(!lib.isTrackInAlbumSequence(at: 0))
    }

    @Test @MainActor
    func preArmedNextTracksNextReplayGainWithoutRedundantSetNext() async throws {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        session.playbackEngine.switchSource(to: .localFiles)
        session.dsp.setIsUpsamplingEnabled(true)
        session.setReplayGainMode(.track)
        let lib = session.localLibrary
        lib.persistsQueueState = false

        let setNextCount = Mutex(0)
        let status = LocalFilePlaybackStatus(
            active: true, paused: false, formatSwitchPending: false, reachedEOF: false,
            sampleRate: 44_100, currentFrame: 100, totalFrames: 44_100 * 10, transitionGen: 1
        )
        lib.fileBridge = FilePlaybackControlBridge(
            start: { _, _, _, _, _, _, _, _, _, _, _, _ in true },
            stop: {},
            setPaused: { _ in },
            seek: { _ in true },
            reconfigure: { _, _, _, _, _ in true },
            advanceFormatSwitch: { _, _, _ in true },
            setNext: { _, _, _, _ in
                setNextCount.withLock { $0 += 1 }
                return true
            },
            status: { status }
        )

        func makeItem(path: String, album: String, rg: ReplayGainTags) -> LocalQueueItem {
            let meta = LocalAudioTrackMetadata(
                title: "Track", artist: "Artist", album: album, albumArtist: "Artist",
                year: "2025", genre: "", trackNumber: 1, trackTotal: 2, discNumber: 1,
                coverData: nil, coverMime: "", replayGain: rg
            )
            let info = LocalAudioFileInfo(sampleRate: 44_100, bitsPerSample: 16, channels: 2, totalFrames: 44_100 * 10, codec: "FLAC")
            return LocalQueueItem(url: URL(fileURLWithPath: path), info: info, metadata: meta)
        }

        let rgA = ReplayGainTags(trackGainDb: -6.0, albumGainDb: -4.0, trackPeak: 0.9, albumPeak: 0.95)
        let rgB = ReplayGainTags(trackGainDb: 3.0, albumGainDb: -2.0, trackPeak: 0.9, albumPeak: 0.95)
        lib.queue = [
            makeItem(path: "/a.flac", album: "Same", rg: rgA),
            makeItem(path: "/b.flac", album: "Same", rg: rgB),
        ]
        lib.currentIndex = 0
        let activeCfg = lib.currentPlaybackConfig(forSampleRate: 44_100, codec: "FLAC")
        lib.setPlaybackActive(playing: true, paused: false, config: activeCfg)
        lib.syncPreArmedNext()
        // Clip-safe positive track gain on B is capped to -20 * log10(0.9).
        let expectedCapped = -20.0 * log10(0.9)
        #expect(try abs(#require(lib.preArmedNext?.preGainDb) - expectedCapped) < 1e-6)
        await Task.yield()
        try? await Task.sleep(for: .milliseconds(30))
        let countAfterArm = setNextCount.withLock { $0 }
        #expect(countAfterArm == 1)

        // Switching ReplayGain mode updates preArmedNext.preGainDb without re-invoking setNext.
        session.setReplayGainMode(.album)
        #expect(lib.isPlaying)
        #expect(try abs(#require(lib.preArmedNext?.preGainDb) - -2.0) < 1e-6)
        session.setReplayGainPreventClipping(false)
        session.setReplayGainMode(.track)
        #expect(try abs(#require(lib.preArmedNext?.preGainDb) - 3.0) < 1e-6)
        session.setReplayGainMode(.off)
        #expect(lib.preArmedNext?.preGainDb == nil)
        #expect(lib.isPlaying)
        try? await Task.sleep(for: .milliseconds(30))
        #expect(setNextCount.withLock { $0 } == countAfterArm)
    }

    @Test @MainActor
    func mainNudgeImmediatelyTriggersFormatSwitchAndGaplessTransitionWithoutDisplayTimer() async {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        let prevNudge = SessionExecutionControl.active.onMainNudge
        defer {
            session.displayTimer?.invalidate()
            session.displayTimer = nil
            SessionExecutionControl.active.onMainNudge = prevNudge
        }
        session.analyser.startDisplayTimer()
        session.displayTimer?.invalidate()
        session.displayTimer = nil

        session.playbackEngine.switchSource(to: .localFiles)
        let lib = session.localLibrary
        lib.persistsQueueState = false

        let state = Mutex<(status: LocalFilePlaybackStatus, advanceCalls: Int)>((
            LocalFilePlaybackStatus(
                active: true, paused: false, formatSwitchPending: false, reachedEOF: false,
                sampleRate: 44_100, currentFrame: 100, totalFrames: 44_100 * 10, transitionGen: 1
            ),
            0
        ))
        lib.fileBridge = FilePlaybackControlBridge(
            start: { _, _, _, _, _, _, _, _, _, _, _, _ in true },
            stop: {},
            setPaused: { _ in },
            seek: { _ in true },
            reconfigure: { _, _, _, _, _ in true },
            advanceFormatSwitch: { _, _, _ in
                state.withLock { s in
                    s.advanceCalls += 1
                    s.status = LocalFilePlaybackStatus(
                        active: true, paused: false, formatSwitchPending: false, reachedEOF: false,
                        sampleRate: 96_000, currentFrame: 0, totalFrames: 96_000 * 10, transitionGen: 2
                    )
                }
                return true
            },
            setNext: { _, _, _, _ in true },
            status: { state.withLock(\.status) }
        )

        let info44 = LocalAudioFileInfo(sampleRate: 44_100, bitsPerSample: 16, channels: 2, totalFrames: 44_100 * 10, codec: "FLAC")
        let info96 = LocalAudioFileInfo(sampleRate: 96_000, bitsPerSample: 24, channels: 2, totalFrames: 96_000 * 10, codec: "FLAC")
        lib.queue = [
            LocalQueueItem(url: URL(fileURLWithPath: "/a44.flac"), info: info44, metadata: nil),
            LocalQueueItem(url: URL(fileURLWithPath: "/b44.flac"), info: info44, metadata: nil),
            LocalQueueItem(url: URL(fileURLWithPath: "/c96.flac"), info: info96, metadata: nil),
        ]
        lib.currentIndex = 0
        lib.setLastObservedTransitionGen(1)
        lib.setPlaybackActive(playing: true, paused: false, config: nil)

        // 1. Gapless transition nudges MainActor directly -> advances currentIndex immediately.
        state.withLock {
            $0.status = LocalFilePlaybackStatus(
                active: true, paused: false, formatSwitchPending: false, reachedEOF: false,
                sampleRate: 44_100, currentFrame: 12, totalFrames: 44_100 * 10, transitionGen: 2
            )
        }
        SessionExecutionControl.active.onMainNudge?()
        #expect(lib.currentIndex == 1)

        // 2. Format-switch pending nudges MainActor directly -> triggers advanceFormatSwitch without displayTimer.
        state.withLock {
            $0.status = LocalFilePlaybackStatus(
                active: true, paused: false, formatSwitchPending: true, reachedEOF: false,
                sampleRate: 44_100, currentFrame: 44_100 * 10, totalFrames: 44_100 * 10, transitionGen: 2
            )
        }
        SessionExecutionControl.active.onMainNudge?()
        for _ in 0..<50 {
            if lib.currentIndex == 2 { break }
            try? await Task.sleep(for: .milliseconds(10))
        }
        #expect(state.withLock(\.advanceCalls) == 1)
        #expect(lib.currentIndex == 2)
    }

    @Test @MainActor
    func repeatOneGaplessTransitionReArmsSetNextAndPreGain() async throws {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        let prevNudge = SessionExecutionControl.active.onMainNudge
        defer {
            session.displayTimer?.invalidate()
            session.displayTimer = nil
            SessionExecutionControl.active.onMainNudge = prevNudge
        }
        session.analyser.startDisplayTimer()
        session.displayTimer?.invalidate()
        session.displayTimer = nil

        session.playbackEngine.switchSource(to: .localFiles)
        session.dsp.setIsUpsamplingEnabled(true)
        session.setReplayGainMode(.track)
        let lib = session.localLibrary
        lib.persistsQueueState = false
        lib.repeatMode = .one

        let state = Mutex<(status: LocalFilePlaybackStatus, setNextPaths: [String?])>((
            LocalFilePlaybackStatus(
                active: true, paused: false, formatSwitchPending: false, reachedEOF: false,
                sampleRate: 44_100, currentFrame: 100, totalFrames: 44_100 * 10, transitionGen: 1
            ),
            []
        ))
        lib.fileBridge = FilePlaybackControlBridge(
            start: { _, _, _, _, _, _, _, _, _, _, _, _ in true },
            stop: {},
            setPaused: { _ in },
            seek: { _ in true },
            reconfigure: { _, _, _, _, _ in true },
            advanceFormatSwitch: { _, _, _ in true },
            setNext: { path, _, _, _ in
                state.withLock { $0.setNextPaths.append(path) }
                return true
            },
            status: { state.withLock(\.status) }
        )

        let rgA = ReplayGainTags(trackGainDb: -6.0, albumGainDb: -6.0, trackPeak: 0.8, albumPeak: 0.8)
        let meta = LocalAudioTrackMetadata(
            title: "Loop", artist: "Artist", album: "Single", albumArtist: "Artist",
            year: "2025", genre: "", trackNumber: 1, trackTotal: 1, discNumber: 1,
            coverData: nil, coverMime: "", replayGain: rgA
        )
        let info = LocalAudioFileInfo(sampleRate: 44_100, bitsPerSample: 16, channels: 2, totalFrames: 44_100 * 10, codec: "FLAC")
        lib.queue = [LocalQueueItem(url: URL(fileURLWithPath: "/loop.flac"), info: info, metadata: meta)]
        lib.currentIndex = 0
        lib.setLastObservedTransitionGen(1)
        let activeCfg = lib.currentPlaybackConfig(forSampleRate: 44_100, codec: "FLAC")
        lib.setPlaybackActive(playing: true, paused: false, config: activeCfg)
        session.syncReplayGainForActiveTrack()
        lib.syncPreArmedNext()
        try? await Task.sleep(for: .milliseconds(30))
        #expect(lib.isPlaying)
        #expect(state.withLock(\.setNextPaths) == ["/loop.flac"])
        #expect(try abs(#require(lib.preArmedNext?.preGainDb) - -6.0) < 1e-6)

        // After C++ gapless transition consumes mNext, MainActor must re-arm /loop.flac for the next repeat.
        state.withLock {
            $0.status = LocalFilePlaybackStatus(
                active: true, paused: false, formatSwitchPending: false, reachedEOF: false,
                sampleRate: 44_100, currentFrame: 8, totalFrames: 44_100 * 10, transitionGen: 2
            )
        }
        SessionExecutionControl.active.onMainNudge?()
        try? await Task.sleep(for: .milliseconds(30))
        #expect(lib.isPlaying)
        #expect(lib.currentIndex == 0)
        #expect(state.withLock(\.setNextPaths) == ["/loop.flac", "/loop.flac"])
        #expect(try abs(#require(lib.preArmedNext?.preGainDb) - -6.0) < 1e-6)
    }

    @Test @MainActor
    func adoptPromotedReplayGainUpdatesStoredGainAndRespectsEligibility() throws {
        let defaults = AppSettingsStore.defaults
        let savedGain = defaults.object(forKey: StreamSession.dsdPCMGainKey)
        let savedMode = defaults.object(forKey: StreamSession.replayGainModeKey)
        let savedSource = defaults.object(forKey: StreamSession.inputSourceKey)
        defer {
            for (key, value) in [
                (StreamSession.dsdPCMGainKey, savedGain),
                (StreamSession.replayGainModeKey, savedMode),
                (StreamSession.inputSourceKey, savedSource),
            ] {
                if let value {
                    defaults.set(value, forKey: key)
                } else {
                    defaults.removeObject(forKey: key)
                }
            }
        }

        let session = StreamSession(liveRuntimeWithoutHAL: true)
        session.playbackEngine.switchSource(to: .localFiles)
        session.dsp.setIsUpsamplingEnabled(true)
        session.setReplayGainMode(.auto)
        session.setDSDPCMGain(.db6)

        let tags = ReplayGainTags(trackGainDb: -6.5, albumGainDb: -3.5, trackPeak: 0.9, albumPeak: 0.9)
        session.adoptPromotedReplayGain(tags: tags, adjacentSameAlbum: true, isDecimatedDSD: false)
        #expect(try abs(#require(session.dsp.activeReplayGainDb) - -3.5) < 1e-9)
        #expect(session.dsp.activeDSDDSPBoostDb == 0)
        #expect(try abs(#require(session.activeTrackPreGainDb) - -3.5) < 1e-9)

        session.adoptPromotedReplayGain(tags: tags, adjacentSameAlbum: false, isDecimatedDSD: true)
        #expect(try abs(#require(session.dsp.activeReplayGainDb) - -6.5) < 1e-9)
        #expect(session.dsp.activeDSDDSPBoostDb == 6)
        #expect(try abs(#require(session.activeTrackPreGainDb) - -0.5) < 1e-9)

        session.adoptPromotedReplayGain(tags: nil, adjacentSameAlbum: false, isDecimatedDSD: false)
        #expect(session.dsp.activeReplayGainDb == nil)
        #expect(session.dsp.activeDSDDSPBoostDb == 0)
        #expect(session.activeTrackPreGainDb == nil)

        session.dsp.setIsUpsamplingEnabled(false)
        session.adoptPromotedReplayGain(tags: tags, adjacentSameAlbum: true, isDecimatedDSD: true)
        #expect(session.dsp.activeReplayGainDb == nil)
        #expect(session.dsp.activeDSDDSPBoostDb == 0)

        session.dsp.setIsUpsamplingEnabled(true)
        session.playbackEngine.switchSource(to: .appleMusic)
        session.adoptPromotedReplayGain(tags: tags, adjacentSameAlbum: true, isDecimatedDSD: true)
        #expect(session.dsp.activeReplayGainDb == nil)
        #expect(session.dsp.activeDSDDSPBoostDb == 0)
    }

    @Test @MainActor
    func gaplessTransitionAdoptsPromotedReplayGainAndReArmsFollowingTrack() async throws {
        let defaults = AppSettingsStore.defaults
        let savedMode = defaults.object(forKey: StreamSession.replayGainModeKey)
        let savedSource = defaults.object(forKey: StreamSession.inputSourceKey)
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        let prevNudge = SessionExecutionControl.active.onMainNudge
        defer {
            session.displayTimer?.invalidate()
            session.displayTimer = nil
            SessionExecutionControl.active.onMainNudge = prevNudge
            for (key, value) in [
                (StreamSession.replayGainModeKey, savedMode),
                (StreamSession.inputSourceKey, savedSource),
            ] {
                if let value {
                    defaults.set(value, forKey: key)
                } else {
                    defaults.removeObject(forKey: key)
                }
            }
        }
        session.analyser.startDisplayTimer()
        session.displayTimer?.invalidate()
        session.displayTimer = nil

        session.playbackEngine.switchSource(to: .localFiles)
        session.dsp.setIsUpsamplingEnabled(true)
        session.setReplayGainMode(.track)
        let lib = session.localLibrary
        lib.persistsQueueState = false
        lib.repeatMode = .off

        let state = Mutex<(status: LocalFilePlaybackStatus, setNextPaths: [String?])>((
            LocalFilePlaybackStatus(
                active: true, paused: false, formatSwitchPending: false, reachedEOF: false,
                sampleRate: 44_100, currentFrame: 100, totalFrames: 44_100 * 10, transitionGen: 1
            ),
            []
        ))
        lib.fileBridge = FilePlaybackControlBridge(
            start: { _, _, _, _, _, _, _, _, _, _, _, _ in true },
            stop: {},
            setPaused: { _ in },
            seek: { _ in true },
            reconfigure: { _, _, _, _, _ in true },
            advanceFormatSwitch: { _, _, _ in true },
            setNext: { path, _, _, _ in
                state.withLock { $0.setNextPaths.append(path) }
                return true
            },
            status: { state.withLock(\.status) }
        )

        func makeTrack(_ name: String, trackNum: Int, gainDb: Double) -> LocalQueueItem {
            let rg = ReplayGainTags(trackGainDb: gainDb, albumGainDb: gainDb, trackPeak: 0.8, albumPeak: 0.8)
            let meta = LocalAudioTrackMetadata(
                title: name, artist: "Artist", album: "Album", albumArtist: "Artist",
                year: "2025", genre: "", trackNumber: trackNum, trackTotal: 3, discNumber: 1,
                coverData: nil, coverMime: "", replayGain: rg
            )
            let info = LocalAudioFileInfo(
                sampleRate: 44_100, bitsPerSample: 16, channels: 2,
                totalFrames: 44_100 * 10, codec: "FLAC"
            )
            return LocalQueueItem(url: URL(fileURLWithPath: "/\(name).flac"), info: info, metadata: meta)
        }

        lib.queue = [
            makeTrack("trackA", trackNum: 1, gainDb: -7.0),
            makeTrack("trackB", trackNum: 2, gainDb: -2.5),
            makeTrack("trackC", trackNum: 3, gainDb: -4.0),
        ]
        lib.currentIndex = 0
        lib.setLastObservedTransitionGen(1)
        let activeCfg = lib.currentPlaybackConfig(forSampleRate: 44_100, codec: "FLAC")
        lib.setPlaybackActive(playing: true, paused: false, config: activeCfg)
        session.syncReplayGainForActiveTrack()
        lib.syncPreArmedNext()
        try? await Task.sleep(for: .milliseconds(30))
        #expect(try abs(#require(session.dsp.activeReplayGainDb) - -7.0) < 1e-6)
        #expect(state.withLock(\.setNextPaths) == ["/trackB.flac"])
        #expect(try abs(#require(lib.preArmedNext?.preGainDb) - -2.5) < 1e-6)

        state.withLock {
            $0.status = LocalFilePlaybackStatus(
                active: true, paused: false, formatSwitchPending: false, reachedEOF: false,
                sampleRate: 44_100, currentFrame: 8, totalFrames: 44_100 * 10, transitionGen: 2
            )
        }
        SessionExecutionControl.active.onMainNudge?()
        try? await Task.sleep(for: .milliseconds(30))
        #expect(lib.currentIndex == 1)
        #expect(try abs(#require(session.dsp.activeReplayGainDb) - -2.5) < 1e-6)
        #expect(try abs(#require(session.activeTrackPreGainDb) - -2.5) < 1e-6)
        #expect(state.withLock(\.setNextPaths) == ["/trackB.flac", "/trackC.flac"])
        #expect(try abs(#require(lib.preArmedNext?.preGainDb) - -4.0) < 1e-6)
    }
}
