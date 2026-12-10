# Contributing to Quantap

Official Quantap releases are published here as tagged release snapshots from private development; day-to-day development and pull requests do not happen against this repository.

## Building and testing from source

1. **Prerequisites & build:** Follow [`BUILDING.md`](BUILDING.md) to install prerequisites (`xcodegen`, `swiftlint`, `swiftformat`, `clang-format`, `cppcheck`, `llvm`), open `Quantap.xcodeproj`, and run `./scripts/local-ci.sh`.
2. **Architecture:** Read [`architecture.md`](architecture.md) for the Design A boundary:
   - **C++** owns audio processing, timing, real-time paths, data production, and all audio/session gates (hunt, lock, mute, listen, play path, device and rate decisions).
   - **Swift** owns UI chrome, `AppSettingsStore` settings persistence, and UI-only presentation.
3. **Layout & naming:**
   - Source tree layout and `TypeRole` file splitting: [`docs/source-layout.md`](docs/source-layout.md).
   - C ABI / C++ / Swift identifier rules: [`docs/naming-conventions.md`](docs/naming-conventions.md).
   - When adding or moving files locally, regenerate `Quantap.xcodeproj` with `./scripts/generate-xcodeproj.sh` and format with `./scripts/format-sources.sh`.
4. **Tests:** Read [`docs/testing.md`](docs/testing.md). Pure-Swift types belong in `QuantapCore` with hostless tests in `QuantapCoreTests`.

## Reporting issues

If you hit a bug on a published release, open an issue with your macOS version, Quantap version (`About Quantap`), audio output device (USB DAC or DLNA renderer), and steps to reproduce. All maintained documentation is indexed in [`docs/index.md`](docs/index.md).
