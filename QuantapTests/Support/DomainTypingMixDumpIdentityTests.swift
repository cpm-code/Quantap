import CoreAudio
@testable import Quantap
import Testing

extension DomainTypingTests {
    @Test func mixDumpIdentityUsesPresentIDsNotZeroSentinel() {
        let loopback = HALObjectID(1)
        let output = HALObjectID(2)
        let tap = HALObjectID(3)
        let localDAC = HALObjectID(4)
        #expect(isMusicMixDump(
            device: loopback,
            loopback: loopback,
            musicSharesLocalDAC: false,
            output: output,
            tapAggregate: tap
        ))
        #expect(!isMusicMixDump(device: tap, loopback: loopback, musicSharesLocalDAC: false, output: output, tapAggregate: tap))
        #expect(!isMusicMixDump(
            device: .none,
            loopback: loopback,
            musicSharesLocalDAC: false,
            output: output,
            tapAggregate: tap
        ))
        #expect(!isMusicMixDump(
            device: HALObjectID(AudioObjectID(kAudioObjectUnknown)),
            loopback: loopback,
            musicSharesLocalDAC: false,
            output: output,
            tapAggregate: tap
        ))
        #expect(isMusicMixDump(device: output, loopback: .none, musicSharesLocalDAC: true, output: output, tapAggregate: tap))
        #expect(!isMusicMixDump(device: tap, loopback: .none, musicSharesLocalDAC: true, output: output, tapAggregate: tap))
        #expect(isMixDumpDevice(
            device: tap,
            loopback: loopback,
            musicSharesLocalDAC: false,
            output: output,
            tapAggregate: tap,
            localDACClock: localDAC,
            processTapCapture: true
        ))
        #expect(!isMixDumpDevice(
            device: tap,
            loopback: loopback,
            musicSharesLocalDAC: false,
            output: output,
            tapAggregate: tap,
            localDACClock: localDAC,
            processTapCapture: false
        ))
        #expect(!isMixDumpDevice(
            device: .none,
            loopback: loopback,
            musicSharesLocalDAC: true,
            output: output,
            tapAggregate: tap,
            localDACClock: localDAC,
            processTapCapture: true
        ))
        #expect(!isMusicMixDump(
            device: output,
            loopback: loopback,
            musicSharesLocalDAC: false,
            output: output,
            tapAggregate: tap
        ))
        #expect(!isMusicMixDump(
            device: output,
            loopback: .none,
            musicSharesLocalDAC: true,
            output: output,
            tapAggregate: output
        ), "shared Local DAC that is also the TAP aggregate is not Music mix dump")
        #expect(isMixDumpDevice(
            device: output,
            loopback: loopback,
            musicSharesLocalDAC: true,
            output: output,
            tapAggregate: tap,
            localDACClock: localDAC,
            processTapCapture: false
        ))
        #expect(!isMixDumpDevice(
            device: tap,
            loopback: loopback,
            musicSharesLocalDAC: false,
            output: output,
            tapAggregate: tap,
            localDACClock: tap,
            processTapCapture: true
        ), "TAP aggregate that is the Local DAC clock is not a mix-dump physical write")
        #expect(!isMixDumpDevice(
            device: HALObjectID(9),
            loopback: loopback,
            musicSharesLocalDAC: false,
            output: output,
            tapAggregate: tap,
            localDACClock: localDAC,
            processTapCapture: true
        ))
        #expect(isMixDumpDevice(
            device: HALObjectID(3),
            loopback: HALObjectID(1),
            musicSharesLocalDAC: false,
            output: HALObjectID(2),
            tapAggregate: HALObjectID(3),
            localDACClock: HALObjectID(4),
            processTapCapture: true
        ))
        #expect(!isMixDumpDevice(
            device: HALObjectID(0),
            loopback: HALObjectID(1),
            musicSharesLocalDAC: true,
            output: HALObjectID(2),
            tapAggregate: HALObjectID(3),
            localDACClock: HALObjectID(4),
            processTapCapture: true
        ))
        #expect(isMusicMixDump(
            device: HALObjectID(1),
            loopback: HALObjectID(1),
            musicSharesLocalDAC: false,
            output: HALObjectID(2),
            tapAggregate: HALObjectID(3)
        ))
    }

    @Test func comboEffectiveMultiplierCartesianModeEnabledAppliedAndAllowed() {
        let grids: [[Int]] = [
            DSPLive.allowedMultipliers,
            [2, 4],
            [4, 8, 16],
            [16],
            [],
        ]
        let applieds = [-8, -1, 0, 1, 2, 4, 8, 16, 32]
        for enabled in [false, true] {
            for mode in DSPMultiplierMode.allCases {
                for applied in applieds {
                    for allowed in grids {
                        let got = DSPComboSnapshot.effectiveMultiplier(
                            enabled: enabled,
                            mode: mode,
                            applied: applied,
                            allowed: allowed
                        )
                        let want: Int = if enabled {
                            max(applied, 1)
                        } else if mode == .times1 {
                            1
                        } else if allowed.isEmpty {
                            1
                        } else if mode.isAuto {
                            allowed.max() ?? 1
                        } else if allowed.contains(Int(mode.rawValue)) {
                            Int(mode.rawValue)
                        } else {
                            // Nearest legal L: below the pick first, else the first above.
                            allowed.filter { $0 <= Int(mode.rawValue) }.max()
                                ?? allowed.filter { $0 > Int(mode.rawValue) }.min()
                                ?? 1
                        }
                        #expect(got == want, "on=\(enabled) \(mode) applied=\(applied) allowed=\(allowed)")
                    }
                }
            }
        }
        #expect(DSPComboSnapshot.effectiveMultiplier(enabled: false, mode: Int(3), applied: 1, allowed: DSPLive.allowedMultipliers) == DSPComboSnapshot.effectiveMultiplier(enabled: false, mode: .auto, applied: 1, allowed: DSPLive.allowedMultipliers), "invalid Int mode clamps to Auto before effective L")
        #expect(DSPComboSnapshot.effectiveMultiplier(enabled: false, mode: Int(-1), applied: 1, allowed: DSPLive.allowedMultipliers) == 16)
        #expect(DSPComboSnapshot.effectiveMultiplier(enabled: true, mode: Int(8), applied: 2, allowed: []) == 2)
    }
}

/// Device=0 cases keep the Swift `HALObjectID.isPresent` guard the shell had;
/// C compares raw IDs only.
private func isMusicMixDump(
    device: HALObjectID,
    loopback: HALObjectID,
    musicSharesLocalDAC: Bool,
    output: HALObjectID,
    tapAggregate: HALObjectID
) -> Bool {
    guard device.isPresent else { return false }
    return quantap_mix_dump_is_music(
        device.rawValue,
        loopback.rawValue,
        musicSharesLocalDAC ? 1 : 0,
        output.rawValue,
        tapAggregate.rawValue
    ) != 0
}

private func isMixDumpDevice(
    device: HALObjectID,
    loopback: HALObjectID,
    musicSharesLocalDAC: Bool,
    output: HALObjectID,
    tapAggregate: HALObjectID,
    localDACClock: HALObjectID,
    processTapCapture: Bool
) -> Bool {
    guard device.isPresent else { return false }
    return quantap_mix_dump_is_device(
        device.rawValue,
        loopback.rawValue,
        musicSharesLocalDAC ? 1 : 0,
        output.rawValue,
        tapAggregate.rawValue,
        localDACClock.rawValue,
        processTapCapture ? 1 : 0
    ) != 0
}

extension DomainTypingTests {
    @Test func resolvedMultiplierIntOverloadDoesNotClampInvalidL() {
        let allowed = DSPLive.allowedMultipliers
        let dac192 = RendererCapabilities.make(rates: [StreamFormat.cdRate, StreamFormat.dvdRate, 88_200, 96_000, 176_400, 192_000])
        #expect(dac192.resolvedMultiplier(mode: Int(3), nativeRate: StreamFormat.cdRate, allowed: allowed) == 3)
        #expect(dac192.resolvedMultiplier(mode: DSPMultiplierMode.clamped(3), nativeRate: StreamFormat.cdRate, allowed: allowed) == 4, "typed clamp to Auto uses the grid max, leftover Int 3 does not")
        #expect(dac192.resolvedMultiplier(mode: Int(1), nativeRate: StreamFormat.cdRate, allowed: allowed) == 1)
        #expect(dac192.resolvedMultiplier(mode: Int(32), nativeRate: StreamFormat.cdRate, allowed: allowed) == 4)
        let unknown = RendererCapabilities.unknown
        #expect(unknown.resolvedMultiplier(mode: Int(1), nativeRate: StreamFormat.cdRate, allowed: allowed) == 1)
        #expect(unknown.resolvedMultiplier(mode: Int(8), nativeRate: StreamFormat.cdRate, allowed: allowed) == 8)
        #expect(unknown.resolvedMultiplier(mode: Int(3), nativeRate: StreamFormat.cdRate, allowed: allowed) == 1)
        #expect(unknown.resolvedMultiplier(mode: Int(-1), nativeRate: 7_999, allowed: allowed) == 1)
        #expect(StreamFormat.sanitizedRate(0) == StreamFormat.cdRate, "0 Hz is below the 44.1 kHz floor")
        #expect(StreamFormat.sanitizedRate(7_999) == StreamFormat.cdRate)
        #expect(StreamFormat.sanitizedRate(.nan) == StreamFormat.cdRate)
        #expect(StreamFormat.sanitizedRate(.infinity) == StreamFormat.cdRate)
        #expect(StreamFormat.sanitizedRate(-.infinity) == StreamFormat.cdRate)
        #expect(!(StreamFormat.isLiveRate(.nan)))
        #expect(!(StreamFormat.isLiveRate(.infinity)))
        #expect(!(StreamFormat.isLiveRate(7_999)))
        #expect(!(StreamFormat.isLiveRate(8_000)))
        #expect(!(StreamFormat.isLiveRate(22_050)))
        #expect(!(StreamFormat.isLiveRate(32_000)))
        #expect(!(StreamFormat.isLiveRate(44_099)))
        #expect(StreamFormat.isLiveRate(StreamFormat.minRate))
        #expect(StreamFormat.minRate == StreamFormat.cdRate)
        #expect(StreamFormat.minRate == StreamFormat.cdRate)
        #expect(SRCDesign.minRate == StreamFormat.minRate)
        #expect(quantap_pcm_min_rate() == StreamFormat.cdRate)
        #expect(StreamFormat.sanitizedRate(StreamFormat.minRate) == StreamFormat.minRate)
        #expect(StreamFormat.sanitizedRate(8_000) == StreamFormat.cdRate)
        #expect(StreamFormat.sanitizedRate(8_001) == StreamFormat.cdRate)
        #expect(StreamFormat.sanitizedRate(32_000) == StreamFormat.cdRate)
        #expect(StreamFormat.usbPCMRates == [
            StreamFormat.cdRate, StreamFormat.dvdRate, 88_200, 96_000,
            176_400, 192_000, 352_800, 384_000,
            705_600, 768_000,
        ])
        #expect(StreamFormat.usbPCMRates.count == 10)
        for rate in StreamFormat.usbPCMRates {
            #expect(StreamFormat.isLiveRate(rate), "\(rate)")
            #expect(StreamFormat.sanitizedRate(rate) == rate)
        }
        #expect(StreamFormat.capRate(StreamFormat.cdRate, to: [7_999, StreamFormat.dvdRate]) == StreamFormat.dvdRate)
        #expect(StreamFormat.capRate(StreamFormat.minRate, to: [StreamFormat.minRate, StreamFormat.cdRate]) == StreamFormat.minRate)
        #expect(StreamFormat.capRate(StreamFormat.cdRate, to: [7_999]) == StreamFormat.cdRate, "sub-floor advertised rates drop out")
        #expect(dac192.resolvedMultiplier(mode: .times8, nativeRate: 0, allowed: allowed) == 4, "0 Hz sanitizes to 44.1 so Auto-grid max L is 4, then min(8, 4)")
        #expect(dac192.resolvedMultiplier(mode: .auto, nativeRate: 7_999, allowed: allowed) == 4, "sub-44.1 kHz sanitizes to 44.1; Auto is 44.1×4")
        #expect(dac192.resolvedMultiplier(mode: .auto, nativeRate: .nan, allowed: allowed) == 4)
        #expect(dac192.resolvedMultiplier(mode: .auto, nativeRate: .infinity, allowed: allowed) == 4)
        #expect(dac192.resolvedMultiplier(mode: .times2, nativeRate: -1, allowed: allowed) == 2)
        #expect(dac192.resolvedMultiplier(mode: .times4, nativeRate: StreamFormat.dvdRate, allowed: allowed) == 4)
        #expect(dac192.resolvedMultiplier(mode: .times16, nativeRate: StreamFormat.dvdRate, allowed: allowed) == 4)
    }

    @Test func aBCompareResolvedLMatchesEveryModePairAndNonPositiveL() {
        for live in DSPMultiplierMode.allCases {
            for preset in DSPMultiplierMode.allCases {
                #expect(DSPABCompare.resolvedLMatches(
                    liveMode: live, liveL: 8, presetMode: preset, presetResolvedL: 8
                ), "matching L \(live) vs \(preset)")
                #expect(DSPABCompare.resolvedLMatches(
                    liveMode: live, liveL: 8, presetMode: preset, presetResolvedL: 4
                ) == (live == preset), "mismatched L \(live) vs \(preset)")
            }
        }
        #expect(DSPABCompare.resolvedLMatches(liveMode: .times2, liveL: 2, presetMode: .times2, presetResolvedL: 99))
        #expect(DSPABCompare.resolvedLMatches(liveMode: .auto, liveL: 0, presetMode: .times4, presetResolvedL: 1))
        #expect(DSPABCompare.resolvedLMatches(liveMode: .times8, liveL: -4, presetMode: .times16, presetResolvedL: 0))
        #expect(!(DSPABCompare.resolvedLMatches(liveMode: .times2, liveL: 0, presetMode: .times4, presetResolvedL: 4)))
        #expect(DSPABCompare.resolvedLMatches(liveMode: Int(3), liveL: 8, presetMode: Int(99), presetResolvedL: 1))
    }
}
