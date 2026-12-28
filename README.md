# Quantap

**Bit-perfect lossless Apple Music & local file playback, DSD/DoP 1.1, integer-family FIR upsampling, and audiophile DSP for macOS — direct to a USB DAC or DLNA renderer.**

[![Latest Release](https://img.shields.io/github/v/release/cpm-code/Quantap)](https://github.com/cpm-code/Quantap/releases/latest)
[![Platform](https://img.shields.io/badge/macOS-15%2B%20%C2%B7%20Apple%20Silicon-black)](#requirements)
[![License](https://img.shields.io/badge/License-GPL--3.0-blue)](LICENSE)

**[Download latest `.dmg`](https://github.com/cpm-code/Quantap/releases/latest)** · [Key Features](#key-features) · [Quick Start](#quick-start) · [Audio Integrity](#audio-integrity) · [Architecture](architecture.md) · [Build from Source](BUILDING.md)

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
- **Automatic sample-rate grid hunting (`44.1–192 kHz`):** Walks `Mix → Cadence → Play` and locks only after proving 16-bit or 24-bit integrity on the live stream.
- **Built-in Bit Tests:** Includes Quantap walking-bit / PRBS test patterns and RME ADI-2 bit-test WAV verification to confirm your DAC path end to end.
- **Automatic Apple Music checklist:** Inspects Lossless, EQ, Sound Check, Sound Enhancer, Crossfade / AutoMix, Dolby Atmos, and Music's 100% volume state so nothing silently alters your signal.

### Integer-Family Upsampling & Noise-Shaped Dither
- **Strict clock-family upsampling (`2×` / `4×` / `8×` / `16×`):** Multiplies within the track's own family (`44.1 → 88.2 / 176.4 / 352.8 / 705.6 kHz`, or `48 → 96 / 192 / 384 / 768 kHz`) — never `44.1 → 192 kHz`.
- **MQT & selectable polyphase FIR presets:** Only engaged when every armed output supports the target rate and 24-bit depth, keeping the filter preset fixed for the session with no mid-track stepping.
- **Psychoacoustic & HP-TPDF dither:** Dedicated **44.1 kHz & 48 kHz 9th-order Wannamaker** psychoacoustic noise shaping for 16-bit output (with 3rd-order ultrasonic shaping at 88.2 / 96 kHz, both in DSP and in the non-DSP HAL software-volume path), and 64-bit HP-TPDF for 24/32-bit output.

### Local File Library & Gapless Playback
- **Native lossless decoders:** Gapless playback for **FLAC, WAV, AIFF, ALAC, DSD (`.dsf`/`.dff`), and CUE sheets** with queue, playlists, search, embedded/fetched cover art, single-pass downsampled Now Playing artwork, and memory-mapped SQLite (`WAL` + `FTS5` + `COLLATE NOCASE` indexes).
- **ReplayGain:** Track / Album / Auto modes with clipping prevention, selectable from the Library toolbar popover.

### DSD Playback (DoP 1.1 & DSD → PCM)
- **Native DoP 1.1 passthrough:** Bit-exact DSD64 / DSD128 / DSD256 delivery to DSD-capable USB DACs when DSP is off.
- **DSD → PCM decimation:** High-quality L1D-tiled linear-phase or minimum-phase FIR decimation with configurable **Low-Pass Cutoff** (`Auto` / `24` / `30` / `50` / `70 kHz`) and **DSD Gain** (`0` / `+3` / `+6 dB`) under **Outputs → DSD**. When DSP is on, `DSDDecimator` decodes at unity `0 dB` into 32-bit `int32` for unclipped headroom and applies DSD gain live in 64-bit float alongside ReplayGain and PEQ trim.

### PEQ, OPRA, Crossfeed, Equal-Loudness & Convolution
- **Source-rate EQ & headphone profiles:** Parametric EQ, Graphic EQ (**Min / Linear** Type-I odd-length symmetric FIR using cached `FFTSetupD`, zero-phase real IFFT, and L1D-tiled partitioned FFT convolution), and built-in [OPRA](https://github.com/opra-project/OPRA) headphone profiles (CC BY-SA 4.0) applied *before* any upsampling. Toggling **Linear** preserves your matched headphone profile.
- **75%-overlap stereo-linked MQT HPSS:** Improved harmonic/percussive transient separation with live stereo-linked `max(L, R)` energy detection.
- **2nd-order critically damped Crossfeed:** Meier-style `Q = 0.5` (12 dB/oct) head-shadow crossfeed (**Subtle**, **Natural**, **Speaker**) with fractional-sample Lagrange delay.
- **4-band ISO 226:2023 Equal-Loudness:** Dynamic low-volume bass, presence, and treble compensation with configurable **Reference Level** and **Strength**.
- **3 Hz DC blocker & adaptive ≥1.4 MHz True-Peak Limiter:** Passband-normalized 64-bit NEON sub-sonic DC blocker ahead of the oversampled True-Peak Limiter so vinyl/vintage DC offsets never waste headroom.
- **Single-stage 64-bit software volume & L/R balance:** When DSP is on with software volume, attenuation and full-range L/R balance (`-50 … +50`) run in 64-bit float inside DSP (fixed-point dB encoding, true digital silence at mute/0%, 20 ms linear ramp, single quantization pass — no double-dithering). Non-DSP software volume also supports 64-bit L/R balance (keeping bit-exact bypass when centered at 100%) and 16-bit Wannamaker shaping.
- **Live partitioned FFT convolution (`Import IR…`):** Load a WAV, AIFF, or FLAC impulse response (up to 65,536 taps stereo) running partitioned FFT on the live engine with automatic peak headroom auto-trim on import.
- **Live A|B & ABX comparison:** Parallel-pipeline switching across **PEQ, Crossfeed, and Filter**, plus a 32-bit lossless **Hold** reference (honoring active DSP software volume and balance).

### Profiles & Full-Settings Inspector
- **Top-level Profiles panel & Settings (`⌘,`) → Profiles tab:** Save, apply, rename, duplicate, rebind, delete, and export/import profiles as JSON — bound per DAC / renderer or kept portable.
- **Central `ProfileSettingsRegistry` & Inspector dialog:** Covers audio, engine, and UI settings organized by Area → Sub-Area with live-diff badges (`Differs from live`), search, and **Copy Summary**.

### Time-Aligned Analyser, Meters & Diagnostics
- **Single-command-buffer Metal FFT & VU meters:** Batched across all visible layers per vsync tick with configurable **Auto / 30 / 60 / 120 Hz** refresh (capped to your display's refresh rate), **RMS** or **LUFS (ML / SL)** scaling, `BS.1770-4` 4× True Peak, Crest factor, and Clip counts.
- **Latency-aligned traces:** When DSP is active, the **Source** trace is delayed by DSP latency to align with the DSP output; **Hold** captures pre-PEQ Source, **PEQ** shows post-PEQ Source, and **Solo Δ** shows `Hold − DSP Unshaped` (the exact difference DSP made).
- **Precision markers & export:** `−96.33 dBFS` (16-bit), `−120.41 dBFS` (20-bit), and `−144.49 dBFS` (24-bit) noise-floor lines, collapsible **Compare** bar, and CSV / PNG export.
- **Source-aware Diagnostics:** Full pipeline inspector covering Apple Music, Local Library, and DSD/DoP with live Path verdict, `File / Library` log filtering, and real-time Limiter GR, Loudness, and PEQ group-delay telemetry.

### Exclusive USB DAC, DLNA & Volume Safety
- **Outputs:** Exclusive **Local DAC** mode, **Local renderer** (HTTP stream to the same DAC), and **Remote renderer** (LAN DLNA, runnable alongside Local DAC with automatic **PipeCeiling** capability capping to the least capable armed sink), plus dedicated **Outputs → DSD** and **Outputs → Sync** (A/V sync offset) sections.
- **Always-24 / Always-32 Handoff:** Optional sink-only widening (`Auto / 16 / 24 / 32`) so 16-bit and 24-bit playlist changes stay in an `int32` ring without rebuilding.
- **Volume safety:** New DACs default to **Software** volume with a **40%** ceiling (`40% / 60% / 80% / 100%` selectable) and per-DAC **USB** hardware volume memory. Optional PEQ headroom recovery uses DAC hardware volume instead of digital gain.

### Notes & Artwork
- Click the album artwork to open release-matched liner notes and credits from MusicBrainz, Fanart.tv, and Deezer (with **Wrong** / **Looks right** feedback controls).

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
| **DSP \| noop** | Whole-number `L ∈ {2, 4, 8, 16}` polyphase FIR + Source-rate PEQ, or an identity `noop` hop when off — keeping the exact same topology either way. |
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
- [dr_flac](https://github.com/mackron/dr_libs) — single-header FLAC decoder by David Reid (`MIT-0` / Public Domain).
