import CoreAudio
@testable import Quantap
import XCTest

final class DomainTypingTests: XCTestCase {
    /// Legal ints + clamp outliers (null-ish invalid) + JSON Int round-trip.
    func testMultiplierModeNormalAndOutliers() throws {
        XCTAssertEqual(DSPMultiplierMode.allCases, [.auto, .times2, .times4, .times8, .times16])
        XCTAssertEqual(DSPMultiplierMode.allCases.map(\.rawValue), [0, 2, 4, 8, 16])
        XCTAssertEqual(DSPMultiplierMode.manualCases, [.times2, .times4, .times8, .times16])
        XCTAssertEqual(DSPMultiplierMode.manualFactors, DSPLive.allowedMultipliers)
        XCTAssertEqual(DSPLive.allowedMultipliers, [2, 4, 8, 16])
        for mode in DSPMultiplierMode.allCases {
            XCTAssertEqual(DSPMultiplierMode(rawValue: mode.rawValue), mode)
            XCTAssertEqual(DSPMultiplierMode.clamped(Int(mode.rawValue)), mode)
            XCTAssertEqual(mode.storedInt, Int(mode.rawValue))
            XCTAssertEqual(mode.menuTag, String(mode.rawValue))
            XCTAssertEqual(mode.id, Int(mode.rawValue))
            XCTAssertEqual(DSPMultiplierMode.clamped(mode), mode)
            XCTAssertEqual(DSPMultiplierMode.clamped(mode), mode)
            let data = try JSONEncoder().encode(mode)
            XCTAssertEqual(try JSONDecoder().decode(DSPMultiplierMode.self, from: data), mode)
            XCTAssertEqual(try JSONDecoder().decode(Int.self, from: data), Int(mode.rawValue))
        }
        let invalid = [Int.min, -1, 1, 3, 5, 6, 7, 9, 10, 15, 32, 64, Int.max]
        for raw in invalid {
            XCTAssertEqual(DSPMultiplierMode.clamped(raw), .auto, "\(raw)")
            XCTAssertEqual(DSPMultiplierMode.clamped(raw), .auto)
        }
        XCTAssertEqual(DSPMultiplierMode.clamped(0), .auto)
        for factor in DSPLive.allowedMultipliers {
            XCTAssertEqual(DSPMultiplierMode.clamped(factor).factor, factor)
            XCTAssertFalse(DSPMultiplierMode.clamped(factor).isAuto)
        }
        XCTAssertTrue(DSPMultiplierMode.auto.isAuto)
        XCTAssertNil(DSPMultiplierMode.auto.factor)
        XCTAssertEqual(DSPMultiplierMode.auto.designMultiplier, DSPLive.defaultMultiplier)
        XCTAssertEqual(DSPMultiplierMode.times4.designMultiplier, 4)
        let labels: [(DSPMultiplierMode, String)] = [
            (.auto, "Auto"), (.times2, "2×"), (.times4, "4×"), (.times8, "8×"), (.times16, "16×"),
        ]
        for (mode, label) in labels {
            XCTAssertEqual(mode.pickerLabel, label)
        }
        XCTAssertEqual(try JSONDecoder().decode(DSPMultiplierMode.self, from: Data("4".utf8)), .times4)
        let config = DSPUserConfig.make()
        XCTAssertEqual(config.upsampleMultiplierMode, .times4)
        let encoded = try JSONEncoder().encode(config)
        let object = try JSONSerialization.jsonObject(with: encoded) as? [String: Any]
        XCTAssertEqual(object?["upsampleMultiplierMode"] as? Int, 4)
        let invalidCfg = DSPUserConfig.make(name: "Bad", mode: DSPMultiplierMode.clamped(1))
        XCTAssertEqual(invalidCfg.upsampleMultiplierMode, .auto)
        let decodedInvalid = try JSONDecoder().decode(
            DSPUserConfig.self,
            from: Data("""
            {"id":"00000000-0000-0000-0000-000000000001","name":"X","isUpsamplingEnabled":true,"upsampleMultiplierMode":3,"taps":16384,"phase":"minimum","passband":"sox","allowImaging":false}
            """.utf8)
        )
        XCTAssertEqual(decodedInvalid.upsampleMultiplierMode, .auto)
    }

    func testResolvedMultiplierUsesTypedModeForEveryGridBranch() {
        let allowed = DSPLive.allowedMultipliers
        let unknown = RendererCapabilities.unknown
        XCTAssertEqual(unknown.resolvedMultiplier(mode: .auto, nativeRate: StreamFormat.cdRate, allowed: allowed), 1)
        for mode in DSPMultiplierMode.manualCases {
            XCTAssertEqual(
                unknown.resolvedMultiplier(mode: mode, nativeRate: StreamFormat.cdRate, allowed: allowed),
                Int(mode.rawValue)
            )
        }
        let empty = RendererCapabilities(rates: [], bitDepths: [24], channels: 2)
        XCTAssertEqual(empty.resolvedMultiplier(mode: .auto, nativeRate: StreamFormat.cdRate, allowed: allowed), 1)
        XCTAssertEqual(empty.resolvedMultiplier(mode: .times8, nativeRate: StreamFormat.cdRate, allowed: allowed), 8)

        var open = RendererCapabilities(rates: [StreamFormat.cdRate, StreamFormat.dvdRate], bitDepths: [16, 24], channels: 2)
        open.pcmRateOpen = true
        XCTAssertEqual(open.resolvedMultiplier(mode: .auto, nativeRate: StreamFormat.cdRate, allowed: allowed), 1)
        XCTAssertEqual(open.resolvedMultiplier(mode: .times4, nativeRate: StreamFormat.cdRate, allowed: allowed), 4)

        let dac192 = RendererCapabilities.make(rates: [StreamFormat.cdRate, StreamFormat.dvdRate, 88_200, 96_000, 176_400, 192_000])
        XCTAssertEqual(dac192.resolvedMultiplier(mode: .auto, nativeRate: StreamFormat.cdRate, allowed: allowed), 4)
        XCTAssertEqual(dac192.resolvedMultiplier(mode: .times16, nativeRate: StreamFormat.cdRate, allowed: allowed), 4)
        XCTAssertEqual(dac192.resolvedMultiplier(mode: .times2, nativeRate: StreamFormat.cdRate, allowed: allowed), 2)
        XCTAssertEqual(dac192.resolvedMultiplier(mode: Int(0), nativeRate: StreamFormat.cdRate, allowed: allowed), 4)

        let dac48 = RendererCapabilities(rates: [StreamFormat.cdRate, StreamFormat.dvdRate], bitDepths: [16, 24], channels: 2)
        XCTAssertEqual(dac48.resolvedMultiplier(mode: .auto, nativeRate: StreamFormat.cdRate, allowed: allowed), 1)
        XCTAssertEqual(dac48.resolvedMultiplier(mode: .times4, nativeRate: StreamFormat.cdRate, allowed: allowed), 1)
    }

    func testRendererProfilePersistsMultiplierAsIntAndClamps() throws {
        let profile = RendererProfile(key: "box", name: "Box", dspEnabled: true, dspMultiplierMode: .times8)
        XCTAssertEqual(profile.dspMultiplierMode, .times8)
        XCTAssertTrue(profile.summary.contains("DSP 8×"))
        let auto = RendererProfile(key: "box", name: "Box", dspEnabled: true, dspMultiplierMode: .auto)
        XCTAssertTrue(auto.summary.contains("DSP Auto"))
        let off = RendererProfile(key: "box", name: "Box", dspEnabled: false, dspMultiplierMode: .times4)
        XCTAssertTrue(off.summary.contains("DSP off"))
        let bad = RendererProfile(key: "box", name: "Box", dspEnabled: true, dspMultiplierMode: DSPMultiplierMode.clamped(3))
        XCTAssertEqual(bad.dspMultiplierMode, .auto)
        let data = try JSONEncoder().encode(profile)
        let object = try JSONSerialization.jsonObject(with: data) as? [String: Any]
        XCTAssertEqual(object?["dspMultiplierMode"] as? Int, 8)
        let decoded = try JSONDecoder().decode(
            RendererProfile.self,
            from: Data(#"{"key":"box","name":"Box","streamBody":"wav","wavUnknownLength":false,"adapterBSDName":"","dspEnabled":true,"dspMultiplierMode":1,"always24BitPipe":false,"dspOutputBits":32,"dspLimitCeilingDb":-0.1,"lanMonitorEnabled":true}"#.utf8)
        )
        XCTAssertEqual(decoded.dspMultiplierMode, .auto)
    }

    /// Badge / save / nativeDepth for every kind; normal 16/24 + outlier fallbacks.
    func testTapPayloadKindEveryCaseBadgeSaveAndNativeDepth() {
        XCTAssertEqual(TapPayloadKind.allCases.count, 6)
        let rows: [(TapPayloadKind, String, Int?, Int, Int)] = [
            (.unknown, "INT24", 24, 16, 24),
            (.float32, "INT24", 24, 16, 24),
            (.int16, "INT16", 16, 16, 16),
            (.int24, "INT24", 24, 24, 24),
            (.float24, "INT24", 24, 24, 24),
            (.modified24, "MOD24", nil, 24, 24),
        ]
        XCTAssertEqual(Set(rows.map(\.0)), Set(TapPayloadKind.allCases))
        for (kind, badge, save, native16, native24) in rows {
            XCTAssertEqual(kind.badge, badge, "\(kind)")
            XCTAssertEqual(kind.saveCaseBitDepth, save, "\(kind)")
            XCTAssertEqual(kind.nativeBitDepth(fallback: 16), native16, "\(kind) 16")
            XCTAssertEqual(kind.nativeBitDepth(fallback: 24), native24, "\(kind) 24")
            XCTAssertEqual(kind.isInt16, kind == .int16)
            XCTAssertEqual(TapPayloadChrome.qualityIsInt16(kind), kind == .int16)
            XCTAssertEqual(TapPayloadChrome.saveCaseBits(kind, fallback: 16), save ?? 16, "\(kind)")
        }
        XCTAssertEqual(TapPayloadKind(badge: "INT16"), .int16)
        XCTAssertEqual(TapPayloadKind(badge: "INT24"), .int24)
        XCTAssertEqual(TapPayloadKind(badge: "MOD24"), .modified24)
        XCTAssertEqual(TapPayloadKind(badge: "int16"), .unknown)
        XCTAssertEqual(TapPayloadKind(badge: " Float32 "), .unknown)
        XCTAssertEqual(TapPayloadKind(badge: nil), .unknown)
        XCTAssertEqual(TapPayloadKind(badge: "nope"), .unknown)
        XCTAssertEqual(TapPayloadKind(badge: ""), .unknown)

        let fallbacks = [0, 8, 15, 16, 20, 24, 32, Int.max, Int.min]
        for kind in TapPayloadKind.allCases {
            for fallback in fallbacks {
                let native = kind.nativeBitDepth(fallback: fallback)
                switch kind {
                case .int16:
                    XCTAssertEqual(native, 16, "\(kind) \(fallback)")
                case .int24, .float24, .modified24:
                    XCTAssertEqual(native, 24, "\(kind) \(fallback)")
                case .unknown, .float32:
                    XCTAssertEqual(native, StreamFormat.tapWidth(fallback), "\(kind) \(fallback)")
                }
                let save = TapPayloadChrome.saveCaseBits(kind, fallback: fallback)
                if let bits = kind.saveCaseBitDepth {
                    XCTAssertEqual(save, bits, "\(kind) \(fallback)")
                } else {
                    XCTAssertEqual(save, StreamFormat.tapWidth(fallback), "MOD24 \(fallback)")
                }
            }
        }
    }

    func testHopNativeBitsEnumeratesKindConfirmModifiedAndMusicWidth() {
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
                        XCTAssertEqual(
                            typed,
                            kind.hopNativeBits(confirmed: confirmed, modified: modified, musicBits: music),
                            "\(kind) conf=\(confirmed) mod=\(modified) music=\(music)"
                        )
                        if modified {
                            XCTAssertEqual(typed, 24)
                            continue
                        }
                        if kind == .int16 {
                            XCTAssertEqual(typed, 16)
                            continue
                        }
                        if confirmed {
                            XCTAssertEqual(typed, 24)
                        } else {
                            XCTAssertEqual(typed, music >= 24 ? 24 : 16)
                        }
                    }
                }
            }
        }
        XCTAssertEqual(PackedPipe.hopNativeBits(tapBadge: "INT16", tapConfirmed: false, tapModified: false, musicBits: 16), 16)
        XCTAssertEqual(PackedPipe.hopNativeBits(tapBadge: "INT24", tapConfirmed: false, tapModified: false, musicBits: 16), 16)
        XCTAssertEqual(PackedPipe.hopNativeBits(tapBadge: "INT24", tapConfirmed: true, tapModified: false, musicBits: 16), 24)
        XCTAssertEqual(PackedPipe.hopNativeBits(tapBadge: "MOD24", tapConfirmed: true, tapModified: false, musicBits: 16), 24)
        XCTAssertEqual(PackedPipe.hopNativeBits(tapBadge: "INT16", tapConfirmed: true, tapModified: true, musicBits: 16), 24)
    }

    /// SOAP tokens + whitespace/case outliers + non-finite HTTP-in.
    func testDMRParseEverySOAPTokenEmptyWhitespaceLowercaseAndOther() {
        XCTAssertEqual(DMRTransportState.soapCases.count, 5)
        XCTAssertEqual(DMRTransportState.parse("STOPPED"), .stopped)
        XCTAssertEqual(DMRTransportState.parse("PLAYING"), .playing)
        XCTAssertEqual(DMRTransportState.parse("PAUSED_PLAYBACK"), .pausedPlayback)
        XCTAssertEqual(DMRTransportState.parse("TRANSITIONING"), .transitioning)
        XCTAssertEqual(DMRTransportState.parse("NO_MEDIA_PRESENT"), .noMediaPresent)
        XCTAssertEqual(DMRTransportState.parse("playing"), .playing)
        XCTAssertEqual(DMRTransportState.parse("  STOPPED  "), .stopped)
        XCTAssertEqual(DMRTransportState.parse(""), .stopped)
        XCTAssertEqual(DMRTransportState.parse("   "), .stopped)
        XCTAssertEqual(DMRTransportState.parse("RECORDING"), .other("RECORDING"))
        XCTAssertEqual(DMRTransportState.parse(" recording "), .other(" recording "))
        for state in DMRTransportState.soapCases {
            XCTAssertEqual(DMRTransportState.parse(state.soap), state)
            XCTAssertEqual(DMRTransportState.parse(state.soap.lowercased()), state)
            XCTAssertEqual(DMRTransportState.parse("  \(state.soap)  "), state)
            XCTAssertEqual(DMRTransportState.parse(state.soap.capitalized), state)
            XCTAssertEqual(state.chromeSOAPRow(), state.soap)
        }
        XCTAssertEqual(DMRTransportState.parse("No_Media_Present"), .noMediaPresent)
        XCTAssertEqual(DMRTransportState.parse("Paused_Playback"), .pausedPlayback)
        XCTAssertEqual(
            Set(DMRTransportState.soapCases.map(\.soap)),
            ["STOPPED", "PLAYING", "PAUSED_PLAYBACK", "TRANSITIONING", "NO_MEDIA_PRESENT"]
        )
        XCTAssertTrue(DMRTransportState.playing.isPlaying)
        for state in DMRTransportState.soapCases where state != .playing {
            XCTAssertFalse(state.isPlaying, "\(state)")
        }
        XCTAssertTrue(DMRTransportState.stopped.isIdleStopped)
        XCTAssertTrue(DMRTransportState.noMediaPresent.isIdleStopped)
        XCTAssertTrue(DMRTransportState.other("").isIdleStopped)
        XCTAssertTrue(DMRTransportState.other("  ").isIdleStopped)
        XCTAssertFalse(DMRTransportState.playing.isIdleStopped)
        XCTAssertFalse(DMRTransportState.pausedPlayback.isIdleStopped)
        XCTAssertFalse(DMRTransportState.transitioning.isIdleStopped)
        XCTAssertFalse(DMRTransportState.other("RECORDING").isIdleStopped)
        XCTAssertEqual(DMRTransportState.playing.soap, "PLAYING")
        XCTAssertEqual(DMRTransportState.pausedPlayback.soap, "PAUSED_PLAYBACK")
        XCTAssertEqual(DMRTransportState.other("RECORDING").soap, "RECORDING")
        XCTAssertEqual(DMRTransportState.other("A"), DMRTransportState.other("A"))
        XCTAssertNotEqual(DMRTransportState.other("A"), DMRTransportState.other("B"))

        XCTAssertEqual(DMRTransportState.other("\n\t").chromeSOAPRow(), "—")
        XCTAssertFalse(DMRTransportState.stopped.httpInIsPlaying(rxBytesPerSecond: .nan))
        XCTAssertTrue(DMRTransportState.stopped.httpInIsPlaying(rxBytesPerSecond: .infinity))
        XCTAssertFalse(DMRTransportState.stopped.httpInIsPlaying(rxBytesPerSecond: -.infinity))
        XCTAssertTrue(DMRTransportState.playing.httpInIsPlaying(rxBytesPerSecond: .nan))
        XCTAssertEqual(
            DMRTransportState.pausedPlayback.httpInStatus(rxBytesPerSecond: 0, clientCount: 0),
            DMRTransportState.pausedPlayback.soap.capitalized
        )
        XCTAssertEqual(
            DMRTransportState.transitioning.httpInStatus(rxBytesPerSecond: 0, clientCount: 0),
            DMRTransportState.transitioning.soap.capitalized
        )
        XCTAssertEqual(DMRTransportState.other("RECORDING").httpInStatus(rxBytesPerSecond: 0, clientCount: 0), "RECORDING".capitalized)
    }

    func testDMRChromeEnumeratesSOAPRowAndHTTPInStatus() {
        for state in DMRTransportState.soapCases {
            XCTAssertEqual(state.chromeSOAPRow(), state.soap)
        }
        XCTAssertEqual(DMRTransportState.other("").chromeSOAPRow(), "—")
        XCTAssertEqual(DMRTransportState.other("  ").chromeSOAPRow(), "—")
        XCTAssertEqual(DMRTransportState.other("RECORDING").chromeSOAPRow(), "RECORDING")

        let rates: [Double] = [0, 500, 501, 1_000]
        let clients = [0, 1, 2]
        for rate in rates {
            for count in clients {
                for state in DMRTransportState.soapCases + [.other("RECORDING"), .other("")] {
                    let status = state.httpInStatus(rxBytesPerSecond: rate, clientCount: count)
                    let playing = state.httpInIsPlaying(rxBytesPerSecond: rate)
                    XCTAssertEqual(playing, rate > 500 || state.isPlaying)
                    if playing {
                        XCTAssertEqual(status, "Playing")
                    } else if count > 0 {
                        XCTAssertEqual(status, "Waiting PCM")
                    } else if state.isIdleStopped {
                        XCTAssertEqual(status, "Idle")
                    } else {
                        XCTAssertEqual(status, state.soap.capitalized)
                    }
                }
            }
        }
    }

    func testHALObjectIDTreatsZeroAndUnknownAsAbsent() {
        XCTAssertEqual(AudioObjectID(kAudioObjectUnknown), 0)
        XCTAssertFalse(HALObjectID.none.isPresent)
        XCTAssertFalse(HALObjectID(0).isPresent)
        XCTAssertFalse(HALObjectID(AudioObjectID(kAudioObjectUnknown)).isPresent)
        XCTAssertNil(HALObjectID(0).present)
        XCTAssertNil(HALObjectID.present(0))
        XCTAssertNil(HALObjectID.present(AudioObjectID(kAudioObjectUnknown)))
        let live = HALObjectID(7)
        XCTAssertTrue(live.isPresent)
        XCTAssertEqual(live.present, 7)
        XCTAssertEqual(HALObjectID.present(7), live)
        XCTAssertEqual(HALObjectID.present(7)?.rawValue, 7)
        XCTAssertEqual(HALObjectID.present(42)?.rawValue, 42)
        XCTAssertEqual(AudioObjectID(12).asHAL, HALObjectID(12))
        XCTAssertNotEqual(HALObjectID(1), HALObjectID(2))
        XCTAssertEqual(Set([HALObjectID(1), HALObjectID(1), HALObjectID(2)]).count, 2)
        XCTAssertTrue(HALObjectID(AudioObjectID.max).isPresent)
        XCTAssertNil(HALObjectID.present(0)?.rawValue)
        XCTAssertEqual(HALObjectID.none.rawValue, 0)
        XCTAssertEqual(HALObjectID.none, HALObjectID(AudioObjectID(kAudioObjectUnknown)))
    }

    // DSPOutputPick: legal cases + JSON Int + clamp outliers.
}
