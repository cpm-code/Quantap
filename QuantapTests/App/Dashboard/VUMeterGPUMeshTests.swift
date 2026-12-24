import Foundation
@testable import Quantap
import Synchronization
import Testing

/// The native meter meshes must match the Swift meshes they replaced, vertex for vertex and bit for bit.
struct VUMeterGPUMeshTests {
    private struct SplitMix {
        var state: UInt64

        mutating func next() -> UInt64 {
            state &+= 0x9E37_79B9_7F4A_7C15
            var z = state
            z = (z ^ (z >> 30)) &* 0xBF58_476D_1CE4_E5B9
            z = (z ^ (z >> 27)) &* 0x94D0_49BB_1331_11EB
            return z ^ (z >> 31)
        }

        mutating func pick<T>(_ values: [T]) -> T {
            values[Int(next() % UInt64(values.count))]
        }

        mutating func unit() -> Double {
            Double(next() >> 11) / Double(1 << 53)
        }
    }

    private static let levels: [Float] = [
        0, -0, -0.5, 1e-7, 1e-5, 0.000_011, 0.001, 0.01, 0.1, 0.25, 0.5, 0.708, 0.891, 0.9, 0.95, 1, 1.5,
        .nan, .infinity, -.infinity, .leastNonzeroMagnitude,
    ]
    private static let lengths: [Double] = [0, -3, 0.5, 1, 1.5, 4, 4.5, 5, 8, 80, 200, 333.3, .nan, .infinity]
    private static let scales: [Double] = [0, -1, 1, 1.5, 2, 3, .nan]
    private static let windows: [(Double, Double)] = [
        (-60, 0), (-144, 0), (-64, -10), (-24, 0), (-12, 0), (0, 0), (-10, -64), (.nan, 0), (-60, .infinity),
    ]

    private func bits(_ verts: [VUMeterGPUVertex]) -> [UInt32] {
        verts.flatMap { [$0.x, $0.y, $0.r, $0.g, $0.b, $0.a].map(\.bitPattern) }
    }

    private func track(_ rng: inout SplitMix) -> VUMeterGPUMesh.Track {
        VUMeterGPUMesh.Track(
            x: rng.next() % 4 == 0 ? rng.pick(Self.lengths) : rng.unit() * 40,
            y: rng.unit() * 60,
            width: rng.next() % 2 == 0 ? rng.pick(Self.lengths) : rng.unit() * 300,
            height: rng.pick([0, 1, 8, 8.5, -1, .nan])
        )
    }

    private func level(_ rng: inout SplitMix) -> Float {
        rng.next() % 3 == 0 ? rng.pick(Self.levels) : Float(rng.unit() * 1.1)
    }

    @Test func vUBarsMatchSwiftMesh() {
        var rng = SplitMix(state: 0x51EC_7A01)
        var compared = 0
        for _ in 0..<20_000 {
            let (floor, ceiling) = rng.pick(Self.windows)
            let args = (
                left: level(&rng), right: level(&rng), holdLeft: level(&rng), holdRight: level(&rng),
                trackL: track(&rng), trackR: track(&rng), scale: rng.pick(Self.scales)
            )
            let native = VUMeterGPUMesh.bars(
                left: args.left, right: args.right, holdLeft: args.holdLeft, holdRight: args.holdRight,
                trackL: args.trackL, trackR: args.trackR, scale: args.scale, floor: floor, ceiling: ceiling
            )
            let swift = VUMeterGPUMesh.swiftBars(
                left: args.left, right: args.right, holdLeft: args.holdLeft, holdRight: args.holdRight,
                trackL: args.trackL, trackR: args.trackR, scale: args.scale, floor: floor, ceiling: ceiling
            )
            #expect(bits(native) == bits(swift), "\(args) window \(floor)…\(ceiling)")
            compared += swift.count
        }
        #expect(compared > 50_000)
    }

    @Test func fillBarsMatchSwiftMesh() {
        var rng = SplitMix(state: 0xF111_BA25)
        let colors: [SIMD4<Float>] = [FillBarMesh.orange, FillBarMesh.teal, FillBarMesh.purple, FillBarMesh.ink, FillBarMesh.orangeWait]
        let fractions: [Double] = [0, -0.0, -0.2, 0.001, 0.5, 0.999, 1, 1.4, .nan, .infinity, -.infinity]
        var compared = 0
        for _ in 0..<20_000 {
            let lanes = (0..<Int(rng.next() % 4)).map { _ in
                FillBarLane(
                    fill: rng.next() % 2 == 0 ? rng.pick(fractions) : rng.unit(),
                    peak: rng.next() % 2 == 0 ? rng.pick(fractions) : rng.unit(),
                    showWait: rng.next() % 2 == 0,
                    fillColor: rng.pick(colors),
                    waitColor: rng.pick(colors),
                    marker: rng.pick(colors)
                )
            }
            let bounds = CGSize(
                width: rng.next() % 4 == 0 ? rng.pick(Self.lengths) : rng.unit() * 400,
                height: rng.next() % 4 == 0 ? rng.pick(Self.lengths) : rng.unit() * 40
            )
            let scale = rng.pick(Self.scales)
            let native = FillBarMesh.triangles(lanes: lanes, bounds: bounds, scale: scale)
            let swift = FillBarMesh.swiftTriangles(lanes: lanes, bounds: bounds, scale: scale)
            #expect(bits(native) == bits(swift), "\(lanes) \(bounds) \(scale)")
            compared += swift.count
        }
        #expect(compared > 50_000)
    }

    @Test func ballisticsMatchSwiftMeter() {
        var rng = SplitMix(state: 0xBA11_1571)
        let dts: [Double] = [0, 1.0 / 120, 1.0 / 60, 0.05, 0.3, 2, -0.01, .nan, .infinity]
        var steps = 0
        for _ in 0..<400 {
            var native = QuantapLiveMeterChannel()
            var swift = QuantapLiveMeterChannel()
            var now = rng.unit() * 100
            for _ in 0..<200 {
                let dt = rng.next() % 5 == 0 ? rng.pick(dts) : rng.unit() / 30
                now += dt.isFinite ? max(dt, 0) : 0.1
                let instant = level(&rng)
                VUMeterGPUMesh.ballisticsStep(&native, instant: instant, dt: dt, now: now)
                SwiftMeterBallistics.step(&swift, instant: instant, dt: dt, now: now)
                #expect(native.level.bitPattern == swift.level.bitPattern, "level at \(instant) dt \(dt)")
                #expect(native.hold.bitPattern == swift.hold.bitPattern, "hold at \(instant) dt \(dt)")
                #expect(native.holdUntil.bitPattern == swift.holdUntil.bitPattern)
                if native.level.bitPattern != swift.level.bitPattern { return }
                steps += 1
            }
        }
        #expect(steps == 80_000)
    }

    @Test func writeFillsCallerBufferAndClipsToCapacity() {
        let input = QuantapVUMeterBarsIn(
            left: 0.5, right: 0.9, holdLeft: 0.7, holdRight: 1,
            trackL: VUMeterGPUMesh.Track(x: 0, y: 0, width: 120, height: 6),
            trackR: VUMeterGPUMesh.Track(x: 0, y: 8, width: 120, height: 6),
            scale: 2, floor: VUMeterGPUMesh.minDB, ceiling: 0
        )
        let full = VUMeterGPUMesh.bars(
            left: 0.5, right: 0.9, holdLeft: 0.7, holdRight: 1,
            trackL: input.trackL, trackR: input.trackR, scale: 2
        )
        #expect(full.count >= 12)
        let stride = MemoryLayout<VUMeterGPUVertex>.stride
        let raw = UnsafeMutableRawPointer.allocate(byteCount: 24 * stride, alignment: 16)
        defer { raw.deallocate() }
        #expect(VUMeterGPUMesh.write(input, into: raw, byteCapacity: 24 * stride) == full.count)
        let written = UnsafeBufferPointer(start: raw.assumingMemoryBound(to: VUMeterGPUVertex.self), count: full.count)
        #expect(Array(written) == full)
        #expect(VUMeterGPUMesh.write(input, into: raw, byteCapacity: 6 * stride + 1) <= 6)
        #expect(VUMeterGPUMesh.write(input, into: raw, byteCapacity: 0) == 0)
    }

    @Test func drawableFlightLedgerPreservesEpochAndReleasesPending() throws {
        final class LayerToken {}
        let token = LayerToken()
        let id = ObjectIdentifier(token)
        let ledger = MetalDrawableFlightLedger()

        let t1 = ledger.tryBegin(id: id, maximumDrawableCount: 3)
        let t2 = ledger.tryBegin(id: id, maximumDrawableCount: 3)
        #expect(t1 != nil)
        #expect(t2 != nil)
        #expect(ledger.tryBegin(id: id, maximumDrawableCount: 3) == nil)

        let pendingEpoch = ledger.epoch(of: id)
        #expect(pendingEpoch == 2)
        let redrawn = Mutex(0)
        let recycled = Mutex(0)
        let redraw = MetalDrawableRedraw(
            epoch: pendingEpoch,
            recycle: { recycled.withLock { $0 += 1 } },
            redraw: { redrawn.withLock { $0 += 1 } }
        )
        #expect(ledger.setPending(id: id, redraw: redraw) == nil)

        // Ending one of two in-flight drawables frees a slot immediately and preserves epoch.
        let pending = try ledger.end(id: id, ticket: #require(t1), retry: true, maximumDrawableCount: 3)
        #expect(pending != nil)
        #expect(ledger.epoch(of: id) == pendingEpoch)
        #expect(ledger.epoch(of: id) == pending?.epoch)
        pending?.redraw()
        #expect(redrawn.withLock { $0 } == 1)

        // Reset advances epoch monotonically (ABA protection) and returns any queued redraw for recycling.
        let redraw2 = MetalDrawableRedraw(
            epoch: ledger.epoch(of: id),
            recycle: { recycled.withLock { $0 += 1 } },
            redraw: { redrawn.withLock { $0 += 1 } }
        )
        #expect(ledger.setPending(id: id, redraw: redraw2) == nil)
        let dropped = ledger.reset(layerIDs: [id])
        #expect(dropped.count == 1)
        let postResetEpoch = ledger.epoch(of: id)
        #expect(postResetEpoch == pendingEpoch &+ 1)
        #expect(postResetEpoch > pendingEpoch)
        dropped.forEach { $0.recycle() }
        #expect(recycled.withLock { $0 } == 1)
        _ = try ledger.end(id: id, ticket: #require(t2), retry: true, maximumDrawableCount: 3)
        let t3 = ledger.tryBegin(id: id, maximumDrawableCount: 3)
        #expect(t3 != nil)
        #expect(ledger.epoch(of: id) == postResetEpoch &+ 1)
    }
}
