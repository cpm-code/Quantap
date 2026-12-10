import AudioToolbox
import CoreAudio
@testable import Quantap
import XCTest

extension HALDeviceVolumeTests {
    func testDeclineIntegerRetryAtMixAndMixTimesL() {
        struct RateCase {
            let hz: Double
            let label: String
        }
        let rates: [RateCase] = [
            .init(hz: StreamFormat.cdRate, label: "Mix 44.1"),
            .init(hz: StreamFormat.dvdRate, label: "Mix 48"),
            .init(hz: 88_200, label: "Mix 88.2"),
            .init(hz: 96_000, label: "Mix 96"),
            .init(hz: 176_400, label: "Mix 176.4"),
            .init(hz: 192_000, label: "Mix 192"),
            .init(hz: 352_800, label: "Mix×L ×8 @44.1"),
            .init(hz: 705_600, label: "Mix×L ×16 @44.1"),
            .init(hz: 768_000, label: "Mix×L ×16 @48"),
        ]
        for c in rates {
            XCTAssertTrue(DACAUHALPolicy.clearsIntegerDeclineOnReadyCommit(), c.label)
            XCTAssertTrue(
                DACAUHALPolicy.forceIntegerRetryOnReady(
                    declined: true, haveInteger: false, currentRateHz: c.hz
                ),
                "\(c.label) Ready declined→retry"
            )
            XCTAssertTrue(
                DACAUHALPolicy.forceIntegerRetryOnReady(
                    declined: false, haveInteger: false, currentRateHz: c.hz
                ),
                "\(c.label) Ready float→retry"
            )
            XCTAssertFalse(
                DACAUHALPolicy.forceIntegerRetryOnReady(declined: false, haveInteger: true),
                "\(c.label) Ready integer healthy"
            )
            XCTAssertTrue(
                DACAUHALPolicy.forceIntegerRetryOnVolumeWire(
                    declined: true, haveInteger: false, currentRateHz: c.hz
                ),
                "\(c.label) Wire declined→retry"
            )
            XCTAssertTrue(
                DACAUHALPolicy.forceIntegerRetryOnVolumeWire(
                    declined: false, haveInteger: false, currentRateHz: c.hz
                ),
                "\(c.label) Wire float→retry"
            )
            XCTAssertFalse(
                DACAUHALPolicy.forceIntegerRetryOnVolumeWire(declined: false, haveInteger: true),
                "\(c.label) Wire integer healthy"
            )
            XCTAssertTrue(
                DACAUHALPolicy.volumeLatchRestartsClient(
                    pipeChanged: false,
                    retryAfterDecline: true
                ),
                "\(c.label) latch after decline"
            )
            XCTAssertFalse(
                DACAUHALPolicy.volumeLatchRestartsClient(
                    pipeChanged: false,
                    retryAfterDecline: false
                ),
                "\(c.label) latch same Wire no decline"
            )
            XCTAssertEqual(
                DACAUHALPolicy.integerDeclineChromeReason(status: -10_875, rateHz: c.hz),
                String(format: "integer AUHAL declined at %.0f Hz (HAL -10875)", c.hz),
                c.label
            )
        }

        XCTAssertTrue(
            DACAUHALPolicy.skipsDeclinedUSBRestart(
                analogOwned: true,
                declined: true,
                haveInteger: false,
                physicalNeedsRestamp: false,
                declineRateHz: 705_600,
                currentRateHz: 705_600
            ),
            "same Mix×L decline skips USB restart"
        )
        XCTAssertTrue(
            DACAUHALPolicy.skipsDeclinedUSBRestart(
                analogOwned: true,
                declined: true,
                haveInteger: false,
                physicalNeedsRestamp: false,
                declineRateHz: StreamFormat.cdRate,
                currentRateHz: StreamFormat.cdRate
            ),
            "same Mix decline skips USB restart"
        )
        XCTAssertFalse(
            DACAUHALPolicy.skipsDeclinedUSBRestart(
                analogOwned: true,
                declined: true,
                haveInteger: false,
                physicalNeedsRestamp: false,
                declineRateHz: 705_600,
                currentRateHz: StreamFormat.cdRate
            ),
            "Mix×L decline → Mix R retries"
        )
        XCTAssertFalse(
            DACAUHALPolicy.skipsDeclinedUSBRestart(
                analogOwned: true,
                declined: true,
                haveInteger: false,
                physicalNeedsRestamp: false,
                declineRateHz: StreamFormat.cdRate,
                currentRateHz: 705_600
            ),
            "Mix decline → Mix×L R retries"
        )
        XCTAssertFalse(
            DACAUHALPolicy.skipsDeclinedUSBRestart(
                analogOwned: true,
                declined: true,
                haveInteger: false,
                physicalNeedsRestamp: false,
                declineRateHz: 352_800,
                currentRateHz: 88_200
            ),
            "×8 decline → Mix R retries"
        )
        XCTAssertFalse(
            DACAUHALPolicy.skipsDeclinedUSBRestart(
                analogOwned: true,
                declined: true,
                haveInteger: false,
                physicalNeedsRestamp: true,
                declineRateHz: 705_600,
                currentRateHz: 705_600
            ),
            "physical restamp retries at Mix×L"
        )

        XCTAssertFalse(
            DACAUHALPolicy.recordsIntegerDecline(
                wantedInteger: true,
                adoptedFloat: true,
                triedIntegerCandidates: false
            ),
            "rate-lag float must not record decline"
        )
        XCTAssertTrue(
            DACAUHALPolicy.recordsIntegerDecline(
                wantedInteger: true,
                adoptedFloat: true,
                triedIntegerCandidates: true
            ),
            "HAL-refused integer records decline"
        )
        XCTAssertFalse(
            DACAUHALPolicy.recordsIntegerDecline(
                wantedInteger: true,
                adoptedFloat: false,
                triedIntegerCandidates: true
            ),
            "integer client clears decline path"
        )
        XCTAssertFalse(
            DACAUHALPolicy.recordsIntegerDecline(
                wantedInteger: false,
                adoptedFloat: true,
                triedIntegerCandidates: true
            ),
            "software float without want does not decline"
        )
    }

    func testDSPRateAndStartKeepTheSameDACUnit() {
        XCTAssertEqual(DACAUHALPolicy.outputPlay(hasUnit: false, sameDevice: true), .mintNewUnit)
        XCTAssertEqual(DACAUHALPolicy.outputPlay(hasUnit: true, sameDevice: true), .adoptInPlace)
        XCTAssertEqual(DACAUHALPolicy.outputPlay(hasUnit: true, sameDevice: false), .mintNewUnit)
        XCTAssertEqual(DACAUHALPolicy.loopbackStart(hasUnit: false), .mintNewUnit)
        XCTAssertEqual(DACAUHALPolicy.loopbackStart(hasUnit: true), .adoptInPlace)
    }

    func testMasterCarriesVolumeAndChannelsStayAtZero() {
        XCTAssertEqual(HALDeviceVolume.serialAttenuatorStages(elements: [0, 1, 2]), 1)
        let shared = HALDeviceVolume.defaultSoftwareDecibelRange
        XCTAssertEqual(HALDeviceVolume.analogDecibels(scalar: 0.5, range: shared, stages: 1), shared.lowerBound / 2, accuracy: 0.0001)
        XCTAssertEqual(quantap_dac_volume_element_db(0, 1, -30), -30, accuracy: 0.0001)
        XCTAssertEqual(quantap_dac_volume_element_db(1, 1, -30), 0, accuracy: 0.0001)
        XCTAssertEqual(quantap_dac_volume_element_db(1, 0, -30), -30, accuracy: 0.0001)
    }

    func testPreservingAnalogDoesNotGetLouderOnShorterRange() {
        let ka3: ClosedRange<Float> = -127.5...0
        let ua2: ClosedRange<Float> = -63.5...0
        let analog = HALDeviceVolume.analogDecibels(scalar: 0.5, range: ka3, stages: 2)
        XCTAssertLessThan(analog, -120)
        let held = HALDeviceVolume.scalarPreservingAnalog(analogDecibels: analog, newRange: ua2, newStages: 1)
        XCTAssertEqual(HALDeviceVolume.decibels(scalar: held, range: ua2), -63.5, accuracy: 0.0001)
        let sameDB = HALDeviceVolume.scalarPreservingAnalog(analogDecibels: -20, newRange: ua2, newStages: 1)
        XCTAssertEqual(HALDeviceVolume.decibels(scalar: sameDB, range: ua2), -20, accuracy: 0.0001)
    }

    func testPCMReleaseBlockedWhenChipIsLouderThanSlider() {
        XCTAssertFalse(HALDeviceVolume.isSafeToReleasePCM(loudestDecibels: 0, targetDecibels: -46))
        XCTAssertTrue(HALDeviceVolume.isSafeToReleasePCM(loudestDecibels: -46, targetDecibels: -46))
        XCTAssertFalse(HALDeviceVolume.isSafeToReleasePCM(loudestDecibels: nil, targetDecibels: -46))
        XCTAssertFalse(
            HALDeviceVolume.isSafeToReleasePCM(
                loudestDecibels: -60,
                targetDecibels: -20
            ),
            "stale quiet readback must not release PCM while the chip may still be at 0 dB"
        )
        XCTAssertTrue(HALDeviceVolume.isSafeToReleasePCM(loudestDecibels: -46.5, targetDecibels: -46))
    }
}

extension HALDeviceVolumeTests {
    func testLiveKA3HIDDumpIfPluggedIn() throws {
        guard let snap = FiiOHID.probe(matchingProduct: "KA3") else {
            throw XCTSkip("KA3 not plugged in — live HID is not CI")
        }
        XCTAssertEqual(snap.vendorID, 0x2972)
        XCTAssertEqual(snap.productID, 0x53)
        XCTAssertEqual(snap.kind, .consumerRemote)
        XCTAssertEqual(snap.usagePage, 0x0C)
        XCTAssertEqual(snap.maxInput, 8)
        XCTAssertEqual(snap.maxOutput, 7)
        XCTAssertEqual(snap.maxFeature, 0)
        XCTAssertEqual(snap.reportDescriptor, FiiOHID.ka3ReportDescriptor)
        XCTAssertEqual(snap.outputStatus.count, 7)
    }

    func testKA3HALScalarIsNotPCMVoltage() {
        let db: Float = -21
        let voltage = HALDeviceVolume.linearGain(decibels: db)
        XCTAssertEqual(voltage, pow(10 as Float, db / 20), accuracy: 0.0001)
        let appleScalar: Float = 0.448
        XCTAssertEqual(pow(appleScalar, 3), voltage, accuracy: 0.005)
        XCTAssertGreaterThan(appleScalar / voltage, 4)
        XCTAssertEqual(HALDeviceVolume.linearGain(decibels: db, stages: 2), pow(10 as Float, db * 2 / 20), accuracy: 0.0001)
    }

    func testUSBPhysicalMatrixSixteenAndTwentyFourVsThirtyTwoOnly() {
        XCTAssertEqual(USBPhysicalMatrix.deviceWidth(pipe: 16, advertised: [16, 24]), 16)
        XCTAssertEqual(USBPhysicalMatrix.deviceWidth(pipe: 24, advertised: [16, 24]), 24)
        XCTAssertEqual(USBPhysicalMatrix.packed(16), .int16)
        XCTAssertEqual(USBPhysicalMatrix.auhal(pipe: 16, device: 16), .int16)
        XCTAssertEqual(USBPhysicalMatrix.deviceHop(16), .int16)
        XCTAssertEqual(USBPhysicalMatrix.packed(24), .int24)
        XCTAssertEqual(USBPhysicalMatrix.auhal(pipe: 24, device: 24), .int24)
        XCTAssertEqual(USBPhysicalMatrix.deviceHop(24), .int24)

        XCTAssertEqual(USBPhysicalMatrix.deviceWidth(pipe: 16, advertised: [32]), 32)
        XCTAssertEqual(USBPhysicalMatrix.deviceWidth(pipe: 24, advertised: [32]), 32)
        XCTAssertEqual(USBPhysicalMatrix.auhal(pipe: 16, device: 32), .int16in32)
        XCTAssertEqual(USBPhysicalMatrix.auhal(pipe: 24, device: 32), .int24in32)
        XCTAssertEqual(USBPhysicalMatrix.deviceHop(32), .int32)
        XCTAssertEqual(USBPhysicalMatrix.auhal(pipe: 16, device: 32).cardLabel, "16-in-int32")
        XCTAssertEqual(USBPhysicalMatrix.auhal(pipe: 24, device: 32).cardLabel, "24-in-int32")
        XCTAssertEqual(USBPhysicalMatrix.auhal(pipe: 32, device: 32).cardLabel, "int32")
        XCTAssertEqual(USBPhysicalMatrix.auhal(pipe: 16, device: 24), .int24)
        XCTAssertEqual(USBPhysicalMatrix.deviceWidth(pipe: 32, advertised: [16, 24, 32]), 32)
        XCTAssertEqual(HALDeviceVolume.physicalBitDepth(pipe: 32, maxDepth: 32, matchPipe: true, advertised: [16, 24, 32]), 32)

        XCTAssertEqual(HALDeviceVolume.physicalBitDepth(pipe: 16, maxDepth: 24, matchPipe: true, advertised: [16, 24]), 16)
        XCTAssertEqual(HALDeviceVolume.physicalBitDepth(pipe: 16, maxDepth: 32, matchPipe: true, advertised: [32]), 32)
        XCTAssertEqual(HALDeviceVolume.physicalBitDepth(pipe: 24, maxDepth: 32, matchPipe: true, advertised: [32]), 32)
        XCTAssertEqual(HALDeviceVolume.physicalBitDepth(pipe: 16, maxDepth: 32, matchPipe: true, advertised: [16, 24, 32]), 16)
    }

    func testDACCardAUHALUsesPackedEgressNotWirePackingStory() {
        XCTAssertEqual(USBPhysicalMatrix.packed(32).cardLabel, "int32")
        XCTAssertEqual(USBPhysicalMatrix.packed(24).cardLabel, "int24")
    }

    func testUSBPhysicalMatchesDACInputCappedAtDAC() {
        XCTAssertEqual(HALDeviceVolume.physicalBitDepth(pipe: 16, maxDepth: 24, matchPipe: false), 24)
        XCTAssertEqual(HALDeviceVolume.physicalBitDepth(pipe: 16, maxDepth: 24, matchPipe: true), 24)
        XCTAssertEqual(HALDeviceVolume.physicalBitDepth(pipe: 24, maxDepth: 24, matchPipe: true), 24)
        XCTAssertEqual(HALDeviceVolume.physicalBitDepth(pipe: 24, maxDepth: 16, matchPipe: true), 16)
    }

    func testSoftwarePadsDACStageTo32WhenAdvertised() {
        XCTAssertEqual(HALDeviceVolume.integerPCMWidth(32), 32)
        XCTAssertEqual(HALDeviceVolume.integerPCMWidth(24), 24)
        XCTAssertEqual(HALDeviceVolume.physicalBitDepth(pipe: 24, maxDepth: 32, matchPipe: false), 32)
        XCTAssertEqual(HALDeviceVolume.physicalBitDepth(pipe: 16, maxDepth: 32, matchPipe: false), 32)
        XCTAssertEqual(HALDeviceVolume.physicalBitDepth(pipe: 24, maxDepth: 32, matchPipe: true), 24)
        XCTAssertEqual(HALDeviceVolume.physicalBitDepth(pipe: 16, maxDepth: 32, matchPipe: true), 32)
        XCTAssertEqual(
            HALDeviceVolume.physicalBitDepth(
                pipe: 24, maxDepth: 32, matchPipe: true, advertised: [16, 24, 32], wantDevice: 32
            ),
            32
        )
        XCTAssertEqual(
            HALDeviceVolume.physicalBitDepth(
                pipe: 24, maxDepth: 32, matchPipe: false, advertised: [16, 24, 32], wantDevice: 24
            ),
            24
        )
        XCTAssertEqual(
            HALDeviceVolume.physicalBitDepth(
                pipe: 16, maxDepth: 32, matchPipe: false, advertised: [16, 24, 32], wantDevice: 24
            ),
            24
        )
        XCTAssertEqual(HALDeviceVolume.physicalBitDepth(pipe: 24, maxDepth: 32, matchPipe: true, advertised: [32], wantDevice: 24), 32)
    }

    func testPhysicalFormatScorePrefersExactIntegerWidth() {
        XCTAssertEqual(HALDeviceVolume.physicalFormatScore(bits: 32, isFloat: false, wantBits: 32), 40)
        XCTAssertEqual(HALDeviceVolume.physicalFormatScore(bits: 24, isFloat: false, wantBits: 24), 40)
        XCTAssertEqual(HALDeviceVolume.physicalFormatScore(bits: 16, isFloat: false, wantBits: 16), 40)
        XCTAssertGreaterThan(
            HALDeviceVolume.physicalFormatScore(bits: 32, isFloat: false, wantBits: 32),
            HALDeviceVolume.physicalFormatScore(bits: 24, isFloat: false, wantBits: 32)
        )
        XCTAssertGreaterThan(
            HALDeviceVolume.physicalFormatScore(bits: 24, isFloat: false, wantBits: 24),
            HALDeviceVolume.physicalFormatScore(bits: 32, isFloat: false, wantBits: 24)
        )
        XCTAssertGreaterThan(
            HALDeviceVolume.physicalFormatScore(bits: 32, isFloat: false, wantBits: 24),
            HALDeviceVolume.physicalFormatScore(bits: 32, isFloat: true, wantBits: 24)
        )
    }

    func testWire32BeatsTheCurrentRate24Format() {
        let live24 = physicalFormat(bits: 24, rate: 96_000)
        let ranged32 = physicalFormat(bits: 32, rate: 0, range: 44_100...192_000)
        let chosen = HALDeviceVolume.choosePhysicalFormat([live24, ranged32], rate: 96_000, wantBits: 32)
        XCTAssertEqual(chosen?.mBitsPerChannel, 32)
        XCTAssertEqual(chosen?.mSampleRate, 96_000)
        let back = HALDeviceVolume.choosePhysicalFormat([live24, ranged32], rate: 96_000, wantBits: 24)
        XCTAssertEqual(back?.mBitsPerChannel, 24)
        XCTAssertEqual(back?.mSampleRate, 96_000)
    }

    func testWire24BeatsAnExactRate32Format() {
        let live32 = physicalFormat(bits: 32, rate: StreamFormat.cdRate)
        let ranged24 = physicalFormat(bits: 24, rate: 0, range: 44_100...192_000)
        let chosen = HALDeviceVolume.choosePhysicalFormat([live32, ranged24], rate: StreamFormat.cdRate, wantBits: 24)
        XCTAssertEqual(chosen?.mBitsPerChannel, 24)
        let stay = HALDeviceVolume.choosePhysicalFormat([live32, ranged24], rate: StreamFormat.cdRate, wantBits: 32)
        XCTAssertEqual(stay?.mBitsPerChannel, 32)
    }

    func physicalFormat(
        bits: UInt32,
        rate: Double,
        range: ClosedRange<Double>? = nil
    ) -> AudioStreamRangedDescription {
        var desc = AudioStreamRangedDescription()
        desc.mFormat.mFormatID = kAudioFormatLinearPCM
        desc.mFormat.mFormatFlags = kAudioFormatFlagIsSignedInteger | kAudioFormatFlagIsPacked
        desc.mFormat.mBitsPerChannel = bits
        desc.mFormat.mChannelsPerFrame = 2
        desc.mFormat.mBytesPerFrame = bits >= 32 ? 8 : 6
        desc.mFormat.mBytesPerPacket = desc.mFormat.mBytesPerFrame
        desc.mFormat.mFramesPerPacket = 1
        desc.mFormat.mSampleRate = rate
        if let range {
            desc.mSampleRateRange.mMinimum = range.lowerBound
            desc.mSampleRateRange.mMaximum = range.upperBound
        } else if rate >= StreamFormat.minRate {
            desc.mSampleRateRange.mMinimum = rate
            desc.mSampleRateRange.mMaximum = rate
        }
        return desc
    }

    func testIntegerPCMBitDepthIgnoresFloatAndKeeps32() {
        var i32 = AudioStreamBasicDescription()
        i32.mFormatID = kAudioFormatLinearPCM
        i32.mFormatFlags = kAudioFormatFlagIsSignedInteger | kAudioFormatFlagIsPacked
        i32.mBitsPerChannel = 32
        XCTAssertEqual(HALDeviceVolume.integerPCMBitDepth(i32), 32)

        var i24 = i32
        i24.mBitsPerChannel = 24
        XCTAssertEqual(HALDeviceVolume.integerPCMBitDepth(i24), 24)

        var i16 = i32
        i16.mBitsPerChannel = 16
        XCTAssertEqual(HALDeviceVolume.integerPCMBitDepth(i16), 16)

        var f32 = i32
        f32.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked
        XCTAssertNil(HALDeviceVolume.integerPCMBitDepth(f32))
    }

    func testResolvedNominalRateKeepsExactAndOtherwiseNearest() {
        let usb = [StreamFormat.cdRate, StreamFormat.dvdRate, 96_000, 192_000, 384_000]
        XCTAssertEqual(HALDeviceVolume.resolvedNominalRate(StreamFormat.cdRate, available: usb), StreamFormat.cdRate)
        XCTAssertEqual(HALDeviceVolume.resolvedNominalRate(705_600, available: usb), 384_000)
        XCTAssertEqual(HALDeviceVolume.resolvedNominalRate(96_000, available: usb), 96_000)
    }

    func testNominalClockMatchesDoesNotRestampSameRate() {
        XCTAssertTrue(HALDeviceVolume.nominalClockMatches(StreamFormat.cdRate, StreamFormat.cdRate))
        XCTAssertTrue(HALDeviceVolume.nominalClockMatches(384_000, 384_000.4))
        XCTAssertFalse(HALDeviceVolume.nominalClockMatches(StreamFormat.cdRate, StreamFormat.dvdRate))
        XCTAssertFalse(HALDeviceVolume.nominalClockMatches(nil, StreamFormat.cdRate))
        XCTAssertTrue(
            HALDeviceVolume.nominalClockMatches(
                384_000,
                HALDeviceVolume.resolvedNominalRate(
                    705_600,
                    available: [StreamFormat.cdRate, StreamFormat.dvdRate, 96_000, 192_000, 384_000]
                )
            )
        )
    }

    func testPhysicalClockMatchesSkipsIdenticalIntegerPCM() {
        var a = AudioStreamBasicDescription()
        a.mSampleRate = StreamFormat.cdRate
        a.mFormatID = kAudioFormatLinearPCM
        a.mFormatFlags = kAudioFormatFlagIsSignedInteger | kAudioFormatFlagIsPacked
        a.mBitsPerChannel = 24
        a.mChannelsPerFrame = 2
        a.mBytesPerFrame = 6
        var b = a
        XCTAssertTrue(HALDeviceVolume.physicalClockMatches(a, b))
        b.mSampleRate = StreamFormat.dvdRate
        XCTAssertFalse(HALDeviceVolume.physicalClockMatches(a, b))
        b = a
        b.mBitsPerChannel = 16
        XCTAssertFalse(HALDeviceVolume.physicalClockMatches(a, b))
        var f32 = a
        f32.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked
        f32.mBitsPerChannel = 32
        XCTAssertFalse(HALDeviceVolume.physicalClockMatches(a, f32))
    }
}

// Test-only views on C door exports; production calls the doors directly.

extension HALDeviceVolume {
    static func integerPCMWidth(_ bits: Int) -> Int {
        Int(quantap_usb_integer_pcm_width(pipeInt(bits)))
    }

    static func physicalBitDepth(pipe: Int, maxDepth: Int, matchPipe: Bool, advertised: [Int] = [], wantDevice: Int? = nil) -> Int {
        let raw = advertised.map { pipeInt($0) }
        return raw.withUnsafeBufferPointer { buf in
            Int(quantap_usb_physical_bit_depth(pipeInt(pipe), pipeInt(maxDepth), matchPipe ? 1 : 0, buf.baseAddress, Int32(buf.count), wantDevice == nil ? 0 : 1, pipeInt(wantDevice ?? 0)))
        }
    }

    static func physicalFormatScore(bits: Int, isFloat: Bool, wantBits: Int) -> Int {
        Int(quantap_usb_physical_format_score(pipeInt(bits), isFloat ? 1 : 0, pipeInt(wantBits)))
    }

    static func resolvedNominalRate(_ want: Double, available: [Double]) -> Double {
        available.withUnsafeBufferPointer { buf in
            quantap_usb_resolved_nominal_rate(want, buf.baseAddress, Int32(buf.count))
        }
    }

    static func volumeNeedsWrite(current: Float?, want: Float) -> Bool {
        quantap_dac_volume_needs_write(current != nil ? 1 : 0, current ?? 0, want) != 0
    }
}

extension HALDeviceExtras {
    var fiioHIDSummary: String {
        if let hid = fiioHID { return hid.summary }
        guard fiioKAFamily else { return "" }
        return "FiiO HID: plug the KA dongle in to dump IF2 (not HAL volume)"
    }
}

extension DACVolumeProfile {
    static func allowsAutoSelect(profile: DACVolumeProfile) -> Bool {
        quantap_dac_volume_profile_allows_auto_select(profile.isUnknown ? 1 : 0) != 0
    }
}

extension FiiOHID {
    static let ka3ReportDescriptor = Data([0x05, 0x0C, 0x09, 0x01, 0xA1, 0x01, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x07, 0x09, 0xE9, 0x09, 0xEA, 0x09, 0xE2, 0x09, 0xB7, 0x09, 0xCD, 0x09, 0xB5, 0x09, 0xB6, 0x81, 0x02, 0x95, 0x39, 0x81, 0x03, 0x75, 0x08, 0x95, 0x07, 0x09, 0x00, 0x91, 0x02, 0xC0])

    static func looksLikeFiiOVendorDescriptor(_ descriptor: Data) -> Bool {
        descriptor.withUnsafeBytes { raw in
            quantap_fiio_hid_looks_vendor(raw.bindMemory(to: UInt8.self).baseAddress, Int32(descriptor.count)) != 0
        }
    }
}
