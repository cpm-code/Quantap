# Swift → C call-site convention

Production Swift (`Quantap/**/*.swift`) calls the bridged C layer one way. This file is the inventory. The lock is `scripts/check-swift-c-calls.py`, run from `scripts/test.sh` before `xcodebuild`.

`SpectrumLaneDb.interpolateDb`, `AudioFormatAnalyzer.depthVerdict`, and `TapGridWindowVoter` stay Swift. They are not C call sites. A Swift formula must not sit beside a C formula for the same bit. This belt does not reopen cleared twins.

## Pattern

One bridged C function has one production owner. With one production caller, that function calls C. With two or more, one Swift function owns the C call and the other callers call that function. Integer casts, `!= 0`, and pointer marshalling (`withUnsafeBufferPointer` and the same family) stay in the owning function. Do not add a second production C call, and do not paste the calculation into the second site.

The Swift name is the verb on that type (`quantap_tone_interp_db` → `DSPToneGraphicInterpolant.db(at:)`, reached as `DSPToneGraphicNode.interpolateDb`). Do not add a second wrapper type, and do not keep a second production call of the same C entry to compare against the first.

Tests under `QuantapTests/` may call the C export to lock bits. That is not a second production owner. The belt does not scan tests.

## What the tree does

The live check is `python3 scripts/check-swift-c-calls.py` (also `--list` and `--list-multi`). On current `main` that reports **0** duplicate owner rows, **0** multi-entry owners, and **499** locked forwarders (plus auto-registered `GeneratedCBridge` wrappers in `Quantap/Audio/Bridge/GeneratedBridge.swift`, verified against `scripts/gen-swift-c-bridge.py --check`):

| Shape | Belt |
| --- | --- |
| One owner, and that owner calls no other C function | The pattern. Owners are listed in `scripts/swift-c-forwarders.txt` (499 rows), plus `GeneratedCBridge` in `Quantap/Audio/Bridge/GeneratedBridge.swift`. |
| One owner, and that owner also calls other C functions | Grandfather list `scripts/swift-c-call-multi.txt` — empty; `MULTI_CAP` is **0**. |
| Two or more owners | Grandfather list `scripts/swift-c-call-duplicates.txt` — empty; `DUP_CAP` is **0**. |

Spectrum FFT C names use the `quantap_spectrum_fft_*` ABI (for example `quantap_spectrum_fft_create`, `quantap_spectrum_fft_kernel_destroy`, `quantap_spectrum_fft_kernel_prepare_paint`). There is no remaining `SpectrumFFTCreate`-style export.

## Belt

`scripts/check-swift-c-calls.py` (self-test, then the tree):

- A new second production owner of a bridged C function fails. `scripts/swift-c-call-duplicates.txt` only shrinks (`DUP_CAP` 0). When a symbol is down to one owner, delete every row for it. Do not add a row. Do not raise the cap.
- A new production function that calls two or more bridged C functions fails. `scripts/swift-c-call-multi.txt` only shrinks (`MULTI_CAP` 0).
- Owner keys are `Type.method`. Overloads that share a name keep the parameter labels (`HALDeviceVolume.clampPercent(_:)` and `clampPercent(_:allowAboveSafety:)`). A parameter rename on a unique method does not move the row.
- `--prune` deletes stale rows only. It refuses a new row. After it shrinks a file, lower the matching cap in the script.

The earlier duplicate and multi-entry peels (Spectrum hop / FFT / grid, DSP live pipeline, hunt egress, volume clamp, and the rest of the leftover groups) are complete. Do not re-open a second production owner or a multi-entry forwarder to land new work.
