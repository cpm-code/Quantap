import AudioToolbox
import CoreAudio
@testable import Quantap
import XCTest

/// Runs when a USB output is plugged in. Skips on a machine with none, so CI stays green.
/// Reads the device census and the current physical format, then runs the unity integer
/// DAC fill at that format. Does not Set Nominal, move System Default, or start IO.
final class LiveDACCapabilitiesTests: XCTestCase {
    func testPluggedUSBOutputCensusAndUnityFill() throws {
        let dacs = Self.pluggedUSBOutputs()
        try XCTSkipUnless(!dacs.isEmpty, "no USB output plugged in — live DAC census is not CI")
        for dac in dacs {
            assertCensus(dac)
            assertUnityFill(dac)
        }
    }

    private func assertCensus(_ dac: HALAudioDevice) {
        let caps = HALAudioDevice.capabilities(of: dac.id)
        XCTAssertFalse(caps.isUnknown, "\(dac.name) listed no integer PCM modes")
        XCTAssertGreaterThanOrEqual(caps.channels, 2, dac.name)
        XCTAssertEqual(caps.channels, max(dac.outputChannels, 2), dac.name)
        XCTAssertFalse(caps.modes.isEmpty, dac.name)
        XCTAssertEqual(caps.rates, caps.rates.sorted(), dac.name)
        XCTAssertEqual(caps.bitDepths, caps.bitDepths.sorted(), dac.name)
        XCTAssertEqual(Set(caps.bitDepths), Set(caps.modes.map(\.bitDepth)), dac.name)
        for mode in caps.modes {
            XCTAssertGreaterThanOrEqual(mode.sampleRate, StreamFormat.minRate, dac.name)
            XCTAssertTrue([16, 24, 32].contains(mode.bitDepth), "\(dac.name) depth \(mode.bitDepth)")
            XCTAssertFalse(mode.isFloat, dac.name)
            let live = StreamFormat.live(sampleRate: mode.sampleRate, bitDepth: mode.bitDepth, channels: caps.channels)
            XCTAssertTrue(LocalDACClock.rateMatches(live.sampleRate, mode.sampleRate), dac.name)
            XCTAssertEqual(live.bitDepth, mode.bitDepth, dac.name)
        }
        for pair in zip(caps.modes, caps.modes.dropFirst()) {
            let ordered = LocalDACClock.rateMatches(pair.0.sampleRate, pair.1.sampleRate)
                ? pair.0.bitDepth <= pair.1.bitDepth
                : pair.0.sampleRate < pair.1.sampleRate
            XCTAssertTrue(ordered, dac.name)
        }
        for depth in caps.bitDepths {
            for rate in StreamFormat.usbPCMRates {
                XCTAssertTrue(
                    caps.modes.contains {
                        LocalDACClock.rateMatches($0.sampleRate, rate) && $0.bitDepth == depth
                    },
                    "\(dac.name) missing \(Int(rate)) Hz \(depth)-bit"
                )
            }
        }
        if let nominal = HALAudioDevice.currentNominalRate(dac.id) {
            let listed = caps.rates.contains { LocalDACClock.rateMatches($0, nominal) }
                || HALAudioDevice.nominalRates(dac.id).contains { LocalDACClock.rateMatches($0, nominal) }
            XCTAssertTrue(listed, "\(dac.name) nominal \(nominal)")
        }
    }

    private func assertUnityFill(_ dac: HALAudioDevice) {
        let streams = HALAudioDevice.mixHALCopyStreamIDs(dac.id, scope: kAudioDevicePropertyScopeOutput)
        XCTAssertFalse(streams.isEmpty, dac.name)
        var physical = QuantapPhysicalASBD()
        let status = quantap_usb_get_stream_physical_format(streams[0], &physical)
        XCTAssertEqual(status, noErr, dac.name)
        let asbd = Self.asbd(physical)
        if let nominal = HALAudioDevice.currentNominalRate(dac.id), asbd.mSampleRate >= StreamFormat.minRate {
            XCTAssertTrue(
                DACIntegerFill.physicalMatchesClientRate(asbd, clock: nominal),
                "\(dac.name) physical \(asbd.mSampleRate) nominal \(nominal)"
            )
        }
        if let layout = DACIntegerFill.layout(from: asbd) {
            XCTAssertFalse(DACIntegerFill.clientCandidates(physical: asbd, rate: asbd.mSampleRate).isEmpty, dac.name)
            fillUnity(layout, label: dac.name)
            return
        }
        let caps = HALAudioDevice.capabilities(of: dac.id)
        guard let mode = caps.modes.first else { return }
        fillUnity(Self.packedLayout(mode), label: dac.name)
    }

    private func fillUnity(_ layout: DACIntegerLayout, label: String) {
        XCTAssertTrue((2...4).contains(layout.containerBytes), "\(label) container \(layout.containerBytes)")
        let stereo = DACIntegerLayout.make(container: layout.containerBytes, bits: layout.bits, payload: layout.payloadBits, alignedHigh: layout.alignedHigh)
        assertFill(Self.samples(bytes: stereo.containerBytes), pipeBytes: stereo.containerBytes, layout: stereo, label: label)
        if Self.widensSixteen(stereo) {
            assertFill(Self.samples(bytes: 2), pipeBytes: 2, layout: stereo, label: label)
        }
    }

    private static func widensSixteen(_ layout: DACIntegerLayout) -> Bool {
        layout.containerBytes == 3
            || (layout.containerBytes == 4 && (layout.bits != 24 || layout.alignedHigh))
    }

    private func assertFill(
        _ samples: [Int32],
        pipeBytes: Int,
        layout: DACIntegerLayout,
        label: String
    ) {
        let frames = samples.count / 2
        let packed = Self.packLE(samples, bytes: pipeBytes)
        AudioTestHelpers.withInterleavedABL(frames: frames, containerBytes: layout.containerBytes, channels: 2, fillByte: 0xA5) { abl, dest in
            let peaks = packed.withUnsafeBufferPointer { src in
                DACIntegerFill.fillShort(abl, src.baseAddress!, frames: frames, pipeBPS: pipeBytes, layout: layout)
            }
            let shift = pipeBytes == layout.containerBytes ? 0 : (layout.containerBytes == 3 ? 8 : 16)
            if shift == 0, DACIntegerFill.unityCopiesPackedBytes(pipeBPS: pipeBytes, layout: layout) {
                let out = Array(UnsafeBufferPointer(start: dest, count: packed.count))
                XCTAssertEqual(out, packed, label)
            }
            for index in samples.indices {
                XCTAssertEqual(
                    DACIntegerFill.readClient(dest, index: index, layout: layout),
                    samples[index] << shift,
                    "\(label) sample \(index)"
                )
            }
            XCTAssertGreaterThan(peaks.peakL, 0, label)
            XCTAssertGreaterThan(peaks.peakR, 0, label)
        }
    }

    private static func pluggedUSBOutputs() -> [HALAudioDevice] {
        HALAudioDevice.all().filter { device in
            device.outputChannels > 0
                && HALAudioDevice.isUSB(device.id)
                && !device.isExcludedLoopback
                && !device.isLoopbackDriver
                && !device.looksLikeBuiltinSpeakers
                && !device.isWireless
                && !QuantapPaths.isOwnVirtualDevice(device.name)
        }
    }

    private static func packedLayout(_ mode: StreamFormat) -> DACIntegerLayout {
        let container = mode.bitDepth >= 32 ? 4 : (mode.bitDepth >= 24 ? 3 : 2)
        return DACIntegerLayout.make(container: container, bits: mode.bitDepth, alignedHigh: false)
    }

    private static func asbd(_ physical: QuantapPhysicalASBD) -> AudioStreamBasicDescription {
        AudioStreamBasicDescription(
            mSampleRate: physical.sampleRate,
            mFormatID: physical.formatID,
            mFormatFlags: physical.formatFlags,
            mBytesPerPacket: physical.bytesPerPacket,
            mFramesPerPacket: physical.framesPerPacket,
            mBytesPerFrame: physical.bytesPerFrame,
            mChannelsPerFrame: physical.channelsPerFrame,
            mBitsPerChannel: physical.bitsPerChannel,
            mReserved: physical.reserved
        )
    }

    private static func samples(bytes: Int) -> [Int32] {
        if bytes <= 2 {
            return [0, 1, -1, 1_000, -1_000, 32_767, -32_768, 7]
        }
        if bytes == 3 {
            return [0, 1, -1, 0x12_3456, -0x80_0000, 0x7F_FFFF, 64, -64]
        }
        return [0, 1, -1, 1_000_000, -1_000_000, Int32.max, Int32.min, 64]
    }

    private static func packLE(_ samples: [Int32], bytes: Int) -> [UInt8] {
        var out: [UInt8] = []
        out.reserveCapacity(samples.count * bytes)
        for sample in samples {
            var word = sample
            for _ in 0..<bytes {
                out.append(UInt8(truncatingIfNeeded: word))
                word >>= 8
            }
        }
        return out
    }
}
