@testable import Quantap
import XCTest

@MainActor
extension GridProveMaskTests {
    func testDepthNeverRebuildsLeavesKeepWithinScrubAllowanceEveryRate() {
        IOProcAllowance.reset()
        defer { IOProcAllowance.reset() }
        let pin = Int32(quantapTapIOProcFrames)
        let previous = quantap_rt_log_get_amount()
        defer { quantap_rt_log_set_amount(previous) }
        quantap_rt_log_set_amount(Int32(quantapLogAmountGeneral))
        quantap_rt_log_reset_for_tests()
        var sawUnproven = false
        var sawWrong = false

        func huntNotes() -> String {
            var lines: [String] = []
            var record = quantap_rt_log_record_zero()
            while quantap_rt_log_pop(&record) != 0 {
                let text = withUnsafePointer(to: &record.text) { ptr in
                    String(cString: UnsafeRawPointer(ptr).assumingMemoryBound(to: CChar.self))
                }
                if text.contains("grid-hunt") { lines.append(text) }
            }
            return lines.joined(separator: "\n")
        }

        func keepNote(
            _ hunt: OpaquePointer,
            packBits: Int32,
            hz: Double,
            measured: Double,
            lost: Int32,
            hard: Int32,
            clean: Int32,
            slidingOn: Int32 = 1,
            gridMayAbsorb: Int32 = 1
        ) -> Int32 {
            quantap_grid_hunt_keep_note(hunt, pin, packBits, hz, measured, lost, hard, clean, slidingOn, gridMayAbsorb)
        }

        for rate in GridHuntRate.allCases {
            let hz = rate.hz
            let scrub = Int(quantap_grid_ioproc_count(hz, Int32(quantapIOProcDialScrub)))
            let cleanNeed = Int(quantap_grid_ioproc_count(hz, Int32(quantapIOProcDialClean)))
            XCTAssertGreaterThanOrEqual(scrub, cleanNeed, "\(hz) scrub allowance covers clean-to-lock")
            XCTAssertGreaterThan(cleanNeed, 0)

            guard let fx = GridHuntFixture() else { return }
            let hunt = fx.hunt
            quantap_grid_hunt_keep_arm(hunt, hz, 24)
            for n in 1..<scrub {
                XCTAssertEqual(
                    keepNote(hunt, packBits: 16, hz: hz, measured: hz, lost: 0, hard: 0, clean: 1),
                    Int32(quantapKeepProveHold),
                    "\(hz) depth-stuck callback \(n) stays inside the allowance"
                )
            }
            XCTAssertEqual(
                keepNote(hunt, packBits: 16, hz: hz, measured: hz, lost: 0, hard: 0, clean: 1),
                Int32(quantapKeepProveLeave),
                "\(hz) depth never rebuilt — leave on the scrub dial"
            )

            quantap_grid_hunt_keep_arm(hunt, hz, 24)
            for n in 1..<cleanNeed {
                XCTAssertEqual(
                    keepNote(hunt, packBits: 24, hz: hz, measured: hz, lost: 0, hard: 0, clean: 1),
                    Int32(quantapKeepProveHold),
                    "\(hz) clean callback \(n)"
                )
            }
            XCTAssertEqual(
                keepNote(hunt, packBits: 24, hz: hz, measured: hz, lost: 0, hard: 0, clean: 1),
                Int32(quantapKeepProveRelease),
                "\(hz) clean dial releases"
            )
            XCTAssertEqual(
                keepNote(hunt, packBits: 24, hz: hz, measured: hz, lost: 0, hard: 0, clean: 0),
                Int32(quantapKeepProveRelease),
                "\(hz) slide residual at lock rides after Release"
            )
            let outside = hz * 1.05
            var afterRelease = Int32(quantapKeepProveHold)
            var dirtyAfterRelease = 0
            repeat {
                afterRelease = keepNote(
                    hunt, packBits: 24, hz: hz, measured: outside, lost: 0, hard: 0, clean: 0
                )
                dirtyAfterRelease += 1
                XCTAssertNotEqual(
                    afterRelease, Int32(quantapKeepProveRelease),
                    "\(hz) cadence-out \(dirtyAfterRelease) must not stay released"
                )
                XCTAssertLessThanOrEqual(dirtyAfterRelease, scrub, "\(hz) Leave must arrive within the scrub allowance")
            } while afterRelease == Int32(quantapKeepProveHold)
            XCTAssertEqual(afterRelease, Int32(quantapKeepProveLeave), "\(hz) Leave after cadence-out + scrub allowance")
            XCTAssertEqual(dirtyAfterRelease, scrub, "\(hz) consecutive cadence-out hits scrub exactly on Leave")

            quantap_grid_hunt_keep_arm(hunt, hz, 24)
            let partial = max(1, cleanNeed - 1)
            for n in 1...partial {
                XCTAssertEqual(
                    keepNote(hunt, packBits: 24, hz: hz, measured: hz, lost: 0, hard: 0, clean: 1),
                    Int32(quantapKeepProveHold),
                    "\(hz) partial clean \(n)"
                )
            }
            var afterPartial = Int32(quantapKeepProveHold)
            var dirtyAfterPartial = 0
            repeat {
                afterPartial = keepNote(
                    hunt, packBits: 24, hz: hz, measured: outside, lost: 0, hard: 0, clean: 0
                )
                dirtyAfterPartial += 1
                XCTAssertNotEqual(
                    afterPartial, Int32(quantapKeepProveRelease),
                    "\(hz) post-partial cadence-out \(dirtyAfterPartial) must not Release"
                )
                XCTAssertLessThanOrEqual(dirtyAfterPartial, scrub, "\(hz) Leave after partial clean within scrub")
            } while afterPartial == Int32(quantapKeepProveHold)
            XCTAssertEqual(afterPartial, Int32(quantapKeepProveLeave), "\(hz) Leave after partial clean via since-arm wall")
            XCTAssertEqual(
                dirtyAfterPartial, scrub - partial,
                "\(hz) wall Leave at since==scrub (dirty \(dirtyAfterPartial) = scrub-partial)"
            )

            quantap_grid_hunt_keep_arm(hunt, hz, 24)
            let almost = max(1, scrub - 1)
            for n in 1...almost {
                XCTAssertEqual(
                    keepNote(hunt, packBits: 24, hz: hz, measured: outside, lost: 0, hard: 0, clean: 0),
                    Int32(quantapKeepProveHold),
                    "\(hz) cadence-out \(n)/\(almost) before mid at-lock"
                )
            }
            XCTAssertEqual(
                keepNote(hunt, packBits: 24, hz: hz, measured: hz, lost: 0, hard: 0, clean: 1),
                Int32(quantapKeepProveLeave),
                "\(hz) mid at-lock at since==scrub Leaves via keep-wall"
            )

            quantap_grid_hunt_keep_arm(hunt, hz, 24)
            var flicker = Int32(quantapKeepProveHold)
            var ticks = 0
            while flicker == Int32(quantapKeepProveHold), ticks < scrub * 2 {
                // Keep odd ticks cadence-out so only the since-arm wall can Leave.
                flicker = keepNote(
                    hunt, packBits: 24, hz: hz, measured: outside, lost: 0, hard: 0, clean: 0
                )
                ticks += 1
            }
            XCTAssertEqual(flicker, Int32(quantapKeepProveLeave), "\(hz) since-arm scrub wall Leaves under cadence-out run")
            XCTAssertEqual(ticks, scrub, "\(hz) wall fires at since-arm == scrub (\(ticks))")

            quantap_grid_hunt_keep_arm(hunt, hz, 24)
            XCTAssertEqual(
                keepNote(hunt, packBits: 24, hz: hz, measured: hz, lost: 0, hard: 1, clean: 1),
                Int32(quantapKeepProveDrop),
                "\(hz) hard residual drops immediately"
            )
            quantap_grid_hunt_keep_arm(hunt, hz, 24)
            let other = hz == StreamFormat.cdRate ? 96_000.0 : StreamFormat.cdRate
            XCTAssertEqual(
                keepNote(hunt, packBits: 24, hz: hz, measured: other, lost: 0, hard: 0, clean: 1),
                Int32(quantapKeepProveDrop),
                "\(hz) catalog rate-change drops immediately"
            )
            quantap_grid_hunt_keep_arm(hunt, hz, 24)
            XCTAssertEqual(
                keepNote(hunt, packBits: 16, hz: hz, measured: 0, lost: 1, hard: 0, clean: 0),
                Int32(quantapKeepProveHold),
                "\(hz) a lost cadence is a gap, not a wrong rate"
            )
            if rate == .hz44100 {
                let logged = huntNotes()
                sawUnproven = logged.contains("grid-hunt leave") && logged.contains("why=keep-unproven")
                sawWrong = logged.contains("why=wrong-rate")
            }
        }
        XCTAssertTrue(sawUnproven, "44.1 leave names keep-unproven")
        XCTAssertTrue(sawWrong, "44.1 drop names why=wrong-rate")

        let locked = 192_000.0
        let edge = locked * quantap_grid_hunt_cadence_tight_tol()
        XCTAssertFalse(KeepProveRate.cadenceOutsideBand(measuredHz: locked + edge, lockedHz: locked, lost: false))
        XCTAssertTrue(KeepProveRate.cadenceOutsideBand(measuredHz: locked + edge + 1, lockedHz: locked, lost: false))
        XCTAssertFalse(
            KeepProveRate.cadenceOutsideBand(measuredHz: StreamFormat.cdRate, lockedHz: locked, lost: true),
            "a lost cadence is a gap"
        )
        XCTAssertTrue(KeepProveRate.wrongRate(measuredHz: locked, lockedHz: locked, lost: false, hardResidual: true))
        XCTAssertFalse(KeepProveRate.wrongRate(measuredHz: locked, lockedHz: locked, lost: false, hardResidual: false))
        XCTAssertFalse(
            KeepProveRate.wrongRate(
                measuredHz: locked * 0.72, lockedHz: locked, lost: false, hardResidual: false
            ),
            "soft Cadence blip is not wrongRate"
        )
        XCTAssertTrue(
            KeepProveRate.wrongRate(
                measuredHz: StreamFormat.cdRate, lockedHz: locked, lost: false, hardResidual: false
            ),
            "catalog rate-change punches wrongRate"
        )
        XCTAssertEqual(
            KeepProveRate.wrongRate(
                measuredHz: locked * 0.72, lockedHz: locked, lost: false, hardResidual: false
            ),
            quantap_grid_hunt_locked_rate_punch(locked * 0.72, locked, 0) != 0,
            "Swift wrongRate mirrors C++ locked_rate_punch"
        )

        for rate in GridHuntRate.allCases {
            let hz = rate.hz
            let scrub = Int(quantap_grid_ioproc_count(hz, Int32(quantapIOProcDialScrub)))
            let session = StreamSession(preview: .idle)
            session.mixClockFollowsMusic = false
            defer {
                session.gridHunt.gridHuntTask?.cancel()
                session.gridHunt.gridHuntTask = nil
                session.captureModel.tapIOStartArmed = false
                session.http.stop()
                session.isStreaming = false
            }
            guard let fx = GridHuntFixture() else { return }
            let hunt = fx.hunt
            session.captureModel.tapIOStartArmed = true
            session.gridHuntState = .playing
            session.gridLockedHz = hz
            session.inputFormat = StreamFormat(sampleRate: hz, bitDepth: 24, channels: 2)
            session.gridProveGaplessPreFence = true
            session.gridProveKind = Int32(quantapGridProveKindKeep)
            quantap_grid_hunt_keep_arm_ride(hunt, hz, 24, 1, 0, 0)
            XCTAssertEqual(session.gridProveState, Int32(quantapGridProveStateIdle), "\(hz) keep armed looks like playing")
            XCTAssertEqual(session.gridProveKind, Int32(quantapGridProveKindKeep), "\(hz) keep kind marks grace")
            for n in 1..<scrub {
                XCTAssertEqual(
                    quantap_grid_hunt_keep_note(hunt, pin, 16, hz, hz, 0, 0, 1, 1, 1),
                    Int32(quantapKeepProveHold),
                    "\(hz) session callback \(n)"
                )
                XCTAssertEqual(session.gridProveState, Int32(quantapGridProveStateIdle), "\(hz) still playing inside the allowance")
                XCTAssertEqual(session.gridProveKind, Int32(quantapGridProveKindKeep))
                XCTAssertEqual(session.gridHuntState, .playing)
            }
            XCTAssertEqual(
                quantap_grid_hunt_keep_note(hunt, pin, 16, hz, hz, 0, 0, 1, 1, 1),
                Int32(quantapKeepProveLeave),
                "\(hz) session leaves when depth never rebuilds"
            )
            XCTAssertEqual(session.gridProveState, Int32(quantapGridProveStateIdle), "\(hz) soft-ride still playing")
            XCTAssertEqual(session.gridProveKind, Int32(quantapGridProveKindKeep), "\(hz) soft-ride keeps grace")
            XCTAssertEqual(session.gridHuntState, .playing, "\(hz) no hard_leave rehunt")
            XCTAssertEqual(session.gridHardLeaveArmedEpoch, 0, "\(hz) no hard_leave arm")
            XCTAssertEqual(session.gridLockedHz, hz, accuracy: 0.5)
        }
    }
}

@MainActor
extension GridProveMaskTests {
    func testScrubSeekHoldThenSettleClearsWatchEveryRate() {
        IOProcAllowance.reset()
        defer { IOProcAllowance.reset() }

        func scrubNote(
            _ hunt: OpaquePointer,
            packBits: Int32,
            hz: Double,
            measured: Double,
            lost: Int32,
            hard: Int32,
            clean: Int32
        ) -> Int32 {
            quantap_grid_hunt_scrub_note(hunt, measured, hard)
        }

        for rate in GridHuntRate.allCases {
            let hz = rate.hz
            let scrub = Int(quantap_grid_ioproc_count(hz, Int32(quantapIOProcDialScrub)))
            let cleanNeed = Int(quantap_grid_ioproc_count(hz, Int32(quantapIOProcDialClean)))
            guard let fx = GridHuntFixture() else { return }
            let hunt = fx.hunt

            quantap_grid_hunt_scrub_arm(hunt, hz, 24)
            for n in 1...(scrub + cleanNeed) {
                XCTAssertEqual(
                    scrubNote(hunt, packBits: 24, hz: hz, measured: hz, lost: 0, hard: 0, clean: 1),
                    Int32(quantapKeepProveHold),
                    "\(hz) seek-pending clean \(n) stays Hold"
                )
            }
            XCTAssertEqual(
                scrubNote(hunt, packBits: 24, hz: hz, measured: hz * 0.72, lost: 0, hard: 0, clean: 1),
                Int32(quantapKeepProveHold),
                "\(hz) soft Cadence blip during seek Holds"
            )
            XCTAssertEqual(
                scrubNote(hunt, packBits: 24, hz: hz, measured: hz, lost: 0, hard: 1, clean: 1),
                Int32(quantapKeepProveDrop),
                "\(hz) hard residual during seek Drops"
            )
            quantap_grid_hunt_scrub_arm(hunt, hz, 24)
            let other = hz == StreamFormat.cdRate ? 96_000.0 : StreamFormat.cdRate
            XCTAssertEqual(
                scrubNote(hunt, packBits: 24, hz: hz, measured: other, lost: 0, hard: 0, clean: 1),
                Int32(quantapKeepProveDrop),
                "\(hz) catalog rate-change during seek Drops"
            )
            XCTAssertEqual(
                quantap_grid_hunt_scrub_peek(hunt), Int32(quantapKeepProveDrop),
                "\(hz) peek sees Drop while seek still pending"
            )

            quantap_grid_hunt_scrub_arm(hunt, hz, 24)
            quantap_grid_hunt_scrub_settle(hunt)
            XCTAssertEqual(quantap_grid_hunt_scrub_peek(hunt), Int32(quantapKeepProveHold), "\(hz) settle cleared scrubWatch")
            for n in 1...(scrub + cleanNeed) {
                XCTAssertEqual(
                    scrubNote(hunt, packBits: 24, hz: hz, measured: hz, lost: 0, hard: 0, clean: 0),
                    Int32(quantapKeepProveHold),
                    "\(hz) post-settle scrub_note \(n) is inert"
                )
            }
        }
    }
}
