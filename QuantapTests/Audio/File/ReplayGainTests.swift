import Foundation
@testable import Quantap
import Testing

@Suite("ReplayGain")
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
    func compareToneIntentTracksReplayGainChanges() {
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

        session.dsp.setActiveReplayGainDb(-6.0)
        session.reconcileCompareTone(rate: 48_000)
        let secondIntent = session.dspAB.lastStagedCompareIntent
        #expect(secondIntent != firstIntent)
        #expect(secondIntent?.replayGainDb == -6.0)
        #expect(session.dspAB.abCompareToneGen == firstGen &+ 1)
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
}
