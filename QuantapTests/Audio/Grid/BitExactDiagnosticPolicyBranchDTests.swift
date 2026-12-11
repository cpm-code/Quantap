import CoreAudio
@testable import Quantap
import Testing

extension BitExactDiagnosticPolicyTests {
    @Test func allowOnceBitExactMomentDeniesEveryOp() {
        let live = TapLifecycleSnapshot.afterAllow
        for op in AllowOnce.Op.allCases {
            #expect(!(AllowOnce.permits(op, during: .bitExactDiagnostic, snapshot: live)), "bitExactDiagnostic must not \(op) after Allow")
        }
        #expect(!(AllowOnce.requires(.mixNominalSampleRate, during: .bitExactDiagnostic)))
        #expect(!(quantap_bit_exact_diagnostic_may_follow_music_clock(1) != 0))
        #expect(quantap_bit_exact_diagnostic_may_follow_music_clock(0) != 0)
    }

    func cleanSnapshot() -> EngineDiagnosticSnapshot {
        EngineDiagnosticSnapshot(
            dspEnabled: false,
            dspABBypass: false,
            toneABBypass: false,
            toneShaping: false,
            outputVolume: 1,
            allowAboveSafety: true,
            outputMuted: false,
            always24BitPipe: false,
            always32BitPipe: false
        )
    }

    func hop(_ snap: BitExactPathSnapshot, _ id: String) -> BitExactDiagnosticHop {
        let hops = snap.diagnosticHops()
        guard let found = hops.first(where: { $0.id == id }) else {
            Issue.record("missing hop \(id) in \(hops.map(\.id))")
            return BitExactDiagnosticHop(id: id, caption: "", width: "", detail: "")
        }
        return found
    }

    func snap(
        source: BitExactDiagnosticSourceKind = .synthetic(
            depth: .int24,
            rateLabel: "44.1 kHz",
            stereo: .identical
        ),
        tapOut: HopWidth = .int24,
        tapQuality: String = "bit-perfect",
        handoff: HopWidth = .int24,
        packed: HopWidth = .int24,
        packedRate: String = "44.1 kHz",
        dspOn: Bool = false,
        always24: Bool = false,
        always24Parked: Bool = false,
        showsHTTP: Bool = false,
        httpSending: Bool = false,
        showsDAC: Bool = true,
        auhal: HopWidth = .int24,
        device: HopWidth = .int24,
        integerClient: Bool = true,
        integerDeclined: Bool = false,
        usbVolume: Bool = true,
        deviceName: String = "FiiO KA3",
        remaining: Int? = 4,
        active: Bool = true,
        ingestOn: Bool = true,
        musicPlaying: Bool = false
    ) -> BitExactPathSnapshot {
        AudioTestHelpers.bitExactPathSnap(
            source: source,
            tapOut: tapOut,
            tapQuality: tapQuality,
            handoff: handoff,
            packed: packed,
            packedRate: packedRate,
            dspOn: dspOn,
            always24: always24,
            always24Parked: always24Parked,
            showsHTTP: showsHTTP,
            httpSending: httpSending,
            showsDAC: showsDAC,
            auhal: auhal,
            device: device,
            integerClient: integerClient,
            integerDeclined: integerDeclined,
            usbVolume: usbVolume,
            deviceName: deviceName,
            remaining: remaining,
            active: active,
            ingestOn: ingestOn,
            musicPlaying: musicPlaying
        )
    }

    func makeWAV(
        rate: Int,
        depth: Int,
        pcm: Data,
        channels: Int = 2,
        audioFormat: UInt16 = 1,
        validBits: Int? = nil,
        containerBytes: Int? = nil,
        fmtSize: UInt32? = nil,
        extraOddList: Bool = false
    ) -> Data {
        AudioTestHelpers.makeWAV(
            rate: rate,
            depth: depth,
            pcm: pcm,
            channels: channels,
            audioFormat: audioFormat,
            validBits: validBits,
            containerBytes: containerBytes,
            fmtSize: fmtSize,
            extraOddList: extraOddList
        )
    }

    func makeWAVFmtOnly(rate: Int, depth: Int) -> Data {
        var data = Data()
        func appendASCII(_ s: String) {
            data.append(contentsOf: s.utf8)
        }
        func appendU16(_ v: UInt16) {
            var le = v.littleEndian
            withUnsafeBytes(of: &le) { data.append(contentsOf: $0) }
        }
        func appendU32(_ v: UInt32) {
            var le = v.littleEndian
            withUnsafeBytes(of: &le) { data.append(contentsOf: $0) }
        }
        appendASCII("RIFF")
        appendU32(36)
        appendASCII("WAVE")
        appendASCII("fmt ")
        appendU32(16)
        appendU16(1)
        appendU16(2)
        appendU32(UInt32(rate))
        appendU32(UInt32(rate * 4))
        appendU16(4)
        appendU16(UInt16(depth))
        return data
    }
}

extension BitExactDiagnosticPolicyTests {
    @Test func bitExactPlayGateHardStartGates() {
        func block(
            ingest: Bool = true,
            music: Bool = false,
            holdCause: LocalDACHoldCause = .none,
            dac: Bool = true,
            localDAC: Bool = true,
            usb: Bool = true,
            integer: Bool = true,
            declined: Bool = false
        ) -> BitExactPlayBlock? {
            BitExactPlayGate.block(
                ingestOn: ingest,
                musicPlaying: music,
                holdCause: holdCause,
                isLocalDACMode: dac,
                localDACLive: localDAC,
                usbVolume: usb,
                integerClient: integer,
                integerDeclined: declined
            )
        }
        func mayBegin(
            ingest: Bool = true,
            music: Bool = false,
            holdCause: LocalDACHoldCause = .none,
            dac: Bool = true,
            localDAC: Bool = true,
            usb: Bool = true,
            integer: Bool = true,
            declined: Bool = false
        ) -> Bool {
            BitExactPlayGate.mayBegin(
                ingestOn: ingest,
                musicPlaying: music,
                holdCause: holdCause,
                isLocalDACMode: dac,
                localDACLive: localDAC,
                usbVolume: usb,
                integerClient: integer,
                integerDeclined: declined
            )
        }
        func disabledReason(
            ingest: Bool = true,
            music: Bool = false,
            holdCause: LocalDACHoldCause = .none,
            dac: Bool = true,
            localDAC: Bool = true,
            usb: Bool = true,
            integer: Bool = true,
            declined: Bool = false
        ) -> String {
            BitExactPlayGate.disabledReason(
                ingestOn: ingest,
                musicPlaying: music,
                holdCause: holdCause,
                isLocalDACMode: dac,
                localDACLive: localDAC,
                usbVolume: usb,
                integerClient: integer,
                integerDeclined: declined
            )
        }

        #expect(BitExactPlayBlock.allCases.count == 11)
        #expect(LocalDACHoldCause.allCases.count == 5)
        #expect(block() == nil)
        #expect(mayBegin())
        #expect(disabledReason() == "")

        #expect(block(music: true) == .musicPlaying)
        #expect(block(ingest: false) == .ingestOff)
        #expect(block(holdCause: .mixHuntWait) == .localDACHoldWait)
        #expect(block(holdCause: .startHog) == .localDACHoldStartHog)
        #expect(block(holdCause: .waitExpired) == .localDACHoldExpired)
        #expect(block(holdCause: .keepProve) == .localDACHoldKeepProve)
        #expect(block(dac: false) == .notLocalDACMode)
        #expect(block(localDAC: false) == .localDACNotLive)
        #expect(block(usb: false) == .softwareVolume)
        #expect(block(integer: false, declined: true) == .integerDeclined)
        #expect(block(integer: true, declined: true) == .integerDeclined)
        #expect(block(integer: false) == .notIntegerClient)

        #expect(block(ingest: false, music: true, holdCause: .mixHuntWait) == .musicPlaying)
        #expect(block(ingest: false, holdCause: .waitExpired, dac: false) == .ingestOff)
        #expect(block(holdCause: .startHog, dac: false, localDAC: false) == .localDACHoldStartHog)
        #expect(block(dac: false, localDAC: false, usb: false) == .notLocalDACMode)
        #expect(block(localDAC: false, usb: false, integer: false) == .localDACNotLive)
        #expect(block(usb: false, integer: false, declined: true) == .softwareVolume)
        #expect(block(integer: false, declined: true) == .integerDeclined)

        #expect(BitExactPlayGate.reason(.musicPlaying) == BitExactMusicBanner.pauseBeforePlay)
        #expect(BitExactPlayGate.reason(.ingestOff) == "Start ingest first so the DAC can play the pattern.")
        #expect(BitExactPlayGate.reason(.localDACHoldWait) == LocalDACHoldCause.mixHuntWait.playReason)
        #expect(BitExactPlayGate.reason(.localDACHoldStartHog) == LocalDACHoldCause.startHog.playReason)
        #expect(BitExactPlayGate.reason(.localDACHoldExpired) == LocalDACHoldCause.waitExpired.playReason)
        #expect(BitExactPlayGate.reason(.localDACHoldKeepProve) == LocalDACHoldCause.keepProve.playReason)
        #expect(!(BitExactPlayGate.reason(.localDACHoldExpired).localizedCaseInsensitiveContains("wait, then")), "expired Play-reason must not tell the user to wait")
        #expect(BitExactPlayGate.reason(.notLocalDACMode) == "Play needs the Local DAC output so 0 dBFS reaches the chip.")
        #expect(BitExactPlayGate.reason(.localDACNotLive) == "Start ingest first so the DAC is hogged.")
        #expect(BitExactPlayGate.reason(.softwareVolume) == "Pick USB volume so PCM stays 1 (bit-perfect).")
        #expect(BitExactPlayGate.reason(.integerDeclined) == "Integer AUHAL was declined — Play would be float32, not bit-perfect.")
        #expect(BitExactPlayGate.reason(.notIntegerClient) == "Wait for integer AUHAL — float32 is not a bit-perfect listen.")
        for playBlock in BitExactPlayBlock.allCases {
            #expect(!(BitExactPlayGate.reason(playBlock).isEmpty))
        }
        #expect(BitExactPlayGate.playBlock(for: .none) == nil)
        #expect(BitExactPlayGate.playBlock(for: .mixHuntWait) == .localDACHoldWait)
        #expect(BitExactPlayGate.playBlock(for: .startHog) == .localDACHoldStartHog)
        #expect(BitExactPlayGate.playBlock(for: .waitExpired) == .localDACHoldExpired)
        #expect(BitExactPlayGate.playBlock(for: .keepProve) == .localDACHoldKeepProve)
        for cause in LocalDACHoldCause.allCases {
            if cause.isHolding {
                #expect(!(cause.playReason.isEmpty), "\(cause.rawValue)")
                #expect(!(cause.qualityHelp?.isEmpty ?? true), "\(cause.rawValue)")
                #expect((cause.tapCardLabel == "Held") == (cause == .waitExpired), "\(cause.rawValue)")
            } else {
                #expect(cause.playReason == "")
                #expect(cause.qualityHelp == nil)
                #expect(cause.tapCardLabel == nil)
            }
        }

        #expect(!mayBegin(music: true))
        #expect(!mayBegin(ingest: false))
        #expect(!mayBegin(holdCause: .mixHuntWait))
        #expect(!mayBegin(holdCause: .waitExpired))
        #expect(!mayBegin(dac: false))
        #expect(!mayBegin(localDAC: false))
        #expect(!mayBegin(usb: false), "software volume is not a bit-perfect listen")
        #expect(!mayBegin(integer: false, declined: true))
        #expect(!mayBegin(integer: false))

        #expect(disabledReason(music: true) == BitExactMusicBanner.pauseBeforePlay)
        #expect(disabledReason(holdCause: .mixHuntWait) == BitExactPlayGate.reason(.localDACHoldWait))
        #expect(disabledReason(holdCause: .waitExpired) == BitExactPlayGate.reason(.localDACHoldExpired))
        #expect(disabledReason(usb: false) == BitExactPlayGate.reason(.softwareVolume))

        #expect(BitExactPlayGate.block(
            ingestOn: true,
            musicPlaying: false,
            holdCause: .mixHuntWait,
            isLocalDACMode: true,
            localDACLive: true,
            usbVolume: true,
            integerClient: true,
            integerDeclined: false
        ) == .localDACHoldWait)
        #expect(BitExactPlayGate.block(
            ingestOn: true,
            musicPlaying: false,
            holdCause: .startHog,
            isLocalDACMode: true,
            localDACLive: true,
            usbVolume: true,
            integerClient: true,
            integerDeclined: false
        ) == .localDACHoldStartHog)

        var seen = Set<BitExactPlayBlock>()
        let flags = [false, true]
        for music in flags {
            for ingest in flags {
                for holdCause in LocalDACHoldCause.allCases {
                    for dac in flags {
                        for localDAC in flags {
                            for usb in flags {
                                for integer in flags {
                                    for declined in flags {
                                        let expected: BitExactPlayBlock? = if music {
                                            .musicPlaying
                                        } else if !ingest {
                                            .ingestOff
                                        } else if let hold = BitExactPlayGate.playBlock(for: holdCause) {
                                            hold
                                        } else if !dac {
                                            .notLocalDACMode
                                        } else if !localDAC {
                                            .localDACNotLive
                                        } else if !usb {
                                            .softwareVolume
                                        } else if declined {
                                            .integerDeclined
                                        } else if !integer {
                                            .notIntegerClient
                                        } else {
                                            nil
                                        }
                                        let got = BitExactPlayGate.block(
                                            ingestOn: ingest,
                                            musicPlaying: music,
                                            holdCause: holdCause,
                                            isLocalDACMode: dac,
                                            localDACLive: localDAC,
                                            usbVolume: usb,
                                            integerClient: integer,
                                            integerDeclined: declined
                                        )
                                        #expect(got == expected, "music=\(music) ingest=\(ingest) hold=\(holdCause) dac=\(dac) localDAC=\(localDAC) usb=\(usb) integer=\(integer) declined=\(declined)")
                                        #expect(BitExactPlayGate.mayBegin(
                                            ingestOn: ingest,
                                            musicPlaying: music,
                                            holdCause: holdCause,
                                            isLocalDACMode: dac,
                                            localDACLive: localDAC,
                                            usbVolume: usb,
                                            integerClient: integer,
                                            integerDeclined: declined
                                        ) == (expected == nil))
                                        #expect(BitExactPlayGate.disabledReason(
                                            ingestOn: ingest,
                                            musicPlaying: music,
                                            holdCause: holdCause,
                                            isLocalDACMode: dac,
                                            localDACLive: localDAC,
                                            usbVolume: usb,
                                            integerClient: integer,
                                            integerDeclined: declined
                                        ) == (expected.map(BitExactPlayGate.reason) ?? ""))
                                        if let got {
                                            seen.insert(got)
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
        #expect(seen == Set(BitExactPlayBlock.allCases))
    }

    @Test func listenSafetyCopyNamesAmpAndHeadphones() {
        #expect(BitExactListenSafety.short == "amp or headphones off or very low (0 dBFS)")
        #expect(BitExactListenSafety.confirm.contains("Full-scale 0 dBFS on the Local DAC"))
        #expect(BitExactListenSafety.confirm.contains("Unplug headphones"))
        #expect(BitExactListenSafety.confirm.contains("amplifier and speakers off or very low"))
    }
}
