# Track-change matrix

**Pipeline (audio):** normative stack and two-bucket behaviour — [`lock-owned-playback-pipeline.md`](lock-owned-playback-pipeline.md). This file is the field-case index.

**Scope:** one table for “switch track while playing” (Soft Ready: soft-ride keep-unproven + modified cold leave). Detail: [`grid-hunt-e2e.md`](grid-hunt-e2e.md), [`grid-session-state-machine.md`](grid-session-state-machine.md), [Track rate lookup](#track-rate-lookup), [`field-checklist.md`](field-checklist.md).

**How to read.** Each row is a field case. **Path** is the live product outcome. **Code** and **Tests** are tip owners — not fiction. A cell with no Swift Testing/native belt says **no test yet**.

**Source of truth while playing (rate).** `playerInfo` notify has **no timing guarantee** and, while lock-owned, **never reparks** — identity + optional seed only. **Leave / hunt** while locked comes from TAP/grid: **pack@lock**, live **cadence ±2%**, keep-prove Leave/Drop, and hard leave after play_hold. **Preferred** for soft-ride Leave is Music **file** seed, then stashed park seed, then DB (`TrackRateRace.softRideLeavePreferredHz` / `softKeepStashParkSeedHz`). Detail: [Track rate lookup](#track-rate-lookup), session SM cadence duties.

**Design A (keep-prove C++).** `playReady` = `slidingOn` && `gridMayAbsorb`. `packAtLock` = mix-rate pack match; `packReady` = packAtLock && depth == wantBits (Release bar). `wrongDepthPoison` = folded packBits > 0 && folded < wantBits (sustained lower depth vs higher want — not transient higher-depth hop fold). **Soft-ride ride:** `softRideRideAtLock` = `keepSoftRide` && packAtLock && **live in-band cadence** && !wrongDepthPoison && **preferred matches lock** → no Off or since-arm credit toward keep-unproven / keep-wall (scrub dial serves **Release**, not hop-flap Leave). Seeded **preferred ≠ lock** is not ride (Off → Leave toward preferred). Dead or out-of-band measured Hz is **not** ride. **Hard / !softRide grace:** `graceHoldAtLock` also when packAtLock && !playReady && !wrongDepthPoison. Still **Off→Leave:** !packAtLock, wrongDepthPoison, cadence-out (incl. playReady + live out-of-band). Still **Drop:** catalog wrong-rate. `shapeHoldAtLock` = packReady + in-band + playReady + !thisClean → since-arm Hold. Swift Leave/wipe: `quantap_keep_prove_plan_leave_tick` + `quantap_grid_hunt_keep_take_apply` only.

### Transient splice vs wrong mix clock

**Cadence flutter.** Same-rate splices often show a short measured-Hz dip outside ±2% before recover. `quantap_grid_hunt_disruption_locked_class` treats **cadence-out + !playReady** as splice; **cadence-out + playReady** marks wrong-clock *class* for observability — live Leave still needs scrub/off **dwell**, except soft-ride paths that intentionally Leave on sustained playReady+cadence-out toward preferred.

| Observation | Typical cause | Continue / hunt |
| --- | --- | --- |
| Grid off or cadence blink; **pack@lock**; measured Hz **in band** at lock | Seek, tk splice, shape, Music pause flap | **Continue** on lock — keep/scrub/post-lock prove grace; soft-ride **ride@lock** only if preferred matches lock |
| **pack@lock**; measured Hz **briefly outside ±2%** then back in-band (same rate) | Same-rate tk notify, seek/scrub splice, shape — Music measure catches up | **Splice** — scrub/keep dials + grace (`!playReady`, seek-hold Hold); not instant hunt from one window |
| **!packAtLock** or cadence-out with **playReady** | Wrong nominal / real rate mismatch (SRC lie) | **Off → Leave** or **Drop** → hard_leave / hunt toward preferred or next candidate |
| Grid dirty; cadence in band; **wrong file rate at this mix** (e.g. 192 content @ 44.1 lock) | Mix not yet stepped | In-band at wrong lock must **not** ride forever — **preferred ≠ lock** → Leave |
| Cadence ≠ Mix chrome while **hunting** | Mix Set lag vs measure | **`skipOffVote`** — do not Step from that alone |

## Matrix

| Field case | Path (what should happen) | Code | Tests |
| --- | --- | --- | --- |
| Same-rate track notify while lock-owned (album continuum / KeepLock soft-ride) | Soft-keep: no `switchTrackRepark`, no immediate hard leave; join SRC / gapless pre-fence; rings stay up | `TrackRateRace.notifySeedHz` + C++ `MusicRateSeedBridge` (`ownsLockRate` → soft keep); `TrackRateRace.maySoftCrossTrackKeepLock` | `TrackRateLookupMaySoftCrossTests.testOwnsLockSoftRidesJoinSRCWithoutAlbumOrPidGate` / `testOwnsLockSoftKeepsOnBPDipWithoutAlbumOrPidGate`; `GridProveMaskTrackChangeFunnelTests.testSoftKeepNotifyDoesNotHardLeaveLock` / `testSameRateSoftKeepSkipsCrossTrackFDLCut`; `GridHardLeaveDesignBTests.testSeedMismatchWhileLockedStaysSoftKeep` |
| Same-rate **cross-album** tk→tk soft keep (not full gapless pre-fence) | `maySoftCrossTrackKeepLock` — soft keep without album continuum pre-fence; still no notify repark while lock-owned | `TrackRateRace.maySoftCrossTrackKeepLock` | `TrackRateLookupMaySoftCrossTests.testMaySoftCrossTrackKeepLockGatesPreFenceAndWipe` |
| **Picker / skip** cross-track while locked (`gaplessPreFence=false`, not album continuum) | Hard keep path: may wipe rings (`KeepNotifyEgress`); first **slidingOff** fence can arm hard leave; not the soft album join SRC pre-fence | `KeepNotifyEgress` / `applyKeepNotifyEgress`; `applyGridProveMask(.trackNotifyKeep, gaplessPreFence:)` | `GridProveMaskSoftKeepGaplessTests.testSoftCrossTrackRingsWipeLeavesDACHoldAlone`; `GridProveMaskDepthNeverRebuildsKeepNotifyEgressTests`; `GridProveMaskTrackChangeFunnelTests` |
| **In-track seek** while lock-owned (same file rate) | `scrub_arm` → seek-hold: hard wrong-rate **Drop** only; soft cadence blip **Hold**; grid/cadence may drop — **no hunt** if rate unchanged; `scrub_settle` → locked leave owns playing grace (not parallel scrub Off wall) | `quantap_grid_hunt_scrub_*` (`GridHuntKeepScrubSeek.cpp`); `StreamSessionGridProve` arm/settle | native `GridHuntKeepScrubLogLinesPolicyTests.testScrubSettleClearsWatchLockedLeaveOwnsGraceAt44100`; native seek-hold Drop belt in same file |
| **Post-lock unmute** scrub prove (same rate, after seek to 0) | `GridProveKind.scrub` shields rehunt until release; **#884** fresh `slidingOn` window after seek before release; chrome **proving** while unreleased — not bit-perfect lock | `GridProveMask` + `ScrubFreshWindow`; `settleGridProveScrubAfterSeek` / `tickGridProveScrubFreshRelease` | `GridProveMaskTests`; `GridProveMaskScrubFreshWindowTests` (`testBeltScrubShieldHoldsOnStaleConfirmUntilFreshCleanWindow` / `testBeltScrubUnbrokenRunReleasesAfterOneWindow`); native `KeepLeaveBridgePolicyTests` |
| **Music pause / unpause** while lock-owned | `pauseHold` playing mode; cadence **meterOnly** in playing (no re-prove / leave-lock from Cadence); egress sticky-close then pending reopen — **no notify repark**, no hunt. A locked in-cadence song with a non-silent tap is not a pause (`quantap_grid_hunt_locked_cadence_holds_dac`); a silent tap still closes, and a measurement that has left the lock still leaves | `GridSession.classifyPlayingMode` / C++ `quantap_grid_hunt_is_pause_or_silent` / `quantap_grid_hunt_locked_cadence_holds_dac`; session SM cadence duties | `GridSessionHandingOffDirtyTests.testPauseUnpauseModeTransitions`; `GridSessionLockedPlayingUserTests`; `GridMixHuntHuntIgnoresStalePostLockProveTests`; `BlackHoleMusicE2ETests.testPauseUnpauseWhileLockedDoesNotRehunt`; `testLockedCadenceHoldIsNotAPause` |
| **playerInfo notify** (untimed) while lock-owned | Bind identity; **no** `switchTrackRepark`; disagreeing Music/DB seed **soft-keeps** — rate leave only via TAP/grid keep-prove / Step | `TrackRateRace.notifyAction` / `notifySeedHz` → C++ `MusicRateSeedBridge`; `applyHuntTrackIdentity` | `TrackRateLookupLookupLatencyBeatsTests.testNotifySeedHzIgnoresFileProbeWhileOwnsLock`; `GridHardLeaveDesignBTests.testSeedMismatchWhileLockedStaysSoftKeep`; `GridProveMaskTrackChangeFunnelTests.testSoftKeepNotifyDoesNotHardLeaveLock` |
| **KeepLock park stash** when file rate ≠ lock (notify seed nil or stale) | Refresh `gridHuntParkSeedHz` from **Music file** over notify-only seed so Leave preferred is not a prior album walk | `TrackRateRace.softKeepStashParkSeedHz`; `quantap_track_rate` keep-lock / `applyHuntTrackIdentityKeepLock` | `TrackRateLookupLookupLatencyBeatsTests.testSoftKeepStashParkSeedHzFileBeatsNotifyWhileLockedAt192`; pairs with preferred row below |
| Soft-ride **Release** (lossy / SRC / unit-dyadic at lock) | Release when pack-at-lock + cadence ±2% + `thisClean` + `playReady`; in-band `!thisClean` **Hold** (no Release, no Off) | `quantap_grid_hunt_keep_note` (`GridHuntKeepScrubSeek.cpp`) | `GridProveMaskSoftKeepGaplessTests.testSoftRideSlideResidualAtLockReleasesNotLeave`; native `GridHuntKeepScrubLogLinesPolicyTests` — **#1638** |
| Soft-ride **ride@lock** (gapless album hop — scrub → Release, not hop-flap Leave) | `softRideRideAtLock`: in-band pack@lock && !wrongDepthPoison && **preferred matches lock** → **no Off/since** toward keep-unproven / keep-wall (hogPark, c16=0 / packBits==0, playReady before packReady, Faster/Midlife flicker — replaces piecemeal grace rows **#1701/#1704/#1711/#1717**). **Not** ride: !packAtLock, wrongDepthPoison, **cadence-out**, **seeded preferred ≠ lock** (Off → Leave toward preferred). Catalog **Drop** unchanged | `softRideRideAtLock` / `graceHoldAtLock` in `quantap_grid_hunt_keep_note` | `GridProveMaskSoftKeepHogParkTests` (incl. soft-ride cadence-out Leave); native `GridHuntKeepScrubLogLinesPolicyTests.testSoftRideRideAtLock*`; native `GridHuntKeepScrubLogLinesPolicyTests` soft-ride preferred disagree rows |
| Hard keep **grace@lock** (`!keepSoftRide`, hogPark / Start-hog @ !playReady) | packAtLock && !playReady && !wrongDepthPoison → Hold (no Off toward keep-unproven) | same `graceHoldAtLock` non-soft branch | `GridProveMaskSoftKeepHogParkTests.testSoftKeepStartHogCadenceOutGraceHoldDoesNotLeave`; native packBits=0 / transient higher-depth @ !playReady |
| Soft-ride keep-unproven Hold (same-rate Speak→Breathe / preferred nil or matches lock / !modified) | After C++ Leave: **must not** `armHardLeaveLock` while soft-ride + preferred agrees (or is nil) **and** !modified@arm; Drop still hard-leaves | `quantap_keep_prove_plan_leave_tick` → Hold | `GridProveMaskSoftKeepGaplessTests.testSoftRideKeepUnprovenDoesNotHardLeave`; `GridProveMaskDepthNeverRebuildsTests.testDepthNeverRebuildsLeavesKeepWithinScrubAllowanceEveryRate` — **#1645** |
| Soft-ride keep-unproven Leave toward seeded preferred (mid-play pick higher rate while soft-kept lower) | C++ Leave + preferred ≠ lock → hard_leave park @ preferred; Swift **preferred** = Music **file** seed, then park seed, then DB (file beats stale park after e.g. 192 walk → 96 k attach) | `keep_arm_ride` + plan in `keep_note`; Swift `take_apply` | `GridProveMaskSoftKeepGaplessTests.testSoftRideKeepUnprovenLeavesTowardSeededPreferred`; `TrackRateLookupLookupLatencyBeatsTests.testSoftRideLeavePreferredHzFileBeatsStaleParkSeed` — **#1652** |
| Soft-ride keep-unproven + modified cold leave (Tears / poison lock) | C++ Leave + preferred nil/match + **`modified24` latched at keep arm** → cold hard_leave (mid-hop LSB modified does not count) | `keepModifiedAtArm` + plan | `GridProveMaskSoftKeepGaplessTests.testSoftRideKeepUnprovenModifiedLeavesCold`; `GridProveMaskSoftKeepHogParkTests.testSoftRideHopModifiedAfterArmDoesNotColdLeave` — **#1654** |
| Rate hop while locked (e.g. 44.1→192) / wrong-rate Drop | Arm → hold → commit hard leave: mute → fanout.stop → wipe → gate; then park/hunt | `armHardLeaveLock` / `commitHardLeaveLock` / `hardLeaveLockForTrackChange`; C++ `HardLeaveBridge` | `GridProveMaskSoftKeepGaplessTests.testRateHop44100To192000MuteStopWipeEmptiesPack`; `GridProveMaskTrackChangeFunnelTests`; `GridHardLeaveDesignBTests`; native `HardLeaveBridgePolicyTests` |
| Late keep while `gridHardLeaveCommitted` | **No soft restore** until committed clears | `quantap_track_rate` keep-lock / `applyHuntTrackIdentityKeepLock` | `GridHardLeaveDesignBTests.testLateKeepAfterCommitCannotSoftRestore` |
| Direct pick / identity keep **during** post-hard-leave hunt (`committed` still set) — stub bleed class | **Must** `clearGaplessKeepPack()` + `wipePlayPath()` | same committed branch | `GridHardLeaveDesignBTests.testAdoptAfterHardLeaveCutsStubNoSoftRestore` — **#1637** |
| WalkClear relock after rate-changing hard leave (e.g. 44.1 leave → lock @48k) | `walk_relock` **WalkClear** clears `committed` | `HardLeaveBridge.cpp` | `GridHardLeaveDesignBTests.testWalkClearRelockClearsCommittedForSoftRide`; native `HardLeaveBridgePolicyTests` — **#1646** |
| WalkSameRate relock (landed Hz == walkFromHz) | SameRate also clears `committed` | same orchestrate | `GridHardLeaveDesignBTests.testWalkSameRateLogAfterCommitAndRelock` |
| Hard keep / cross-track wipe (not soft-ride) | Mute/wipe shared with hard leave; soft keep does **not** share the ring cut | `muteThenWipeOwnedLockForHardLeave` | `GridProveMaskTrackChangeFunnelTests`; `GridProveMaskSoftKeepGaplessTests.testSoftCrossTrackRingsWipeLeavesDACHoldAlone` |
| Same-rate depth hold while streaming (Source **Handoff** / pipe depth) | Live packed depth held both ways while same rate + streaming | `PackedPipe.heldSameRateContainer` | `PackedPipeTests.testHeldSameRateContainerHoldsBothDirectionsWhileStreaming` |
| Cadence ≠ Mix while hunt armed (Off vote path) | Mismatch feeds grid but **does not** vote Off (`skipOffVote`) | `TapPathSliding.cpp` + `quantap_tap_sliding_feed_skip_off_vote` | `GridProveMaskScrubFreshWindowTests.testCadenceMixMismatchSkipsOffVoteWhileHuntArmed`; native `KeepLeaveBridgePolicyTests` |
| cut → stub → new (pick while rings still hold prior PCM after hard leave) | Must wipe on committed keep (#1637) | committed keep wipe path | #1637 / soft-keep funnel; Speak→Breathe blip = #1645 |
| **Classifier belt** | C++ PROVE perimeter — splice vs wrong clock | `GridHuntAllowanceBridge` (`disruption_locked_class`, soft-ride ride, release prove). No app Swift classifier. | native `GridHuntAllowanceBridgePolicyTests`; `GridHuntDisruptionPolicyTests` (C ABI) |

## Peel pins this matrix must keep current

| PR | One line |
| --- | --- |
| **#1637** | Post-hard-leave identity keep: clear keep pack + wipe; still no soft restore |
| **#1638** | Soft-ride Release needs `thisClean` |
| **#1645** | Swift: keep-unproven Leave must not hard_leave when !modified@arm + preferred nil/match |
| **#1646** | WalkClear relock clears `gridHardLeaveCommitted` |
| **#1652** | Swift: keep-unproven leaves toward seeded preferred when preferred ≠ lock |
| **#1654** | Swift: keep-unproven + `modified24`@arm → cold hard_leave (needs C++ Leave first) |
| **#1701** | C++ grace@lock: Release needs `playReady`; !playReady grace (hard keep) |
| **post-#1701 / Black Steel #6** | C++ !playReady grace: Start-hog cadence-out must not Off-credit |
| **#1704** | C++ !playReady grace: packBits==0 depth rebuild |
| **Shack depth fold** | C++ !playReady grace: transient higher-depth fold; sustained lower still poisons |
| **#1711** | C++ since-arm Hold under grace@lock / shape residual (superseded for soft-ride by ride@lock) |
| **#1717** | C++ playReady + !packReady hop confirm (superseded by ride@lock) |
| **ride@lock consolidate** | C++ `softRideRideAtLock`: one gapless scrub→Release ride; Leave on !pack@lock / poison / cadence-out / **preferred ≠ lock** |
| **File-first preferred** | File-first keep preferred + park stash on notify; C++ `preferredDisagrees` disables ride@lock |
| **#1706** | Music card cover: nil-ready Notes cache + same-key nil cover still run iTunes-only `MusicInsightClient.cover` |

## Code review queue (after matrix)

Use this list for the next implementation pass — **no change implied** until a row lacks a belt or field disagrees.

1. ~~**#884 scrub fresh window**~~ — `ScrubFreshWindow` + belts in `GridProveMaskScrubFreshWindowTests` / native `KeepLeaveBridgePolicyTests`.
2. ~~**Cadence ≠ Mix while hunting** (matrix row)~~ — `quantap_tap_sliding_feed_skip_off_vote` belt (Hold→gridOff Step ladder still field-only).
3. **Observability** (deferred) — mix-clock logs; chrome buckets later.
4. **Notify lag** — file-first preferred closes stale-park class; if Leave still slow with correct file, tune scrub dial only with field capture — not notify repark while locked.

## Out of scope here

- Hunt Step / park / Mix Set order (see e2e + session SM).
- Mac gate / Architecture stamps (docs-only Soft Ready peel).
- Chrome slogans; Cadence≠Mix Off skip is described only as the `skipOffVote` fact above.

---

## Track rate lookup

Live: SQLite store in C++ `TrackRateStoreBridge` (Swift `TrackRateStore` is a thin wrapper); race / seed policy in C++ `MusicRateSeedBridge`.

### Normative owners

| Concern | Doc / code |
|---------|------------|
| Hunt lock + Step/Play | [`grid-hunt-e2e.md`](grid-hunt-e2e.md) |
| Session phases (idle / hunting / held / handingOff / playing) | [`grid-session-state-machine.md`](grid-session-state-machine.md) |
| DSP on/off egress R | [`dsp-pipe-state-machine.md`](dsp-pipe-state-machine.md) |
| Race + seed policy | C++ `MusicRateSeedBridge` decide tables; Swift thin `TrackRateRace` (`Quantap/Audio/Grid/TrackRateRace.swift`); AppleScript stays Swift |
| Persist proven lock | `TrackRateStoreBridge` via `TrackRateStore` (`remember` only at bit-perfect slidingOn / proven grid lock) |

### Production seed

Live identity comes from Music **`playerInfo`** (trusted key → SQLite row) for **park**. Cold park does not take a script-only Music rate as content. Music card `playerInfo` is chrome / identity only while locked — TAP/grid owns place and rate leave proof (#998 Design B).

Locked **notify** seed (`TrackRateRace.notifySeedHz` → C++ `MusicRateSeedBridge` / `quantap_music_notify_seed_hz`; hard-leave / keep-lock still `quantap_track_rate_*`): while `ownsLockRate` (handingOff / playing), Music/DB seed **always soft-keeps** — no `switchTrackRepark` / immediate hard leave from notify, even when a probed content rate disagrees with the lock. Same-rate and nil probe keep (album continuum soft-ride). Script-only 44.1 is not a content rate. Hard leave while locked comes only from **TAP/grid leave proof** (keep-prove leave/drop, C++ Step): arm → one `KeepProveDelay` / play_hold → commit mute → fanout.stop → wipe → gate (mute on commit, not on arm). Epoch-gated abort; after commit, late keep cannot soft-restore. Unlock / hunting still reparks on DB other rate or disagreeing seed at the hunt edge. **Field-case table:** the matrix above (seek, pause, notify vs pack, gapless vs picker).

### Rules (summary)

1. Seed park from SQLite when `playerInfo` identity is **trusted**; else last proven lock; else cold 44.1.
2. Never write a wrong rate to Local DAC — hard leave mute/wipe lands on **commit** after TAP/grid leave proof (not on Music notify while locked).
3. Gapless keep while lock-owned: soft keep for any Music/DB seed (Design B). Soft keep-prove releases once the clean-to-lock IOProc dial is met (no readout mute). Keep-prove in play_hold may abort an armed hard leave.
4. Sustained grid **modified** / TAP/grid leave proof re-hunts while locked. Leave-lock and every hunt step clear `srcBlock` so dirty windows can Step (`why=gridOff`) until the file rate Plays (srcBlock clear from #972; notify repark-while-locked superseded by #998). At the hunt edge (not lock-owned), DB other rate or disagreeing seed still reparks.
5. Proven grid at lock may adopt over a disagreeing DB seed; `why=vol` is meter-only (not a hunt/lock mode).
6. `TrackRateStore.remember` only at bit-perfect slidingOn; a proven lock may adopt/overwrite a disagreeing DB seed.
7. Recreate the SQLite file only on `SQLITE_CORRUPT` / `SQLITE_NOTADB` (extended codes masked to primary); `busyTimeoutMs` = 2s — BUSY / LOCKED / IOERR / FULL keep remembered rates (#789; `testOnlyADamagedFileIsRecreated`).

Prefer the grid / PipeMode winners when they conflict with older lore in root docs.
