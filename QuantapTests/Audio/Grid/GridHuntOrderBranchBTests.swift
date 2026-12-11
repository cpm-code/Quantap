@testable import Quantap
import Testing

extension GridHuntOrderTests {
    @Test func dirtySettleIOProcsDoNotCreditGoodPreRoll() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let locked = StreamFormat.dvdRate
        let next = 96_000.0
        let pin = Int(quantapTapIOProcFrames)
        quantap_grid_hunt_set_proven_rate(hunt, locked)
        let startNs: UInt64 = 6_000_000_000
        var seq = quantapArmHuntSettled(hunt, candidateHz: locked, startNs: startNs)
        let bad = measuredIOProc([Float](repeating: 0.001, count: pin))
        var sensors = QuantapGridHuntSensors()
        sensors.tapPeak = 1
        sensors.measuredHz = locked
        sensors.musicIO = 1
        sensors.absorb = 1
        sensors.packHz = locked
        sensors.tapHz = locked
        sensors.ioprocBudget = 32
        sensors.ioprocBadCount = bad.count
        sensors.ioprocFrames = Int32(pin)
        sensors.ioprocFirstOff = bad.first
        let procs = max(1, (Int(quantap_grid_depth_window_frames(locked)) + max(0, Int(bad.first)) + pin - 1) / pin)
        sensors.nowNs = startNs
        var stepped = QuantapGridHuntDecision()
        for _ in 1...procs {
            seq += 1
            sensors.cadenceSeq = seq
            stepped = quantap_grid_hunt_on_window(hunt, sensors)
        }
        #expect(stepped.action == Int32(quantapGridHuntActionStep))
        _ = quantap_grid_hunt_take_apply(hunt)
        fx.arm(candidateHz: next, startNs: startNs + 1_000_000_000, candidateBits: 24)
        #expect(quantap_grid_hunt_pre_roll_open(hunt) == 0, "leave-lock does not leave srcBlock set")

        let nextProcs = Int(quantap_hunt_preroll_samples(next)) / pin
        sensors.measuredHz = next
        sensors.packHz = next
        sensors.tapHz = next
        sensors.nowNs = startNs + 2_000_000_000
        // Dirty settle callbacks via on_window (vote still closed): no good credit,
        // no bad/Step spend.
        sensors.ioprocBudget = 32
        sensors.ioprocBadCount = bad.count
        sensors.ioprocFrames = Int32(pin)
        sensors.ioprocFirstOff = 0
        for n in 1...nextProcs {
            sensors.cadenceSeq = 0
            let dirty = quantap_grid_hunt_on_window(hunt, sensors)
            #expect(dirty.action == Int32(quantapGridHuntActionWait))
            #expect(dirty.apply == 0, "dirty settle \(n) must not Step (vote closed)")
            #expect(quantap_grid_hunt_budget_ioproc_used(hunt) == 0)
            #expect(quantap_grid_hunt_cadence_ready(hunt) == 0)
        }
        // credit_clean_ioproc is the clean path only — dirty must not call it.
        // Finish settle with no IOProc frames — goodSamples stayed 0.
        sensors.ioprocBudget = 32
        sensors.ioprocBadCount = 0
        sensors.ioprocFrames = quantapCleanLockFrames(next) + Int32(pin)
        sensors.ioprocFirstOff = -1
        sensors.slidingOff = 0
        sensors.cadenceSeq = 1
        sensors.confirm24 = Int32(AudioFormatAnalyzer.confirmWindows)
        sensors.depthFoldedBits = 24
        let played = quantap_grid_hunt_on_window(hunt, sensors)
        #expect(quantap_grid_hunt_cadence_ready(hunt) == 1)
        #expect(played.action == Int32(quantapGridHuntActionPlay), "srcBlock is clear — bit-perfect does not wait out an SRC pre-roll")
        #expect(played.apply == 1)
    }

    /// Losing cadence clears overlapped settle goodSamples credit.
    @Test func cadenceLossResetsSettleGoodPreRollCredit() {
        guard let fx = GridHuntFixture() else { return }
        let hunt = fx.hunt
        let locked = StreamFormat.dvdRate
        let next = 96_000.0
        let pin = Int(quantapTapIOProcFrames)
        quantap_grid_hunt_set_proven_rate(hunt, locked)
        let startNs: UInt64 = 7_000_000_000
        var seq = quantapArmHuntSettled(hunt, candidateHz: locked, startNs: startNs)
        let bad = measuredIOProc([Float](repeating: 0.001, count: pin))
        var sensors = QuantapGridHuntSensors()
        sensors.tapPeak = 1
        sensors.measuredHz = locked
        sensors.musicIO = 1
        sensors.absorb = 1
        sensors.packHz = locked
        sensors.tapHz = locked
        sensors.ioprocBudget = 32
        sensors.ioprocBadCount = bad.count
        sensors.ioprocFrames = Int32(pin)
        sensors.ioprocFirstOff = bad.first
        let procs = max(1, (Int(quantap_grid_depth_window_frames(locked)) + max(0, Int(bad.first)) + pin - 1) / pin)
        sensors.nowNs = startNs
        var stepped = QuantapGridHuntDecision()
        for _ in 1...procs {
            seq += 1
            sensors.cadenceSeq = seq
            stepped = quantap_grid_hunt_on_window(hunt, sensors)
        }
        #expect(stepped.action == Int32(quantapGridHuntActionStep))
        _ = quantap_grid_hunt_take_apply(hunt)
        fx.arm(candidateHz: next, startNs: startNs + 1_000_000_000, candidateBits: 24)
        #expect(quantap_grid_hunt_pre_roll_open(hunt) == 0, "leave-lock does not leave srcBlock set")

        let nextProcs = Int(quantap_hunt_preroll_samples(next)) / pin
        for _ in 1...nextProcs {
            quantap_grid_hunt_credit_clean_ioproc(hunt, Int32(pin))
        }

        // Cadence miss clears settle + overlapped good credit.
        sensors.measuredHz = next * 1.05
        sensors.packHz = next
        sensors.tapHz = next
        sensors.musicIO = 1
        sensors.absorb = 1
        sensors.cadenceSeq = 1
        sensors.ioprocBudget = 0
        sensors.ioprocFrames = 0
        sensors.nowNs = startNs + 2_000_000_000
        let lost = quantap_grid_hunt_on_window(hunt, sensors)
        #expect(lost.action == Int32(quantapGridHuntActionWait))
        #expect(quantap_grid_hunt_cadence_ready(hunt) == 0)

        sensors.measuredHz = next
        // Clear Step-phase off sensors; a stale badCount would spend the Off pre-roll and Step instead of re-filling goodSamples for Play.
        sensors.ioprocBadCount = 0
        sensors.ioprocFirstOff = -1
        sensors.ioprocBudget = 32
        sensors.ioprocFrames = quantapCleanLockFrames(next) + Int32(pin)
        sensors.slidingOff = 0
        sensors.confirm24 = Int32(AudioFormatAnalyzer.confirmWindows)
        sensors.depthFoldedBits = 24
        // Cadence loss cleared the settle credit. srcBlock is not stuck, so
        // this clean bit-perfect window Plays without refilling an SRC pre-roll.
        sensors.cadenceSeq = 2
        let afterLoss = quantap_grid_hunt_on_window(hunt, sensors)
        #expect(quantap_grid_hunt_cadence_ready(hunt) == 1)
        #expect(afterLoss.action == Int32(quantapGridHuntActionPlay), "cadence loss does not revive srcBlock")
        #expect(afterLoss.apply == 1)
    }

    @Test func customDecodeRejectsInvalidStoredValues() {
        #expect(GridHuntOrder.decodeCustom(nil) == nil)
        #expect(GridHuntOrder.decodeCustom([]) == nil)
        #expect(GridHuntOrder.decodeCustom([0, 1, 2]) == nil)
        #expect(GridHuntOrder.decodeCustom([0, 0, 2, 3, 4, 5]) == nil)
        #expect(GridHuntOrder.decodeCustom([0, 1, 2, 3, 4, 99]) == nil)
        #expect(GridHuntOrder.decodeCustom([-1, 1, 2, 3, 4, 5]) == nil)
    }

    @Test func customDecodeAcceptsValidPermutation() throws {
        let raw = [4, 2, 0, 5, 3, 1]
        let decoded = GridHuntOrder.decodeCustom(raw)
        #expect(decoded?.map { Int($0.rawValue) } == raw)
        #expect(try GridHuntOrder.apply(preset: .custom, custom: #require(decoded)))
        #expect(GridSession.huntRates == [176_400, 88_200, StreamFormat.cdRate, 192_000, 96_000, StreamFormat.dvdRate])
    }

    @Test func invalidCustomFallsBackToProductionOnApply() {
        let bad: [GridHuntRate] = [.hz44100, .hz44100, .hz48000, .hz88200, .hz96000, .hz176400]
        #expect(!(GridHuntOrder.apply(preset: .custom, custom: bad)))
        #expect(GridSession.huntRates == GridHuntOrderPreset.production.fixedRates)
    }

    @Test(.enabled(if: userDefaultsSuiteAvailable, "UserDefaults suite unavailable"))
    func loadFromDefaultsRestoresPresetAndCustom() throws {
        let (defaults, suite) = try Self.freshDefaults()
        defer { defaults.removePersistentDomain(forName: suite) }
        defaults.set(GridHuntOrderPreset.hiResFirst.rawValue, forKey: GridHuntOrder.presetKey)
        defaults.set([0, 2, 4, 1, 3, 5], forKey: GridHuntOrder.customKey)
        let loaded = GridHuntOrder.load(from: defaults)
        #expect(loaded.preset == .hiResFirst)
        #expect(loaded.rates == GridHuntOrderPreset.hiResFirst.fixedRates)
        #expect(GridHuntOrder.applyFromStore(defaults: defaults))
        #expect(GridSession.huntRates == GridHuntOrderPreset.hiResFirst.fixedRates)
    }

    @Test(.enabled(if: userDefaultsSuiteAvailable, "UserDefaults suite unavailable"))
    func loadInvalidPresetFallsBackToProduction() throws {
        let (defaults, suite) = try Self.freshDefaults()
        defer { defaults.removePersistentDomain(forName: suite) }
        defaults.set("not-a-preset", forKey: GridHuntOrder.presetKey)
        let loaded = GridHuntOrder.load(from: defaults)
        #expect(loaded.preset == .production)
        #expect(loaded.rates == GridHuntOrderPreset.production.fixedRates)
    }

    @Test func huntOrderPrefsKeyStringsAreHuntVocabulary() {
        #expect(GridHuntOrder.presetKey == "gridHuntOrderPreset")
        #expect(GridHuntOrder.customKey == "gridHuntOrderCustom")
        // StreamSession key *values* locked equal in SettingsManagerTests.
    }

    /// XCTest threw XCTSkip here. Swift Testing cannot skip from inside a helper, so the two callers
    /// carry the same gate as an .enabled(if:) trait, checked before the body runs.
    nonisolated static var userDefaultsSuiteAvailable: Bool {
        let suite = "GridHuntOrderTests.\(UUID().uuidString)"
        guard let defaults = UserDefaults(suiteName: suite) else { return false }
        defaults.removePersistentDomain(forName: suite)
        return true
    }

    static func freshDefaults() throws -> (UserDefaults, String) {
        let suite = "GridHuntOrderTests.\(UUID().uuidString)"
        let defaults = try #require(UserDefaults(suiteName: suite), "UserDefaults suite unavailable")
        return (defaults, suite)
    }

    @MainActor
    @Test func resetHuntOrderClearsCustomAfterProductionPreset() {
        let custom = Array(GridHuntOrder.productionRates.reversed())
        let session = StreamSession(preview: .idle)
        session.setGridHuntOrderCustomOrder(custom)
        #expect(session.gridHunt.orderPreset == .custom)
        #expect(session.gridHunt.orderCustom == custom)
        #expect(GridSession.huntRates == custom.map(\.hz))

        // Picker path keeps the stored custom permutation so it can be re-selected.
        session.setGridHuntOrderPreset(.production)
        #expect(session.gridHunt.orderPreset == .production)
        #expect(session.gridHunt.orderCustom == custom)
        #expect(GridSession.huntRates == GridHuntOrderPreset.production.fixedRates)

        // A second setGridHuntOrderPreset(.production) would no-op and leave
        // custom dirty; Reset must still restore the ship ladder.
        session.resetGridHuntOrderToProduction()
        #expect(session.gridHunt.orderPreset == .production)
        #expect(session.gridHunt.orderCustom == GridHuntOrder.productionRates)
        #expect(GridSession.huntRates == GridHuntOrderPreset.production.fixedRates)
        #expect(GridSession.huntRates == GridHuntOrder.productionRates.map(\.hz))
    }
}
