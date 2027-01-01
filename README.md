# Quantap

**Bit-perfect lossless Apple Music & local file playback, DSD/DoP 1.1, integer-family FIR upsampling, and audiophile DSP for macOS — direct to a USB DAC or DLNA renderer.**

[![Latest Release](https://img.shields.io/github/v/release/cpm-code/Quantap)](https://github.com/cpm-code/Quantap/releases/latest)
[![Platform](https://img.shields.io/badge/macOS-15%2B%20%C2%B7%20Apple%20Silicon-black)](#requirements)
[![License](https://img.shields.io/badge/License-GPL--3.0-blue)](LICENSE)

**[Download latest `.dmg`](https://github.com/cpm-code/Quantap/releases/latest)** · [Key Features](#key-features) · [EQ Modes](#choosing-an-eq-mode-geq-vs-peq-vs-convolution-ir) · [Quick Start](#quick-start) · [Audio Integrity](#audio-integrity) · [Architecture](architecture.md) · [Build from Source](BUILDING.md)

![Quantap dashboard playing lossless Apple Music through 16× MQT DSP to a USB DAC](docs/media/dashboard.png)

> [!NOTE]
> **Beta:** Local **USB DAC** playback is the primary focus and ready for daily listening; **DLNA network rendering** is under active development. New DACs start in **Software** volume mode with a **40%** safety cap by default — check your volume level before switching to USB hardware volume.

---

## Why Quantap

Apple Music on macOS can stream lossless audio up to **192 kHz / 24-bit**, but macOS does not send it to your DAC untouched by default:

- **Shared system mixing & resampling:** Core Audio's system mixer, system volume, EQ, Sound Check, and shared output devices sit between Apple Music and your DAC.
- **No built-in exclusive USB mode or DSP:** Apple Music doesn't take exclusive control of a USB DAC, doesn't verify bit-exact delivery, and doesn't offer parametric EQ, headphone profiles, or integer-family upsampling.
- **AirPlay resamples:** Casual network playback does not preserve native sample rates, and a DLNA renderer expects a clean live PCM/WAV stream at a rate it actually supports.

**How Quantap differs from log-based sample-rate switchers:** Quantap captures Apple Music's PCM stream directly via a Core Audio process tap, automatically steers the clock to match each track's true sample rate, **mathematically proves** 16-bit and 24-bit bit-perfect integrity on the live audio stream, and sends the result exclusively to your USB DAC and/or DLNA renderer — with an optional, latency-aligned DSP and metering pipeline in between.

---

## Key Features

### Verified Bit-Perfect Playback
- **Automatic sample-rate grid hunting (`44.1–192 kHz`):** Automatically tracks each track's sample rate and locks only after proving 16-bit or 24-bit integrity on the live stream.
- **Built-in Bit Tests:** Includes Quantap walking-bit / PRBS test patterns and RME ADI-2 bit-test WAV verification to confirm your DAC path end to end.
- **Automatic Apple Music checklist:** Inspects Lossless, EQ, Sound Check, Sound Enhancer, Crossfade / AutoMix, Dolby Atmos, and Music's 100% volume state so nothing silently alters your signal.

### Integer-Family Upsampling & Noise-Shaped Dither
- **Strict clock-family upsampling (`2×` / `4×` / `8×` / `16×`):** Multiplies within the track's own family (`44.1 → 88.2 / 176.4 / 352.8 / 705.6 kHz`, or `48 → 96 / 192 / 384 / 768 kHz`) — never `44.1 → 192 kHz`.
- **MQT & selectable polyphase FIR presets:** Only engaged when every armed output supports the target rate and 24-bit depth, keeping the filter preset fixed for the session with no mid-track stepping.
- **Psychoacoustic & HP-TPDF dither:** **Wannamaker** psychoacoustic noise shaping for 16-bit output and 64-bit **HP-TPDF** dither for 24/32-bit output.

### Local File Library & Gapless Playback
- **Native lossless decoders:** Gapless playback for **FLAC, WAV, AIFF, ALAC, DSD (`.dsf`/`.dff`), and CUE sheets** with queue, playlists, search, embedded/fetched cover art, and fast SQLite-backed search.
- **ReplayGain:** Track / Album / Auto modes with clipping prevention.

### DSD Playback (DoP 1.1 & DSD → PCM)
- **Native DoP 1.1 passthrough:** Bit-exact DSD64 / DSD128 / DSD256 delivery to DSD-capable USB DACs when DSP is off.
- **DSD → PCM decimation:** High-quality linear-phase or minimum-phase FIR decimation with configurable **Low-Pass Cutoff** (`Auto` / `24` / `30` / `50` / `70 kHz`) and **DSD Gain** (`0` / `+3` / `+6 dB`). When DSP is on, DSD decodes at unity `0 dB` with full headroom and applies DSD gain, ReplayGain, and EQ trim together in 64-bit float.

### EQ, Crossfeed & Mastering DSP
- **Source-rate 64-bit EQ (`GEQ`, `PEQ`, & Convolution `IR`):** Built-in [AutoEq](https://github.com/jaakkopasanen/AutoEq) & [OPRA](https://github.com/opra-project/OPRA) headphone catalogs, live **Linear ↔ Min** phase switching, and external IR convolution — see [Choosing an EQ Mode](#choosing-an-eq-mode-geq-vs-peq-vs-convolution-ir).
- **Harmonic / percussive separation (MQT HPSS):** Stereo-linked transient separation for cleaner upsampling.
- **Crossfeed:** Meier-style head-shadow crossfeed (**Subtle**, **Natural**, **Speaker**) with fractional-sample delay.
- **4-band ISO 226:2023 Equal-Loudness:** Dynamic low-volume bass, presence, and treble compensation with configurable **Reference Level** and **Strength**.
- **DC blocker & True-Peak Limiter:** Sub-sonic DC removal ahead of an oversampled True-Peak Limiter so DC offsets and inter-sample peaks never clip.
- **64-bit software volume & L/R balance:** Full-range attenuation and L/R balance (`-50 … +50`) in 64-bit float, keeping bit-exact bypass when DSP is off and volume is centered at 100%.
- **Live A|B & ABX comparison:** Parallel-pipeline switching across **EQ, Crossfeed, and Filter**, plus a 32-bit lossless **Hold** reference (honoring active DSP software volume and balance).

### Profiles & Full-Settings Inspector
- **Output Profiles:** Save, apply, rename, duplicate, rebind, delete, and export/import profiles as JSON — bound per DAC / renderer or kept portable.
- **Full-Settings Inspector:** Browse, search, and diff saved profiles against live settings.

### Time-Aligned Analyser, Meters & Diagnostics
- **Metal-accelerated FFT & VU meters:** Up to 120 Hz refresh, **RMS** or **LUFS (ML / SL)** scaling, `BS.1770-4` 4× True Peak, Crest factor, and Clip counts. DSP and DAC VU meters stay **pre-volume** under DSP software volume (time-aligned across USB ↔ Software transitions).
- **Latency-aligned traces:** When DSP is active, the **Source** trace is delayed by DSP latency to align with the DSP output; **Hold** captures pre-EQ Source, **EQ** shows post-EQ Source, and **Solo Δ** shows `Hold − DSP Unshaped` (the exact difference DSP made).
- **Precision markers & export:** `−96.33 dBFS` (16-bit), `−120.41 dBFS` (20-bit), and `−144.49 dBFS` (24-bit) noise-floor lines, **Compare** bar, and CSV / PNG export.
- **Source-aware Diagnostics:** Full pipeline inspector covering Apple Music, Local Library, and DSD/DoP with live Path verdict and real-time Limiter, Loudness, and EQ group-delay telemetry.

### Exclusive USB DAC, DLNA & Volume Safety
- **Outputs:** Exclusive **Local DAC** mode, **Local renderer** (HTTP stream to the same DAC), and **Remote renderer** (LAN DLNA, runnable alongside Local DAC and automatically capped to the least capable armed output), plus configurable A/V sync offset.
- **Optional fixed-depth output (`Auto / 16 / 24 / 32-bit`):** Keeps 16-bit and 24-bit playlist transitions seamless without renegotiating your DAC.
- **Volume safety:** New DACs default to **Software** volume with a **40%** ceiling (`40% / 60% / 80% / 100%` selectable) and per-DAC **USB** hardware volume memory. Optional EQ headroom recovery uses DAC hardware volume instead of digital gain.

### Notes & Artwork
- Click the album artwork to open release-matched liner notes and credits from MusicBrainz, Fanart.tv, and Deezer.

---

## Quick Start

### Requirements
- **Apple Silicon Mac** running **macOS 15.0 or later**
- **Apple Music** with Lossless streaming enabled
- **[BlackHole 2ch](https://existential.audio/blackhole/)** (or equivalent 2-channel loopback driver) set as macOS System Sound Output
- Optional: a **USB DAC** and/or a **DLNA renderer** on your local network

### Setup
1. **Install BlackHole 2ch** so Quantap can steer Apple Music's output clock cleanly while keeping macOS system alerts out of your speakers:
   ```bash
   brew install --cask blackhole-2ch
   ```
   Reboot after installing, then open **System Settings → Sound** and set **Output** to **BlackHole 2ch**.
2. **Install Quantap via Homebrew** (recommended — the cask's postflight step clears the macOS quarantine attribute automatically and updates with `brew upgrade --cask quantap`):
   ```bash
   brew tap cpm-code/tap
   brew trust cpm-code/tap   # required once on Homebrew 7+
   brew install --cask quantap
   ```
   Or download the latest `.dmg` manually from [Releases](https://github.com/cpm-code/Quantap/releases/latest) (if macOS Gatekeeper blocks a browser-downloaded build, run `xattr -dr com.apple.quarantine /Applications/Quantap.app` after dragging it to Applications).

   Launch Quantap and grant the three first-launch permissions when prompted:
   - **Automation (Apple Music)** — checks Music's lossless, Atmos, EQ, and Sound Check settings.
   - **Microphone** — required by macOS to open your USB DAC for audio output.
   - **System Audio Recording** — captures Apple Music's playback stream directly.
   *(Note: macOS treats each newly downloaded ad-hoc build as a new binary and may re-prompt once.)*
3. **Verify the in-app Apple Music checklist:** Ensure Lossless is on, Apple Music's volume is at **100%**, and EQ, Sound Check, Sound Enhancer, Crossfade / AutoMix, and Dolby Atmos are off.
4. **Play:** Start a lossless track in Apple Music, arm **Local DAC** (or a renderer) in Quantap, and click **Start**. Click **Stop** to close playback ingest while keeping Source monitoring and meters active.

---

## Audio Integrity

| Label | What it means |
| --- | --- |
| **Bit-perfect (16-bit)** | All 16 bits are recovered bit-for-bit (`65,536 / 65,536` codes). Core Audio rounding is automatically corrected so the output matches Music's PCM identically. |
| **Bit-perfect (24-bit)** | All 24 bits are recovered bit-for-bit (`16,777,216 / 16,777,216` codes) on the live Core Audio stream with zero quantization error. |

*Dolby Atmos / Spatial Audio is not supported.*

### How Apple Music streams behave
- **Stream warm-up vs. local files:** Local and downloaded lossless files lock almost immediately. When starting a new Apple Music stream, adaptive streaming (HLS) can occasionally take ~10–15 seconds to step up from its initial buffer to clean Lossless — Quantap automatically cycles and locks as soon as it settles, and subsequent tracks typically lock quickly.
- **Bandwidth drops:** If your connection or Mac can't sustain Hi-Res bandwidth, Music may drop to Lossy or standard 44.1 / 48 kHz lossless. Quantap will never pass lossy audio off as lossless — it keeps hunting until a clean lossless stream arrives.
- **Track starts & gapless transitions:** Music can emit brief non-exact PCM at track starts (filtered out) or across gapless handoffs (passed smoothly for a split second so playback never stutters).
- **Animated album artwork:** Keeping Music in the foreground on an animated album page can occasionally glitch macOS audio feeds. Using the Mini Player or keeping Music in the background keeps the feed clean.

---

## Choosing an EQ Mode: GEQ vs. PEQ vs. Convolution IR

All three EQ modes run in **64-bit `double`** at each track's native **Source sample rate** *before* any upsampling, with clickless crossfade and automatic headroom management. For most headphone and tonal EQ tasks, **Graphic EQ (`GEQ`) is the recommended default — often better than both `PEQ` and imported Convolution `IR` files.**

| Mode | Best for | DSP engine | Phase control | Multi-rate playback (`44.1 → 192 kHz+`) | Catalog & import |
| --- | --- | --- | --- | --- | --- |
| **`GEQ` (Recommended)** | Headphone correction & accurate target curves | Up to 512 log-interpolated nodes → fresh native-rate 64-bit FIR (Linear: `8,191` taps @ 44.1/48 kHz scaling per octave up to `131,071` taps @ 705.6/768 kHz; Min: `2,048`–`32,768` taps) on partitioned FFT | **Linear** (default, Type-I symmetric zero-phase, Kaiser `β = 8.0`) or **Min** (cepstral/Hilbert), switchable live | **Synthesized natively at every sample rate** — never resampled | Built-in **[AutoEq](https://github.com/jaakkopasanen/AutoEq)** (127-band, MIT) + Equalizer APO `GraphicEQ` |
| **`PEQ`** | Manual tone shaping & editable parametric profiles | Up to 256 bands (Peak, Shelf, Cut, Notch, Band-Pass/Stop; Analog-Matched Orfanidis/Massberg or Cookbook) | **Linear** (default, Type-I FIR via FFT, `8,191`–`131,071` taps) or **Min** (direct 64-bit NEON SOS biquads, near-zero latency), switchable live | **Computed natively at every sample rate** — never resampled | Built-in **[OPRA](https://github.com/opra-project/OPRA)** catalog (`CC BY-SA 4.0`) + Equalizer APO filters |
| **`IR` (Convolution)** | Asymmetric L/R room correction, excess-phase room time correction, hardware/venue IRs | Mono or true-stereo 64-bit partitioned FFT convolution (up to `65,536` taps/ch) with peak headroom auto-trim | **Fixed** to whatever phase was baked into the imported file | **Resampled on the fly** whenever track rate ≠ file rate | `Import IR…` (`.wav`, `.aiff`, `.flac`) |

### Why `GEQ` is usually the best choice — even over `IR` and `PEQ`

- **Same 64-bit partitioned FFT engine as Convolution IR, without single-rate resampling:** An external `.wav` / `.aiff` / `.flac` impulse response is baked at one fixed sample rate (usually 44.1 or 48 kHz). As your queue moves across 44.1, 48, 96, and 192 kHz tracks, an imported IR has to be resampled to match each track's rate. Quantap's **GEQ** instead generates a fresh, mathematically exact **64-bit FIR directly at the track's exact native sample rate** — doubling tap length per octave (Linear-phase: `8,191` → `16,383` → `32,767` → `65,535` → `131,071` taps for a constant ~170 ms window / ~85 ms group delay; Min-phase: `2,048` → `32,768` taps) with zero IR resampling overhead or Nyquist compromise.
- **More accurate than 5–10 band `PEQ` on complex headphones:** Standard parametric presets approximate measured headphone curves with a handful of bell and shelf filters, leaving residual fitting error around narrow upper-midrange and treble resonances. **GEQ** traces up to **512 log-interpolated points** (such as AutoEq's 127-band curves) directly, without biquad-count compromises — and every band remains editable if you want to fine-tune a preset.
- **Live Linear ↔ Minimum phase switching:** An imported IR locks you into a single phase response. With **GEQ**, you can toggle live between **Linear phase** (zero phase distortion, constant group delay via a strictly symmetric Kaiser `β = 8.0` windowed Type-I FIR) and **Minimum phase** (zero pre-ringing, lower latency via cepstral/Hilbert reconstruction) on the exact same curve — without exporting or managing multiple WAV files.
- **Zero-friction workflow:** Apply a 127-band AutoEq profile with automatic headroom trim in one click, and switch **Linear ↔ Min** anytime.

### When to use `PEQ` or `Convolution (IR)` instead

- **Use `PEQ`** when you want to adjust sound **by hand** (e.g., adding a `+3 dB` low shelf at `85 Hz`, taming a specific treble peak, or tweaking an **OPRA** preset band-by-band), or when you want near-zero-latency direct IIR biquads (`PEQ` + **Min** phase).
- **Use `Convolution (IR)`** when your filter **cannot be described by a single shared stereo magnitude curve** — specifically **independent Left/Right speaker & room correction** (from REW, Acourate, Audiolense, or Dirac exports), **excess/mixed-phase time-domain room correction**, or specialized cabinet/venue impulse responses.

---

## Live Signal Path & Architecture

The **Live Signal Path** at the top of the Dashboard shows the complete chain from **Music → Mix → Source → Egress → Sink → Volume** (plus the blue **DSP** hop when DSP is active). **Green** means proven and clean, **amber** flags software volume, **red** warns when Music settings interfere, and **neutral / proving** prevent false greens during rate hunting or seeks.

![Audio pipeline](docs/diagrams/audio-pipeline.svg)

<details>
<summary>Architecture & internal terminology</summary>

### Pipeline stages

| Stage | Role |
| --- | --- |
| **Mix Nominal** | Grid hunt sets Music's shared output clock to each candidate rate. |
| **Source** | Core Audio process tap capturing float PCM at Music's native clock (`44.1–192 kHz`). |
| **Pack (ingress)** | Mix-side integer pipe after Source (`int32` container when sinks allow `≥ 24-bit`). |
| **DSP \| noop** | Whole-number `L ∈ {2, 4, 8, 16}` polyphase FIR + Source-rate EQ, or an identity `noop` hop when off — keeping the exact same topology either way. |
| **Pack (egress)** | `Mix` or `Mix×L` words prepared for armed outputs. |
| **Fan-out** | Barrier-coordinated copy to Local DAC and/or HTTP/DLNA renderer, bounded by the least capable armed sink (**PipeCeiling**). |

### Building blocks

![Building blocks](docs/diagrams/building-blocks.svg)

| Block | What it owns | Deep dive |
| --- | --- | --- |
| **Hunt** | `Mix → Cadence → Play\|Step` rate detection | [`docs/grid-hunt-e2e.md`](docs/grid-hunt-e2e.md), [`docs/grid-session-state-machine.md`](docs/grid-session-state-machine.md) |
| **PipeMode** | `Intent → Ready @ R` generation-gated DSP transitions | [`docs/dsp-pipe-state-machine.md`](docs/dsp-pipe-state-machine.md) |
| **PipeCeiling** | Lowest armed endpoint capability intersection | [`architecture.md`](architecture.md) |
| **EgressClock** | Single writer for Local DAC Nominal, AUHAL, and ring format | [`architecture.md`](architecture.md) |
| **Fan-out** | Flush barrier, PCM rings, and HTTP/DLNA stream adopt | [`docs/fanout-flush-barrier.md`](docs/fanout-flush-barrier.md) |

### Glossary

| Term | Where you see it | Meaning |
| --- | --- | --- |
| **Source** | Dashboard, hop cards, **Handoff**, spectrum **Hold** | Apple Music's captured PCM stream (referred to as **TAP** / `CATap` in internal C++ docs). |
| **Source Out** | Grid-vote hop card | 16-bit / 24-bit integrity vote on the Source stream. |
| **Source×L** | Grid / DSP UI | Source sample rate multiplied by integer `L`. |
| **TAP** (in UI) | DSP filter copy only | Number of **FIR filter taps** (e.g., `255` or `39` taps). |
| **Grid** | Classifier & hunt | Sample-rate and `16\|24`-bit integrity domain. |
| **Cadence** | Hunt state | Post-`Mix Set` wall-clock IOProc measurement (`±2%` around candidate rate). |
| **Lock** | Hunt state | Hunt has proven rate and bit depth; playback opens cleanly. |
| **Soft keep / Hard leave** | Track transitions | Stay locked without muting vs. mute → stop fan-out → wipe → gate on rate/grid mismatch. |
| **Wipe / Silence** | Play ring | **Wipe** empties the play ring; **Silence** sends zeros while keeping ring PCM intact. |
| **Claim** | Play ring | DAC read/play cursor (`mConsumed ≤ mClaim ≤ mWrite`). |

</details>

---

## Documentation

| Guide | What it covers |
| --- | --- |
| **Audio engine deep dive** | [`docs/audio-engine-deep-dive.md`](docs/audio-engine-deep-dive.md) |
| **Build, test & release** | [`BUILDING.md`](BUILDING.md) |
| **How to contribute** | [`CONTRIBUTING.md`](CONTRIBUTING.md) |
| **Architecture (normative)** | [`architecture.md`](architecture.md) |
| **Analyser math & binning** | [`docs/analyser-align-bin.md`](docs/analyser-align-bin.md) |
| **All documentation** | [`docs/index.md`](docs/index.md) |

**Not in scope yet:** Dolby Atmos / Spatial Audio; long-running `> 2 GiB` unknown-length WAV soak testing on Signature Rendu SE.

---

## Related Projects

Other great macOS projects in the Apple Music lossless and EQ space:

- [LosslessSwitcher](https://github.com/vincentneo/LosslessSwitcher)
- [Choritsu](https://github.com/jcongaku/apple-music-lossless-eq)
- [Lurar](https://github.com/anmolbyte/lurar)
- [CoreEQ](https://github.com/AndreyPudov/core-eq)

---

## License

Copyright (C) 2026 cpm-code. Quantap is free software licensed under the GNU General Public License v3.0 ([`GPL-3.0-only`](LICENSE)).

### Acknowledgements
- [OPRA](https://github.com/opra-project/OPRA) — headphone EQ profiles (`CC BY-SA 4.0`).
- [AutoEq](https://github.com/jaakkopasanen/AutoEq) — 127-band headphone Graphic EQ curves by Jaakko Pasanen (`MIT`).
- [dr_flac](https://github.com/mackron/dr_libs) — single-header FLAC decoder by David Reid (`MIT-0` / Public Domain).
