// swift-tools-version: 6.0
import PackageDescription

private func nativeTarget(
    _ name: String,
    path: String,
    dependencies: [Target.Dependency] = []
) -> Target {
    .target(
        name: name,
        dependencies: dependencies,
        path: path,
        publicHeadersPath: ".",
        cxxSettings: [
            .headerSearchPath(".."),
            .unsafeFlags(["-std=gnu++23", "-fno-fast-math"]),
        ]
    )
}

let package = Package(
    name: "QuantapNative",
    platforms: [.macOS(.v15)],
    products: [
        .library(name: "QuantapSupport", targets: ["QuantapSupport"]),
        .library(name: "QuantapTap", targets: ["QuantapTap"]),
        .library(name: "QuantapDSP", targets: ["QuantapDSP"]),
        .library(name: "QuantapGrid", targets: ["QuantapGrid"]),
        .library(name: "QuantapHAL", targets: ["QuantapHAL"]),
        .library(name: "QuantapControl", targets: ["QuantapControl"]),
        .library(name: "QuantapSourceToSink", targets: ["QuantapSourceToSink"]),
        .library(name: "QuantapSpectrum", targets: ["QuantapSpectrum"]),
        .library(name: "QuantapNetwork", targets: ["QuantapNetwork"]),
        .library(name: "QuantapHost", targets: ["QuantapHost"]),
    ],
    targets: [
        nativeTarget("QuantapSupport", path: "Quantap/Audio/Native/Support"),
        nativeTarget("QuantapGrid", path: "Quantap/Audio/Native/Grid", dependencies: ["QuantapSupport"]),
        nativeTarget("QuantapDSP", path: "Quantap/Audio/Native/DSP", dependencies: ["QuantapSupport"]),
        nativeTarget("QuantapTap", path: "Quantap/Audio/Native/Tap", dependencies: ["QuantapSupport", "QuantapGrid"]),
        nativeTarget("QuantapHAL", path: "Quantap/Audio/Native/HAL", dependencies: ["QuantapSupport"]),
        nativeTarget("QuantapControl", path: "Quantap/Audio/Native/Control", dependencies: ["QuantapSupport", "QuantapHAL"]),
        nativeTarget("QuantapSpectrum", path: "Quantap/Audio/Native/Spectrum", dependencies: ["QuantapSupport"]),
        nativeTarget("QuantapNetwork", path: "Quantap/Audio/Native/Network", dependencies: ["QuantapSupport"]),
        nativeTarget(
            "QuantapSourceToSink",
            path: "Quantap/Audio/Native/SourceToSink",
            dependencies: ["QuantapSupport", "QuantapTap", "QuantapDSP", "QuantapHAL", "QuantapControl"]
        ),
        nativeTarget(
            "QuantapHost",
            path: "Quantap/Audio/Native/Host",
            dependencies: ["QuantapSupport", "QuantapSourceToSink", "QuantapControl"]
        ),
    ],
    cxxLanguageStandard: .gnucxx2b
)
