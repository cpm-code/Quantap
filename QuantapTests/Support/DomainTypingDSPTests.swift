import CoreAudio
@testable import Quantap
import Testing

extension DomainTypingTests {
    @Test func dSPOutputPickNormalAndOutliers() throws {
        #expect(DSPOutputPick.allCases == [.follow, .bits24, .bits32])
        #expect(DSPOutputPick.allCases.map(\.rawValue) == [0, 24, 32])
        #expect(DSPOutputPick.follow.rawValue == DSPOutputDepth.followSink)
        #expect(DSPOutputPick.follow.isFollow)
        #expect(!(DSPOutputPick.bits24.isFollow))
        #expect(!(DSPOutputPick.bits32.isFollow))
        for pick in DSPOutputPick.allCases {
            #expect(DSPOutputPick(rawValue: pick.rawValue) == pick)
            #expect(DSPOutputPick.clamped(pick.rawValue) == pick)
            #expect(pick.storedInt == pick.rawValue)
            #expect(DSPOutputDepth.isFollow(pick) == pick.isFollow)
            #expect(DSPOutputDepth.isFollow(pick.rawValue) == pick.isFollow)
            let data = try JSONEncoder().encode(pick)
            #expect(try JSONDecoder().decode(DSPOutputPick.self, from: data) == pick)
            #expect(try JSONDecoder().decode(Int.self, from: data) == pick.rawValue)
        }
        let invalid = [Int.min, -1, 1, 8, 16, 48, 64, Int.max]
        for raw in invalid {
            #expect(DSPOutputPick.clamped(raw) == .follow, "\(raw)")
        }
        #expect(try JSONDecoder().decode(DSPOutputPick.self, from: Data("0".utf8)) == .follow)
        #expect(try JSONDecoder().decode(DSPOutputPick.self, from: Data("24".utf8)) == .bits24)
        #expect(try JSONDecoder().decode(DSPOutputPick.self, from: Data("32".utf8)) == .bits32)
        #expect(DSPOutputPick.clamped(0, rendererMax: 32) == .follow)
        #expect(DSPOutputPick.clamped(24, rendererMax: 32) == .bits24)
        #expect(DSPOutputPick.clamped(32, rendererMax: 32) == .bits32)
        #expect(DSPOutputPick.clamped(32, rendererMax: 24) == .bits24)
        #expect(DSPOutputPick.clamped(16, rendererMax: 32) == .bits32, "DSP floor is 24, so 16 falls through to 32")
        #expect(DSPOutputPick.clamped(99, rendererMax: 24) == .bits24, "out-of-range numbered pick clamps to the sink max")
    }

    /// DACWirePick: legal cases + JSON + clamp outliers against advertised.
    @Test func dACWirePickNormalAndOutliers() throws {
        #expect(DACWirePick.allCases == [.follow, .bits16, .bits24, .bits32])
        #expect(DACWirePick.allCases.map(\.rawValue) == [0, 16, 24, 32])
        #expect(DACWirePick.follow.rawValue == DACPhysicalDepth.followInput)
        #expect(DACWirePick.follow.isFollow)
        for pick in DACWirePick.allCases {
            #expect(DACWirePick(rawValue: pick.rawValue) == pick)
            #expect(DACWirePick.clamped(pick.rawValue) == pick)
            #expect(DACPhysicalDepth.isFollow(pick) == pick.isFollow)
        }
        for raw in [Int.min, -1, 8, 12, 20, 48, Int.max] {
            #expect(DACWirePick.clamped(raw) == .follow, "\(raw)")
        }
        for pick in DACWirePick.allCases {
            let data = try JSONEncoder().encode(pick)
            #expect(try JSONDecoder().decode(DACWirePick.self, from: data) == pick)
            #expect(try JSONDecoder().decode(Int.self, from: data) == pick.rawValue)
        }
        let advertised = [16, 24, 32]
        #expect(DACWirePick.clamped(0, advertised: advertised, packedBits: 24) == .follow)
        #expect(DACWirePick.clamped(24, advertised: advertised, packedBits: 24) == .bits24)
        #expect(DACWirePick.clamped(32, advertised: advertised, packedBits: 24) == .bits32)
        #expect(DACWirePick.clamped(16, advertised: advertised, packedBits: 24) == .bits32, "16 is not a legal wire for packed 24")
        #expect(DACWirePick.clamped(16, advertised: [24, 32], packedBits: 24) == DACWirePick.clamped(
            DACPhysicalDepth.clamp(16, advertised: [24, 32], packedBits: 24)
        ))
    }

    @Test func packedPipeDepthInputsMatchesFiveArgPackedDepth() {
        let inputs = PackedPipeDepthInputs(musicBits: 16, dspOn: true, always24: true, rendererMax: 32, dspOutputBits: 24)
        #expect(inputs.packedDepth == PackedPipe.packedDepth(
            musicBits: 16,
            dspOn: true,
            always24: true,
            rendererMax: 32,
            dspOutputBits: 24
        ))
        #expect(inputs.handoffDepth == PackedPipe.handoffDepth(
            nativeBits: 16,
            dspOn: true,
            lock24: true,
            rendererMax: 32,
            dspOutputBits: 24
        ))
        #expect(inputs.packedDepth == inputs.handoffDepth)
        #expect(PackedPipe.packedDepth(inputs) == inputs.packedDepth)
    }

    @Test func reclockSnapshotMatchingDefault() {
        #expect(ReclockSnapshot.matching.phase == .matching)
        #expect(ReclockSnapshot.matching.generation == 0)
        #expect(abs((ReclockSnapshot.matching.targetRate) - 0) <= 0)
        let gate = ReclockGate()
        #expect(gate.snapshot() == .matching)
        let gen = gate.bumpGeneration()
        let snap = gate.snapshot()
        #expect(snap.generation == gen)
        #expect(snap.phase == .matching)
        #expect(gate.beginReclocking(targetRate: 96_000, generation: gen))
        let hunting = gate.snapshot()
        #expect(hunting.phase == .reclocking)
        #expect(abs((hunting.targetRate) - 96_000) <= 0)
        #expect(hunting.generation == gen)
    }

    @Test func bitExactPlayFactsAndMusicBannerCases() {
        #expect(BitExactMusicBanner.allCases == [.pauseBeforePlay, .pauseBeforeStop, .doNotStart, .startIngestFirst])
        for banner in BitExactMusicBanner.allCases {
            switch banner {
            case .pauseBeforePlay:
                #expect(banner.text == BitExactMusicBanner.pauseBeforePlay)
                #expect(banner.urgent)
            case .pauseBeforeStop:
                #expect(banner.text == BitExactMusicBanner.pauseBeforeStop)
                #expect(banner.urgent)
            case .doNotStart:
                #expect(banner.text == BitExactMusicBanner.doNotStart)
                #expect(!(banner.urgent))
            case .startIngestFirst:
                #expect(banner.text == BitExactMusicBanner.startIngestFirst)
                #expect(banner.urgent)
            @unknown default:
                Issue.record("banner \(banner)")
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
        #expect(BitExactPlayGate.block(holding) == .localDACHoldExpired)
        #expect(BitExactPlayGate.disabledReason(holding) == LocalDACHoldCause.waitExpired.playReason)
        #expect(BitExactPlayGate.block(open) == nil)
        #expect(BitExactPlayGate.mayBegin(open))
        #expect(BitExactPlayGate.disabledReason(open) == "")

        var music = open
        music.musicPlaying = true
        #expect(BitExactPlayGate.block(music) == .musicPlaying)
        #expect(!(BitExactPlayGate.mayBegin(music)))
        #expect(BitExactPlayGate.disabledReason(music) == BitExactPlayGate.reason(.musicPlaying))
    }

    @Test func tapCadenceReadyFromSnapshot() {
        let live = TapCadenceSnapshot(measuredHz: StreamFormat.cdRate, lost: false)
        let ready = live.ready(wantHz: StreamFormat.cdRate)
        #expect(ready.matches)
        #expect(!(ready.lost))
        #expect(abs((ready.measuredHz) - (StreamFormat.cdRate)) <= 0)
        #expect(abs((ready.wantHz) - (StreamFormat.cdRate)) <= 0)
        #expect(MixHuntReady.localDACMayUnmute(ready))
        #expect(MixHuntReady.localDACMayUnmute(ready))

        let lost = TapCadenceSnapshot(measuredHz: StreamFormat.cdRate, lost: true).ready(wantHz: StreamFormat.cdRate)
        #expect(!(lost.matches))
        #expect(lost.lost)
        #expect(!(MixHuntReady.localDACMayUnmute(lost)))

        let subFloor = TapCadenceSnapshot(measuredHz: 7_999, lost: false).ready(wantHz: StreamFormat.cdRate)
        #expect(!(subFloor.matches))
        #expect(!(MixHuntReady.localDACMayUnmute(subFloor)))

        let mismatch = TapCadenceSnapshot(measuredHz: StreamFormat.dvdRate, lost: false).ready(wantHz: StreamFormat.cdRate)
        #expect(!(mismatch.matches))
        #expect(!(MixHuntReady.localDACMayUnmute(mismatch)))

        // wantHz is sanitized — property + match use the clamped file rate.
        let badWant = TapCadenceSnapshot(measuredHz: StreamFormat.cdRate, lost: false).ready(wantHz: 7_999)
        #expect(abs((badWant.wantHz) - (StreamFormat.sanitizedRate(7_999))) <= 0)
        #expect(abs((badWant.wantHz) - (StreamFormat.cdRate)) <= 0)
        #expect(badWant.matches, "sub-floor want sanitizes to 44.1 and can match measured 44.1")
        let badWantMiss = TapCadenceSnapshot(measuredHz: 96_000, lost: false).ready(wantHz: 7_999)
        #expect(abs((badWantMiss.wantHz) - (StreamFormat.cdRate)) <= 0)
        #expect(!(badWantMiss.matches))
        let nanWant = TapCadenceSnapshot(measuredHz: 96_000, lost: false).ready(wantHz: .nan)
        #expect(abs((nanWant.wantHz) - (StreamFormat.sanitizedRate(.nan))) <= 0)
        #expect(abs((nanWant.wantHz) - (StreamFormat.cdRate)) <= 0)
        #expect(!(nanWant.matches))

        // Software leave-named: MixSwitchPlaybackFacts deleted — Native map.
        let keep = MixSwitchPlaybackAction.from(unmute: MixHuntReady.localDACMayUnmute(ready))
        #expect(keep == .keepPlaying)
        #expect(MixSwitchPlaybackAction.from(unmute: MixHuntReady.localDACMayUnmute(lost)) == .holdMuted)
        #expect(MixSwitchPlaybackAction.from(unmute: MixHuntReady.localDACMayUnmute(ready), silent: true) == .restoreLevel)
        #expect(MixSwitchPlaybackAction.from(unmute: MixHuntReady.localDACMayUnmute(ready), outputLive: false, dacRendering: false) == .restampOutput)
        #expect(Set([
            keep,
            MixSwitchPlaybackAction.from(unmute: MixHuntReady.localDACMayUnmute(lost)),
            MixSwitchPlaybackAction.from(unmute: MixHuntReady.localDACMayUnmute(ready), silent: true),
            MixSwitchPlaybackAction.from(unmute: MixHuntReady.localDACMayUnmute(ready), outputLive: false, dacRendering: false),
        ]) == Set(MixSwitchPlaybackAction.allCases))
    }
}

extension DomainTypingTests {
    @Test func uPnPSOAPActionEverySpecTokenEmptyNoneAndOther() {
        #expect(UPnPSOAPAction.soapCases.count == 24)
        let soaps = UPnPSOAPAction.soapCases.map(\.soap)
        #expect(Set(soaps).count == soaps.count)
        #expect(UPnPSOAPAction.parse("") == .none)
        #expect(UPnPSOAPAction.parse("  ") == .none)
        #expect(UPnPSOAPAction.none.soap == "")
        for action in UPnPSOAPAction.soapCases {
            #expect(UPnPSOAPAction.parse(action.soap) == action, "\(action.soap)")
            #expect(UPnPSOAPAction.parse("  \(action.soap)  ") == action)
        }
        #expect(UPnPSOAPAction.parse("extra") == .other("extra"))
        #expect(UPnPSOAPAction.parse(" extra ") == .other(" extra "))
        #expect(UPnPSOAPAction.parse("play") == .other("play"))
        #expect(UPnPSOAPAction.parse("Play").soap == "Play")
        let queries: Set<UPnPSOAPAction> = [.browse, .search]
        for action in UPnPSOAPAction.soapCases {
            #expect(action.isContentDirectoryQuery == queries.contains(action), "\(action)")
        }
        #expect(!(UPnPSOAPAction.none.isContentDirectoryQuery))
        #expect(!(UPnPSOAPAction.other("Browse").isContentDirectoryQuery))
        #expect(!(UPnPSOAPAction.getSystemUpdateID.isContentDirectoryQuery))
        let noops: Set<UPnPSOAPAction> = [
            .getDeviceCapabilities, .getTransportSettings, .getMediaInfo, .seek, .next, .previous,
        ]
        for action in UPnPSOAPAction.soapCases {
            #expect(action.isAVTransportNoop == noops.contains(action), "\(action)")
        }
        #expect(!(UPnPSOAPAction.none.isAVTransportNoop))
        #expect(!(UPnPSOAPAction.play.isAVTransportNoop))
        #expect(!(UPnPSOAPAction.other("Seek").isAVTransportNoop))
        #expect(UPnPSOAPAction.parse("GetSearchCapabilities") == .getSearchCapabilities)
        #expect(UPnPSOAPAction.parse("GetSortCapabilities") == .getSortCapabilities)
        #expect(!(UPnPSOAPAction.none.isSOAPWire))
        #expect(!(UPnPSOAPAction.other("Seek").isSOAPWire))
        #expect(UPnPSOAPAction.none.wireName == nil)
        #expect(UPnPSOAPAction.other("X_Vendor").wireName == nil)
        for action in UPnPSOAPAction.soapCases {
            #expect(action.isSOAPWire, "\(action.soap)")
            #expect(action.wireName == action.soap)
        }
        #expect(DMRTransportState.other("RECORDING").soap == "RECORDING")
        #expect(DMRTransportState.other("RECORDING").soapWire == "STOPPED")
        #expect(DMRTransportState.playing.soapWire == "PLAYING")
        for state in DMRTransportState.soapCases {
            #expect(state.soapWire == state.soap, "\(state.soap)")
        }
    }

    @Test func dSPRemoteRendererMenuParseLeftoverTagsAndTypedIdentity() {
        #expect(DSPRemoteRendererMenuSelection.parse("off") == .off)
        for mode in DSPMultiplierMode.allCases {
            #expect(DSPRemoteRendererMenuSelection.parse(mode.menuTag) == .mode(mode), "\(mode.menuTag)")
            #expect(DSPRemoteRendererMenuSelection.mode(mode).tag == mode.menuTag)
        }
        #expect(DSPRemoteRendererMenuSelection.parse("1") == .mode(.times1))
        #expect(DSPRemoteRendererMenuSelection.parse("3") == .mode(.auto))
        #expect(DSPRemoteRendererMenuSelection.parse("32") == .mode(.auto))
        #expect(DSPRemoteRendererMenuSelection.parse("-1") == .mode(.auto))
        #expect(DSPRemoteRendererMenuSelection.parse("nope") == nil)
        #expect(DSPRemoteRendererMenuSelection.parse("off ") == nil)
        #expect(DSPRemoteRendererMenuSelection.parse("") == nil)
        #expect(DSPRemoteRendererMenuSelection.off.tag == "off")
        #expect(DSPRemoteRendererMenuSelection.off != DSPRemoteRendererMenuSelection.mode(.auto))
    }

    @Test func remoteRendererPCMMenusParseLeftoverTagsIdentityAndLegalBits() {
        #expect(RemoteRendererPCMRateMenuSelection.parse("choose") == .choose)
        #expect(RemoteRendererPCMRateMenuSelection.parse("44100") == .hertz(StreamFormat.cdRateHz))
        #expect(RemoteRendererPCMRateMenuSelection.parse("44100.4") == .hertz(StreamFormat.cdRateHz))
        #expect(RemoteRendererPCMRateMenuSelection.parse("0") == .hertz(0))
        #expect(RemoteRendererPCMRateMenuSelection.parse("nope") == nil)
        #expect(RemoteRendererPCMRateMenuSelection.parse("-1") == nil)
        #expect(RemoteRendererPCMRateMenuSelection.parse("nan") == nil)
        #expect(RemoteRendererPCMRateMenuSelection.parse("inf") == nil)
        #expect(RemoteRendererPCMRateMenuSelection.parse("") == nil)
        #expect(RemoteRendererPCMRateMenuSelection.parse("+96000") == .hertz(96_000))
        #expect(RemoteRendererPCMRateMenuSelection.choose.tag == "choose")
        #expect(RemoteRendererPCMRateMenuSelection.hertz(96_000).tag == "96000")
        #expect(RemoteRendererPCMRateMenuSelection.choose == RemoteRendererPCMRateMenuSelection.choose)
        #expect(RemoteRendererPCMRateMenuSelection.choose != RemoteRendererPCMRateMenuSelection.hertz(StreamFormat.cdRateHz))
        #expect(Set([RemoteRendererPCMRateMenuSelection.choose, .hertz(StreamFormat.cdRateHz), .hertz(StreamFormat.cdRateHz)]).count == 2)

        #expect(RemoteRendererPCMDepthMenuSelection.legalBits == [16, 24, 32])
        #expect(RemoteRendererPCMDepthMenuSelection.parse("choose") == .choose)
        #expect(RemoteRendererPCMDepthMenuSelection.parse("16") == .bits(16))
        #expect(RemoteRendererPCMDepthMenuSelection.parse("24") == .bits(24))
        #expect(RemoteRendererPCMDepthMenuSelection.parse("32") == .bits(32))
        #expect(RemoteRendererPCMDepthMenuSelection.parse("20") == .bits(StreamFormat.pcmWidth(20)))
        #expect(RemoteRendererPCMDepthMenuSelection.parse("8") == .bits(16))
        #expect(RemoteRendererPCMDepthMenuSelection.parse("0") == .bits(16))
        #expect(RemoteRendererPCMDepthMenuSelection.parse("-1") == .bits(16))
        #expect(RemoteRendererPCMDepthMenuSelection.parse("31") == .bits(24))
        #expect(RemoteRendererPCMDepthMenuSelection.parse("33") == .bits(32))
        #expect(RemoteRendererPCMDepthMenuSelection.parse("24.9") == nil)
        #expect(RemoteRendererPCMDepthMenuSelection.parse("nope") == nil)
        #expect(RemoteRendererPCMDepthMenuSelection.parse("24 ") == nil)
        #expect(RemoteRendererPCMDepthMenuSelection.parse("") == nil)
        #expect(RemoteRendererPCMDepthMenuSelection.choose.tag == "choose")
        #expect(RemoteRendererPCMDepthMenuSelection.bits(24).tag == "24")
        #expect(RemoteRendererPCMDepthMenuSelection.choose != RemoteRendererPCMDepthMenuSelection.bits(16))
        for bits in RemoteRendererPCMDepthMenuSelection.legalBits {
            #expect(RemoteRendererPCMDepthMenuSelection.parse(String(bits)) == .bits(bits), "\(bits)")
            #expect(RemoteRendererPCMDepthMenuSelection.bits(bits).tag == String(bits))
        }
    }

    @Test func appleMusicBundleMatchesExactIDOrAppleBundleNamedMusic() {
        #expect(AppleMusicBundle.allCases.map(\.rawValue) == ["com.apple.Music", "com.apple.Music.Mac", "com.apple.iTunes"])
        for bundle in AppleMusicBundle.allCases {
            #expect(AppleMusicBundle.matches(bundle.rawValue), "\(bundle.rawValue)")
            #expect(AppleMusicBundle.matches(bundleID: bundle.rawValue, localizedName: nil), "\(bundle.rawValue)")
        }
        #expect(!(AppleMusicBundle.matches(nil)))
        #expect(!(AppleMusicBundle.matches("")))
        #expect(!(AppleMusicBundle.matches("com.apple.Safari")))
        #expect(!(AppleMusicBundle.matches("com.apple.music")), "bundle IDs are exact, not case-folded")
        #expect(AppleMusicBundle.matches(bundleID: "com.apple.Music", localizedName: "Safari"), "exact ID wins")

        // Fallback: an Apple bundle whose localized name is “Music” (renamed / future ID).
        #expect(AppleMusicBundle.matches(bundleID: "com.apple.Music.next", localizedName: "Music"))
        #expect(AppleMusicBundle.applePrefix == "com.apple.")

        // The tap targets this PID — nothing fuzzy may match.
        #expect(!(AppleMusicBundle.matches(bundleID: nil, localizedName: "Music")), "no bundle ID, no tap")
        #expect(!(AppleMusicBundle.matches(bundleID: "com.third.MusicPlayer", localizedName: nil)))
        #expect(!(AppleMusicBundle.matches(bundleID: "com.third.MusicPlayer", localizedName: "Music")), "third-party named Music")
        #expect(!(AppleMusicBundle.matches(bundleID: "X-MUSIC-Y", localizedName: nil)))
        #expect(!(AppleMusicBundle.matches(bundleID: "com.apple.Safari", localizedName: "music")), "name is case-sensitive")
        #expect(!(AppleMusicBundle.matches(bundleID: "com.apple.Safari", localizedName: "iTunes")))
        #expect(!(AppleMusicBundle.matches(bundleID: "com.apple.Safari", localizedName: "Safari")))
        #expect(!(AppleMusicBundle.matches(bundleID: "com.apple.Safari", localizedName: nil)))
        #expect(!(AppleMusicBundle.matches(bundleID: nil, localizedName: nil)))
        #expect(!(AppleMusicBundle.matches(bundleID: "", localizedName: "Music")))
    }

    @Test func musicPlayerStateParseOrderPlayingAndRecognizedTokens() {
        #expect(MusicPlayerState.knownCases.count == 7)
        #expect(Set(MusicPlayerState.knownCases).count == MusicPlayerState.knownCases.count)
        #expect(MusicPlayerState.parse("paused") == .paused)
        #expect(MusicPlayerState.parse("paused playing") == .paused)
        #expect(MusicPlayerState.parse("stopped") == .stopped)
        #expect(MusicPlayerState.parse("stopping") == .stopped)
        #expect(MusicPlayerState.parse("true") == .boolTrue)
        #expect(MusicPlayerState.parse("YES") == .boolTrue)
        #expect(MusicPlayerState.parse("1") == .boolTrue)
        #expect(MusicPlayerState.parse("false") == .boolFalse)
        #expect(MusicPlayerState.parse("no") == .boolFalse)
        #expect(MusicPlayerState.parse("0") == .boolFalse)
        #expect(MusicPlayerState.parse("playing") == .playing)
        #expect(MusicPlayerState.parse("play") == .playing)
        #expect(MusicPlayerState.parse("now playing") == .playing)
        #expect(MusicPlayerState.parse("fast forwarding") == .fastForwarding)
        #expect(MusicPlayerState.parse("rewinding") == .rewinding)
        #expect(MusicPlayerState.parse("rewind") == .rewinding)
        #expect(MusicPlayerState.parse(" FAST ") == .fastForwarding)
        #expect(MusicPlayerState.parse("PLAYING") == .playing)
        #expect(MusicPlayerState.parse("stoppable") == .stopped)
        #expect(MusicPlayerState.parse("unpaused") == .paused)
        #expect(MusicPlayerState.parse("") == .other(""))
        #expect(MusicPlayerState.parse("   ") == .other("   "))
        #expect(MusicPlayerState.parse("unknown") == .other("unknown"))

        let playing: Set<MusicPlayerState> = [.playing, .fastForwarding, .rewinding, .boolTrue]
        for state in MusicPlayerState.knownCases {
            #expect(state.isPlaying == playing.contains(state), "\(state)")
        }
        #expect(!(MusicPlayerState.other("playing").isPlaying))
        #expect(!(MusicPlayerState.other("true").isPlaying))
        let leftovers = [
            "playing", "paused", "stopped", "true", "false", "fast", "rewind", "nope", "", "  ",
        ]
        for raw in leftovers {
            #expect(MusicAppleScript.isPlayerPlaying(raw) == MusicPlayerState.parse(raw).isPlaying, "\(raw)")
        }
        #expect(MusicAppleScript.isPlayerPlaying("playing"))
        #expect(!(MusicAppleScript.isPlayerPlaying("paused")))
        #expect(!(MusicAppleScript.isPlayerPlaying("")))
        let recognized: Set<MusicPlayerState> = [
            .playing, .paused, .stopped, .fastForwarding, .rewinding,
        ]
        for state in MusicPlayerState.knownCases {
            #expect(state.isRecognizedPlayerToken == recognized.contains(state), "\(state)")
        }
        #expect(!(MusicPlayerState.other("playing").isRecognizedPlayerToken))
        #expect(!(MusicPlayerState.boolTrue.isRecognizedPlayerToken))
        #expect(!(MusicPlayerState.boolFalse.isRecognizedPlayerToken))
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
