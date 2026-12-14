import Foundation
import Metal

struct SpectrumLane: Sendable, Equatable {
    var db: [Float]
    var dbSecondary: [Float]
    var sampleRate: Double
    var fftSize: Int

    static let silent = SpectrumLane(db: [], dbSecondary: [], sampleRate: 0, fftSize: 0)

    var nyquist: Double {
        StreamFormat.isLiveRate(sampleRate) ? sampleRate / 2 : 0
    }

    func csv(slopeDbPerOctave: Double) -> String {
        let n = db.count
        let fs = sampleRate
        let fftN = max(fftSize, 1)
        var lines: [String] = [
            "# Quantap spectrum fs=\(Int(fs.rounded())) fft=\(fftN) slope=\(slopeDbPerOctave)",
            SpectrumExport.csvHeader,
        ]
        if n == 0 {
            return lines.joined(separator: "\n") + "\n"
        }
        for k in 0..<n {
            let hz = Double(k) * fs / Double(fftN)
            let live = Double(db[k])
            let held = k < dbSecondary.count ? Double(dbSecondary[k]) : live
            lines.append(SpectrumExport.csvLine(hz: hz, db: live, dbMax: held))
        }
        return lines.joined(separator: "\n") + "\n"
    }
}

final nonisolated class SpectrumStore: Sendable {
    private let cppBox: UncheckedSendableBox<OpaquePointer>
    private var cpp: OpaquePointer {
        cppBox.value
    }

    init() {
        cppBox = UncheckedSendableBox(quantap_spectrum_store_create())
    }

    deinit {
        quantap_spectrum_store_destroy(cpp)
    }

    func publish(_ frame: SpectrumFrame) {
        publishDisplay(
            tap: frame.tap,
            dsp: frame.dsp,
            underlay: frame.underlay,
            delta: frame.delta,
            bypassHold: frame.bypassHold,
            tone: frame.tone,
            soloDelta: frame.soloDelta,
            shaped: frame.shaped,
            shapedPipe: frame.shapedPipe,
            scalarsIn: frame.publishScalarsIn
        )
    }

    func publishDisplay(
        tap: SpectrumLane,
        dsp: SpectrumLane,
        underlay: SpectrumLane,
        delta: SpectrumLane,
        bypassHold: SpectrumLane,
        tone: SpectrumLane,
        soloDelta: SpectrumLane,
        shaped: SpectrumLane,
        shapedPipe: SpectrumLane,
        scalarsIn: QuantapSpectrumPublishScalarsIn
    ) {
        let lanesSwift = [
            tap, dsp, underlay, delta, bypassHold,
            tone, soloDelta, shaped, shapedPipe,
        ]
        var scalars = scalarsIn
        withLaneIns(lanesSwift) { lanes in
            quantap_spectrum_store_display_publish(cpp, lanes, &scalars)
        }
    }

    static let toneLiveLaneMask: UInt32 = (1 << UInt32(quantapSpectrumLaneTap)) | (1 << UInt32(quantapSpectrumLaneTone))

    func snapshot() -> SpectrumFrame {
        var fresh = SpectrumFrame.silent
        return pullFrame(present: nil, recycling: &fresh)
    }

    func refreshSnapshot(_ existing: inout SpectrumFrame, laneMask: UInt32 = .max) {
        existing = pullFrame(present: nil, recycling: &existing, laneMask: laneMask)
    }

    private func buildTraceRaw(
        _ trace: OpaquePointer,
        present: UInt64,
        settings: inout QuantapSpectrumTraceSettings,
        out: inout QuantapSpectrumTraceOut
    ) {
        _ = quantap_spectrum_trace_build(trace, cpp, present, &settings, &out)
    }

    func buildTrace(
        _ trace: OpaquePointer,
        present: UInt64,
        settings: QuantapSpectrumTraceSettings,
        into verts: inout [QuantapSpectrumTraceVertex]
    ) -> QuantapSpectrumTraceOut {
        var s = settings
        var out = QuantapSpectrumTraceOut()
        for _ in 0..<3 {
            verts.withUnsafeMutableBufferPointer { buf in
                out.verts = buf.count > 0 ? buf.baseAddress : nil
                out.cap = Int32(buf.count)
                buildTraceRaw(trace, present: present, settings: &s, out: &out)
            }
            out.verts = nil
            guard out.total > out.cap else { break }
            let room = Int(out.total) + Int(out.total) / 4
            verts = [QuantapSpectrumTraceVertex](repeating: QuantapSpectrumTraceVertex(), count: room)
        }
        return out
    }

    func buildTrace(
        _ trace: OpaquePointer,
        present: UInt64,
        settings: QuantapSpectrumTraceSettings,
        into pool: MetalVertexPool,
        hintCapacity: Int
    ) -> (checkout: MetalVertexPool.Checkout?, count: Int, capacity: Int) {
        var s = settings
        let stride = MemoryLayout<QuantapSpectrumTraceVertex>.stride
        var capVerts = max(hintCapacity, 1_024)
        for _ in 0..<3 {
            guard let checkout = pool.checkout(byteCount: capVerts * stride) else {
                return (nil, 0, capVerts)
            }
            let bufVerts = checkout.buffer.length / stride
            var out = QuantapSpectrumTraceOut()
            out.verts = checkout.buffer.contents().assumingMemoryBound(to: QuantapSpectrumTraceVertex.self)
            out.cap = Int32(bufVerts)
            buildTraceRaw(trace, present: present, settings: &s, out: &out)
            if out.total <= out.cap {
                return (checkout, Int(out.count), bufVerts)
            }
            pool.recycle(checkout.id)
            capVerts = Int(out.total) + Int(out.total) / 4
        }
        return (nil, 0, capVerts)
    }

    func presentTick(targetHostSeconds: Double) -> UInt64 {
        quantap_spectrum_store_present_tick(cpp, targetHostSeconds, nil)
    }

    func snapshotChromeScalars() -> QuantapSpectrumChrome {
        var out = QuantapSpectrumChrome()
        storeSnapshotChrome(&out)
        return out
    }

    func snapshotChrome() -> SpectrumChrome {
        var out = quantap_spectrum_chrome_silent()
        storeSnapshotChrome(&out)
        return SpectrumChrome(out)
    }

    private func storeSnapshotChrome(_ out: inout QuantapSpectrumChrome) {
        quantap_spectrum_store_snapshot_chrome(cpp, &out)
    }

    func publishedHopSeq() -> UInt64 {
        quantap_spectrum_store_hop_seq(cpp)
    }

    func reset() {
        quantap_spectrum_store_reset(cpp)
    }

    var nativeStore: OpaquePointer {
        cpp
    }

    /// Sized from the last frame so steady-state needs one C call; retries only if a lane grew.
    private func pullFrame(present: UInt64?, recycling recycled: inout SpectrumFrame, laneMask: UInt32 = .max) -> SpectrumFrame {
        let n = Int(quantapSpectrumLaneCount)
        var scalars = SpectrumFrame.silentPolicyScalars()
        var (dbArrays, secArrays) = recycled.takeBins()
        return withUnsafeTemporaryAllocation(of: QuantapSpectrumLaneOut.self, capacity: n) { outs in
            for attempt in 0..<3 {
                dbArrays.withUnsafeMutableBufferPointer { dbOuter in
                    secArrays.withUnsafeMutableBufferPointer { secOuter in
                        Self.bindLanes(0, outs, dbOuter.baseAddress!, secOuter.baseAddress!, laneMask: laneMask) {
                            copyLanes(present: present, lanes: outs.baseAddress!, scalars: &scalars)
                        }
                    }
                }
                var grew = false
                // Last try keeps what was written (truncated) rather than grow unread bins.
                let last = attempt == 2
                for i in 0..<n {
                    if (laneMask & (1 << UInt32(i))) == 0 {
                        if !dbArrays[i].isEmpty { dbArrays[i].removeAll(keepingCapacity: false) }
                        if !secArrays[i].isEmpty { secArrays[i].removeAll(keepingCapacity: false) }
                        outs[i] = QuantapSpectrumLaneOut()
                        continue
                    }
                    let wantDb = last ? min(Int(outs[i].dbCount), dbArrays[i].count) : Int(outs[i].dbTotal)
                    let wantSec = last
                        ? min(Int(outs[i].dbSecondaryCount), secArrays[i].count) : Int(outs[i].dbSecondaryTotal)
                    grew = Self.fit(&dbArrays[i], max(wantDb, 0)) || grew
                    grew = Self.fit(&secArrays[i], max(wantSec, 0)) || grew
                }
                if !grew { break }
            }
            return SpectrumFrame(lanes: outs, scalars: scalars, dbArrays: dbArrays, secArrays: secArrays)
        }
    }

    private static func fit(_ bins: inout [Float], _ count: Int) -> Bool {
        if count < bins.count {
            bins.removeLast(bins.count - count)
            return false
        }
        guard count > bins.count else { return false }
        bins.reserveCapacity(count)
        bins.append(contentsOf: repeatElement(0, count: count - bins.count))
        return true
    }

    private static func bindLanes(
        _ idx: Int,
        _ outs: UnsafeMutableBufferPointer<QuantapSpectrumLaneOut>,
        _ dbOuter: UnsafeMutablePointer<[Float]>,
        _ secOuter: UnsafeMutablePointer<[Float]>,
        laneMask: UInt32,
        _ body: () -> Void
    ) {
        guard idx < outs.count else {
            body()
            return
        }
        if (laneMask & (1 << UInt32(idx))) == 0 {
            outs[idx] = QuantapSpectrumLaneOut()
            bindLanes(idx + 1, outs, dbOuter, secOuter, laneMask: laneMask, body)
            return
        }
        (dbOuter + idx).pointee.withUnsafeMutableBufferPointer { dbBuf in
            (secOuter + idx).pointee.withUnsafeMutableBufferPointer { secBuf in
                outs[idx] = QuantapSpectrumLaneOut(
                    db: dbBuf.count > 0 ? dbBuf.baseAddress : nil, dbCap: Int32(dbBuf.count), dbCount: 0,
                    dbSecondary: secBuf.count > 0 ? secBuf.baseAddress : nil,
                    dbSecondaryCap: Int32(secBuf.count), dbSecondaryCount: 0,
                    sampleRate: 0, fftSize: 0, dbTotal: 0, dbSecondaryTotal: 0
                )
                bindLanes(idx + 1, outs, dbOuter, secOuter, laneMask: laneMask, body)
            }
        }
    }

    private func copyLanes(
        present: UInt64?,
        lanes: UnsafeMutablePointer<QuantapSpectrumLaneOut>,
        scalars: inout QuantapSpectrumFrameScalars
    ) {
        if let present {
            storeCopyPresent(present, lanes: lanes, scalars: &scalars)
        } else {
            storeCopyFrame(lanes: lanes, scalars: &scalars)
        }
    }

    private func storeCopyFrame(
        lanes: UnsafeMutablePointer<QuantapSpectrumLaneOut>,
        scalars: inout QuantapSpectrumFrameScalars
    ) {
        quantap_spectrum_store_copy_frame(cpp, lanes, &scalars)
    }

    private func storeCopyPresent(
        _ present: UInt64,
        lanes: UnsafeMutablePointer<QuantapSpectrumLaneOut>,
        scalars: inout QuantapSpectrumFrameScalars
    ) {
        quantap_spectrum_store_copy_present(cpp, present, lanes, &scalars)
    }

    private func withLaneIns(_ lanesSwift: [SpectrumLane], _ body: (UnsafePointer<QuantapSpectrumLaneIn>) -> Void) {
        var storage = Array(
            repeating: QuantapSpectrumLaneIn(
                db: nil,
                dbCount: 0,
                dbSecondary: nil,
                dbSecondaryCount: 0,
                sampleRate: 0,
                fftSize: 0
            ),
            count: lanesSwift.count
        )
        func bind(_ i: Int, _ lane: SpectrumLane, _ cont: () -> Void) {
            lane.db.withUnsafeBufferPointer { dbBuf in
                lane.dbSecondary.withUnsafeBufferPointer { secBuf in
                    storage[i] = QuantapSpectrumLaneIn(
                        db: dbBuf.baseAddress,
                        dbCount: Int32(dbBuf.count),
                        dbSecondary: secBuf.baseAddress,
                        dbSecondaryCount: Int32(secBuf.count),
                        sampleRate: lane.sampleRate,
                        fftSize: Int32(lane.fftSize)
                    )
                    cont()
                }
            }
        }
        func chain(_ i: Int) {
            if i >= lanesSwift.count {
                storage.withUnsafeBufferPointer { buf in
                    guard let base = buf.baseAddress else { return }
                    body(base)
                }
                return
            }
            bind(i, lanesSwift[i]) { chain(i + 1) }
        }
        chain(0)
    }
}
