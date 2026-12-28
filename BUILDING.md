# Building Quantap

Product overview and usage live in [`README.md`](README.md). This guide covers cloning, building, running tests, formatting, versioning, and cutting releases.

## Requirements

- **Apple Silicon Mac**, **macOS 15.0+**
- **Xcode** (full Xcode app — not Command Line Tools alone)
- **Apple Music** for live playback runs
- A **2-channel loopback driver** (such as [BlackHole 2ch](https://existential.audio/blackhole/)) set as macOS Sound Output
- Optional: **USB DAC** and/or **DLNA renderer** on your LAN
- **Homebrew tools** for formatting, linting, project generation, and local CI:

```bash
brew install swiftlint swiftformat clang-format cppcheck llvm xcodegen
```

> **Note:** `llvm` (`clang-tidy`) is keg-only. Keep **Apple clang** first on `PATH` (`/usr/bin` ahead of Homebrew `llvm`) so native C++ tests build with Apple Clang. Style scripts invoke Homebrew `llvm` tools directly.

---

## Clone and run (Xcode)

> **Ad-hoc signing:** Quantap is ad-hoc signed with no Developer Team, App Store target, or notarized distribution. Downloaded `.app` bundles require **right-click → Open** on first launch.

1. Clone `main`.
2. Open `Quantap.xcodeproj` in Xcode (generated from [`project.yml`](project.yml) via `./scripts/generate-xcodeproj.sh`).
3. Select the **Quantap** scheme and **My Mac** destination.
4. Choose **Product → Run** (`⌘R`).

On first launch, grant **Automation** (Apple Music), **Microphone** (Local DAC), and **System Audio Recording** (Source) while Quantap is idle. A new ad-hoc binary identity creates a fresh TCC client.

To build from the terminal:

```bash
sudo xcode-select -s /Applications/Xcode.app/Contents/Developer
xcodebuild -project Quantap.xcodeproj -scheme Quantap -configuration Debug \
  -destination 'platform=macOS' -derivedDataPath build/DerivedData-dev build
```

> Use a dedicated `-derivedDataPath` (not the default live path) when building from the terminal so you don't invalidate the running app's ad-hoc TCC identity.

---

## Regenerating the Xcode project & formatting

- **Xcode project:** `Quantap.xcodeproj` is generated declaratively from [`project.yml`](project.yml). Whenever you add, move, or remove source files or build settings, run:

  ```bash
  ./scripts/generate-xcodeproj.sh
  ```

- **Formatting:** Format all Swift and C/C++ sources in place (using [`.swiftformat`](.swiftformat) and [`.clang-format`](.clang-format)) with:

  ```bash
  ./scripts/format-sources.sh
  ```

- **Modular Native C++23 build:** Compile all 11 Native C++23 domain static archives (`libquantap_<Domain>.a`) independently with:

  ```bash
  ./scripts/build-native-modules.sh
  ```

---

## Tests & local CI

All automated gates run unsigned without live TCC, Music, or DAC hardware:

- **Quick gate suite:** `./scripts/test.sh`
- **Full local CI + report:** `./scripts/local-ci.sh` (writes a dated `REPORT.md` and per-stage logs under `build/style-report/`, gitignored; set `QUANTAP_LOCAL_CI_SKIP_XCTEST=1` to skip the XCTest phase).

### What the gates check

- **Policy & structure scripts:**
  - Naming conventions (`scripts/check-naming.py` — [`docs/naming-conventions.md`](docs/naming-conventions.md))
  - Swift→C call-site ownership (`scripts/check-swift-c-calls.py`) and generated bridge drift (`scripts/gen-swift-c-bridge.py --check`)
  - Swift HAL/network/vDSP bypass ban (`scripts/check-swift-hal-bypass.py`)
  - No source-grep tests (`scripts/check-no-source-grep-tests.py`)
  - File-length caps (`scripts/check-filesplit-caps.py` — 800-line ceiling) and `PartN` peel ban (`scripts/check-no-partn-peels.py`)
  - Xcode target membership (`scripts/check-xcode-target-membership.py`) and `SWIFT_TREAT_WARNINGS_AS_ERRORS` (`scripts/check-swift-warnings-as-errors.py`)
  - RT no-alloc / no-lock contract (`scripts/check-rt-contract.py`, `scripts/check-nslock-off-rt-paths.py`)
  - Session ownership, source boundary, concurrency escapes, and testing inventory (`scripts/check-session-ownership.py`, `scripts/check-source-boundary.py`, `scripts/check-swift-concurrency-escapes.py`, `scripts/check-testing-inventory.py`)
  - Privacy & git identity preflight (`scripts/check-privacy-preflight.py`)
- **Style & static analysis (strict):**
  - [`scripts/check-swift-style.sh`](scripts/check-swift-style.sh) (`swiftlint --strict` + `swiftformat --lint`)
  - [`scripts/check-cxx-style.sh`](scripts/check-cxx-style.sh) (`clang-format --dry-run -Werror`, `clang-tidy` via `compile_commands.json`, `cppcheck --enable=warning`)
- **Test suites:**
  - Native C++23 policy, ASan, TSan, RTSan (`QUANTAP_NATIVE_RTSAN=1`), parser fuzzer smoke (`scripts/fuzz-parsers.sh`), and deadline suites (`scripts/run-native-cpp-tests.sh`)
  - `QuantapCoreTests` (hostless pure-Swift package/framework tests) and `QuantapTests` (`TEST_HOST` → `Quantap.app`, using isolated `AppSettingsStore.defaults` suite `com.quantap.app.xctest` and loopback-only test sockets so CI triggers zero macOS permission prompts)
- **Hard gate in `local-ci.sh`:** [`scripts/periphery-report.sh`](scripts/periphery-report.sh) + [`scripts/check-periphery-baseline.py`](scripts/check-periphery-baseline.py) (`0 / 0` unused symbols). SonarQube for IDE / SonarLint is IDE-only (or optional `QUANTAP_SONAR_SCAN=1` with a local SonarQube server).

Details on test targets, harnesses, and how to add tests: [`docs/testing.md`](docs/testing.md).

---

## Repo layout

| Path | What it holds |
| --- | --- |
| `Quantap/` | Main macOS app (SwiftUI + `Audio/Native` C++23 DSP/HAL/control) — [`docs/source-layout.md`](docs/source-layout.md) |
| `QuantapCore/` | Pure-Swift core types and policies (`LockedBoundedCache`, `QuantapCorePanelOrder`) |
| `QuantapTests/` | App-hosted Swift Testing suite mirroring `Quantap/` domains |
| `QuantapCoreTests/` | Hostless Swift Testing suite for `QuantapCore` |
| `project.yml` | Declarative XcodeGen spec for `Quantap`, `QuantapCore`, `QuantapTests`, and `QuantapCoreTests` |
| `architecture.md` | Normative overview (Design A, stages, module map, clocks, threads, Allow-once) |
| `Quantap/Audio/Native/Support/PolicyTables.cpp` | Allow-once matrix (`quantap_allow_once_permits` / `requires`) and core policy tables |
| `docs/` | User guides and technical reference — [`docs/index.md`](docs/index.md) |
| `scripts/` | Project generation, formatting, CI gates, version bump, and release helpers |

---

## Versioning

A **release is a tag on `main`**: `vMAJOR.MINOR.REVISION` (for example `v0.1.1`). That string is `CFBundleShortVersionString`, and `CFBundleVersion` is the monotonically increasing `REVISION`. **About Quantap** displays `Version 0.1.1 α (<commit>)`.

| Piece | Meaning |
| --- | --- |
| `MAJOR` | Release generation |
| `MINOR` | Feature/fix update within that generation |
| `REVISION` | Monotonic build counter (never resets) |
| `maturity` | `α` / `β` / `gold` via `./scripts/bump-version.sh` |

`./scripts/bump-version.sh alpha|beta|gold` updates `Quantap/Version.xcconfig`. Keep `Version.xcconfig` uncommitted when iterating locally.

## Release (maintainers)

- `./scripts/release.sh` — print-only tag and version summary.
- `./scripts/release-git-ready.sh` — fast-forward `main` to `origin/main` with `cpm` author; refuses dirty worktrees or a live Quantap process.
- `./scripts/build-release.sh` — builds ad-hoc Release `.app` + DMG under `build/Quantap/<version>/`, commits the build counter as `cpm`, tags `v<version>`, and pushes.
- `./scripts/release-notes.sh` — drafts `notes.md` for `gh release create` (`--repo` defaults to `cpm-code/Quantap`; override with `QUANTAP_GH_REPO`).

---

## Allow-once (TCC) & App Sandbox

- **Live Allow-once:** Live Allow-once checks bind to the running ad-hoc `Quantap.app`. Rebuilding the on-disk bundle while Quantap is running changes its `cdhash` and can re-prompt System Audio Recording — always use an isolated `-derivedDataPath` (or `./scripts/test.sh`).
- **App Sandbox stays off:** `Quantap/Quantap.entitlements` intentionally sets `com.apple.security.app-sandbox` to **false** because Core Audio process taps, exclusive USB DAC hog mode / integer restamp, Apple Events to Music, and LAN UPnP/SSDP/HTTP serving require an unsandboxed host. Do not enable the sandbox as a drive-by change.

## License

[GPL-3.0](LICENSE).
