# Naming conventions

One convention per language, chosen from what the tree already does most. Layout (which folder a file lives in) is [`source-layout.md`](source-layout.md); this page is how things are named.

**Lock:** [`scripts/check-naming.py`](../scripts/check-naming.py), run by `./scripts/test.sh` before `xcodebuild` (so CI fails on a new violation). The script self-tests the rule snippets first, then walks the tree. Run it directly on any machine with Python 3:

```sh
./scripts/check-naming.py            # self-test + check
./scripts/check-naming.py --list     # every current violation, with file:line
./scripts/check-naming.py --self-test
```

A violation fails the run. Rename the symbol. There is no grandfather list.

[`scripts/filesplit-caps.txt`](../scripts/filesplit-caps.txt) is the universal file-length ceiling table, enforced by [`scripts/check-filesplit-caps.py`](../scripts/check-filesplit-caps.py) (Swift `file_length` equivalent and the C/C++ cap script). Every Swift / C / C++ source under `Quantap/` and `QuantapTests/` must stay ≤ `DEFAULT_CAP` (800), with zero grandfather rows. [`scripts/periphery-report.sh`](../scripts/periphery-report.sh) + [`scripts/check-periphery-baseline.py`](../scripts/check-periphery-baseline.py) enforce `0 / 0` unused symbols as a hard gate in `./scripts/local-ci.sh`. There is no type-body budget table. SwiftLint / SwiftFormat / clang-format / clang-tidy / cppcheck ([`scripts/check-swift-style.sh`](../scripts/check-swift-style.sh), [`scripts/check-cxx-style.sh`](../scripts/check-cxx-style.sh)) do not own naming or file length — leave those ratchets here.

## Acronyms (every language)

An acronym is **ALL CAPS** inside an identifier and **all lowercase** when it starts a lowerCamel name.

| Good | Bad |
| --- | --- |
| `DSPBlock`, `isDSPEnabled`, `dspEnabled` | `DspBlock`, `isDspEnabled` |
| `samplePCMMix`, `pcmRing` | `samplePcmMix` |
| `kLUFSGatingBlocks`, `mFFTSize` | `kLUFSGatingBlocks`, `mFFTSize` |

Checked list: ABL AE ASBD AUHAL CPU CSV DAC DIDL DMR DSP EQ FFT FIR GPU HAL HID HPSS HTTP ID IO IR JSON LAN LSB LUFS MPSC PCM PEQ PNG RMS RT SOAP SOS SSDP TCC TPDF UI UID URI URL USB UUID VU WAV XML.

These are **words**, not acronyms: `Tap` (never `TAP` in an identifier — the chrome string “TAP” is fine), `Hz`, `Db` (decibel), `Ms`, `Ns`, `Neon`. `DB` means database or a brand (`AudioDB`). `SRC` is the sample-rate converter; spell a source `source`, not `Src` (not machine-checked: `src` is also a common pointer name).

## C ABI — everything Swift sees through `Quantap-Bridging-Header.h`

| Kind | Rule | Example |
| --- | --- | --- |
| Function | `quantap_<module>_<words>`, lowercase snake_case | `quantap_tap_path_create` |
| HAL / AU callback | `quantap<Name>` + `IOProc` / `AURender` / `RenderCallback` / `IOCallback` / `Consume` | `quantapTapIOProc`, `quantapLocalDACAURender` |
| Opaque handle | `typedef struct QuantapFooBar QuantapFooBar;` — functions taking it as the first argument start `quantap_foo_bar_` | `QuantapDSPRun` → `quantap_dsp_run_start` |
| Type / typedef | `QuantapPascalCase`; the struct tag equals the typedef | `QuantapGridVerdict` |
| Enum constant | `quantap<Module><Value>` lowerCamel | `quantapGridHuntWhyNone` |
| Struct field | lowerCamel | `padZeros` |
| Macro | `QUANTAP_UPPER_SNAKE` | `QUANTAP_SEQLOCK_WRITE` |

snake_case is reserved for the C ABI. Acronym runs lower as one word in the snake form: `QuantapDSPBlock` → `quantap_dsp_block_*`.

## C++ internals (`Quantap/Audio/Native/`)

| Kind | Rule | Example |
| --- | --- | --- |
| Type (`class` / `struct` / `union` / `enum`) | PascalCase, no namespace | `ToneStage`, `LockFreePCMRingBuffer` |
| Function / method | lowerCamel | `packReadySlots`, `applyBlockVerdict` |
| File-local helper | `static` (or an anonymous namespace in a `.cpp`, never in a header) | `static int tapCountLessThan(...)` |
| Constant (`constexpr`, file or class scope) | `kPascalCase` | `kPathFrames` |
| Enumerator | `kPascalCase` | `kSlotEmpty` |
| `class` data member | `mPascalCase` | `mFFTSetup` |
| `struct` data member | lowerCamel | `candidateHz` |

## Swift

| Kind | Rule |
| --- | --- |
| Type, protocol, typealias | PascalCase, no underscores (`#Preview` or `FooPreviews`, not `Foo_Previews`) |
| Function, property, local, enum case | lowerCamel, no underscores (test names too) |
| Private backing store | `_name` |
| Constant | `static let name` — no `k` prefix |
| Math-style single letters | `L`, `R`, `N` allowed for locals |

Persisted strings (UserDefaults keys, `Codable` keys, raw values) keep their stored spelling even when the Swift identifier is renamed.

## Files

| Kind | Rule |
| --- | --- |
| Swift | `PascalCase.swift`; FileSplit pattern `TypeRole.swift`, never `Type+Role` |
| C / C++ | `PascalCase.{c,cpp,h,hpp}` under `Quantap/Audio/Native/` (bridging header excepted) |
| `.h` vs `.hpp` | `.h` must parse as C (C++ only inside `#ifdef __cplusplus`). C++-only headers are `.hpp` (`DSPBlockInternal.hpp`) |
| Header protection | `#pragma once` as the first directive, exactly once per header. Include guards (`#ifndef Stem_h` / `#define Stem_h`, or `Stem_hpp`) are not allowed. Swift bridging headers (`*-Bridging-Header.h`) are exempt from `#pragma once` and must not use it: Clang compiles the bridging header as a main file and reports `#pragma once in main file`. Include guards are still rejected there |
| C++ split | `TypeRole.cpp` beside `Type.h` / `TypeInternal.hpp` |
| C-ABI boundary | `*Bridge.{h,cpp,swift}` names the Swift ↔ C++ C-ABI boundary (`extern "C"` headers/implementations and thin Swift wrappers) |
| Tests | `<Type>Tests.swift` declares one Swift Testing `@Suite` type (`struct` or `final class`) named `<Type>Tests` (at most one test type per file, non-empty; a split file that only adds `extension <Type>Tests` declares none); helpers end in `TestSupport` or `Harness` and declare no suite. Applies to `QuantapTests/` and `QuantapCoreTests/`. `XCTestCase` subclasses and `import XCTest` are violations. Name all test files (Swift and C++ `NativeTests/*Tests.cpp`) after the **subsystem/domain area** they test — never after audits, reviews, `/boost` passes, or cleanup waves (`Audit*`, `Boost*`, `Review*`) |
| Docs | `docs/**/*.md` kebab-case; root `README` / `BUILDING` / `CONTRIBUTING` / `LICENSE` upper case; `architecture.md` |
| Scripts | `scripts/kebab-case.{sh,py,swift,txt}` |

## Cross-language

One concept, one stem. A C handle `Quantap<Stem>`, its functions `quantap_<stem>_*`, the C++ class `<Stem>`, the Swift wrapper `<Stem>` (or a documented domain name), and Swift methods as the verb in lowerCamel (`quantap_pcm_ring_write` → `PCMRingBuffer.write`). The checker enforces the handle prefix; the rest is review.

Production Swift calls each bridged C function from one forwarder on the type that owns the call. That forwarder calls that one C entry. Other production code calls the forwarder. Lock: [`scripts/check-swift-c-calls.py`](../scripts/check-swift-c-calls.py). Inventory: [`docs/swift-c-callsite-convention.md`](swift-c-callsite-convention.md).

All naming rules above (including `quantap_*` / `Quantap*` C ABI prefixes, header C-parseability and header protection (`#pragma once`), no header anonymous namespaces, and one Swift Testing `@Suite` type per `*Tests.swift` file, with no `XCTestCase`) run at zero violations with no grandfather baseline.

## Domain glossary

| Term | Meaning |
| --- | --- |
| `Chrome` | Read-only UI presentation snapshots pushed from Session / C++ into SwiftUI views (`CaptureChrome`, `OutputSinkChrome`, `signalPathChrome`). |
| `Grid` / `Hunt` / `Park` / `Lock` | Sample-rate detection, candidate stepping, parked fallback rate, and locked playback rate ownership (`SessionGridHuntController`, `GridSession`, `HuntPackParkState`). |
| `Tap` / `Hop` / `SourceToSink` / `Pipe` | Core Audio process tap (`Tap`), stage in the live signal chain (`Hop`), end-to-end audio pipeline (`SourceToSink`), and packed PCM transport (`Pipe`). |
| `*Bridge` / `*Presentation` | C-ABI boundary (`extern "C"` shims + thin Swift wrappers) and C++-formatted UI strings/tones/models (distinct from plot/canvas rendering). |
