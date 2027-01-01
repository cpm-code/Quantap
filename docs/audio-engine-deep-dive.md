# Quantap Audio Engine Deep Dive

This guide explains the signal-processing and bit-exact engineering inside Quantap's native C++ audio engine. It complements the overview in [`README.md`](../README.md) and the normative thread/state-machine specification in [`architecture.md`](../architecture.md).

---

## 1. Bit-Perfect 16-Bit & 24-Bit Live Grid Recovery

Log-based sample-rate switchers watch Apple Music's logs and hope macOS delivers matching PCM. Quantap instead captures Apple Music's live stream directly via a Core Audio process tap (`CATap`) and **mathematically proves** integer grid integrity on the audio samples themselves before unlocking playback.

### How grid recovery works
- **Exact float-to-integer grid classification:** Core Audio delivers `CATap` audio as 32-bit IEEE-754 `float` normalized to `[-1.0, +1.0)`. Because `float` has a 24-bit significand (23 explicit mantissa bits + 1 implicit leading bit), every signed 16-bit integer (`65,536` codes, scaled by `2^15 = 32,768`) and every signed 24-bit integer (`16,777,216` codes, scaled by `2^23 = 8,388,608`) maps onto an exact representable grid point.
- **Core Audio rounding correction & residual binning:** For every live block, Quantap computes `x = f * scale` and the distance to the nearest integer `r = |x - nearbyintf(x)|` in SIMD (`TapGridBins.cpp`). If Core Audio's mixer or SRC has resampled the stream, applied volume/EQ/Sound Check, or fed lossy AAC, samples fall off the integer lattice and land in the non-hit residual bins.
- **Zero-dither exact recovery:** When a stream proves bit-perfect at 16-bit (`kLat16`) or 24-bit (`kLat24`), `nearbyintf(f * scale)` recovers the original integer words bit-for-bit (`quantap_tap_recovered_int24` / `pack16in24` / `pack16in32` / `packInt24`) with **zero dither** and zero quantization error.
- **Automatic rate hunting (`44.1–192 kHz`):** During a track start or rate change, Quantap steers the loopback clock (`Mix Nominal`), discards the first `2,048`-frame post-switch transient, measures wall-clock IOProc cadence (`±2%`), and only opens egress once a clean 16-bit or 24-bit grid vote locks.

---

## 2. Integer-Family Upsampling, MQT HPSS & Partitioned FIR Design

Quantap enforces **strict integer-family upsampling** (`L ∈ {2, 4, 8, 16}`):
- `44.1 kHz` family → `88.2 / 176.4 / 352.8 / 705.6 kHz`
- `48 kHz` family → `96 / 192 / 384 / 768 kHz`
- Cross-family resampling (e.g. `44.1 → 192 kHz`) is intentionally forbidden.

### Partitioned polyphase FIR architecture
- **Tap lengths:** `16k` to `1M` taps (`16,384` up to `1,048,576` taps, all `2^n`), executed in 64-bit `double` via uniform partitioned overlap-add FFT convolution (`InterpolatorDSPProcess.cpp`).
- **Prototypes & phase responses:** Selectable **Hann**, **Kaiser/Slepian (`β = 10`)**, and **Remez / weighted least-squares** prototypes across **Linear**, **Passband-linear**, **Intermediate** (SoX phase lerp or cepstral lifter), **Minimum** (real-cepstrum / Kolmogorov), **Maximum**, **Apodizing (90%)**, **Main-lobe**, and **Gaussian (all-positive, never-ring)** kernels.
- **4-phase NEON complex-MAC:** Partitioned frequency-domain accumulation processes four polyphase lanes with ARM64 NEON (`float64x2_t`) and `vDSP` split-complex FFTs, keeping cache footprint bounded via 32-bin tiling.

### MQT: Dual-Window 75%-Overlap Stereo-Linked HPSS Transient/Harmonic Split
The default **MQT** preset uses **Hybrid: transients** with **Kaiser** prototype, **HPSS** split, and **Spectral mix** structure:
- **Dual-window 75%-overlap Hann STFT:** `HPSSDSP` runs at the track's native Source rate using a **long window** (FFT capped at `1,024`, `mHop = mFFTN / 4`, COLA sum `2.0`) for fine bass/mid harmonic frequency resolution paired with a **4× shorter window** (`mShortFFTN = mFFTN / 4`, `256`-point FFT / `64`-sample hop) above a smooth `1.5–2.5 kHz` crossover (`kDualCrossLoHz` / `kDualCrossHiHz`) for crisp treble transient timing resolution.
- **Bark-adaptive & rate-scaled median soft mask:** A rate-scaled temporal median (`17` hops at `44.1 kHz` up to `65` hops at `176.4/192 kHz`, maintaining a constant ~90–100 ms physical window) estimates harmonic energy while a Zwicker Bark-scaled spectral median (`±7–9` bins in bass up to `±20` bins in treble, preserving full window width at DC/Nyquist edges) estimates percussive energy, using a `β = 1.2` (`1.44` squared) transient margin, rate-constant ~9.7 ms release decay, full audible bass weight (`≥ 20 Hz`, DC/`< 20 Hz` de-weighted), and a `24–36 kHz` ultrasonic taper.
- **Delay-aligned dual-phase synthesis:** Sustained harmonic content routes through linear-phase sinc while detected percussive attacks crossfade smoothly to delay-aligned minimum-phase sinc, sharing one Source FFT per channel in **Spectral mix** mode so latency stays constant and L/R stereo imaging never shifts.

---

## 3. Source-Rate 64-Bit EQ (`GEQ` / `PEQ` / `IR`)

All EQ runs in **64-bit `double`** at the track's native **Source sample rate** *before* upsampling, with clickless crossfade and automatic peak headroom trim.

| Mode | Engine | Tap Length / Topology | Phase Control | Rate-Change Behavior |
| --- | --- | --- | --- | --- |
| **`GEQ`** | Up to 512 log-interpolated nodes → partitioned FFT (`QuantapDSPToneGraphicFFT`) | **Linear:** `8,191` taps @ 44.1/48 kHz scaling per octave up to `131,071` taps @ 705.6/768 kHz (`kHistCap = 131,072`)<br>**Min:** `2,048`–`32,768` taps | Live **Linear** (Type-I symmetric, Kaiser `β = 8.0`) ↔ **Min** (cepstral/Hilbert) | Synthesized natively in C++ from `QuantapToneSpec` at every rate |
| **`PEQ`** | Up to 256 parametric bands (Peak, Shelf, Cut, Notch, Band-Pass/Stop; Orfanidis/Massberg analog-matched or Cookbook) | **Linear:** Type-I FIR (`8,191`–`131,071` taps)<br>**Min:** Direct 64-bit NEON SOS biquads (`sosStereoTiledNeon`) | Live **Linear** ↔ **Min** (near-zero latency IIR) | Synthesized natively in C++ from `QuantapToneSpec` at every rate |
| **`IR`** | Mono or true-stereo partitioned FFT convolution | Up to `65,536` taps/channel | Fixed to imported file | Resampled on the fly when track rate ≠ IR file rate |

### Why octave-scaled Linear-phase FIR matters
- **Constant ~170 ms time window (~85 ms group delay):** Doubling the tap count per octave (`8,191 → 16,383 → 32,767 → 65,535 → 131,071`) preserves identical sub-bass frequency resolution (`20–100 Hz`) whether playing a `44.1 kHz` CD rip or a `192 kHz` master.
- **Kaiser `β = 8.0` window:** Provides a ~35–40% narrower main lobe than 4-term Blackman-Harris while maintaining ~80 dB stopband rejection (`DSPToneEQDesign.cpp`), computed with symmetric NEON vectorization.
- **Native C++ rate-change synthesis (`QuantapToneSpec`):** EQ curve specifications are stored natively as `QuantapToneSpec` so track rate transitions re-synthesize fresh native-rate 64-bit filters directly on the DSP worker without Swift round-trips or IR resampling artifacts.
- **Tilt, Bass & Treble Voicing macros (`DSPToneCurveBridge.cpp`):** Broad tonal balance controls fold directly into the native 64-bit EQ synthesis alongside PEQ/GEQ — a complementary `1 kHz` zero-dB-pivot **Tilt** pair (`±6 dB`, `Q = 0.5`) plus overshoot-free Butterworth **Bass** (`105 Hz`, `±12 dB`, `Q = 0.707`) and **Treble** (`5 kHz`, `±12 dB`, `Q = 0.707`) shelves, automatically matching the active Linear or Minimum phase mode.
- **Single-core fast path for light Min-phase PEQ:** When `frames * nSections < 8,192`, Min-phase PEQ runs directly on single-core NEON `sosStereoTiledNeon` to avoid thread-wakeup overhead; heavier workloads parallelize L and R across two cores via `DSPToneEQSOSOverlap`.

---

## 4. Mastering DSP Chain

When DSP is active, audio flows through a unified 64-bit `double` mastering chain after upsampling (or at 1× in Bypass mode):

1. **Sub-Sonic DC Blocker (3 Hz):**
   - Passband-normalized 1st-order high-pass filter (`dcR = exp(-2π · 3.0 / outRate)`, `dcNorm = 0.5 * (1 + dcR)`), fused with `preLimiterGain` in a single NEON pass (`DSPBlock.cpp`) so DC offsets never bias the limiter or downstream DAC.
2. **4-Band ISO 226:2023 Equal-Loudness (`DSPLoudness`):**
   - Minimum-phase 4-band contour modeled from ISO 226:2023 equal-loudness parameters anchored at **30 Hz**, **80 Hz**, **3,150 Hz** (presence peaking EQ, clamped to `±4.0 dB`), and **14 kHz** relative to 1 kHz, with configurable **Reference Level** and **Strength** and pole-safe parameter slewing.
3. **2nd-Order Critically Damped Meier Crossfeed (`DSPCrossfeed`) & Diffuse-Field Binaural HRTF (`DSPBinaural`):**
   - **Meier Crossfeed:** Three calibrated presets (**Subtle** `−9.0 dB / 1,100 Hz / 220 µs`, **Natural** `−6.5 dB / 1,000 Hz / 261 µs`, **Speaker** `−5.0 dB / 950 Hz / 310 µs`) plus optional 100 Hz bass centering, using a 2nd-order critically damped low-pass (`Q = 0.5`, 12 dB/oct, exact DC group delay compensation) paired with a **4-point Lagrange** fractional-sample delay line (`15 ms` clickless fade, `20 ms` parameter slew).
   - **Binaural HRTF Virtualizer:** Diffuse-field-compensated stereo HRTF with three speaker-angle presets (**30° Studio**, **25° Intimate**, **40° Wide**), Woodworth-Schlosberg spherical-head ITD (4-point Lagrange fractional delay), and a 5-biquad ipsilateral pinna + contralateral head-shadow/pinna + diffuse-field HF compensation network with click-free per-sample NEON coefficient slewing (`20 ms` slew, `15 ms` fade), plus optional 6-tap nearfield early reflections (`4.2 kHz` air-absorption LPF, power-normalized for unity loudness).
4. **Adaptive ≥1.4 MHz True-Peak Limiter (`TruePeakLimiter`):**
   - Automatically selects the smallest oversampling factor `OS ∈ {2, 4, 8, 16}` such that `outputRate × OS ≥ 1.4 MHz` (`kMinDetectRate = 1.4e6`), built from a tapered Kaiser (`β = 10.0`) half-band cascade (`255 / 47 / 23 / 19` taps) with L/R parallelized across two cores (`TruePeakLimiterCascade.cpp`).
   - Uses a symmetric `4 ms` lookahead (`kLookAheadSeconds = 0.004`), 3-box `C²` B-spline sliding-minimum gain envelope, and dual time-constant release (`20 ms` fast, `150 ms` slow, `10 ms` quiet release) against a configurable ceiling (default `−0.1 dBTP`).
5. **Single-Stage 64-Bit Software Volume & L/R Balance:**
   - Applied once in 64-bit `double` (`-50 … +50` balance) right before final output quantization. When DSP is off and volume is at 100% centered (or USB hardware volume is active), the path stays bit-exact bypass.
6. **Wannamaker Psychoacoustic, 5th/7th-Order Ultrasonic Noise Shaping & 64-Bit HP-TPDF Dither (`QuantapDither.hpp`):**
   - **16-bit at `44.1 / 48 kHz`:** Distinct **9th-order** Wannamaker F-weighted coefficient sets at `44.1 kHz` and `48 kHz` (notching quantization noise around the ear's 3 kHz sensitivity peak).
   - **16-bit at `88.2 / 96 kHz`:** **3rd-order** ultrasonic shaper.
   - **16-bit & 24-bit at `176.4–768 kHz`:** **5th-order** ultrasonic noise shaper at `176.4 / 192 kHz` (`−24 dB` in `0–20 kHz`) and **7th-order** ultrasonic noise shaper at `352.8–768 kHz` (`−36 dB` in `0–20 kHz`), with stereo L/R feedback computed in parallel via NEON `float64x2_t` and automatic state reset across sample-rate regime transitions.
   - **24-bit (`≤ 96 kHz`) & 32-bit output:** High-pass triangular PDF (**HP-TPDF**) dither seeded by a 32-bit LCG (plus 1st-order noise shaping at `4× / 8×` upsampling when DSP is active).

---

## 5. DSD / DoP 1.1 & Gapless Local Library Playback

### Native DoP 1.1 passthrough
- When DSP is off and the armed USB DAC supports DoP, Quantap packs raw DSD64 (`2.8224 MHz`), DSD128 (`5.6448 MHz`), or DSD256 (`11.2896 MHz`) directly into DoP 1.1 24-bit PCM carriers (`176.4/192`, `352.8/384`, or `705.6/768 kHz`) with bit-exact marker framing.

### L1D-tiled DSD → PCM FIR decimation (`DSDDecimator.hpp`)
- When playing to PCM-only DACs or when DSP is enabled, Quantap decimates 1-bit DSD directly to 64-bit PCM (`16×` for DSD64/128, `32×` for DSD256, `64×` for DSD512) with configurable **Low-Pass Cutoff** (`Auto / 24 / 30 / 50 / 70 kHz`), **Linear** or **Minimum** phase, and **DSD Gain** (`0 / +3 / +6 dB`).
- Bit-order reversal uses ARM64 NEON `vrbitq_u8` (16 bytes/instruction), and the byte-table FIR kernel tiles taps for the **L1D cache** while maintaining 4-way accumulators for bit-exact reduction order. When DSP is on, DSD decodes at unity `0 dB` with full headroom and folds DSD gain, ReplayGain, and EQ trim together in 64-bit float.

### Sample-exact gapless ReplayGain boundary promotion
- For local **FLAC, WAV, AIFF, ALAC, DSD, and CUE** queues, `GaplessFileStream` pre-opens the next track off-RT and feeds continuous PCM frames across same-format track boundaries.
- `FilePlaybackFeederLoop` records the exact byte offset (`ring->totalWritten() + gaplessBoundaryOffset * 8`) at which the next track begins in the ingress ring (`onGaplessIngressBoundary`), allowing ReplayGain and track metadata to promote at the **exact sample boundary** without glitches, gaps, or premature gain jumps.

---

## 6. Latency-Aligned Metal FFT, Pre-Volume VU Metering & Apple Silicon Design

### Time-aligned Analyser & metering ([`docs/analyser-align-bin.md`](analyser-align-bin.md))
- **Pre-volume VU & BS.1770-4 metering:** DSP and DAC VU meters read pre-volume peaks (`vDSP_maxmgvD` and NaN-safe NEON Hold peak scans) so meters remain calibrated and continuous across USB ↔ Software volume transitions. True Peak uses the **ITU-R BS.1770-4 Annex 2** 4× oversampled FIR filter; loudness tracks **RMS** and **LUFS** (Momentary 400 ms, Short-Term 3 s, and gated Integrated LUFS with `-70 LUFS` absolute and `-10 LU` relative gates).
- **Latency-aligned traces:** When DSP is active, the **Source** trace reads the latency-matched **Hold** lane (pre-EQ ingress delayed by DSP group delay) with a matching time window so frequency bins align in Hz; **EQ** shows post-EQ Source; **Solo Δ** computes `Hold − DSP Unshaped` sample-for-sample in the same window so you see the exact spectral change introduced by DSP.
- **Metal-accelerated display:** Spectrum curves and VU bars render at up to 120 Hz on the GPU, completely decoupled from audio deadlines.

### Apple Silicon (`arm64`) architecture & `768 kHz` real-time headroom
- **Unconditional ARM64 NEON & Accelerate:** First-party native code targets Apple Silicon exclusively (`<arm_neon.h>`, `vDSP`, `vForce`) with `-O3`, ThinLTO (`LLVM_LTO = YES_THIN`), and strict IEEE-754 arithmetic (no `-ffast-math`).
- **Thread & deadline discipline ([`docs/realtime-audio-path.md`](realtime-audio-path.md)):**
  - At `192 kHz × 4 = 768 kHz`, a `4,096`-frame DAC cycle is **`5.33 ms`** (`5.81 ms` at `705.6 kHz`).
  - The Fanout feeder runs at a **`1 ms` period (`0.5 ms` slice)** preemptible `THREAD_TIME_CONSTRAINT`, well inside the `5.33 ms` DAC cycle.
  - DSP, FIR, and the four stereo-overlap helper feeders (`DSPToneEQSOSOverlap`, `DSPToneGraphicFFTOverlap`, `HPSSOverlap`, `TruePeakLimiterCascade`) run at `QOS_CLASS_USER_INTERACTIVE` with hardware FTZ/DAZ rather than `THREAD_TIME_CONSTRAINT` so `15–25 ms` heavy FIR/EQ compute bursts never preempt `coreaudiod`'s `5.33–5.81 ms` DAC IO thread.
  - Automated native CI (`PlaybackSim` `expectHeadroom` across `44.1–768 kHz`) verifies that per-block DSP compute stays well within real-time ingress budgets alongside bit-exact output verification.
