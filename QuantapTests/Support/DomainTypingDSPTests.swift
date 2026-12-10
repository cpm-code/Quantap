import CoreAudio
@testable import Quantap
import XCTest

extension DomainTypingTests {
    func testDSPOutputPickNormalAndOutliers() throws {
        XCTAssertEqual(DSPOutputPick.allCases, [.follow, .bits24, .bits32])
        XCTAssertEqual(DSPOutputPick.allCases.map(\.rawValue), [0, 24, 32])
        XCTAssertEqual(DSPOutputPick.follow.rawValue, DSPOutputDepth.followSink)
        XCTAssertTrue(DSPOutputPick.follow.isFollow)
        XCTAssertFalse(DSPOutputPick.bits24.isFollow)
        XCTAssertFalse(DSPOutputPick.bits32.isFollow)
        for pick in DSPOutputPick.allCases {
            XCTAssertEqual(DSPOutputPick(rawValue: pick.rawValue), pick)
            XCTAssertEqual(DSPOutputPick.clamped(pick.rawValue), pick)
            XCTAssertEqual(pick.storedInt, pick.rawValue)
            XCTAssertEqual(DSPOutputDepth.isFollow(pick), pick.isFollow)
            XCTAssertEqual(DSPOutputDepth.isFollow(pick.rawValue), pick.isFollow)
            let data = try JSONEncoder().encode(pick)
            XCTAssertEqual(try JSONDecoder().decode(DSPOutputPick.self, from: data), pick)
            XCTAssertEqual(try JSONDecoder().decode(Int.self, from: data), pick.rawValue)
        }
        let invalid = [Int.min, -1, 1, 8, 16, 48, 64, Int.max]
        for raw in invalid {
            XCTAssertEqual(DSPOutputPick.clamped(raw), .follow, "\(raw)")
        }
        XCTAssertEqual(try JSONDecoder().decode(DSPOutputPick.self, from: Data("0".utf8)), .follow)
        XCTAssertEqual(try JSONDecoder().decode(DSPOutputPick.self, from: Data("24".utf8)), .bits24)
        XCTAssertEqual(try JSONDecoder().decode(DSPOutputPick.self, from: Data("32".utf8)), .bits32)
        XCTAssertEqual(DSPOutputPick.clamped(0, rendererMax: 32), .follow)
        XCTAssertEqual(DSPOutputPick.clamped(24, rendererMax: 32), .bits24)
        XCTAssertEqual(DSPOutputPick.clamped(32, rendererMax: 32), .bits32)
        XCTAssertEqual(DSPOutputPick.clamped(32, rendererMax: 24), .bits24)
        XCTAssertEqual(DSPOutputPick.clamped(16, rendererMax: 32), .bits32, "DSP floor is 24, so 16 falls through to 32")
        XCTAssertEqual(DSPOutputPick.clamped(99, rendererMax: 24), .bits24, "out-of-range numbered pick clamps to the sink max")
    }

    /// DACWirePick: legal cases + JSON + clamp outliers against advertised.
    func testDACWirePickNormalAndOutliers() throws {
        XCTAssertEqual(DACWirePick.allCases, [.follow, .bits16, .bits24, .bits32])
        XCTAssertEqual(DACWirePick.allCases.map(\.rawValue), [0, 16, 24, 32])
        XCTAssertEqual(DACWirePick.follow.rawValue, DACPhysicalDepth.followInput)
        XCTAssertTrue(DACWirePick.follow.isFollow)
        for pick in DACWirePick.allCases {
            XCTAssertEqual(DACWirePick(rawValue: pick.rawValue), pick)
            XCTAssertEqual(DACWirePick.clamped(pick.rawValue), pick)
            XCTAssertEqual(DACPhysicalDepth.isFollow(pick), pick.isFollow)
        }
        for raw in [Int.min, -1, 8, 12, 20, 48, Int.max] {
            XCTAssertEqual(DACWirePick.clamped(raw), .follow, "\(raw)")
        }
        for pick in DACWirePick.allCases {
            let data = try JSONEncoder().encode(pick)
            XCTAssertEqual(try JSONDecoder().decode(DACWirePick.self, from: data), pick)
            XCTAssertEqual(try JSONDecoder().decode(Int.self, from: data), pick.rawValue)
        }
        let advertised = [16, 24, 32]
        XCTAssertEqual(DACWirePick.clamped(0, advertised: advertised, packedBits: 24), .follow)
        XCTAssertEqual(DACWirePick.clamped(24, advertised: advertised, packedBits: 24), .bits24)
        XCTAssertEqual(DACWirePick.clamped(32, advertised: advertised, packedBits: 24), .bits32)
        XCTAssertEqual(
            DACWirePick.clamped(16, advertised: advertised, packedBits: 24),
            .bits32,
            "16 is not a legal wire for packed 24"
        )
        XCTAssertEqual(
            DACWirePick.clamped(16, advertised: [24, 32], packedBits: 24),
            DACWirePick.clamped(
                DACPhysicalDepth.clamp(16, advertised: [24, 32], packedBits: 24)
            )
        )
    }

    func testPackedPipeDepthInputsMatchesFiveArgPackedDepth() {
        let inputs = PackedPipeDepthInputs(musicBits: 16, dspOn: true, always24: true, rendererMax: 32, dspOutputBits: 24)
        XCTAssertEqual(inputs.packedDepth, PackedPipe.packedDepth(
            musicBits: 16,
            dspOn: true,
            always24: true,
            rendererMax: 32,
            dspOutputBits: 24
        ))
        XCTAssertEqual(inputs.handoffDepth, PackedPipe.handoffDepth(
            nativeBits: 16,
            dspOn: true,
            lock24: true,
            rendererMax: 32,
            dspOutputBits: 24
        ))
        XCTAssertEqual(inputs.packedDepth, inputs.handoffDepth)
        XCTAssertEqual(PackedPipe.packedDepth(inputs), inputs.packedDepth)
    }

    func testReclockSnapshotMatchingDefault() {
        XCTAssertEqual(ReclockSnapshot.matching.phase, .matching)
        XCTAssertEqual(ReclockSnapshot.matching.generation, 0)
        XCTAssertEqual(ReclockSnapshot.matching.targetRate, 0, accuracy: 0)
        let gate = ReclockGate()
        XCTAssertEqual(gate.snapshot(), .matching)
        let gen = gate.bumpGeneration()
        let snap = gate.snapshot()
        XCTAssertEqual(snap.generation, gen)
        XCTAssertEqual(snap.phase, .matching)
        XCTAssertTrue(gate.beginReclocking(targetRate: 96_000, generation: gen))
        let hunting = gate.snapshot()
        XCTAssertEqual(hunting.phase, .reclocking)
        XCTAssertEqual(hunting.targetRate, 96_000, accuracy: 0)
        XCTAssertEqual(hunting.generation, gen)
    }

    func testBitExactPlayFactsAndMusicBannerCases() {
        XCTAssertEqual(BitExactMusicBanner.allCases, [.pauseBeforePlay, .pauseBeforeStop, .doNotStart, .startIngestFirst])
        for banner in BitExactMusicBanner.allCases {
            switch banner {
            case .pauseBeforePlay:
                XCTAssertEqual(banner.text, BitExactMusicBanner.pauseBeforePlay)
                XCTAssertTrue(banner.urgent)
            case .pauseBeforeStop:
                XCTAssertEqual(banner.text, BitExactMusicBanner.pauseBeforeStop)
                XCTAssertTrue(banner.urgent)
            case .doNotStart:
                XCTAssertEqual(banner.text, BitExactMusicBanner.doNotStart)
                XCTAssertFalse(banner.urgent)
            case .startIngestFirst:
                XCTAssertEqual(banner.text, BitExactMusicBanner.startIngestFirst)
                XCTAssertTrue(banner.urgent)
            @unknown default:
                XCTFail("banner \(banner)")
            }
        }

        let open = BitExactPlayFacts(
            ingestOn: true,
            musicPlaying: false,
            holdCause: .none,
            isLocalDACMode: true,
            localDACLive: true,
            usbVolume: true,
            integerClient: true,
            integerDeclined: false
        )
        var holding = open
        holding.holdCause = .waitExpired
        XCTAssertEqual(BitExactPlayGate.block(holding), .localDACHoldExpired)
        XCTAssertEqual(BitExactPlayGate.disabledReason(holding), LocalDACHoldCause.waitExpired.playReason)
        XCTAssertNil(BitExactPlayGate.block(open))
        XCTAssertTrue(BitExactPlayGate.mayBegin(open))
        XCTAssertEqual(BitExactPlayGate.disabledReason(open), "")

        var music = open
        music.musicPlaying = true
        XCTAssertEqual(BitExactPlayGate.block(music), .musicPlaying)
        XCTAssertFalse(BitExactPlayGate.mayBegin(music))
        XCTAssertEqual(BitExactPlayGate.disabledReason(music), BitExactPlayGate.reason(.musicPlaying))
    }

    func testTapCadenceReadyFromSnapshot() {
        let live = TapCadenceSnapshot(measuredHz: StreamFormat.cdRate, lost: false)
        let ready = live.ready(wantHz: StreamFormat.cdRate)
        XCTAssertTrue(ready.matches)
        XCTAssertFalse(ready.lost)
        XCTAssertEqual(ready.measuredHz, StreamFormat.cdRate, accuracy: 0)
        XCTAssertEqual(ready.wantHz, StreamFormat.cdRate, accuracy: 0)
        XCTAssertTrue(MixHuntReady.localDACMayUnmute(ready))
        XCTAssertTrue(MixHuntReady.localDACMayUnmute(ready))

        let lost = TapCadenceSnapshot(measuredHz: StreamFormat.cdRate, lost: true).ready(wantHz: StreamFormat.cdRate)
        XCTAssertFalse(lost.matches)
        XCTAssertTrue(lost.lost)
        XCTAssertFalse(MixHuntReady.localDACMayUnmute(lost))

        let subFloor = TapCadenceSnapshot(measuredHz: 7_999, lost: false).ready(wantHz: StreamFormat.cdRate)
        XCTAssertFalse(subFloor.matches)
        XCTAssertFalse(MixHuntReady.localDACMayUnmute(subFloor))

        let mismatch = TapCadenceSnapshot(measuredHz: StreamFormat.dvdRate, lost: false).ready(wantHz: StreamFormat.cdRate)
        XCTAssertFalse(mismatch.matches)
        XCTAssertFalse(MixHuntReady.localDACMayUnmute(mismatch))

        // wantHz is sanitized — property + match use the clamped file rate.
        let badWant = TapCadenceSnapshot(measuredHz: StreamFormat.cdRate, lost: false).ready(wantHz: 7_999)
        XCTAssertEqual(badWant.wantHz, StreamFormat.sanitizedRate(7_999), accuracy: 0)
        XCTAssertEqual(badWant.wantHz, StreamFormat.cdRate, accuracy: 0)
        XCTAssertTrue(badWant.matches, "sub-floor want sanitizes to 44.1 and can match measured 44.1")
        let badWantMiss = TapCadenceSnapshot(measuredHz: 96_000, lost: false).ready(wantHz: 7_999)
        XCTAssertEqual(badWantMiss.wantHz, StreamFormat.cdRate, accuracy: 0)
        XCTAssertFalse(badWantMiss.matches)
        let nanWant = TapCadenceSnapshot(measuredHz: 96_000, lost: false).ready(wantHz: .nan)
        XCTAssertEqual(nanWant.wantHz, StreamFormat.sanitizedRate(.nan), accuracy: 0)
        XCTAssertEqual(nanWant.wantHz, StreamFormat.cdRate, accuracy: 0)
        XCTAssertFalse(nanWant.matches)

        // Software leave-named: MixSwitchPlaybackFacts deleted — Native map.
        let keep = MixSwitchPlaybackAction.from(unmute: MixHuntReady.localDACMayUnmute(ready))
        XCTAssertEqual(keep, .keepPlaying)
        XCTAssertEqual(MixSwitchPlaybackAction.from(unmute: MixHuntReady.localDACMayUnmute(lost)), .holdMuted)
        XCTAssertEqual(MixSwitchPlaybackAction.from(unmute: MixHuntReady.localDACMayUnmute(ready), silent: true), .restoreLevel)
        XCTAssertEqual(
            MixSwitchPlaybackAction.from(unmute: MixHuntReady.localDACMayUnmute(ready), outputLive: false, dacRendering: false),
            .restampOutput
        )
        XCTAssertEqual(
            Set([
                keep,
                MixSwitchPlaybackAction.from(unmute: MixHuntReady.localDACMayUnmute(lost)),
                MixSwitchPlaybackAction.from(unmute: MixHuntReady.localDACMayUnmute(ready), silent: true),
                MixSwitchPlaybackAction.from(unmute: MixHuntReady.localDACMayUnmute(ready), outputLive: false, dacRendering: false),
            ]),
            Set(MixSwitchPlaybackAction.allCases)
        )
    }
}

extension DomainTypingTests {
    func testUPnPSOAPActionEverySpecTokenEmptyNoneAndOther() {
        XCTAssertEqual(UPnPSOAPAction.soapCases.count, 24)
        let soaps = UPnPSOAPAction.soapCases.map(\.soap)
        XCTAssertEqual(Set(soaps).count, soaps.count)
        XCTAssertEqual(UPnPSOAPAction.parse(""), .none)
        XCTAssertEqual(UPnPSOAPAction.parse("  "), .none)
        XCTAssertEqual(UPnPSOAPAction.none.soap, "")
        for action in UPnPSOAPAction.soapCases {
            XCTAssertEqual(UPnPSOAPAction.parse(action.soap), action, action.soap)
            XCTAssertEqual(UPnPSOAPAction.parse("  \(action.soap)  "), action)
        }
        XCTAssertEqual(UPnPSOAPAction.parse("extra"), .other("extra"))
        XCTAssertEqual(UPnPSOAPAction.parse(" extra "), .other(" extra "))
        XCTAssertEqual(UPnPSOAPAction.parse("play"), .other("play"))
        XCTAssertEqual(UPnPSOAPAction.parse("Play").soap, "Play")
        let queries: Set<UPnPSOAPAction> = [.browse, .search]
        for action in UPnPSOAPAction.soapCases {
            XCTAssertEqual(action.isContentDirectoryQuery, queries.contains(action), "\(action)")
        }
        XCTAssertFalse(UPnPSOAPAction.none.isContentDirectoryQuery)
        XCTAssertFalse(UPnPSOAPAction.other("Browse").isContentDirectoryQuery)
        XCTAssertFalse(UPnPSOAPAction.getSystemUpdateID.isContentDirectoryQuery)
        let noops: Set<UPnPSOAPAction> = [
            .getDeviceCapabilities, .getTransportSettings, .getMediaInfo, .seek, .next, .previous,
        ]
        for action in UPnPSOAPAction.soapCases {
            XCTAssertEqual(action.isAVTransportNoop, noops.contains(action), "\(action)")
        }
        XCTAssertFalse(UPnPSOAPAction.none.isAVTransportNoop)
        XCTAssertFalse(UPnPSOAPAction.play.isAVTransportNoop)
        XCTAssertFalse(UPnPSOAPAction.other("Seek").isAVTransportNoop)
        XCTAssertEqual(UPnPSOAPAction.parse("GetSearchCapabilities"), .getSearchCapabilities)
        XCTAssertEqual(UPnPSOAPAction.parse("GetSortCapabilities"), .getSortCapabilities)
        XCTAssertFalse(UPnPSOAPAction.none.isSOAPWire)
        XCTAssertFalse(UPnPSOAPAction.other("Seek").isSOAPWire)
        XCTAssertNil(UPnPSOAPAction.none.wireName)
        XCTAssertNil(UPnPSOAPAction.other("X_Vendor").wireName)
        for action in UPnPSOAPAction.soapCases {
            XCTAssertTrue(action.isSOAPWire, action.soap)
            XCTAssertEqual(action.wireName, action.soap)
        }
        XCTAssertEqual(DMRTransportState.other("RECORDING").soap, "RECORDING")
        XCTAssertEqual(DMRTransportState.other("RECORDING").soapWire, "STOPPED")
        XCTAssertEqual(DMRTransportState.playing.soapWire, "PLAYING")
        for state in DMRTransportState.soapCases {
            XCTAssertEqual(state.soapWire, state.soap, state.soap)
        }
    }

    func testDSPRemoteRendererMenuParseLeftoverTagsAndTypedIdentity() {
        XCTAssertEqual(DSPRemoteRendererMenuSelection.parse("off"), .off)
        for mode in DSPMultiplierMode.allCases {
            XCTAssertEqual(DSPRemoteRendererMenuSelection.parse(mode.menuTag), .mode(mode), mode.menuTag)
            XCTAssertEqual(DSPRemoteRendererMenuSelection.mode(mode).tag, mode.menuTag)
        }
        XCTAssertEqual(DSPRemoteRendererMenuSelection.parse("1"), .mode(.auto))
        XCTAssertEqual(DSPRemoteRendererMenuSelection.parse("32"), .mode(.auto))
        XCTAssertEqual(DSPRemoteRendererMenuSelection.parse("-1"), .mode(.auto))
        XCTAssertNil(DSPRemoteRendererMenuSelection.parse("nope"))
        XCTAssertNil(DSPRemoteRendererMenuSelection.parse("off "))
        XCTAssertNil(DSPRemoteRendererMenuSelection.parse(""))
        XCTAssertEqual(DSPRemoteRendererMenuSelection.off.tag, "off")
        XCTAssertNotEqual(DSPRemoteRendererMenuSelection.off, DSPRemoteRendererMenuSelection.mode(.auto))
    }

    func testRemoteRendererPCMMenusParseLeftoverTagsIdentityAndLegalBits() {
        XCTAssertEqual(RemoteRendererPCMRateMenuSelection.parse("choose"), .choose)
        XCTAssertEqual(RemoteRendererPCMRateMenuSelection.parse("44100"), .hertz(StreamFormat.cdRateHz))
        XCTAssertEqual(RemoteRendererPCMRateMenuSelection.parse("44100.4"), .hertz(StreamFormat.cdRateHz))
        XCTAssertEqual(RemoteRendererPCMRateMenuSelection.parse("0"), .hertz(0))
        XCTAssertNil(RemoteRendererPCMRateMenuSelection.parse("nope"))
        XCTAssertNil(RemoteRendererPCMRateMenuSelection.parse("-1"))
        XCTAssertNil(RemoteRendererPCMRateMenuSelection.parse("nan"))
        XCTAssertNil(RemoteRendererPCMRateMenuSelection.parse("inf"))
        XCTAssertNil(RemoteRendererPCMRateMenuSelection.parse(""))
        XCTAssertEqual(RemoteRendererPCMRateMenuSelection.parse("+96000"), .hertz(96_000))
        XCTAssertEqual(RemoteRendererPCMRateMenuSelection.choose.tag, "choose")
        XCTAssertEqual(RemoteRendererPCMRateMenuSelection.hertz(96_000).tag, "96000")
        XCTAssertEqual(RemoteRendererPCMRateMenuSelection.choose, RemoteRendererPCMRateMenuSelection.choose)
        XCTAssertNotEqual(RemoteRendererPCMRateMenuSelection.choose, RemoteRendererPCMRateMenuSelection.hertz(StreamFormat.cdRateHz))
        XCTAssertEqual(
            Set([RemoteRendererPCMRateMenuSelection.choose, .hertz(StreamFormat.cdRateHz), .hertz(StreamFormat.cdRateHz)]).count,
            2
        )

        XCTAssertEqual(RemoteRendererPCMDepthMenuSelection.legalBits, [16, 24, 32])
        XCTAssertEqual(RemoteRendererPCMDepthMenuSelection.parse("choose"), .choose)
        XCTAssertEqual(RemoteRendererPCMDepthMenuSelection.parse("16"), .bits(16))
        XCTAssertEqual(RemoteRendererPCMDepthMenuSelection.parse("24"), .bits(24))
        XCTAssertEqual(RemoteRendererPCMDepthMenuSelection.parse("32"), .bits(32))
        XCTAssertEqual(RemoteRendererPCMDepthMenuSelection.parse("20"), .bits(StreamFormat.pcmWidth(20)))
        XCTAssertEqual(RemoteRendererPCMDepthMenuSelection.parse("8"), .bits(16))
        XCTAssertEqual(RemoteRendererPCMDepthMenuSelection.parse("0"), .bits(16))
        XCTAssertEqual(RemoteRendererPCMDepthMenuSelection.parse("-1"), .bits(16))
        XCTAssertEqual(RemoteRendererPCMDepthMenuSelection.parse("31"), .bits(24))
        XCTAssertEqual(RemoteRendererPCMDepthMenuSelection.parse("33"), .bits(32))
        XCTAssertNil(RemoteRendererPCMDepthMenuSelection.parse("24.9"))
        XCTAssertNil(RemoteRendererPCMDepthMenuSelection.parse("nope"))
        XCTAssertNil(RemoteRendererPCMDepthMenuSelection.parse("24 "))
        XCTAssertNil(RemoteRendererPCMDepthMenuSelection.parse(""))
        XCTAssertEqual(RemoteRendererPCMDepthMenuSelection.choose.tag, "choose")
        XCTAssertEqual(RemoteRendererPCMDepthMenuSelection.bits(24).tag, "24")
        XCTAssertNotEqual(RemoteRendererPCMDepthMenuSelection.choose, RemoteRendererPCMDepthMenuSelection.bits(16))
        for bits in RemoteRendererPCMDepthMenuSelection.legalBits {
            XCTAssertEqual(RemoteRendererPCMDepthMenuSelection.parse(String(bits)), .bits(bits), "\(bits)")
            XCTAssertEqual(RemoteRendererPCMDepthMenuSelection.bits(bits).tag, String(bits))
        }
    }

    func testAppleMusicBundleMatchesExactIDOrAppleBundleNamedMusic() {
        XCTAssertEqual(AppleMusicBundle.allCases.map(\.rawValue), ["com.apple.Music", "com.apple.Music.Mac", "com.apple.iTunes"])
        for bundle in AppleMusicBundle.allCases {
            XCTAssertTrue(AppleMusicBundle.matches(bundle.rawValue), bundle.rawValue)
            XCTAssertTrue(AppleMusicBundle.matches(bundleID: bundle.rawValue, localizedName: nil), bundle.rawValue)
        }
        XCTAssertFalse(AppleMusicBundle.matches(nil))
        XCTAssertFalse(AppleMusicBundle.matches(""))
        XCTAssertFalse(AppleMusicBundle.matches("com.apple.Safari"))
        XCTAssertFalse(AppleMusicBundle.matches("com.apple.music"), "bundle IDs are exact, not case-folded")
        XCTAssertTrue(AppleMusicBundle.matches(bundleID: "com.apple.Music", localizedName: "Safari"), "exact ID wins")

        // Fallback: an Apple bundle whose localized name is “Music” (renamed / future ID).
        XCTAssertTrue(AppleMusicBundle.matches(bundleID: "com.apple.Music.next", localizedName: "Music"))
        XCTAssertEqual(AppleMusicBundle.applePrefix, "com.apple.")

        // The tap targets this PID — nothing fuzzy may match.
        XCTAssertFalse(AppleMusicBundle.matches(bundleID: nil, localizedName: "Music"), "no bundle ID, no tap")
        XCTAssertFalse(AppleMusicBundle.matches(bundleID: "com.third.MusicPlayer", localizedName: nil))
        XCTAssertFalse(AppleMusicBundle.matches(bundleID: "com.third.MusicPlayer", localizedName: "Music"), "third-party named Music")
        XCTAssertFalse(AppleMusicBundle.matches(bundleID: "X-MUSIC-Y", localizedName: nil))
        XCTAssertFalse(AppleMusicBundle.matches(bundleID: "com.apple.Safari", localizedName: "music"), "name is case-sensitive")
        XCTAssertFalse(AppleMusicBundle.matches(bundleID: "com.apple.Safari", localizedName: "iTunes"))
        XCTAssertFalse(AppleMusicBundle.matches(bundleID: "com.apple.Safari", localizedName: "Safari"))
        XCTAssertFalse(AppleMusicBundle.matches(bundleID: "com.apple.Safari", localizedName: nil))
        XCTAssertFalse(AppleMusicBundle.matches(bundleID: nil, localizedName: nil))
        XCTAssertFalse(AppleMusicBundle.matches(bundleID: "", localizedName: "Music"))
    }

    func testMusicPlayerStateParseOrderPlayingAndRecognizedTokens() {
        XCTAssertEqual(MusicPlayerState.knownCases.count, 7)
        XCTAssertEqual(Set(MusicPlayerState.knownCases).count, MusicPlayerState.knownCases.count)
        XCTAssertEqual(MusicPlayerState.parse("paused"), .paused)
        XCTAssertEqual(MusicPlayerState.parse("paused playing"), .paused)
        XCTAssertEqual(MusicPlayerState.parse("stopped"), .stopped)
        XCTAssertEqual(MusicPlayerState.parse("stopping"), .stopped)
        XCTAssertEqual(MusicPlayerState.parse("true"), .boolTrue)
        XCTAssertEqual(MusicPlayerState.parse("YES"), .boolTrue)
        XCTAssertEqual(MusicPlayerState.parse("1"), .boolTrue)
        XCTAssertEqual(MusicPlayerState.parse("false"), .boolFalse)
        XCTAssertEqual(MusicPlayerState.parse("no"), .boolFalse)
        XCTAssertEqual(MusicPlayerState.parse("0"), .boolFalse)
        XCTAssertEqual(MusicPlayerState.parse("playing"), .playing)
        XCTAssertEqual(MusicPlayerState.parse("play"), .playing)
        XCTAssertEqual(MusicPlayerState.parse("now playing"), .playing)
        XCTAssertEqual(MusicPlayerState.parse("fast forwarding"), .fastForwarding)
        XCTAssertEqual(MusicPlayerState.parse("rewinding"), .rewinding)
        XCTAssertEqual(MusicPlayerState.parse("rewind"), .rewinding)
        XCTAssertEqual(MusicPlayerState.parse(" FAST "), .fastForwarding)
        XCTAssertEqual(MusicPlayerState.parse("PLAYING"), .playing)
        XCTAssertEqual(MusicPlayerState.parse("stoppable"), .stopped)
        XCTAssertEqual(MusicPlayerState.parse("unpaused"), .paused)
        XCTAssertEqual(MusicPlayerState.parse(""), .other(""))
        XCTAssertEqual(MusicPlayerState.parse("   "), .other("   "))
        XCTAssertEqual(MusicPlayerState.parse("unknown"), .other("unknown"))

        let playing: Set<MusicPlayerState> = [.playing, .fastForwarding, .rewinding, .boolTrue]
        for state in MusicPlayerState.knownCases {
            XCTAssertEqual(state.isPlaying, playing.contains(state), "\(state)")
        }
        XCTAssertFalse(MusicPlayerState.other("playing").isPlaying)
        XCTAssertFalse(MusicPlayerState.other("true").isPlaying)
        let leftovers = [
            "playing", "paused", "stopped", "true", "false", "fast", "rewind", "nope", "", "  ",
        ]
        for raw in leftovers {
            XCTAssertEqual(MusicAppleScript.isPlayerPlaying(raw), MusicPlayerState.parse(raw).isPlaying, raw)
        }
        XCTAssertTrue(MusicAppleScript.isPlayerPlaying("playing"))
        XCTAssertFalse(MusicAppleScript.isPlayerPlaying("paused"))
        XCTAssertFalse(MusicAppleScript.isPlayerPlaying(""))
        let recognized: Set<MusicPlayerState> = [
            .playing, .paused, .stopped, .fastForwarding, .rewinding,
        ]
        for state in MusicPlayerState.knownCases {
            XCTAssertEqual(state.isRecognizedPlayerToken, recognized.contains(state), "\(state)")
        }
        XCTAssertFalse(MusicPlayerState.other("playing").isRecognizedPlayerToken)
        XCTAssertFalse(MusicPlayerState.boolTrue.isRecognizedPlayerToken)
        XCTAssertFalse(MusicPlayerState.boolFalse.isRecognizedPlayerToken)
    }
}

/// Test-only reads of the Music rate C exports the app calls from C++.
extension NowPlayingTrack {
    func loopbackDriveRate() -> Double? {
        var out = 0.0
        let ok = kind.withCString {
            quantap_music_loopback_drive_rate(
                $0, sampleRate != nil ? 1 : 0, sampleRate ?? 0, bitRate != nil ? 1 : 0, Int32(bitRate ?? 0),
                probedBitDepth != nil ? 1 : 0, Int32(probedBitDepth ?? 0), probedSampleRate != nil ? 1 : 0,
                probedSampleRate ?? 0, &out
            )
        }
        return ok != 0 ? out : nil
    }

    func inferredFormat() -> StreamFormat {
        var out = QuantapInferredFormat()
        kind.withCString {
            quantap_music_inferred_format(
                $0, sampleRate != nil ? 1 : 0, sampleRate ?? 0, bitRate != nil ? 1 : 0, Int32(bitRate ?? 0),
                probedBitDepth != nil ? 1 : 0, Int32(probedBitDepth ?? 0), probedSampleRate != nil ? 1 : 0,
                probedSampleRate ?? 0, &out
            )
        }
        return StreamFormat(sampleRate: out.sampleRate, bitDepth: Int(out.bitDepth), channels: Int(out.channels))
    }

    static func resolvedSampleRate(
        file: Double?, appleScript: Double?, decoder: Double?, bitDepth: Int?, kind: String
    ) -> Double {
        kind.withCString {
            quantap_music_resolved_sample_rate(
                file != nil ? 1 : 0, file ?? 0, appleScript != nil ? 1 : 0, appleScript ?? 0,
                decoder != nil ? 1 : 0, decoder ?? 0, bitDepth != nil ? 1 : 0, Int32(bitDepth ?? 0), $0
            )
        }
    }

    static func normalizeRate(_ rate: Double?) -> Double? {
        var out = 0.0
        guard quantap_music_normalize_rate(rate != nil ? 1 : 0, rate ?? 0, &out) != 0 else { return nil }
        return out
    }
}

extension MusicAppleScript {
    static func isPlayerPlaying(_ raw: String) -> Bool {
        MusicPlayerState.parse(raw).isPlaying
    }
}

extension QuantapMusicPlayerState {
    var isRecognizedPlayerToken: Bool {
        quantap_music_player_state_is_recognized(kind) != 0
    }
}

extension QuantapMusicPlayerState {
    static func other(_ raw: String) -> MusicPlayerState {
        var out = QuantapMusicPlayerState()
        out.kind = Int32(quantapMusicPlayerStateOther)
        let bytes = Array(raw.utf8CString)
        bytes.withUnsafeBytes { src in
            withUnsafeMutableBytes(of: &out.otherBuf) { dst in
                let n = min(src.count, dst.count)
                if n > 0 { dst.copyBytes(from: UnsafeRawBufferPointer(rebasing: src.prefix(n))) }
                dst[n < dst.count ? n : max(dst.count - 1, 0)] = 0
            }
        }
        return out
    }
}

// Test-only views on C door exports; production calls the doors directly.

extension UPnPSOAPAction {
    /// Spec SOAPACTION / `u:` tag. `none` / `other` are parse-only chrome.
    var isSOAPWire: Bool {
        quantap_soap_action_is_wire(policyCode) != 0
    }

    var isAVTransportNoop: Bool {
        quantap_soap_action_is_av_noop(policyCode) != 0
    }

    var isContentDirectoryQuery: Bool {
        quantap_soap_action_is_content_directory_query(policyCode) != 0
    }
}

extension QuantapDMRTransportState {
    var soapWire: String {
        var buf = [CChar](repeating: 0, count: 128)
        _ = otherRaw.withCString { raw in
            quantap_dmr_transport_state_soap_wire(kind, raw, &buf, Int32(buf.count))
        }
        return QuantapCString.decode(buf)
    }

    var isIdleStopped: Bool {
        otherRaw.withCString { raw in
            quantap_dmr_transport_state_is_idle_stopped(kind, kind == Int32(quantapDMRStateOther) ? raw : nil) != 0
        }
    }
}

extension AppleMusicBundle {
    static let applePrefix = "com.apple."
}

extension QuantapHTTPRearmReason {
    var successLine: String? {
        var buf = [CChar](repeating: 0, count: 96)
        quantap_http_rearm_reason_success_line(Int32(rawValue), &buf, Int32(buf.count))
        let line = QuantapCString.decode(buf)
        return line.isEmpty ? nil : line
    }
}

extension QuantapHTTPMethod {
    var isSafeRead: Bool {
        quantap_http_method_is_safe_read(kind) != 0
    }
}

extension QuantapDLNATransportStatus {
    static var namedCases: [QuantapDLNATransportStatus] {
        allCases.filter { $0.kind != Int32(quantapDLNATransportFailed) }
    }
}
