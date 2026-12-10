import os
@testable import Quantap
import XCTest

/// Serial ingest gate. No HAL.
final class ReclockGateTests: XCTestCase {
    func testContendedSnapshotCannotMatchALiveGenerationOrReady() {
        XCTAssertEqual(ReclockSnapshot.contended.generation, .max)
        XCTAssertNotEqual(ReclockSnapshot.contended.phase, .ready)
        let gate = ReclockGate()
        gate.setStreaming(true)
        XCTAssertTrue(gate.markReadyUnchecked(generation: 0))
        XCTAssertNotEqual(gate.snapshot().generation, ReclockSnapshot.contended.generation)
        XCTAssertEqual(gate.snapshot().phase, .ready)
    }

    func testBumpMutesAndAdvancesGeneration() {
        let gate = ReclockGate()
        gate.setStreaming(true)
        XCTAssertTrue(gate.markReadyUnchecked(generation: 0))
        XCTAssertTrue(gate.isIngestEnabled)

        let next = gate.bumpGeneration()
        XCTAssertEqual(next, 1)
        XCTAssertFalse(gate.isIngestEnabled)
        XCTAssertEqual(gate.snapshot().phase, .matching)
        XCTAssertFalse(gate.markReadyUnchecked(generation: 0))
        XCTAssertTrue(gate.markReadyUnchecked(generation: 1))
        XCTAssertTrue(gate.isIngestEnabled)
    }

    func testBeginReclockingRejectsStaleGeneration() {
        let gate = ReclockGate()
        gate.setStreaming(true)
        _ = gate.bumpGeneration()
        XCTAssertFalse(gate.beginReclocking(targetRate: 96_000, generation: 0))
        XCTAssertTrue(gate.beginReclocking(targetRate: 96_000, generation: 1))
        XCTAssertEqual(gate.snapshot().phase, .reclocking)
        XCTAssertFalse(gate.isIngestEnabled)
        XCTAssertFalse(gate.markReady(observedRate: StreamFormat.cdRate, generation: 1))
        XCTAssertTrue(gate.markReady(observedRate: 96_000, generation: 1))
        XCTAssertEqual(gate.snapshot().phase, .ready)
        XCTAssertTrue(gate.isIngestEnabled)
    }

    func testTapCardHuntLabelDoesNotStartMixHunt() {
        let gate = ReclockGate()
        gate.setStreaming(true)
        XCTAssertTrue(gate.markReadyUnchecked(generation: 0))
        let gen = gate.beginPackedPipeRebuild(tapRate: StreamFormat.cdRate)
        XCTAssertEqual(gen, 1)
        XCTAssertEqual(gate.snapshot().phase, .pipeRebuild)
        XCTAssertFalse(gate.isIngestEnabled)
    }

    func testTapCardHuntLabelKeepsInFlightMixHunt() {
        let gate = ReclockGate()
        _ = gate.bumpGeneration()
        XCTAssertTrue(gate.beginReclocking(targetRate: 96_000, generation: 1))
        _ = gate.beginPackedPipeRebuild(tapRate: 96_000)
        XCTAssertEqual(gate.snapshot().phase, .reclocking)
    }

    func testParkMatchingLeavesTapOffHunt() {
        let gate = ReclockGate()
        gate.setStreaming(true)
        _ = gate.bumpGeneration()
        XCTAssertTrue(gate.beginReclocking(targetRate: StreamFormat.dvdRate, generation: 1))
        gate.parkMatching()
        XCTAssertEqual(gate.snapshot().phase, .matching)
        XCTAssertFalse(gate.isIngestEnabled)
    }

    func testStreamingGate() {
        let gate = ReclockGate()
        XCTAssertTrue(gate.markReadyUnchecked(generation: 0))
        XCTAssertFalse(gate.isIngestEnabled)
        gate.setStreaming(true)
        XCTAssertTrue(gate.isIngestEnabled)
        gate.disableIngest()
        XCTAssertFalse(gate.isIngestEnabled)
    }

    /// The session handler writes `capture.ingestEnabled`, whose didSet reaches
    /// the DSP loop. It must run with the gate unlocked, so a handler that
    /// reads the gate back (or mutates it) cannot deadlock.
    func testIngestChangeFiresOutsideTheLockAndOnlyOnAFlip() {
        let gate = ReclockGate()
        let seen = OSAllocatedUnfairLock(initialState: [Bool]())
        let readBack = OSAllocatedUnfairLock(initialState: [Bool]())
        gate.onIngestChanged = { enabled in
            seen.withLock { $0.append(enabled) }
            readBack.withLock { $0.append(gate.isIngestEnabled) }
            if enabled {
                _ = gate.matchesTarget(StreamFormat.cdRate)
            }
        }
        gate.setStreaming(true)
        XCTAssertEqual(seen.withLock { $0 }, [], "streaming alone is not ingest")
        XCTAssertTrue(gate.markReadyUnchecked(generation: 0))
        XCTAssertEqual(seen.withLock { $0 }, [true])
        XCTAssertEqual(readBack.withLock { $0 }, [true], "handler observes the committed state")
        XCTAssertTrue(gate.markReadyUnchecked(generation: 0))
        XCTAssertEqual(seen.withLock { $0 }, [true], "ready again is not a flip")
        gate.disableIngest()
        XCTAssertEqual(seen.withLock { $0 }, [true, false])
        gate.disableIngest()
        XCTAssertEqual(seen.withLock { $0 }, [true, false])
        XCTAssertTrue(gate.markReadyUnchecked(generation: 0))
        gate.setStreaming(false)
        XCTAssertEqual(seen.withLock { $0 }, [true, false, true, false], "streaming off flips ingest off")
        gate.setStreaming(true)
        XCTAssertEqual(seen.withLock { $0 }, [true, false, true, false, true])
        _ = gate.bumpGeneration()
        XCTAssertEqual(seen.withLock { $0.last }, false)
        XCTAssertTrue(gate.beginReclocking(targetRate: 96_000, generation: 1))
        XCTAssertEqual(seen.withLock { $0.count }, 6, "already off — reclocking does not re-fire")
        XCTAssertTrue(gate.markReady(observedRate: 96_000, generation: 1))
        XCTAssertEqual(seen.withLock { $0.last }, true)
        _ = gate.beginPackedPipeRebuild(tapRate: 96_000)
        XCTAssertEqual(seen.withLock { $0.last }, false)
        XCTAssertTrue(gate.markReadyUnchecked(generation: 2))
        gate.parkMatching()
        XCTAssertEqual(seen.withLock { $0.last }, false)
        XCTAssertEqual(readBack.withLock { $0 }, seen.withLock { $0 }, "every delivery saw the state it announced")
    }

    func testMatchesTarget() {
        let gate = ReclockGate()
        _ = gate.bumpGeneration()
        XCTAssertTrue(gate.beginReclocking(targetRate: 176_400, generation: 1))
        XCTAssertTrue(gate.matchesTarget(176_400))
        XCTAssertFalse(gate.matchesTarget(StreamFormat.cdRate))
        XCTAssertFalse(gate.matchesTarget(.nan))
        XCTAssertFalse(gate.markReady(observedRate: .nan, generation: 1))
        XCTAssertEqual(gate.snapshot().phase, .reclocking)
    }

    func testSubFloorPipeRebuildDoesNotReplaceTheHuntTarget() {
        let gate = ReclockGate()
        _ = gate.bumpGeneration()
        XCTAssertTrue(gate.beginReclocking(targetRate: 96_000, generation: 1))
        _ = gate.beginPackedPipeRebuild(tapRate: 0)
        XCTAssertEqual(gate.snapshot().phase, .reclocking)
        XCTAssertTrue(gate.matchesTarget(96_000))
        XCTAssertFalse(gate.matchesTarget(StreamFormat.cdRate))
        _ = gate.beginPackedPipeRebuild(tapRate: .nan)
        XCTAssertTrue(gate.matchesTarget(96_000))
    }

    func testBumpDuringReclockingStaysOnTheHunt() {
        let gate = ReclockGate()
        gate.setStreaming(true)
        _ = gate.bumpGeneration()
        XCTAssertTrue(gate.beginReclocking(targetRate: StreamFormat.dvdRate, generation: 1))
        let next = gate.bumpGeneration()
        XCTAssertEqual(next, 2)
        XCTAssertEqual(gate.snapshot().phase, .reclocking)
        XCTAssertFalse(gate.isIngestEnabled)
    }
}
