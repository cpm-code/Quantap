@testable import Quantap
import Testing

struct PCMRingBufferStorageTests {
    @Test func physicalBoundIsEightSecondsAtTheWidestPickerFormat() {
        let ring = PCMRingBuffer(capacitySeconds: 1, format: .fallback)
        let bound = PCMRingBuffer.holdBoundFormat
        #expect(bound.sampleRate == 384_000)
        #expect(bound.bitDepth == 32)
        #expect(bound.channels == 2)
        #expect(ring.physicalCapacityBytes == bound.bytesPerFrame * Int((PCMRingBuffer.holdSeconds * Double(bound.framesPerSecond)).rounded(.up)))
        #expect(abs((ring.capacitySeconds) - 1) <= 0.001, "init seconds shape the logical window")
        #expect(ring.capacityBytes <= ring.physicalCapacityBytes)
    }

    @Test func resetMovesTheLogicalWindowWithoutReallocating() {
        let ring = PCMRingBuffer(capacitySeconds: 1, format: .fallback)
        let physical = ring.physicalCapacityBytes
        ring.write(Data(repeating: 0x5A, count: 4_096))
        ring.reset(to: StreamFormat(sampleRate: 192_000, bitDepth: 32, channels: 2))
        #expect(ring.physicalCapacityBytes == physical)
        #expect(abs((ring.capacitySeconds) - (PCMRingBuffer.holdSeconds)) <= 0.001)
        #expect(ring.availableBytes == 0, "reset drops the old-format PCM")
        #expect(ring.capacityBytes % ring.format.bytesPerFrame == 0)
        ring.reset(to: .fallback)
        #expect(ring.physicalCapacityBytes == physical)
        #expect(abs((ring.capacitySeconds) - (PCMRingBuffer.holdSeconds)) <= 0.001)
    }

    @Test func formatsWiderThanTheBoundGetAShorterHold() {
        let ring = PCMRingBuffer()
        let physical = ring.physicalCapacityBytes
        ring.reset(to: StreamFormat(sampleRate: 768_000, bitDepth: 32, channels: 2))
        #expect(ring.physicalCapacityBytes == physical)
        #expect(ring.capacityBytes == (physical / 8) * 8)
        #expect(abs((ring.capacitySeconds) - (PCMRingBuffer.holdSeconds / 2)) <= 0.01)
        #expect(ring.capacityBytes % ring.format.bytesPerFrame == 0)
    }

    @Test func producerWriteNeverLeavesAPartialFrame() {
        let fmt = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2)
        let ring = PCMRingBuffer(capacitySeconds: 0.01, format: fmt)
        ring.setMode(.hold)
        let bpf = fmt.bytesPerFrame
        for _ in 0..<40 {
            ring.write(Data(repeating: 0x11, count: bpf * 37 + 1))
        }
        #expect(ring.availableBytes % bpf == 0)
        #expect(ring.availableBytes <= ring.capacityBytes)
        #expect(ring.overflowDropCount > 0)
        let read = ring.read(maxLength: bpf * 7 + 2)
        #expect(read.count == bpf * 7, "reads stop on a frame boundary")
    }

    @Test func writtenSecondsCountOnlyWhatWasStored() {
        let fmt = StreamFormat(sampleRate: StreamFormat.dvdRate, bitDepth: 16, channels: 2)
        let ring = PCMRingBuffer(capacitySeconds: 0.1, format: fmt)
        ring.setMode(.hold)
        ring.write(Data(repeating: 0x22, count: fmt.bytesPerFrame * 4_800))
        #expect(abs((ring.writtenSecondsSinceReset) - 0.1) <= 0.002)
        ring.write(Data(repeating: 0x22, count: fmt.bytesPerFrame * 480))
        #expect(abs((ring.writtenSecondsSinceReset) - 0.11) <= 0.002, "room-drop then write still counts the block")
        ring.wipe()
        #expect(abs((ring.writtenSecondsSinceReset) - 0) <= 0.0001)
        #expect(ring.availableBytes == 0)
        ring.write(Data(repeating: 0x33, count: fmt.bytesPerFrame * 48))
        #expect(ring.availableBytes > 0)
        ring.dropAvailable()
        #expect(ring.availableBytes == 0, "consumer drop must empty unread PCM")
        #expect(ring.writtenSecondsSinceReset > 0, "dropAvailable must not reset producer counts")
    }

    @Test func ringOffsetSkipsModulusBeforeWrapAndMasksPowerOfTwo() throws {
        let ring = try #require(quantap_pcm_ring_storage_create(24))
        defer { quantap_pcm_ring_storage_destroy(ring) }
        #expect(quantap_pcm_ring_storage_set_capacity(ring, 24) == 24)
        let payload = [UInt8](repeating: 0xAB, count: 20)
        #expect(quantap_pcm_ring_storage_write(ring, payload, 20) == 20)
        var dest = [UInt8](repeating: 0, count: 20)
        #expect(Int(quantap_pcm_ring_storage_read(ring, &dest, 20)) == 20)
        #expect(dest == payload)
        #expect(quantap_pcm_ring_storage_write(ring, payload, 20) == 20)
        dest = [UInt8](repeating: 0, count: 20)
        #expect(Int(quantap_pcm_ring_storage_read(ring, &dest, 20)) == 20)
        #expect(dest == payload)
        // Power-of-two logical capacity still round-trips across the seam.
        let pot = try #require(quantap_pcm_ring_storage_create(32))
        defer { quantap_pcm_ring_storage_destroy(pot) }
        #expect(quantap_pcm_ring_storage_set_capacity(pot, 16) == 16)
        let block = [UInt8](repeating: 0x5A, count: 12)
        #expect(quantap_pcm_ring_storage_write(pot, block, 12) == 12)
        var out = [UInt8](repeating: 0, count: 12)
        #expect(Int(quantap_pcm_ring_storage_read(pot, &out, 12)) == 12)
        #expect(out == block)
        #expect(quantap_pcm_ring_storage_write(pot, block, 12) == 12)
        out = [UInt8](repeating: 0, count: 12)
        #expect(Int(quantap_pcm_ring_storage_read(pot, &out, 12)) == 12)
        #expect(out == block)
    }

    @Test func swiftFormatIsTheCPPSeqlockSnapshot() {
        let first = StreamFormat.fallback
        let ring = PCMRingBuffer(capacitySeconds: 1, format: first)
        #expect(ring.format == first)
        #expect(ring.format.bitDepth == 16)
        #expect(ring.format.channels == 2)
        #expect(!(ring.format.isFloat))
        if let raw = ring.rawRingPointer() {
            let pub = quantap_pcm_ring_load_format(OpaquePointer(raw))
            #expect(abs((pub.sampleRate) - (first.sampleRate)) <= 0.5)
            #expect(Int(pub.bitDepth) == first.bitDepth)
            #expect(Int(pub.channels) == first.channels)
            #expect(pub.isFloat == 0)
        } else {
            Issue.record("raw ring pointer")
        }
        let next = StreamFormat(sampleRate: 96_000, bitDepth: 24, channels: 2)
        ring.reset(to: next)
        #expect(ring.format == next)
        #expect(ring.format.bytesPerFrame == 6)
        if let raw = ring.rawRingPointer() {
            let pub = quantap_pcm_ring_load_format(OpaquePointer(raw))
            #expect(abs((pub.sampleRate) - (next.sampleRate)) <= 0.5)
            #expect(Int(pub.bitDepth) == 24)
            #expect(pub.isFloat == 0)
        }
        let dsp = StreamFormat.dspFloat32(sampleRate: StreamFormat.dvdRate)
        ring.reset(to: dsp)
        #expect(ring.format == dsp)
        #expect(ring.format.isFloat)
        #expect(ring.format.bitDepth == 32)
    }

    /// Unfair lock is not recursive. If the callback still ran under the ring
    /// lock, `liveSeconds` would deadlock here.
    @Test func packTransportCallbackRunsAfterTheRingUnlocks() {
        let ring = PCMRingBuffer(capacitySeconds: 1, format: .fallback)
        let ran = ManagedAtomicFlag()
        ring.onPackTransportChange = {
            _ = ring.liveSeconds
            _ = ring.format
            _ = ring.capacityBytes
            ran.set()
        }
        ring.reset(to: StreamFormat(sampleRate: 96_000, bitDepth: 24, channels: 2))
        #expect(ran.isSet)
        #expect(abs((ring.format.sampleRate) - 96_000) <= 0.5)

        let again = ManagedAtomicFlag()
        ring.onPackTransportChange = {
            _ = ring.liveSeconds
            again.set()
        }
        ring.setMode(.hold)
        #expect(again.isSet)
        ring.setMode(.live)

        let live = ManagedAtomicFlag()
        ring.onPackTransportChange = {
            _ = ring.liveSeconds
            live.set()
        }
        ring.setLiveSeconds(0.2)
        #expect(live.isSet)
        #expect(abs((ring.liveSeconds) - 0.2) <= 0.0001)
    }

    @Test func concurrentSwiftFormatReadersNeverSeeATornSnapshot() {
        let ring = PCMRingBuffer(capacitySeconds: 0.2, format: .fallback)
        let a = StreamFormat.fallback
        let b = StreamFormat.dspFloat32(sampleRate: 192_000)
        ring.reset(to: a)
        let stop = ManagedAtomicFlag()
        let torn = ManagedCounter()
        let ok = ManagedCounter()
        let group = DispatchGroup()

        group.enter()
        DispatchQueue.global(qos: .userInitiated).async {
            var flip = false
            while !stop.isSet {
                ring.reset(to: flip ? b : a)
                flip.toggle()
            }
            group.leave()
        }
        for _ in 0..<3 {
            group.enter()
            DispatchQueue.global(qos: .userInitiated).async {
                while !stop.isSet {
                    let got = ring.format
                    if got == a || got == b {
                        ok.increment()
                    } else {
                        torn.increment()
                    }
                }
                group.leave()
            }
        }

        Thread.sleep(forTimeInterval: 0.4)
        stop.set()
        #expect(group.wait(timeout: .now() + 5) == .success)
        #expect(ok.value > 200)
        #expect(torn.value == 0)
    }

    /// One scanner. `read(into:)` bytes and `takeDisplayPeaks` match a direct
    /// `quantap_pcm_ring_read` on a twin ring loaded with the same packed bytes.
    @Test func readIntoPeaksMatchTheLiveCScan() {
        var wide16 = [Int32](repeating: 0, count: 80)
        wide16[0] = 1
        wide16[1] = -1
        wide16[76] = 20_000
        wide16[77] = -1_000
        wide16[78] = 32_767
        wide16[79] = 1
        assertReadPeaksMatchCScan(
            format: StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2),
            payload: TapProbeFixtures.storePacked(wide16, bits: 16)
        )
        assertReadPeaksMatchCScan(
            format: StreamFormat(sampleRate: StreamFormat.dvdRate, bitDepth: 24, channels: 2),
            payload: TapProbeFixtures.storePacked(
                [0x12_3456, -2, 1, -8_388_607, 0, 255],
                bits: 24
            )
        )
        assertReadPeaksMatchCScan(
            format: StreamFormat(sampleRate: 96_000, bitDepth: 32, channels: 2),
            payload: TapProbeFixtures.storePacked(
                [Int32.max, Int32.min, 3, -5],
                bits: 32
            )
        )
        let floats: [Float] = [-0.75, 0.25, 0, 0, 0.5, -1, 0.125, -0.125]
        assertReadPeaksMatchCScan(
            format: .dspFloat32(sampleRate: StreamFormat.cdRate),
            payload: floats.withUnsafeBytes { Array($0) }
        )
    }

    /// The allocating `read(maxLength:)` entry is the same scan.
    @Test func allocatingReadPeaksMatchTheLiveCScan() {
        let format = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2)
        let payload = TapProbeFixtures.storePacked([16_384, -8_192, 1, -1], bits: 16)
        let facade = PCMRingBuffer(capacitySeconds: 1, format: format)
        let direct = PCMRingBuffer(capacitySeconds: 1, format: format)
        facade.setMode(.hold)
        direct.setMode(.hold)
        payload.withUnsafeBytes { raw in
            facade.write(bytes: raw.baseAddress!, length: raw.count)
            direct.write(bytes: raw.baseAddress!, length: raw.count)
        }
        let data = facade.read(maxLength: payload.count + format.bytesPerFrame - 1)
        var directBytes = [UInt8](repeating: 0, count: payload.count)
        var peakL: Float = -1
        var peakR: Float = -1
        let snap = direct.format
        let nDirect = directBytes.withUnsafeMutableBytes { raw in
            quantap_pcm_ring_read(
                direct.rawRingPointer(),
                raw.baseAddress,
                Int32(raw.count),
                Int32(snap.bytesPerFrame),
                Int32(snap.channels),
                Int32(snap.bitDepth),
                snap.isFloat ? 1 : 0,
                &peakL,
                &peakR
            )
        }
        #expect(data.count == Int(nDirect))
        #expect([UInt8](data) == Array(directBytes.prefix(data.count)))
        let shown = facade.takeDisplayPeaks()
        #expect(shown.peakL == peakL)
        #expect(shown.peakR == peakR)
        #expect(peakL > 0)
    }

    private func assertReadPeaksMatchCScan(
        format: StreamFormat,
        payload: [UInt8],
        sourceLocation: SourceLocation = #_sourceLocation
    ) {
        #expect(format.bytesPerFrame > 1, sourceLocation: sourceLocation)
        #expect(payload.count % format.bytesPerFrame == 0, sourceLocation: sourceLocation)
        let facade = PCMRingBuffer(capacitySeconds: 1, format: format)
        let direct = PCMRingBuffer(capacitySeconds: 1, format: format)
        facade.setMode(.hold)
        direct.setMode(.hold)
        payload.withUnsafeBytes { raw in
            guard let base = raw.baseAddress else {
                Issue.record("payload", sourceLocation: sourceLocation)
                return
            }
            facade.write(bytes: base, length: raw.count)
            direct.write(bytes: base, length: raw.count)
        }
        #expect(facade.availableBytes == payload.count, sourceLocation: sourceLocation)
        #expect(facade.format == direct.format, sourceLocation: sourceLocation)

        var scratch = [UInt8](repeating: 0xA5, count: format.bytesPerFrame)
        let short = scratch.withUnsafeMutableBytes { raw -> Int in
            guard let base = raw.baseAddress else { return -1 }
            return facade.read(into: base, maxLength: format.bytesPerFrame - 1)
        }
        #expect(short == 0, sourceLocation: sourceLocation)
        #expect(facade.availableBytes == payload.count, sourceLocation: sourceLocation)
        #expect(scratch == [UInt8](repeating: 0xA5, count: scratch.count), sourceLocation: sourceLocation)
        let untouched = facade.takeDisplayPeaks()
        #expect(untouched.peakL == 0, sourceLocation: sourceLocation)
        #expect(untouched.peakR == 0, sourceLocation: sourceLocation)

        var facadeBytes = [UInt8](repeating: 0, count: payload.count)
        var directBytes = [UInt8](repeating: 0, count: payload.count)
        let nFacade = facadeBytes.withUnsafeMutableBytes { raw -> Int in
            guard let base = raw.baseAddress else { return 0 }
            return facade.read(into: base, maxLength: raw.count)
        }
        var peakL: Float = -1
        var peakR: Float = -1
        let snap = direct.format
        let nDirect = directBytes.withUnsafeMutableBytes { raw -> Int32 in
            guard let base = raw.baseAddress else { return 0 }
            return quantap_pcm_ring_read(
                direct.rawRingPointer(),
                base,
                Int32(raw.count),
                Int32(snap.bytesPerFrame),
                Int32(snap.channels),
                Int32(snap.bitDepth),
                snap.isFloat ? 1 : 0,
                &peakL,
                &peakR
            )
        }
        #expect(nFacade == Int(nDirect), sourceLocation: sourceLocation)
        #expect(nFacade == payload.count, sourceLocation: sourceLocation)
        #expect(facadeBytes == directBytes, sourceLocation: sourceLocation)
        #expect(peakL > 0, sourceLocation: sourceLocation)

        var drainedBuf = [UInt8](repeating: 0, count: format.bytesPerFrame)
        let drained = drainedBuf.withUnsafeMutableBytes { raw -> Int in
            guard let base = raw.baseAddress else { return -1 }
            return facade.read(into: base, maxLength: raw.count)
        }
        #expect(drained == 0, sourceLocation: sourceLocation)
        let first = facade.takeDisplayPeaks()
        let second = facade.takeDisplayPeaks()
        #expect(first.peakL == peakL, sourceLocation: sourceLocation)
        #expect(first.peakR == peakR, sourceLocation: sourceLocation)
        #expect(second.peakL == peakL, sourceLocation: sourceLocation)
        #expect(second.peakR == peakR, sourceLocation: sourceLocation)
    }
}
