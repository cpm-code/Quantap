import CoreAudio
@testable import Quantap
import Testing

struct DomainTypingTests {
    /// Legal ints + clamp outliers (null-ish invalid) + JSON Int round-trip.
    @Test func multiplierModeNormalAndOutliers() throws {
        #expect(DSPMultiplierMode.allCases == [.auto, .times1, .times2, .times4, .times8, .times16])
        #expect(DSPMultiplierMode.allCases.map(\.rawValue) == [0, 1, 2, 4, 8, 16])
        #expect(DSPMultiplierMode.manualCases == [.times1, .times2, .times4, .times8, .times16])
        #expect(DSPMultiplierMode.upsamplingCases.map { Int($0.rawValue) } == DSPLive.allowedMultipliers)
        #expect(DSPLive.allowedMultipliers == [2, 4, 8, 16])
        for mode in DSPMultiplierMode.allCases {
            #expect(DSPMultiplierMode(rawValue: mode.rawValue) == mode)
            #expect(DSPMultiplierMode.clamped(Int(mode.rawValue)) == mode)
            #expect(mode.storedInt == Int(mode.rawValue))
            #expect(mode.menuTag == String(mode.rawValue))
            #expect(mode.id == Int(mode.rawValue))
            #expect(DSPMultiplierMode.clamped(mode) == mode)
            #expect(DSPMultiplierMode.clamped(mode) == mode)
            let data = try JSONEncoder().encode(mode)
            #expect(try JSONDecoder().decode(DSPMultiplierMode.self, from: data) == mode)
            #expect(try JSONDecoder().decode(Int.self, from: data) == Int(mode.rawValue))
        }
        let invalid = [Int.min, -1, 3, 5, 6, 7, 9, 10, 15, 32, 64, Int.max]
        for raw in invalid {
            #expect(DSPMultiplierMode.clamped(raw) == .auto, "\(raw)")
            #expect(DSPMultiplierMode.clamped(raw) == .auto)
        }
        #expect(DSPMultiplierMode.clamped(0) == .auto)
        for factor in DSPLive.allowedMultipliers {
            #expect(DSPMultiplierMode.clamped(factor).factor == factor)
            #expect(!(DSPMultiplierMode.clamped(factor).isAuto))
        }
        #expect(DSPMultiplierMode.auto.isAuto)
        #expect(DSPMultiplierMode.auto.factor == nil)
        #expect(DSPMultiplierMode.auto.designMultiplier == DSPLive.defaultMultiplier)
        #expect(DSPMultiplierMode.times4.designMultiplier == 4)
        let labels: [(DSPMultiplierMode, String)] = [
            (.auto, "Auto"), (.times1, "1× (Passthrough)"), (.times2, "2×"), (.times4, "4×"), (.times8, "8×"), (.times16, "16×"),
        ]
        for (mode, label) in labels {
            #expect(mode.pickerLabel == label)
        }
        #expect(try JSONDecoder().decode(DSPMultiplierMode.self, from: Data("4".utf8)) == .times4)
        let config = DSPUserConfig.make()
        #expect(config.upsampleMultiplierMode == .times4)
        let encoded = try JSONEncoder().encode(config)
        let object = try JSONSerialization.jsonObject(with: encoded) as? [String: Any]
        #expect(object?["upsampleMultiplierMode"] as? Int == 4)
        let invalidCfg = DSPUserConfig.make(name: "Bad", mode: DSPMultiplierMode.clamped(3))
        #expect(invalidCfg.upsampleMultiplierMode == .auto)
        let decodedInvalid = try JSONDecoder().decode(
            DSPUserConfig.self,
            from: Data("""
            {"id":"00000000-0000-0000-0000-000000000001","name":"X","isUpsamplingEnabled":true,"upsampleMultiplierMode":3,"taps":16384,"phase":"minimum","passband":"sox","allowImaging":false}
            """.utf8)
        )
        #expect(decodedInvalid.upsampleMultiplierMode == .auto)
    }

    @Test func resolvedMultiplierUsesTypedModeForEveryGridBranch() {
        let allowed = DSPLive.allowedMultipliers
        let unknown = RendererCapabilities.unknown
        #expect(unknown.resolvedMultiplier(mode: .auto, nativeRate: StreamFormat.cdRate, allowed: allowed) == 1)
        for mode in DSPMultiplierMode.manualCases {
            #expect(unknown.resolvedMultiplier(mode: mode, nativeRate: StreamFormat.cdRate, allowed: allowed) == Int(mode.rawValue))
        }
        let empty = RendererCapabilities(rates: [], bitDepths: [24], channels: 2)
        #expect(empty.resolvedMultiplier(mode: .auto, nativeRate: StreamFormat.cdRate, allowed: allowed) == 1)
        #expect(empty.resolvedMultiplier(mode: .times8, nativeRate: StreamFormat.cdRate, allowed: allowed) == 8)

        var open = RendererCapabilities(rates: [StreamFormat.cdRate, StreamFormat.dvdRate], bitDepths: [16, 24], channels: 2)
        open.pcmRateOpen = true
        #expect(open.resolvedMultiplier(mode: .auto, nativeRate: StreamFormat.cdRate, allowed: allowed) == 1)
        #expect(open.resolvedMultiplier(mode: .times4, nativeRate: StreamFormat.cdRate, allowed: allowed) == 4)

        let dac192 = RendererCapabilities.make(rates: [StreamFormat.cdRate, StreamFormat.dvdRate, 88_200, 96_000, 176_400, 192_000])
        #expect(dac192.resolvedMultiplier(mode: .auto, nativeRate: StreamFormat.cdRate, allowed: allowed) == 4)
        #expect(dac192.resolvedMultiplier(mode: .times16, nativeRate: StreamFormat.cdRate, allowed: allowed) == 4)
        #expect(dac192.resolvedMultiplier(mode: .times2, nativeRate: StreamFormat.cdRate, allowed: allowed) == 2)
        #expect(dac192.resolvedMultiplier(mode: Int(0), nativeRate: StreamFormat.cdRate, allowed: allowed) == 4)

        let dac48 = RendererCapabilities(rates: [StreamFormat.cdRate, StreamFormat.dvdRate], bitDepths: [16, 24], channels: 2)
        #expect(dac48.resolvedMultiplier(mode: .auto, nativeRate: StreamFormat.cdRate, allowed: allowed) == 1)
        #expect(dac48.resolvedMultiplier(mode: .times4, nativeRate: StreamFormat.cdRate, allowed: allowed) == 1)
    }

    @Test func rendererProfilePersistsMultiplierAsIntAndClamps() throws {
        let profile = RendererProfile(key: "box", name: "Box", dspEnabled: true, dspMultiplierMode: .times8)
        #expect(profile.dspMultiplierMode == .times8)
        #expect(profile.summary.contains("DSP 8×"))
        let auto = RendererProfile(key: "box", name: "Box", dspEnabled: true, dspMultiplierMode: .auto)
        #expect(auto.summary.contains("DSP Auto"))
        let off = RendererProfile(key: "box", name: "Box", dspEnabled: false, dspMultiplierMode: .times4)
        #expect(off.summary.contains("DSP off"))
        let bad = RendererProfile(key: "box", name: "Box", dspEnabled: true, dspMultiplierMode: DSPMultiplierMode.clamped(3))
        #expect(bad.dspMultiplierMode == .auto)
        let data = try JSONEncoder().encode(profile)
        let object = try JSONSerialization.jsonObject(with: data) as? [String: Any]
        #expect(object?["dspMultiplierMode"] as? Int == 8)
        let decoded = try JSONDecoder().decode(
            RendererProfile.self,
            from: Data(#"{"key":"box","name":"Box","streamBody":"wav","wavUnknownLength":false,"adapterBSDName":"","dspEnabled":true,"dspMultiplierMode":3,"always24BitPipe":false,"dspOutputBits":32,"dspLimitCeilingDb":-0.1,"lanMonitorEnabled":true}"#.utf8)
        )
        #expect(decoded.dspMultiplierMode == .auto)
        let decodedPassthrough = try JSONDecoder().decode(
            RendererProfile.self,
            from: Data(#"{"key":"box","name":"Box","streamBody":"wav","wavUnknownLength":false,"adapterBSDName":"","dspEnabled":true,"dspMultiplierMode":1,"always24BitPipe":false,"dspOutputBits":32,"dspLimitCeilingDb":-0.1,"lanMonitorEnabled":true}"#.utf8)
        )
        #expect(decodedPassthrough.dspMultiplierMode == .times1)
    }

    /// Badge / save / nativeDepth for every kind; normal 16/24 + outlier fallbacks.
    @Test func tapPayloadKindEveryCaseBadgeSaveAndNativeDepth() {
        #expect(TapPayloadKind.allCases.count == 6)
        let rows: [(TapPayloadKind, String, Int?, Int, Int)] = [
            (.unknown, "INT24", 24, 16, 24),
            (.float32, "INT24", 24, 16, 24),
            (.int16, "INT16", 16, 16, 16),
            (.int24, "INT24", 24, 24, 24),
            (.float24, "INT24", 24, 24, 24),
            (.modified24, "MOD24", nil, 24, 24),
        ]
        #expect(Set(rows.map(\.0)) == Set(TapPayloadKind.allCases))
        for (kind, badge, save, native16, native24) in rows {
            #expect(kind.badge == badge, "\(kind)")
            #expect(kind.saveCaseBitDepth == save, "\(kind)")
            #expect(kind.nativeBitDepth(fallback: 16) == native16, "\(kind) 16")
            #expect(kind.nativeBitDepth(fallback: 24) == native24, "\(kind) 24")
            #expect(kind.isInt16 == (kind == .int16))
            #expect(TapPayloadChrome.qualityIsInt16(kind) == (kind == .int16))
            #expect(TapPayloadChrome.saveCaseBits(kind, fallback: 16) == save ?? 16, "\(kind)")
        }
        #expect(TapPayloadKind(badge: "INT16") == .int16)
        #expect(TapPayloadKind(badge: "INT24") == .int24)
        #expect(TapPayloadKind(badge: "MOD24") == .modified24)
        #expect(TapPayloadKind(badge: "int16") == .unknown)
        #expect(TapPayloadKind(badge: " Float32 ") == .unknown)
        #expect(TapPayloadKind(badge: nil) == .unknown)
        #expect(TapPayloadKind(badge: "nope") == .unknown)
        #expect(TapPayloadKind(badge: "") == .unknown)

        let fallbacks = [0, 8, 15, 16, 20, 24, 32, Int.max, Int.min]
        for kind in TapPayloadKind.allCases {
            for fallback in fallbacks {
                let native = kind.nativeBitDepth(fallback: fallback)
                switch kind {
                case .int16:
                    #expect(native == 16, "\(kind) \(fallback)")
                case .int24, .float24, .modified24:
                    #expect(native == 24, "\(kind) \(fallback)")
                case .unknown, .float32:
                    #expect(native == StreamFormat.tapWidth(fallback), "\(kind) \(fallback)")
                }
                let save = TapPayloadChrome.saveCaseBits(kind, fallback: fallback)
                if let bits = kind.saveCaseBitDepth {
                    #expect(save == bits, "\(kind) \(fallback)")
                } else {
                    #expect(save == StreamFormat.tapWidth(fallback), "MOD24 \(fallback)")
                }
            }
        }
    }

    @Test func hopNativeBitsEnumeratesKindConfirmModifiedAndMusicWidth() {
        let kinds = TapPayloadKind.allCases
        let confirms = [false, true]
        let modifieds = [false, true]
        let musics = [16, 24]
        for kind in kinds {
            for confirmed in confirms {
                for modified in modifieds {
                    for music in musics {
                        let typed = PackedPipe.hopNativeBits(
                            kind: kind,
                            tapConfirmed: confirmed,
                            tapModified: modified,
                            musicBits: music
                        )
                        #expect(typed == kind.hopNativeBits(confirmed: confirmed, modified: modified, musicBits: music), "\(kind) conf=\(confirmed) mod=\(modified) music=\(music)")
                        if modified {
                            #expect(typed == 24)
                            continue
                        }
                        if kind == .int16 {
                            #expect(typed == 16)
                            continue
                        }
                        if confirmed, kind != .unknown {
                            #expect(typed == 24)
                        } else {
                            #expect(typed == (music >= 24 ? 24 : 16))
                        }
                    }
                }
            }
        }
        #expect(PackedPipe.hopNativeBits(tapBadge: "INT16", tapConfirmed: false, tapModified: false, musicBits: 16) == 16)
        #expect(PackedPipe.hopNativeBits(tapBadge: "INT24", tapConfirmed: false, tapModified: false, musicBits: 16) == 16)
        #expect(PackedPipe.hopNativeBits(tapBadge: "INT24", tapConfirmed: true, tapModified: false, musicBits: 16) == 24)
        #expect(PackedPipe.hopNativeBits(tapBadge: "MOD24", tapConfirmed: true, tapModified: false, musicBits: 16) == 24)
        #expect(PackedPipe.hopNativeBits(tapBadge: "INT16", tapConfirmed: true, tapModified: true, musicBits: 16) == 24)
        #expect(PackedPipe.hopNativeBits(kind: .unknown, tapConfirmed: true, tapModified: false, musicBits: 16) == 16)
    }

    /// SOAP tokens + whitespace/case outliers + non-finite HTTP-in.
    @Test func dMRParseEverySOAPTokenEmptyWhitespaceLowercaseAndOther() {
        #expect(DMRTransportState.soapCases.count == 5)
        #expect(DMRTransportState.parse("STOPPED") == .stopped)
        #expect(DMRTransportState.parse("PLAYING") == .playing)
        #expect(DMRTransportState.parse("PAUSED_PLAYBACK") == .pausedPlayback)
        #expect(DMRTransportState.parse("TRANSITIONING") == .transitioning)
        #expect(DMRTransportState.parse("NO_MEDIA_PRESENT") == .noMediaPresent)
        #expect(DMRTransportState.parse("playing") == .playing)
        #expect(DMRTransportState.parse("  STOPPED  ") == .stopped)
        #expect(DMRTransportState.parse("") == .stopped)
        #expect(DMRTransportState.parse("   ") == .stopped)
        #expect(DMRTransportState.parse("RECORDING") == .other("RECORDING"))
        #expect(DMRTransportState.parse(" recording ") == .other(" recording "))
        for state in DMRTransportState.soapCases {
            #expect(DMRTransportState.parse(state.soap) == state)
            #expect(DMRTransportState.parse(state.soap.lowercased()) == state)
            #expect(DMRTransportState.parse("  \(state.soap)  ") == state)
            #expect(DMRTransportState.parse(state.soap.capitalized) == state)
            #expect(state.chromeSOAPRow() == state.soap)
        }
        #expect(DMRTransportState.parse("No_Media_Present") == .noMediaPresent)
        #expect(DMRTransportState.parse("Paused_Playback") == .pausedPlayback)
        #expect(Set(DMRTransportState.soapCases.map(\.soap)) == ["STOPPED", "PLAYING", "PAUSED_PLAYBACK", "TRANSITIONING", "NO_MEDIA_PRESENT"])
        #expect(DMRTransportState.playing.isPlaying)
        for state in DMRTransportState.soapCases where state != .playing {
            #expect(!(state.isPlaying), "\(state)")
        }
        #expect(DMRTransportState.stopped.isIdleStopped)
        #expect(DMRTransportState.noMediaPresent.isIdleStopped)
        #expect(DMRTransportState.other("").isIdleStopped)
        #expect(DMRTransportState.other("  ").isIdleStopped)
        #expect(!(DMRTransportState.playing.isIdleStopped))
        #expect(!(DMRTransportState.pausedPlayback.isIdleStopped))
        #expect(!(DMRTransportState.transitioning.isIdleStopped))
        #expect(!(DMRTransportState.other("RECORDING").isIdleStopped))
        #expect(DMRTransportState.playing.soap == "PLAYING")
        #expect(DMRTransportState.pausedPlayback.soap == "PAUSED_PLAYBACK")
        #expect(DMRTransportState.other("RECORDING").soap == "RECORDING")
        #expect(DMRTransportState.other("A") == DMRTransportState.other("A"))
        #expect(DMRTransportState.other("A") != DMRTransportState.other("B"))

        #expect(DMRTransportState.other("\n\t").chromeSOAPRow() == "—")
        #expect(!(DMRTransportState.stopped.httpInIsPlaying(rxBytesPerSecond: .nan)))
        #expect(DMRTransportState.stopped.httpInIsPlaying(rxBytesPerSecond: .infinity))
        #expect(!(DMRTransportState.stopped.httpInIsPlaying(rxBytesPerSecond: -.infinity)))
        #expect(DMRTransportState.playing.httpInIsPlaying(rxBytesPerSecond: .nan))
        #expect(DMRTransportState.pausedPlayback.httpInStatus(rxBytesPerSecond: 0, clientCount: 0) == DMRTransportState.pausedPlayback.soap.capitalized)
        #expect(DMRTransportState.transitioning.httpInStatus(rxBytesPerSecond: 0, clientCount: 0) == DMRTransportState.transitioning.soap.capitalized)
        #expect(DMRTransportState.other("RECORDING").httpInStatus(rxBytesPerSecond: 0, clientCount: 0) == "RECORDING".capitalized)
    }

    @Test func dMRChromeEnumeratesSOAPRowAndHTTPInStatus() {
        for state in DMRTransportState.soapCases {
            #expect(state.chromeSOAPRow() == state.soap)
        }
        #expect(DMRTransportState.other("").chromeSOAPRow() == "—")
        #expect(DMRTransportState.other("  ").chromeSOAPRow() == "—")
        #expect(DMRTransportState.other("RECORDING").chromeSOAPRow() == "RECORDING")

        let rates: [Double] = [0, 500, 501, 1_000]
        let clients = [0, 1, 2]
        for rate in rates {
            for count in clients {
                for state in DMRTransportState.soapCases + [.other("RECORDING"), .other("")] {
                    let status = state.httpInStatus(rxBytesPerSecond: rate, clientCount: count)
                    let playing = state.httpInIsPlaying(rxBytesPerSecond: rate)
                    #expect(playing == (rate > 500 || state.isPlaying))
                    if playing {
                        #expect(status == "Playing")
                    } else if count > 0 {
                        #expect(status == "Waiting PCM")
                    } else if state.isIdleStopped {
                        #expect(status == "Idle")
                    } else {
                        #expect(status == state.soap.capitalized)
                    }
                }
            }
        }
    }

    @Test func hALObjectIDTreatsZeroAndUnknownAsAbsent() {
        #expect(AudioObjectID(kAudioObjectUnknown) == 0)
        #expect(!(HALObjectID.none.isPresent))
        #expect(!(HALObjectID(0).isPresent))
        #expect(!(HALObjectID(AudioObjectID(kAudioObjectUnknown)).isPresent))
        #expect(HALObjectID(0).present == nil)
        #expect(HALObjectID.present(0) == nil)
        #expect(HALObjectID.present(AudioObjectID(kAudioObjectUnknown)) == nil)
        let live = HALObjectID(7)
        #expect(live.isPresent)
        #expect(live.present == 7)
        #expect(HALObjectID.present(7) == live)
        #expect(HALObjectID.present(7)?.rawValue == 7)
        #expect(HALObjectID.present(42)?.rawValue == 42)
        #expect(AudioObjectID(12).asHAL == HALObjectID(12))
        #expect(HALObjectID(1) != HALObjectID(2))
        #expect(Set([HALObjectID(1), HALObjectID(1), HALObjectID(2)]).count == 2)
        #expect(HALObjectID(AudioObjectID.max).isPresent)
        #expect(HALObjectID.present(0)?.rawValue == nil)
        #expect(HALObjectID.none.rawValue == 0)
        #expect(HALObjectID.none == HALObjectID(AudioObjectID(kAudioObjectUnknown)))
    }

    // DSPOutputPick: legal cases + JSON Int + clamp outliers.
}
