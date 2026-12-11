import os
@testable import Quantap
import Testing

/// Serial ingest gate. No HAL.
struct ReclockGateTests {
    @Test func contendedSnapshotCannotMatchALiveGenerationOrReady() {
        #expect(ReclockSnapshot.contended.generation == .max)
        #expect(ReclockSnapshot.contended.phase != .ready)
        let gate = ReclockGate()
        gate.setStreaming(true)
        #expect(gate.markReadyUnchecked(generation: 0))
        #expect(gate.snapshot().generation != ReclockSnapshot.contended.generation)
        #expect(gate.snapshot().phase == .ready)
    }

    @Test func bumpMutesAndAdvancesGeneration() {
        let gate = ReclockGate()
        gate.setStreaming(true)
        #expect(gate.markReadyUnchecked(generation: 0))
        #expect(gate.isIngestEnabled)

        let next = gate.bumpGeneration()
        #expect(next == 1)
        #expect(!(gate.isIngestEnabled))
        #expect(gate.snapshot().phase == .matching)
        #expect(!(gate.markReadyUnchecked(generation: 0)))
        #expect(gate.markReadyUnchecked(generation: 1))
        #expect(gate.isIngestEnabled)
    }

    @Test func beginReclockingRejectsStaleGeneration() {
        let gate = ReclockGate()
        gate.setStreaming(true)
        _ = gate.bumpGeneration()
        #expect(!(gate.beginReclocking(targetRate: 96_000, generation: 0)))
        #expect(gate.beginReclocking(targetRate: 96_000, generation: 1))
        #expect(gate.snapshot().phase == .reclocking)
        #expect(!(gate.isIngestEnabled))
        #expect(!(gate.markReady(observedRate: StreamFormat.cdRate, generation: 1)))
        #expect(gate.markReady(observedRate: 96_000, generation: 1))
        #expect(gate.snapshot().phase == .ready)
        #expect(gate.isIngestEnabled)
    }

    @Test func tapCardHuntLabelDoesNotStartMixHunt() {
        let gate = ReclockGate()
        gate.setStreaming(true)
        #expect(gate.markReadyUnchecked(generation: 0))
        let gen = gate.beginPackedPipeRebuild(tapRate: StreamFormat.cdRate)
        #expect(gen == 1)
        #expect(gate.snapshot().phase == .pipeRebuild)
        #expect(!(gate.isIngestEnabled))
    }

    @Test func tapCardHuntLabelKeepsInFlightMixHunt() {
        let gate = ReclockGate()
        _ = gate.bumpGeneration()
        #expect(gate.beginReclocking(targetRate: 96_000, generation: 1))
        _ = gate.beginPackedPipeRebuild(tapRate: 96_000)
        #expect(gate.snapshot().phase == .reclocking)
    }

    @Test func parkMatchingLeavesTapOffHunt() {
        let gate = ReclockGate()
        gate.setStreaming(true)
        _ = gate.bumpGeneration()
        #expect(gate.beginReclocking(targetRate: StreamFormat.dvdRate, generation: 1))
        gate.parkMatching()
        #expect(gate.snapshot().phase == .matching)
        #expect(!(gate.isIngestEnabled))
    }

    @Test func streamingGate() {
        let gate = ReclockGate()
        #expect(gate.markReadyUnchecked(generation: 0))
        #expect(!(gate.isIngestEnabled))
        gate.setStreaming(true)
        #expect(gate.isIngestEnabled)
        gate.disableIngest()
        #expect(!(gate.isIngestEnabled))
    }

    /// The session handler writes `capture.ingestEnabled`, whose didSet reaches
    /// the DSP loop. It must run with the gate unlocked, so a handler that
    /// reads the gate back (or mutates it) cannot deadlock.
    @Test func ingestChangeFiresOutsideTheLockAndOnlyOnAFlip() {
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
        #expect(seen.withLock { $0 } == [], "streaming alone is not ingest")
        #expect(gate.markReadyUnchecked(generation: 0))
        #expect(seen.withLock { $0 } == [true])
        #expect(readBack.withLock { $0 } == [true], "handler observes the committed state")
        #expect(gate.markReadyUnchecked(generation: 0))
        #expect(seen.withLock { $0 } == [true], "ready again is not a flip")
        gate.disableIngest()
        #expect(seen.withLock { $0 } == [true, false])
        gate.disableIngest()
        #expect(seen.withLock { $0 } == [true, false])
        #expect(gate.markReadyUnchecked(generation: 0))
        gate.setStreaming(false)
        #expect(seen.withLock { $0 } == [true, false, true, false], "streaming off flips ingest off")
        gate.setStreaming(true)
        #expect(seen.withLock { $0 } == [true, false, true, false, true])
        _ = gate.bumpGeneration()
        #expect(seen.withLock { $0.last } == false)
        #expect(gate.beginReclocking(targetRate: 96_000, generation: 1))
        #expect(seen.withLock { $0.count } == 6, "already off — reclocking does not re-fire")
        #expect(gate.markReady(observedRate: 96_000, generation: 1))
        #expect(seen.withLock { $0.last } == true)
        _ = gate.beginPackedPipeRebuild(tapRate: 96_000)
        #expect(seen.withLock { $0.last } == false)
        #expect(gate.markReadyUnchecked(generation: 2))
        gate.parkMatching()
        #expect(seen.withLock { $0.last } == false)
        #expect(readBack.withLock { $0 } == seen.withLock { $0 }, "every delivery saw the state it announced")
    }

    @Test func testMatchesTarget() {
        let gate = ReclockGate()
        _ = gate.bumpGeneration()
        #expect(gate.beginReclocking(targetRate: 176_400, generation: 1))
        #expect(gate.matchesTarget(176_400))
        #expect(!(gate.matchesTarget(StreamFormat.cdRate)))
        #expect(!(gate.matchesTarget(.nan)))
        #expect(!(gate.markReady(observedRate: .nan, generation: 1)))
        #expect(gate.snapshot().phase == .reclocking)
    }

    @Test func subFloorPipeRebuildDoesNotReplaceTheHuntTarget() {
        let gate = ReclockGate()
        _ = gate.bumpGeneration()
        #expect(gate.beginReclocking(targetRate: 96_000, generation: 1))
        _ = gate.beginPackedPipeRebuild(tapRate: 0)
        #expect(gate.snapshot().phase == .reclocking)
        #expect(gate.matchesTarget(96_000))
        #expect(!(gate.matchesTarget(StreamFormat.cdRate)))
        _ = gate.beginPackedPipeRebuild(tapRate: .nan)
        #expect(gate.matchesTarget(96_000))
    }

    @Test func bumpDuringReclockingStaysOnTheHunt() {
        let gate = ReclockGate()
        gate.setStreaming(true)
        _ = gate.bumpGeneration()
        #expect(gate.beginReclocking(targetRate: StreamFormat.dvdRate, generation: 1))
        let next = gate.bumpGeneration()
        #expect(next == 2)
        #expect(gate.snapshot().phase == .reclocking)
        #expect(!(gate.isIngestEnabled))
    }
}
