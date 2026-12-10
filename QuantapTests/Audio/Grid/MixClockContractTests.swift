import CoreAudio
@testable import Quantap
import XCTest

/// HAL-plan table, mix-dump Set gate, and app call-site lock.
/// Does not Start Core Audio or mint TCC.
final class MixClockContractTests: XCTestCase {
    func testMusicMixDumpIsLoopbackNotTapAggregate() {
        let loopback: UInt32 = 1
        let output: UInt32 = 2
        let tap: UInt32 = 3
        let localDAC: UInt32 = 4

        XCTAssertTrue(
            isMusicMixDump(
                device: loopback,
                loopbackID: loopback,
                musicSharesLocalDAC: false,
                outputDeviceID: output,
                tapAggregateID: tap
            )
        )
        XCTAssertFalse(
            isMusicMixDump(
                device: tap,
                loopbackID: loopback,
                musicSharesLocalDAC: false,
                outputDeviceID: output,
                tapAggregateID: tap
            ),
            "TAP aggregate NominalSampleRate is TAP identity, not mix clock"
        )
        XCTAssertTrue(
            isMixDumpDevice(
                device: tap,
                loopbackID: loopback,
                musicSharesLocalDAC: false,
                outputDeviceID: output,
                tapAggregateID: tap,
                localDACClockDeviceID: localDAC,
                processTapCapture: true
            )
        )
        XCTAssertTrue(
            isMusicMixDump(
                device: output,
                loopbackID: 0,
                musicSharesLocalDAC: true,
                outputDeviceID: output,
                tapAggregateID: tap
            )
        )
        XCTAssertFalse(
            isMusicMixDump(
                device: tap,
                loopbackID: 0,
                musicSharesLocalDAC: true,
                outputDeviceID: output,
                tapAggregateID: tap
            )
        )
        XCTAssertFalse(
            isMusicMixDump(
                device: 0,
                loopbackID: loopback,
                musicSharesLocalDAC: false,
                outputDeviceID: output,
                tapAggregateID: tap
            )
        )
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

private func isMusicMixDump(
    device: AudioObjectID,
    loopbackID: AudioObjectID,
    musicSharesLocalDAC: Bool,
    outputDeviceID: AudioObjectID,
    tapAggregateID: AudioObjectID
) -> Bool {
    isMusicMixDump(
        device: HALObjectID(device),
        loopback: HALObjectID(loopbackID),
        musicSharesLocalDAC: musicSharesLocalDAC,
        output: HALObjectID(outputDeviceID),
        tapAggregate: HALObjectID(tapAggregateID)
    )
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

private func isMixDumpDevice(
    device: AudioObjectID,
    loopbackID: AudioObjectID,
    musicSharesLocalDAC: Bool,
    outputDeviceID: AudioObjectID,
    tapAggregateID: AudioObjectID,
    localDACClockDeviceID: AudioObjectID,
    processTapCapture: Bool
) -> Bool {
    isMixDumpDevice(
        device: HALObjectID(device),
        loopback: HALObjectID(loopbackID),
        musicSharesLocalDAC: musicSharesLocalDAC,
        output: HALObjectID(outputDeviceID),
        tapAggregate: HALObjectID(tapAggregateID),
        localDACClock: HALObjectID(localDACClockDeviceID),
        processTapCapture: processTapCapture
    )
}
