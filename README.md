# Quantap

**Listen to lossless Apple Music through your local USB DAC or a DLNA renderer on your network — without the macOS system mixer resampling or re-quantizing your audio.**

![Quantap dashboard playing lossless Apple Music through 16× MQT DSP to a USB DAC](docs/media/dashboard.png)

> [!IMPORTANT]
> **Early Alpha — Please Read First**
>
> Quantap is an early alpha focused on local **USB DAC** playback. **DLNA network rendering** is still under active development and needs further real-world soak testing.
>
> I'm sharing Quantap early because it is already useful for USB listening, and feedback and ideas are very welcome.
>
> - **Protect your hearing and gear:** this is alpha software — unexpected volume jumps are rare but possible. Always start with **Software** volume control until you are comfortable with how Quantap behaves, and be extra careful if your DAC has no physical volume knob.
> - **Current test hardware:** Quantap is primarily tested with a **FiiO KA3** using USB hardware volume control.
> - **Recommended DSP preset:** if your DAC supports higher sample rates, try setting DSP to **MQT**.

macOS app for **Apple Silicon** (**macOS 15.0+**). Licensed under [GPL-3.0](LICENSE).

| Guide | What it covers |
| --- | --- |
| **Product & usage** | This README |
| **Build, test & release** | [`BUILDING.md`](BUILDING.md) |
| **How to contribute** | [`CONTRIBUTING.md`](CONTRIBUTING.md) |
| **All documentation** | [`docs/index.md`](docs/index.md) |
| **Architecture (normative)** | [`architecture.md`](architecture.md) |

---

## Why Quantap exists

Apple Music on macOS can stream lossless audio up to **192 kHz / 24-bit**, but getting that audio out of your Mac untouched takes extra care:

- **macOS mixes and resamples by default.** Core Audio's system mixer, system volume, EQ, Sound Check, and shared output devices all sit between Apple Music and your DAC.
- **AirPlay resamples.** Casual network playback does not preserve native sample rates, and a DLNA renderer expects a clean live PCM/WAV stream at a rate it actually supports.
- **Honest upsampling stays in the family.** Multiplying a sample rate should stay in the track's own clock family (`44.1 → 88.2 / 176.4 / 352.8 / 705.6 kHz`, or `48 → 96 / 192 / 384 / 768 kHz`) — never `44.1 → 192 kHz`.

Quantap captures Apple Music's PCM stream directly as **Source**, automatically steers the system mixer to match each track's true sample rate, optionally upsamples by a whole-number factor (`2×`–`16×`), and sends the result exclusively to your USB DAC and/or DLNA renderer.

A typical session takes seconds: open **Apple Music** on a lossless album (with Music's volume at **100%**), choose **Local DAC** or a renderer in Quantap, and click **Start**. Quantap hunts for the track's true sample rate, locks once it proves 16-bit or 24-bit integrity, and begins playing cleanly.

---

## How Apple Music streams behave

Apple Music doesn't always deliver the exact Hi-Res stream you selected in settings. Quantap's hunt and integrity display reflect what Music actually sends:

- **Bandwidth drops:** If your connection or Mac can't sustain Hi-Res bandwidth, Music may fall back to **Lossy** or to a **lower lossless rate** (such as 44.1 or 48 kHz). Quantap will not play lossy audio as lossless — it keeps hunting for a clean lossless stream. Standard 44.1 / 48 kHz lossless plays normally, and if Music later steps up to Hi-Res, Quantap can hunt and lock the higher rate.
- **Track starts and gapless transitions:** Music sometimes sends non-exact PCM for a brief moment at the start of a track. Quantap normally filters that out and plays only proven exact audio. Across a **gapless** transition, there is a split-second handoff where Quantap lets audio pass continuously so you don't hear a gap, even though integrity isn't bit-exact for that instant.
- **Animated album artwork:** When Music is in the foreground on an album page with animated artwork, macOS can occasionally glitch or stall the audio feed (observed on Def Leppard's *Hysteria*). Keeping Music in the background, using the Mini Player, enabling **Low Power Mode**, or turning on **Reduce Motion** in **System Settings → Accessibility → Motion** keeps artwork still and the audio feed clean.

### Audio integrity labels

| Label | What it means |
| --- | --- |
| **Bit-perfect (16-bit)** | All 16 bits are recovered bit-for-bit. Core Audio rounding is automatically corrected so the output matches Music's PCM identically. |
| **Bit-direct (24-bit)** | The upper 22 of 24 bits are recovered identically. The lowest two bits can vary by `±1–2 LSB₂₄` from Core Audio's float rounding on louder passages — roughly `±0.000004 dB` (`~−132.5 dBFS`), well below human hearing and DAC thermal noise. |

*Dolby Atmos / Spatial Audio is not supported.*

---

## Getting started

### Requirements

- **Apple Silicon Mac** running **macOS 15.0 or later**
- **Apple Music** playing a lossless track (volume at **100%**, EQ & Sound Check off)
- A **2-channel loopback audio driver** set as macOS's default Sound Output (see below)
- Optional: a **USB DAC** and/or a **DLNA renderer** on your local network

### First-launch permissions

The first time you open Quantap, macOS asks for three permissions:

1. **Automation (Apple Music)** — lets Quantap read Music's lossless, Atmos, and Sound Check settings so it can warn you if anything would alter your audio.
2. **Microphone** — required by macOS for Quantap to open your USB DAC for audio output.
3. **System Audio Recording** — lets Quantap capture Apple Music's playback stream directly.

Grant these once when prompted. Note that when you install a new ad-hoc build, macOS treats it as a new binary and may ask once again.

### System mixer setup (BlackHole 2ch)

Quantap taps Apple Music's audio before it reaches your speakers or DAC. However, Apple Music still decides what sample rate to output based on your Mac's **System Output** device — so setting System Output to a clean virtual loopback device lets Quantap steer Music's clock automatically *and* keeps macOS system alerts out of your speakers.

**Recommended:** Install [BlackHole 2ch](https://existential.audio/blackhole/):

```bash
brew install --cask blackhole-2ch
```

Reboot after installing, then open **System Settings → Sound** and set **Output** to **BlackHole 2ch**.

### Quick start

1. Open **Apple Music**, set its volume slider to **100%**, and start playing a lossless track.
2. In Quantap, arm **Local DAC**, **Local renderer**, and/or **Remote renderer**.
3. Click **Start**. Quantap walks **Mix → Cadence → Play** (or **Step** to the next candidate rate) and locks onto the track.
4. Click **Stop** to close playback ingest while keeping Source monitoring and VU meters active.

---

## Outputs

| Output | How it works |
| --- | --- |
| **Local DAC** | Plays directly to your USB DAC in exclusive mode. No network streaming. |
| **Local renderer** | Serves a local HTTP stream and plays it to the same DAC (cannot be combined with Local DAC exclusive mode). |
| **Remote renderer** | Discovers a DLNA renderer on your LAN and can run alongside **Local DAC**. When both are armed, Quantap automatically caps the stream to what the *least capable* output supports. |

Network playback defaults to a live **WAV** stream (paced in real time, non-seeking), with raw PCM as an option.

---

## Optional DSP & EQ

- **Off:** Passes Source audio straight through without upsampling (bit-perfect / bit-direct).
- **Upsampling (On):** Whole-number upsampling (`2×`, `4×`, `8×`, `16×`) engaged only when every armed output supports the higher rate and 24-bit depth. The filter preset stays fixed for the session so there is never mid-track stepping.
- **PEQ / Curves:** Source-rate Room and Headphone EQ applied *before* any upsampling, with **Live / Preset / Bypass** modes and **A|B & ABX** parallel-pipeline comparison (covering **PEQ, Crossfeed, and Filter**, plus a 32-bit lossless **Hold** reference). Includes built-in [OPRA](https://github.com/opra-project/OPRA) headphone profiles (CC BY-SA 4.0).
- **Impulse Response (Import IR…):** Load a WAV, AIFF, or FLAC impulse response as an exclusive Curve engine (replaces PEQ / OPRA / Graphic EQ rather than stacking).
- **Dither & Noise Shaping:** Includes a **Psychoacoustic** dither option (3rd-order F-weighted noise shaping), automatically safety-gated to 16-bit output at 44.1 / 48 kHz with bit-identical fallback to HP-TPDF shaped at 24/32-bit or above 48 kHz.

---

## Analyser & meters

The built-in spectrum analyser and meters are grouped into three clean sections:

- **Display:** Window function, Slope, Smoothing, and Averaging.
- **Scale:** Meter mode (RMS or LUFS ML / SL), Noise Floor, and Zoom.
- **Plot:** Hold trace, Reset, and Export (CSV / PNG) alongside the live FFT readout.

Beneath the legend sits a live summary line showing **RMS / LUFS**, **True Peak** (`BS.1770-4 4×`), **Crest factor**, and **Clip** counts. Even when a stage's VU bar or hop card is hidden, a small status dot shows live signal activity at a glance (green, orange above `−6 dBFS`, red above `−1 dBFS`).

- **Time-aligned traces:** Every trace represents the same moment in audio. When DSP is active, the **Source** trace is delayed by DSP latency so it lines up with the DSP output. **Hold** captures pre-PEQ Source; **PEQ** shows post-PEQ Source; **Solo Δ** shows `Hold − DSP Unshaped` (the exact difference DSP made).
- **Legend chips:** Click **Peak** to cycle `Off → Peak (1.7 s hold) → Max (all-time)`, and click the channel chip to cycle `L+R → L → R → L&R → L−R`.
- **Refresh rate:** Under **Setup → Settings**, **VU and spectrum refresh** lets you choose **Auto**, **30**, **60**, or **120 Hz** (capped to your display's refresh rate).
- **Bit floors & Compare:** Quiet gutter markers at **−96.33 dBFS (16-bit)**, **−120.41 dBFS (20-bit)**, and **−144.49 dBFS (24-bit)** let you see the noise floor at a glance, and the collapsible **Compare** bar lets you inspect any two lanes side by side.

For the math behind trace alignment and binning, see [`docs/analyser-align-bin.md`](docs/analyser-align-bin.md).

---

## Volume & safety

- **Software volume first:** New or unfamiliar DACs always start in **Software** volume mode so a device can never jump in at 100% hardware gain. Quantap remembers **USB** vs **Software** mode per DAC.
- **Volume cap:** Set a safety ceiling of **40%**, **60%**, **80%**, or **100%** beside the Software/USB toggle (defaults to **40%**; **Reset to defaults** restores **25%** volume and a **40%** cap).
- **Optional DAC headroom bump:** In PEQ Setup (off by default), when using USB volume and your PEQ curve sits below `0 dB`, Quantap can recover that headroom using the DAC's own hardware volume control instead of digital gain.
- Keep **Apple Music's** own volume slider at **100%**.

---

## Notes & artwork

Clicking the album artwork opens the **Notes** window with track background and credits from MusicBrainz, Fanart.tv, Deezer, and related sources. Packaging art is strictly matched to the playing release so unrelated sleeves never mix. If an image or section looks wrong, use **Wrong** / **Looks right** to hide or confirm it for that release.

## About Quantap

Open **About Quantap** from the Apple menu to view the version (`Version x.y.z α (commit)`), license terms, OPRA credits, and **Buy Me a Coffee** link. Closing the About window never quits the app.

---

## Live Signal Path & architecture

The **Live Signal Path** at the top of the Dashboard shows the complete chain from **Music → Mix → Source → Egress → Sink → Volume** (and includes the blue **DSP** hop whenever DSP is active and attached).

- **Green** means proven and clean; **amber** flags software volume; **red** warns when Music's own settings (such as EQ, Sound Check, or low volume) interfere with a clean Source.
- **Neutral** during rate hunting prevents false greens; **proving** appears briefly after a seek until a fresh clean window confirms the grid.

### Audio pipeline

![Audio pipeline](docs/diagrams/audio-pipeline.svg)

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

### Screenshots

On-device screenshots are tracked in [`docs/field-checklist.md`](docs/field-checklist.md); the remaining placeholder tiles in [`docs/media/`](docs/media/) will be replaced as additional field captures land:

| Capture | Preview | What it shows |
| --- | --- | --- |
| Dashboard & hop cards | ![Dashboard & hop cards](docs/media/dashboard.png) | Live Signal Path row and hop cards at clean lock |
| Analyser (Source vs DSP) | ![awaiting capture](docs/media/placeholder-analyser.svg) | Aligned Source, DSP Shaped, and Unshaped traces |
| Local DAC + remote DLNA | ![awaiting capture](docs/media/placeholder-outputs.svg) | Both sinks armed under PipeCeiling |
| Grid hunt Play | ![awaiting capture](docs/media/placeholder-hunt.svg) | Mix → Cadence → Play progression |

---

## Capabilities at a glance

| Feature | Summary |
| --- | --- |
| **Source capture** | Core Audio process tap on Apple Music at native Mix clock; grid vote classifies 16-bit vs 24-bit integrity. |
| **Grid hunt** | Automatic `Mix → Cadence (±2%) → Play\|Step` rate matching. |
| **DSP upsampling** | Optional whole-number `2× / 4× / 8× / 16×` FIR upsampling when all armed sinks allow it; `noop` identity hop when off. |
| **PEQ & Convolution** | Source-rate PEQ, OPRA headphone profiles, Graphic EQ, or exclusive imported Impulse Response (`.qir`). |
| **Outputs** | Local DAC (exclusive), Local renderer, Remote DLNA renderer — capped to the least capable armed sink. |
| **Volume & safety** | Software volume default, `40% / 60% / 80% / 100%` cap, per-DAC USB mode memory, optional PEQ headroom DAC bump. |
| **Always-24 / Always-32** | Optional sink-only widening (`Auto / 16 / 24 / 32` under Source **Handoff**) so 16/24-bit playlist changes stay in an `int32` ring without rebuilding. |

**Not in scope yet:** Dolby Atmos / Spatial Audio; long-running `> 2 GiB` unknown-length WAV soak testing on Signature Rendu SE.

---

## Glossary

### Source vs TAP

In the app UI, the capture path is always called **Source**. In code and older diagrams you may still see **TAP** (referring to Core Audio's process tap).

| Term | Where you see it | Meaning |
| --- | --- | --- |
| **Source** | Dashboard, hop cards, **Handoff**, spectrum **Hold** | Apple Music's captured PCM stream. |
| **Source Out** | Grid-vote hop card | 16-bit / 24-bit integrity vote on the Source stream. |
| **Source×L** | Grid / DSP UI | Source sample rate multiplied by integer `L`. |
| **TAP** (in UI) | DSP filter copy only | Number of **FIR filter taps** (e.g., `255` or `39` taps) — never the capture path. |
| **TAP** (in code) | Native C++ / internal docs | Core Audio process tap (`CATap`) plumbing. |

### Playback & hunt terms

| Term | Meaning |
| --- | --- |
| **Grid** | Sample-rate and `16\|24`-bit integrity domain (sliding classifier, hunt, lock). |
| **Cadence** | Post-`Mix Set` wall-clock IOProc measurement (`±2%` around candidate rate). |
| **Lock** | Hunt has proven rate and bit depth; playback may open cleanly. |
| **Soft keep** | Lock-owned track transition that stays locked without muting or wiping. |
| **Hard leave** | Proven rate/grid mismatch sequence: mute → stop fan-out → wipe → gate. |
| **Wipe** vs **Silence** | **Wipe** empties the play ring; **Silence** sends zeros while keeping ring PCM intact. |
| **Claim** | DAC read/play cursor on the PCM ring (`mConsumed ≤ mClaim ≤ mWrite`). |

---

## Related projects

Other great macOS projects in the Apple Music lossless and EQ space:

- [LosslessSwitcher](https://github.com/vincentneo/LosslessSwitcher)
- [Choritsu](https://github.com/jcongaku/apple-music-lossless-eq)
- [Lurar](https://github.com/anmolbyte/lurar)
- [CoreEQ](https://github.com/AndreyPudov/core-eq)

---

## License

Copyright (C) 2026 cpm-code. Quantap is free software licensed under the GNU General Public License v3.0 ([`GPL-3.0-only`](LICENSE)).
