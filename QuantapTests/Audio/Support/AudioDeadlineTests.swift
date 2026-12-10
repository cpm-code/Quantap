import AudioToolbox
import Darwin
@testable import Quantap
import XCTest

/// Deadline family: idle render, snap-on-callback, and stub-ring status live in native-cpp-tests.
final class AudioDeadlineTests: XCTestCase {
    func testMachWakeSignalsAndTimesOut() {
        XCTAssertEqual(quantap_wake_exercise(), 0)
    }

    func testIRResampleCacheHitAndLRUEvictionStayBitIdentical() {
        var impulse = [Double](repeating: 0, count: 64)
        impulse[16] = 1.0
        impulse[17] = -0.25
        let ratePairs: [(Double, Double)] = [
            (StreamFormat.cdRate, StreamFormat.dvdRate),
            (StreamFormat.dvdRate, 96_000),
            (StreamFormat.cdRate, 88_200),
            (StreamFormat.cdRate, 96_000),
            (StreamFormat.dvdRate, 176_400),
            (StreamFormat.dvdRate, 192_000),
            (88_200, 96_000),
            (96_000, 192_000),
            (StreamFormat.cdRate, 176_400),
            (StreamFormat.cdRate, 192_000),
        ]
        var firstOut = [Double](repeating: 0, count: 128)
        let firstCount = impulse.withUnsafeBufferPointer { src in
            firstOut.withUnsafeMutableBufferPointer { dst in
                quantap_ir_resample(
                    src.baseAddress!, Int32(src.count),
                    ratePairs[0].0, ratePairs[0].1,
                    dst.baseAddress!, Int32(dst.count)
                )
            }
        }
        XCTAssertGreaterThan(firstCount, 0)
        // Repeat immediately (cache hit) and then overflow the 8-entry LRU and re-query pair 0.
        var hitOut = [Double](repeating: 0, count: 128)
        let hitCount = impulse.withUnsafeBufferPointer { src in
            hitOut.withUnsafeMutableBufferPointer { dst in
                quantap_ir_resample(
                    src.baseAddress!, Int32(src.count),
                    ratePairs[0].0, ratePairs[0].1,
                    dst.baseAddress!, Int32(dst.count)
                )
            }
        }
        XCTAssertEqual(hitCount, firstCount)
        XCTAssertEqual(Array(hitOut.prefix(Int(hitCount))), Array(firstOut.prefix(Int(firstCount))))

        for (inHz, outHz) in ratePairs.dropFirst() {
            var tmp = [Double](repeating: 0, count: 320)
            let written = impulse.withUnsafeBufferPointer { src in
                tmp.withUnsafeMutableBufferPointer { dst in
                    quantap_ir_resample(src.baseAddress!, Int32(src.count), inHz, outHz, dst.baseAddress!, Int32(dst.count))
                }
            }
            XCTAssertGreaterThan(written, 0, "\(inHz)->\(outHz)")
        }

        var rebuiltOut = [Double](repeating: 0, count: 128)
        let rebuiltCount = impulse.withUnsafeBufferPointer { src in
            rebuiltOut.withUnsafeMutableBufferPointer { dst in
                quantap_ir_resample(
                    src.baseAddress!, Int32(src.count),
                    ratePairs[0].0, ratePairs[0].1,
                    dst.baseAddress!, Int32(dst.count)
                )
            }
        }
        XCTAssertEqual(rebuiltCount, firstCount)
        XCTAssertEqual(Array(rebuiltOut.prefix(Int(rebuiltCount))), Array(firstOut.prefix(Int(firstCount))))
        XCTAssertEqual(
            impulse.withUnsafeBufferPointer { src in
                rebuiltOut.withUnsafeMutableBufferPointer { dst in
                    quantap_ir_resample(src.baseAddress!, 0, StreamFormat.cdRate, StreamFormat.dvdRate, dst.baseAddress!, Int32(dst.count))
                }
            },
            0
        )
    }

    func testCallbackSourceDoesNotEnterSwiftOrTakeALock() throws {
        let root = TestSourceLayout.repoRoot()
        let cpp = try quantapDeadlineFamilySource(root: root)
        XCTAssertFalse(cpp.contains("OSAllocatedUnfairLock"))
        XCTAssertFalse(cpp.contains("NSLock"))
        XCTAssertFalse(cpp.contains("dispatch_semaphore"))
        XCTAssertTrue(cpp.contains("QuantapWake"))
        // Family headers mention English "Swift." in comments; only ban a real import.
        XCTAssertFalse(cpp.contains("import Swift"))
        let dsp = try String(contentsOf: root.appendingPathComponent("Quantap/Audio/Native/DSP/DSPBlock.cpp"), encoding: .utf8)
        XCTAssertFalse(dsp.contains("dispatch_semaphore"))
        let fir = try String(contentsOf: root.appendingPathComponent("Quantap/Audio/Native/DSP/InterpolatorDSPFIR.cpp"), encoding: .utf8)
        XCTAssertFalse(fir.contains("dispatch_semaphore"))
        XCTAssertFalse(fir.contains("QuantapWorkgroupMember"))
        let dspRun = try String(contentsOf: root.appendingPathComponent("Quantap/Audio/Native/DSP/DSPBlockRun.cpp"), encoding: .utf8)
        XCTAssertFalse(dspRun.contains("QuantapWorkgroupMember"))
        let feeder = try String(contentsOf: root.appendingPathComponent("Quantap/Audio/Native/DSP/QuantapOverlapFeeder.hpp"), encoding: .utf8)
        XCTAssertFalse(feeder.contains("QuantapWorkgroupMember"))
        let fanout = try String(contentsOf: root.appendingPathComponent("Quantap/Audio/Native/Support/PCMFanoutRT.cpp"), encoding: .utf8)
        XCTAssertFalse(fanout.contains("QuantapWorkgroupMember"))
        let pack = try String(contentsOf: root.appendingPathComponent("Quantap/Audio/Native/Tap/TapPathHandoff.cpp"), encoding: .utf8)
        XCTAssertFalse(pack.contains("QuantapWorkgroupMember"), "pack must stay off the tap IO workgroup")
        XCTAssertFalse(pack.contains("quantap_prefer_feeder"), "pack must stay off the feeder slice")
        let policy = try String(
            contentsOf: root.appendingPathComponent("Quantap/Audio/Native/Support/QuantapThreadPolicy.hpp"),
            encoding: .utf8
        )
        XCTAssertTrue(
            policy.contains("quantap_time_constraint(1, 0.5, \"feeder\""),
            "feeder slice stays under a high-rate DAC cycle"
        )
        XCTAssertTrue(pack.contains("quantap_prefer_soft_rt"), "pack uses the soft pin so the DAC keeps the tighter deadline")
        XCTAssertFalse(fir.contains("pthread_mutex"))
        XCTAssertTrue(fir.contains("QuantapWake"))
        XCTAssertTrue(fir.contains("firPublishRun"))
        XCTAssertTrue(cpp.contains("quantapLocalDACAURender"))
        XCTAssertTrue(cpp.contains("std::atomic"))
        XCTAssertTrue(cpp.contains("quantapHeapCalloc"))
        // The TAP egress reader leaves the pre-roll unread. DAC render uses
        // that lead only when it is the reader of that ring.
        XCTAssertTrue(cpp.contains("playDelayLeadFrames"))
        XCTAssertTrue(cpp.contains("quantap_play_hold_samples"))
        let beforeExports = cpp.components(separatedBy: "extern \"C\"").first ?? ""
        let render = beforeExports.components(separatedBy: "OSStatus render(").last ?? ""
        XCTAssertFalse(render.contains("malloc"))
        XCTAssertFalse(render.contains("calloc"))
        XCTAssertFalse(render.contains("new "))
        XCTAssertTrue(cpp.contains("readable = avail - leadBytes"), "the TAP egress reader must leave the pre-roll unread")
        let proc = cpp.components(separatedBy: "OSStatus quantapTapIOProc(").last ?? ""
        let procBody = proc.components(separatedBy: "quantap_tap_handoff_create").first ?? ""
        XCTAssertFalse(procBody.contains("handoff->fn"), "the workloop copies; it does not pack")
        XCTAssertFalse(procBody.contains("malloc"))
        // Family join sorts LoopbackPull.cpp then.h;.last is the header
        // decl (no publish). Prefer the first body that opens a function.
        let loopback = cpp.components(separatedBy: "OSStatus quantapLoopbackAURender(")
            .dropFirst()
            .first(where: { $0.contains("{") })
            ?? ""
        let loopbackBody = loopback.components(separatedBy: "AURenderCallback quantapLoopbackRenderCallback").first ?? ""
        XCTAssertFalse(
            loopbackBody.contains("quantap_tap_path_on_buffer"),
            "loopback render copies into the TAP handoff; it does not pack"
        )
        XCTAssertFalse(loopbackBody.contains("handoff->fn"))
        XCTAssertTrue(loopbackBody.contains("quantap_loopback_pull_publish"))
        XCTAssertFalse(loopbackBody.contains("malloc"))
        XCTAssertFalse(loopbackBody.contains("calloc"))
        XCTAssertFalse(loopbackBody.contains("new "))
        XCTAssertTrue(cpp.contains("packReadySlots"))
        XCTAssertFalse(cpp.contains("pcm->prefault"))
        XCTAssertTrue(cpp.contains("page[i] = 0"))
        let ring = try String(contentsOf: root.appendingPathComponent("Quantap/Audio/Native/Support/LockFreePCMRingBuffer.hpp"), encoding: .utf8)
        XCTAssertFalse(ring.contains("void prefault"))
        XCTAssertTrue(
            cpp.contains("probeEager") && cpp.contains("state.load(std::memory_order_acquire) == 2"),
            "copyProbe must skip while a ready slot waits unless probeEager"
        )
        XCTAssertTrue(
            cpp.contains("kSlotProbeHold") && cpp.contains("quantap_tap_handoff_probe_holds"),
            "handoff still tracks ProbeHold for explicit borrows"
        )
        XCTAssertTrue(
            cpp.contains("Copy into the probe slot") || cpp.contains("slot->storage + used"),
            "meter probe copies into owned storage (bind-in-place was retired)"
        )
        XCTAssertTrue(cpp.contains("quantap_tap_handoff_probe_holds"))
        XCTAssertFalse(cpp.contains("quantap_tap_path_set_probe"), "dead probeFn setter must stay gone")
        XCTAssertFalse(cpp.contains("probeFn"), "dead probeFn must stay gone")
        XCTAssertTrue(cpp.contains("quantap_grid_probe"))
        XCTAssertTrue(cpp.contains("quantap_silence_fold"))
        let drainDoor = try String(
            contentsOf: root.appendingPathComponent("Quantap/Audio/Native/Support/QuantapRTLog.cpp"),
            encoding: .utf8
        )
        XCTAssertTrue(drainDoor.contains("quantap_rt_log_drain_door_once"))
        XCTAssertTrue(drainDoor.contains("quantap_rt_log_pop"))
    }
}

@_cdecl("quantapTestTapGateIngest")
func quantapTestTapGateIngest(
    _ ctx: UnsafeMutableRawPointer?,
    _ abl: UnsafePointer<AudioBufferList>?
) {
    guard let ctx, let abl else { return }
    let sink = Unmanaged<TapGateSink>.fromOpaque(ctx).takeUnretainedValue()
    let list = UnsafeMutableAudioBufferListPointer(UnsafeMutablePointer(mutating: abl))
    guard let data = list.first?.mData else { return }
    let first = data.load(as: UInt8.self)
    sink.record(first)
    if sink.borrowOn == first {
        sink.borrowedSlot = quantap_tap_handoff_borrow_packing(sink.handoff)
    }
    if sink.gated.contains(first) {
        sink.signalEntered()
        _ = sink.waitResume()
        sink.intactAfterRelease = data.load(as: UInt8.self) == first
    }
}

@_cdecl("quantapTestTapIngest")
func quantapTestTapIngest(
    _ ctx: UnsafeMutableRawPointer?,
    _ abl: UnsafePointer<AudioBufferList>?
) {
    guard let ctx, let abl else { return }
    let sink = Unmanaged<TapCopySink>.fromOpaque(ctx).takeUnretainedValue()
    let list = UnsafeMutableAudioBufferListPointer(UnsafeMutablePointer(mutating: abl))
    if let data = list.first?.mData, let size = list.first?.mDataByteSize {
        sink.bytes = Array(UnsafeRawBufferPointer(start: data, count: Int(size)))
        sink.channels = list.first?.mNumberChannels ?? 0
    }
    sink.signal()
}

@_cdecl("quantapTestTapNoopIngest")
func quantapTestTapNoopIngest(
    _ ctx: UnsafeMutableRawPointer?,
    _ abl: UnsafePointer<AudioBufferList>?
) {
    _ = ctx
    _ = abl
}

/// Address-taken from other TUs must use these — naming the `@_cdecl` funcs
/// from another file re-emits `_quantapTestTap*` and breaks the link.
typealias QuantapTestTapIngestC = @convention(c) (UnsafeMutableRawPointer?, UnsafePointer<AudioBufferList>?) -> Void
let quantapTestTapGateIngestPtr: QuantapTestTapIngestC = quantapTestTapGateIngest
let quantapTestTapIngestPtr: QuantapTestTapIngestC = quantapTestTapIngest
let quantapTestTapNoopIngestPtr: QuantapTestTapIngestC = quantapTestTapNoopIngest

func quantapDeadlineFamilySource(root: URL) throws -> String {
    // Concatenate all Native deadline/tap family TUs so callback locks cover every split TU.
    let native = root.appendingPathComponent("Quantap/Audio/Native", isDirectory: true)
    let prefixes = [
        "DACDeadline", "TapPath", "TapGridConvert", "LoopbackPull",
        "PCMFanoutRT", "AudioDeadline", "ReclockState",
    ]
    let enumerator = FileManager.default.enumerator(at: native, includingPropertiesForKeys: nil, options: [.skipsHiddenFiles])
    var urls: [URL] = []
    while let url = enumerator?.nextObject() as? URL {
        if url.pathComponents.contains("NativeTests") { continue }
        let name = url.lastPathComponent
        guard ["cpp", "hpp", "h", "c"].contains(url.pathExtension) else { continue }
        if prefixes.contains(where: { name.hasPrefix($0) }) {
            urls.append(url)
        }
    }
    urls.sort { $0.lastPathComponent < $1.lastPathComponent }
    return try urls.map { try String(contentsOf: $0, encoding: .utf8) }.joined(separator: "\n")
}
