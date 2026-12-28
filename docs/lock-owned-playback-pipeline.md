# Lock-owned playback pipeline

Normative **audio path** while `ownsLockRate` (`.playing` / `.handingOff`): TAP → pack → rings → egress → DAC. Field cases: [`track-change-matrix.md`](track-change-matrix.md). Chrome out of scope.

## Goals

1. **Do not play wrong** — wrong rate/depth must not reach the listener. After Leave/Drop: **arm → play_hold → commit** mute / fanout.stop / wipe / gate. `quantap_play_hold_samples` is the leave/PROVE hold so the listener stays behind the commit cut.
2. **Hunt when proof fails** — same-rate splice gets **one PROVE window** inside that lead; true wrong clock bypasses the window.

## PROVE (single locked splice model)

While lock-owned, a same-rate splice (notify, gapless hop, seek, post-lock unmute) enters **PROVE** — not a second hunt FSM. Notify **never** reparks mix Nominal.

```
PLAY @ lock
  → splice → PROVE (meter off=0…N, optional early-exit clean streak)
       recovery (scrub-clean / in-band clean) → reset meter → PLAY @ lock
       off or since-arm reaches N           → LEAVE → hard leave → hunt/park
       hard wrong-rate (!pack@lock, catalog, Drop) → immediate LEAVE/DROP (no N)
```

| Symbol | Meaning | Settings dial |
| --- | --- | --- |
| **N** | Scrub allowance — bad meter fills to Leave | **scrub** IOProc dial (`quantap_grid_hunt_prove_allowance`) |
| **Early exit** | Enough consecutive good IOProcs to Release while in-band | **clean** dial in same struct (≤ N; `testCleanLockCannotExceedScrub`) |
| **Hold masks** | Cadence/flutter/hop: do not credit off or since | C++ `quantap_grid_hunt_allowance_compute_holds` |

**Play lead:** `quantap_play_hold_samples` ≥ N×2048 + one source block so the listener stays behind PROVE + commit cut (`PolicyTablesHuntPreroll.cpp`). That block is the hunt fade-out (`quantap_mix_hunt_fade_out_frames`).

**DAC unread lead:** separate from that play_hold window. The live DSP path holds one output block unread (`quantap_dac_play_block_lead_frames`: the source block × L, default 4096 × L). A zero lead is one source block. A −1 lead uses the play-path hold (`playDelayLeadFrames`: `quantap_play_hold_samples` or four AUHAL periods, whichever is longer).

**DAC busy (`halBusy`):** post-lock and chrome read `quantap_dac_render_busy`. It is 1 only while the DAC callback is still in preroll, or a fade still has frames left. No published status, a hunt gate, or a stopped unit is idle. It is not the Start or Stop job.

**TAP-gap fade:** a short callback fades on the third in a row (`kUnderrunStreak` = 3). The underrun badge waits for eight (`kUnderrunBadgeStreak` = 8). Fade-out and fade-in are one source block. Unmute after a hold is two (`quantap_mix_hunt_fade_in_after_hold_frames`). A fade that is still a duration uses the DAC transport rate (`quantap_dac_deadline_transport_rate`).

**Locked cadence:** a locked song that is still in cadence, with a non-silent tap, is not a pause (`quantap_grid_hunt_locked_cadence_holds_dac`). A dark tick while cadence is still at the lock does not close the pause gate. A silent tap does. A measurement that has left the lock is not a hold.

**Code owner:** C++ **`quantap_grid_hunt_prove_keep_tick`** / **`prove_scrub_tick`** / **`prove_locked_off_*`** (`GridHuntProveTick`) + **`GridHuntAllowanceBridge`** (N, holds, verdict, disruption class, soft-ride ride). `keep_note` / `scrub_note` / `grid_ioproc_locked_off` are thin transport.

### Logs (plain English)

| Log | Meaning |
| --- | --- |
| `grid-hunt scrub … off=i/N` | PROVE meter counting (keep or locked-off) |
| `grid-hunt scrub-clean` | Recovery inside window — stay on lock |
| keep **Release** (no leave line) | Early exit from PROVE — good |
| `leave … why=allowance off=N/N` | Locked-off PROVE failed |
| `leave … why=keep-unproven` / `keep-wall off=…/N` | Keep PROVE failed (same N) |
| `why=wrong-rate` / Drop | Skipped PROVE — hunt now |
| `hard_leave_*` | Cutting listener path after Leave decision (not re-proving) |

Cadence may sit outside ±2% briefly; **recovery before N** is success (`!playReady` grace, soft-ride ride, or clean streak clears off).

## Swift ↔ C++ boundary

**C++ owns flow** — hunt vote (`on_window` on pack/cadence), PROVE ticks, allowance verdicts, apply slot contents, hard-leave tables. IOProc and the C++ pack path drive metering; Swift does not step the hunt or PROVE FSM.

**Swift → C++ (only three kinds):**

| Kind | Role | Production owners |
| --- | --- | --- |
| **Settings** | User prefs and IOProc dials → PolicyTables / bridges | Settings UI, `IOProcAllowance`, mix picker where allowed |
| **Start / stop** | TAP / ingest / session lifecycle | Tap HAL bridges, `CaptureTCC` lifecycle — not mix Nominal for PROVE |
| **Apply** | C++ drain + exec plan + **job plan**; Swift hosts run opcode plans from `GridHuntApplyOrchestrator` / `GridHuntApplyOutcomeExecutionBridge` | `quantap_grid_hunt_apply_wake_plan`, `quantap_grid_hunt_apply_*` |

**Swift reads only (UI / chrome / apply planning — not flow):**

| Owner | Symbols |
| --- | --- |
| `GridHuntSnapshot` | `is_armed`, `last_decision`, `tried_mask` |
| `GridMixHunt` + pack bridges | Policy reads (`may_park`, cadence tables, `huntMayAbsorb`, `rateMaskInsert`) |
| `GridProveMask` | C++ table forwarders for chrome; Swift session fields mirror mask **outcomes** after events |
| PROVE meter read | `quantap_grid_hunt_prove_keep_tick` / `quantap_grid_hunt_prove_scrub_tick` (`GridHuntProveTick.cpp`) |

**Do not call from Swift (production):** raw hunt/PROVE mutators (`arm`, `disarm`, `keep_clear`, `scrub_settle`, …). Use **`quantap_grid_hunt_apply_*`** and **`quantap_grid_hunt_prove_apply_*`** only from apply paths.

**Execution end state:** C++ owns decide, order, and control-queue execution (including HAL transport and Source→Sink playback); Swift is UI, settings, Automation, and the dispatch stub — see [`architecture.md`](../architecture.md#design-a-status).

## What never moves rate while locked

- **`playerInfo` notify** — identity + seed only.
- Rate change → TAP leave proof → hard leave → hunt/Step, or same-Hz depth `NativeCommit`.

## Pipeline stack

| Layer | Role |
| --- | --- |
| Pack / grid / cadence | `pack@lock`, sliding grid, ±2% cadence |
| **PROVE** | `prove_keep_tick` / `prove_scrub_tick` / `prove_locked_off_scrub_credit` + AllowanceBridge |
| Swift (UI) | Settings; **GridHuntApplySlot** + apply helpers; chrome via **GridHuntSnapshot** / `GridProveMask` tables |
| Hard leave | C++ **`prove_decide_apply`** + **`HardLeaveBridge`** tick/commit; Swift mute/stop/wipe/gate on **commit** only |
| Rings / DAC | DAC unread lead (one output block on the live DSP path), egress gate, render |

**Drop / hunt-only (not PROVE):** hunting Off Step uses `skipOffVote` when cadence≠mix; post-lock **#884** fresh `slidingOn` is an extra Swift release gate on scrub kind only.

## Wrong mix clock (no PROVE window)

`!pack@lock`, poison depth, catalog Drop, sustained off at N with playReady+cadence-out → Leave/Drop → hard leave → hunt. Preferred ≠ lock steers Leave target (file-first seed).

## Pointers

| Topic | Where |
| --- | --- |
| Matrix / field | `track-change-matrix.md` |
| Hard leave | `grid-hunt-e2e.md`, `HardLeaveBridge` |
| Post-lock #884 | `GridProveMask`, `ScrubFreshWindow` |
| Allow once | `architecture.md` |
