# Analyser — inputs, timing, and binning

**Status:** normative for the Analyser (spectrum) traces. All gathering, timing, and FFT work is C++; Swift only paints what the C++ pump publishes and stores the user's picker choices (Design A).

User-facing summary: [README § Analyser & meters](../README.md#analyser--meters).

---

## One rule: every trace shows the same moment

Every trace is timed on the **fan-out ingress**: the audio that has just entered the play path.

- **DSP off:** that is the newest Source audio.
- **DSP on:** that is "live minus the DSP latency" (FIR peak / L plus limiter look-ahead). A 1M-tap linear-phase kernel therefore shifts every trace by its delay; Source is shown with the same delay so it lines up with the DSP output rather than running ahead of it.

Each trace is stamped with a **source stamp** (Source-rate frame count). Lanes written from the same DSP block carry the same stamp, and the gather lines lanes up by stamp, not by ring frame counts.

## The traces

| Trace (legend) | What it is | Rate / FFT data | Timing |
| --- | --- | --- | --- |
| **Source** (blue) | DSP off: newest TAP audio. DSP on: the **Hold lane** — the DSP's own ingress audio delayed by the DSP latency, **before PEQ**. | Source rate. With DSP on, the FFT length shrinks so the window covers the same seconds as the DSP window (bins line up in Hz). | DSP on: ends on the Hold frame whose stamp equals the DSP stamp at the shared cursor; no matching frame → the lane skips that tick. |
| **Hold** (purple) | The same pre-PEQ delayed audio, each sample repeated L times (zero-order hold, the Bypass staircase). | Source×L. | Shifted by `peak % L` output samples so it lines up with the FIR peak to the exact output sample. |
| **PEQ** (indigo) | Source **after** the PEQ curve: the post-PEQ copy of the same delayed audio. | Same window end stamp, frame count, grid and FFT plan as Source. | Rides Source: drawn only on a tick that published Source. **Empty when PEQ is off or DSP is off** (PEQ only runs inside the DSP block). A flat curve gives Tone = Source. |
| **DSP Unshaped** (teal) | Interpolator output before the quantizer. | Source×L. Each FFT hop takes L× the Source samples (×2/×4/×8/×16) but updates at the same on-screen rate. | Shared DSP cursor. |
| **DSP Shaped** (green) | Packed quantizer output after HP-TPDF(+NS). Passband is block-averaged onto the Source rate for the overlay; Images/NS zoom uses the undecimated Source×L FFT. | Source×L (passband view at Source rate). | Shared DSP cursor. |
| **Solo Δ** (pink) | **Hold minus DSP Unshaped**, sample for sample in the same window, then FFT: what the DSP added or removed. While PEQ shapes the block, the reference is the post-PEQ ZOH, so Solo Δ shows only what the DSP added after PEQ (not the PEQ curve). | Source×L. | Uses only a Hold published in the same tick, so it cannot drift onto older audio. Only a few samples right at a dropped DSP block can differ. |
| **Compare B** | Second interpolator during DSP A/B. | Source×L. | Own 8-slot queue (like lane A), so blocks are not dropped; B's window ends on the frame whose stamp equals A's at the shared cursor, else B skips that tick. |

The legend's **Solo Δ** chip only shows or hides the trace. The audible "solo delta" (linear minus aligned min-phase ring) is the separate DSP Setup toggle **Hear ring only**.

## Hop cursor and catch-up

With DSP on, the shared DSP cursor takes **every whole hop available** on each 120 Hz utility tick, not one hop per tick. Lag stays under one DSP hop plus one tick, so the cursor never falls back to the ring's capacity.

(Before this rule the cursor moved one short hop per 8.3 ms tick, fell ~0.3 s further behind each second, then snapped to the oldest stored audio and stepped by block — the "smooth, then suddenly jerky" display, with Solo Δ subtracting unrelated audio.)

**Overrun safety net:** if a lane's requested window has already been overwritten (`copy_ending` returns a newer window than asked), every gather cursor resets together and nothing is published that tick, so all lanes restart on one cursor.

## Cold start

With DSP on, Source stays empty until the delayed Hold lane is live. There is no stand-in (no block-averaged Shaped, no undelayed TAP).

## Display clock

Published frames are stamped with the source stamp at the window end (`contentSourceFrames / contentSourceRate`) — the same clock with DSP on or off. The FFT and VU gather pump stays at 120 Hz (`quantap_spectrum_pump_cadence_hz`). How often the meters and the plot draw is the Setup → Settings **VU and spectrum refresh** choice (Auto, 30, 60, or 120; Auto follows this screen, up to 120). `SpectrumPresentClock` advances once per painted refresh, blends the two frames that bracket the presentation instant, and applies averaging and peak-hold fall over real elapsed time, so every pane and lane painted in one refresh reads the same instant.

## Frequency axis and binning

- Source and DSP windows cover the same span in seconds, so bin width in Hz matches across traces.
- **Normal zoom:** when Hz/pixel ≥ the Source bin width and the view stays below Source Nyquist, Source×L lanes are collapsed onto the Source axis at display time, so 48 kHz and 768 kHz look matched in-band.
- **Deep zoom / Images:** when zoom densifies past Source resolution, or `fMax` is above Source Nyquist, native Source×L bins are kept. Green switches to the undecimated pipe FFT above Source Nyquist so Hold images vs FIR kill stay honest at L=8/16. When the window spans both, the passband stays Source-sampled and the Images region pipe-native.
- **HF noise shaping:** Shaped may differ from Unshaped/Source above the passband; that is the shaper, not a timing error.
- **Level:** when time-aligned, midband differences are not an FFT scale issue: Source grid paint only changes values below the LSB mark; FIR passband ripple can put green slightly under blue. A hotter midband *and* offset peaks means a time-slice mismatch.
- **Plot edges / Nyquist:** Deep zoom can leave bins mid-window. When the view stays at or below a lane's Nyquist, the curve holds the first and last bin values out to both edges of the plot. When `fMax` is more than about 1% past that lane's Nyquist, the right edge stays at the last in-range bin and the left edge still starts on `fMin`.

## Defaults

**Reset to defaults** (and first launch) sets: Analyser **Enable On**; legend shows **Source** only (Unshaped, Shaped, Hold, PEQ, Solo Δ, Peak, Underlay hidden); slope, averaging, smoothing and secondary (peak) **none**; channel **L+R**.

## Controls

- **Window:** Hann (default), Blackman, Rectangular.
- **Slope:** 0 dB/oct (default) or 3 dB/oct (pink, pivot 1 kHz).
- **Avg:** Off (default), Fast (α 0.40), Slow (α 0.05), Inf (running mean since Reset).
- **Tall** is an icon in the panel header (expand / collapse arrows; tooltip *Expand plot* / *Show controls*). It stays visible while Tall hides the pickers and meter line, so Tall can always be undone.
- **Channel chip** (no Ch picker, no Under chip) cycles L+R → L → R → L&R → L−R. L&R is Left with Right drawn underneath (teal); Peak / Max follow Left. L−R is the stereo difference (L−R)/2. It is one setting (`spectrumChannel`: `sum` / `left` / `right` / `both` / `difference`).
- **Peak** has no picker; its legend chip is the control and persists through the same peak setting. It cycles Off → Peak (1.7 s hold) → Max (all-time, cleared by Reset); its label reads Peak or Max when on and a dimmed Peak when off.
- **Floor:** Auto (bit mark of the Source Out grid; −110 while idle) or −110. Used only with the dBFS meter; disabled otherwise.
- **True peak** is fixed at the BS.1770-4 Annex 2 4× FIR (no picker).
- **Meter line:** RMS (LUFS when the meter is LUFS ML or SL), TP, TP clip, Clip, integrated LUFS, crest, always for the Source trace. Per-channel sample peak is on the Source / DSP VU meters. Two fixed lines in a monospaced font (RMS or LUFS · TP · Integr, then Crest · Clip · TP clip) directly under the legend chips; each field is a left-aligned label, a right-aligned six-cell value, and a left-aligned unit, so values share a right edge and the separators sit in one column. The Plot FFT readout uses the same kind of columns for rate, FFT size, Hz/bin, and ms when Source and DSP both show.
- **No Source picker:** the Source trace, its Peak and the meters always use the Source (tap) lane; DSP Unshaped is its own legend chip. **Export CSV** writes one `# trace=<name>` block per shown trace (the Source lane alone when no trace with data is shown).
- **Layout:** three rounded groups (the same surround as DSP Setup) across the panel width: **Display** (Window · Slope / Smooth · Avg), **Scale** (Meter · Floor / Zoom) and **Plot** (Hold, Reset, Export menu with CSV / PNG — small bordered icon buttons with tooltips; status badge pinned right; the FFT readout under them). Each group first gets the width its content needs. Spare width then goes to Display and Scale, where it collects at the trailing edge of the surround; the two picker columns stay at their ideal widths with a fixed 12 pt gap. Plot may grow by at most 40 pt. A narrower panel moves Plot to its own row, then stacks all three. Pop-ups are each as wide as their widest choice in the small control font and line up by column within a group. Floor is disabled rather than hidden off dBFS; chips reserve the width of their widest label (L+R / Peak), so nothing reflows when state changes. The status line beside *Bit floors* lists only what the chips cannot show (kernel bands, clock mismatch, comb, last stage, zoom range). The plot cursor readout uses the same fixed slots.

## Code map

| Piece | Where |
| --- | --- |
| 120 Hz pump, lane order, overrun stop | `AnalyserUtilityPumpBridge.cpp` |
| Plot-edge hold; stop a lane at its own Nyquist | `SpectrumTraceBuildMesh.cpp`, `SpectrumFFTBlend.cpp` |
| Source, Tone, stamp matching, cursor reset | `AnalyserUtilityGatherBridgeAppendTap.cpp` |
| Shaped, Unshaped, Compare B, Hold, Solo Δ | `AnalyserUtilityGatherBridgeAppendDS.cpp` |
| Gather state / hop build | `AnalyserUtilityGatherBridgeInternal.hpp` |
| Pre-/post-PEQ hand-off from the DSP block | `DSPBlockRun*.cpp`, `DSPBlockX.h` (`dry`, `toneOn`) |
| Compare B queue | `SourceToSinkAB.cpp` |
| One-call Source-to-Sink tick | `SpectrumPumpSourceToSink.cpp` (`quantap_spectrum_pump_context_tick_source_to_sink`) |
| Frame stamp, publish | `SpectrumPumpExecuteBridgeExec.cpp`, `SpectrumPumpPublishBridge*.cpp` |
| Presentation clock | `DisplayVsyncWaitBridge.cpp`, `LiveMeterPresentBridge.cpp` |
| Legend / help text | `SpectrumParameterPaint*.cpp`, `SpectrumPolicyChrome.swift`, `SpectrumPolicyCopy.swift` |
| Native tests | `AnalyserTimingAlignPolicyTests`, `AnalyserTimingStampMatchPolicyTests`, `AnalyserTonePolicyTests`, `AnalyserPEQHandoffPolicyTests`, `AnalyserUtilityBridgeMicroPolicyTests` |
| Swift tests | `SpectrumPumpTests`, `SpectrumPumpUnshapedAndShapedTests`, `SpectrumPumpMismatchedDSTests`, `SpectrumAlignBinTests` |
| User-facing copy | `SpectrumCopy` in `SpectrumPolicyCopy.swift` (including the off-state notice) and `AnalyserBody.resolve` in `AnalyserPanel.swift`. Meter-line and off-state wording are locked by `SpectrumPolicyOverlayLivePanelTests` and `AnalyserBodyOffNoticeTests`. |
