import AVFoundation
import Foundation

struct MusicPlaybackSnapshot: Equatable, Sendable {
    var losslessEnabled: Bool?
    var streamQuality: MusicAudioQuality?
    var downloadQuality: MusicAudioQuality?
    var atmos: MusicAtmosMode?
    var soundCheck: Bool?
    var eqEnabled: Bool?
    var soundVolume: Int?
    var soundEnhancer: Bool?
    var transitions: Bool?

    var conflicts: [MusicPlaybackConflict] {
        var out: [MusicPlaybackConflict] = []
        if losslessEnabled == false {
            out.append(MusicPlaybackConflict(
                kind: .lossless,
                found: "off",
                want: "on",
                logLine: "Music settings: Lossless audio is off \u{2014} turn it on (Music \u{2192} Settings \u{2192} Playback)"
            ))
        }
        if streamQuality == .highQuality {
            out.append(MusicPlaybackConflict(
                kind: .stream,
                found: "High Quality",
                want: "Lossless",
                logLine: "Music settings: Streaming is High Quality AAC \u{2014} set Lossless or Hi-Res Lossless"
            ))
        }
        if let atmos, atmos != .off {
            out.append(MusicPlaybackConflict(
                kind: .atmos,
                found: atmos.label,
                want: "Off",
                logLine: "Music settings: Dolby Atmos is \(atmos.label) \u{2014} set Off for the stereo master"
            ))
        }
        if soundCheck == true {
            out.append(MusicPlaybackConflict(
                kind: .soundCheck,
                found: "on",
                want: "off",
                logLine: "Music settings: Sound Check is on \u{2014} turn it off (alters Source)"
            ))
        }
        if soundEnhancer == true {
            out.append(MusicPlaybackConflict(
                kind: .soundEnhancer,
                found: "on",
                want: "off",
                logLine: "Music settings: Sound Enhancer is on \u{2014} turn it off (Music \u{2192} Settings \u{2192} Playback)"
            ))
        }
        if transitions == true {
            out.append(MusicPlaybackConflict(
                kind: .transitions,
                found: "on",
                want: "off",
                logLine: "Music settings: Song Transitions (Crossfade / AutoMix) is on \u{2014} turn it off (Music \u{2192} Settings \u{2192} Playback)"
            ))
        }
        if eqEnabled == true {
            out.append(MusicPlaybackConflict(
                kind: .eq,
                found: "on",
                want: "off",
                logLine: "Music settings: EQ is on \u{2014} turn it off"
            ))
        }
        if let soundVolume, soundVolume < 100 {
            let found = "\(soundVolume)%"
            out.append(MusicPlaybackConflict(
                kind: .volume,
                found: found,
                want: "100%",
                logLine: "Music settings: volume is \(found) \u{2014} set 100 so Music does not quantize"
            ))
        }
        return out
    }

    var controlsVerified: Bool {
        soundVolume != nil && eqEnabled != nil
    }

    var looksConfirmedLossless: Bool {
        losslessEnabled == true
            && streamQuality != .highQuality
            && atmos == .off
            && soundCheck != true
            && soundEnhancer != true
            && transitions != true
            && eqEnabled == false
            && soundVolume == 100
    }

    var looksConfirmedHiRes: Bool {
        looksConfirmedLossless && streamQuality == .hiResLossless
    }
}

extension MusicPlaybackSnapshot {
    static func fromPlist(_ dict: [String: Any]) -> MusicPlaybackSnapshot {
        func bool(_ key: String) -> Bool? {
            switch dict[key] { case let v as Bool: v; case let v as NSNumber: v.boolValue; default: nil }
        }
        func int(_ key: String) -> Int? {
            switch dict[key] { case let v as Int: v; case let v as NSNumber: v.intValue; default: nil }
        }
        func quality(_ key: String) -> MusicAudioQuality? {
            guard let raw = int(key) else { return nil }
            if raw == 30 { return .hiResLossless }
            return MusicAudioQuality.knownCase(raw)
        }
        let lossless = bool("losslessEnabled")
        return MusicPlaybackSnapshot(
            losslessEnabled: lossless,
            streamQuality: quality("preferredStreamPlaybackAudioQuality") ?? (lossless == true ? .highQuality : nil),
            downloadQuality: quality("preferredDownloadAudioQuality"),
            atmos: int("preferredDolbyAtmosPlaySetting").flatMap { MusicAtmosMode.knownCase($0) },
            soundCheck: bool("optimizeSongVolume"),
            eqEnabled: bool("eqEnabled"),
            soundVolume: nil,
            soundEnhancer: bool("soundEnhancerEnabled") ?? (dict.isEmpty ? nil : false),
            transitions: bool("TransitionsEnabled") ?? bool("crossfadeEnabled") ?? bool("crossFadeEnabled")
        )
    }

    func merging(volume: Int?, eqEnabled: Bool?) -> MusicPlaybackSnapshot {
        var copy = self
        if let volume { copy.soundVolume = volume }
        if let eqEnabled { copy.eqEnabled = (copy.eqEnabled == true) || eqEnabled }
        return copy
    }

    func preservingControls(from previous: MusicPlaybackSnapshot?) -> MusicPlaybackSnapshot {
        guard let previous else { return self }
        var copy = self
        if copy.soundVolume == nil { copy.soundVolume = previous.soundVolume }
        if copy.eqEnabled == nil { copy.eqEnabled = previous.eqEnabled }
        return copy
    }
}

enum MusicPlaybackSettings {
    static let domain = "com.apple.Music"
    private static let plistKeys: [String] = [
        "losslessEnabled",
        "preferredStreamPlaybackAudioQuality",
        "preferredDownloadAudioQuality",
        "preferredDolbyAtmosPlaySetting",
        "optimizeSongVolume",
        "eqEnabled",
        "soundEnhancerEnabled",
        "TransitionsEnabled",
        "crossfadeEnabled",
        "crossFadeEnabled",
    ]

    static func readPlist() -> [String: Any] {
        CFPreferencesAppSynchronize(domain as CFString)
        let keys = plistKeys as CFArray
        var merged: [String: Any] = [:]
        if let any = CFPreferencesCopyMultiple(keys, domain as CFString, kCFPreferencesCurrentUser, kCFPreferencesAnyHost) as? [String: Any] {
            merged.merge(any) { _, new in new }
        }
        if let host = CFPreferencesCopyMultiple(keys, domain as CFString, kCFPreferencesCurrentUser, kCFPreferencesCurrentHost) as? [String: Any] {
            merged.merge(host) { _, new in new }
        }
        return merged
    }

    static func snapshot(volume: Int? = nil, eqEnabled: Bool? = nil, previous: MusicPlaybackSnapshot? = nil) -> MusicPlaybackSnapshot {
        MusicPlaybackSnapshot.fromPlist(readPlist())
            .merging(volume: volume, eqEnabled: eqEnabled)
            .preservingControls(from: previous)
    }
}

enum MusicAutomationEvent: Equatable, Sendable, CaseIterable {
    case sessionStart
    case mixRateSwitch
    case becomeActive
    case musicLaunch
    case musicQuit
}

enum MusicAutomationAction: Equatable, Sendable, CaseIterable {
    case skip
    case dropTap
}

struct MusicAutomationSnapshot: Equatable, Sendable {
    var musicAlreadyLive: Bool
}

enum MusicAutomation {
    static func action(
        for event: MusicAutomationEvent,
        snapshot: MusicAutomationSnapshot
    ) -> MusicAutomationAction {
        fromAction(quantap_music_automation_lifecycle_action(eventCode(event), snapshot.musicAlreadyLive ? 1 : 0))
    }

    private static func eventCode(_ event: MusicAutomationEvent) -> Int32 {
        switch event {
        case .sessionStart: Int32(quantapMusicAutomationEventSessionStart)
        case .mixRateSwitch: Int32(quantapMusicAutomationEventMixRateSwitch)
        case .becomeActive: Int32(quantapMusicAutomationEventBecomeActive)
        case .musicLaunch: Int32(quantapMusicAutomationEventMusicLaunch)
        case .musicQuit: Int32(quantapMusicAutomationEventMusicQuit)
        }
    }

    private static func fromAction(_ code: Int32) -> MusicAutomationAction {
        switch Int(code) {
        case quantapMusicAutomationActionDropTap: .dropTap
        default: .skip
        }
    }
}

enum MusicVolumeForce {
    static let targetVolume = 100

    enum Action: String, CaseIterable, Equatable, Sendable {
        case skipAllowOnce
        case skipAutomation
        case alreadyMax
        case force
    }

    enum Outcome: String, CaseIterable, Equatable, Sendable {
        case allowOnceDenied
        case automationDenied
        case alreadyMax
        case setConfirmed
        case setUnconfirmed
        case scriptFailed
    }

    static func action(
        permitsTell: Bool,
        automation: MusicAutomationAccess
    ) -> Action {
        fromGate(quantap_music_volume_force_gate(permitsTell ? 1 : 0, automation.code))
    }

    private static func fromGate(_ code: Int32) -> Action {
        switch Int(code) {
        case quantapMusicVolumeForceSkipAllowOnce: .skipAllowOnce
        case quantapMusicVolumeForceSkipAutomation: .skipAutomation
        case quantapMusicVolumeForceForce: .force
        default: .skipAllowOnce
        }
    }

    static func outcome(for action: Action) -> Outcome {
        switch action {
        case .skipAllowOnce: .allowOnceDenied
        case .skipAutomation: .automationDenied
        case .alreadyMax: .alreadyMax
        case .force: .scriptFailed // caller replaces after script
        }
    }

    static func parseScriptValue(_ raw: String?) -> (outcome: Outcome, volume: Int?, didWrite: Bool) {
        var outcome = Int32(quantapMusicVolumeOutcomeScriptFailed)
        var volume: Int32 = -1
        var didWrite: Int32 = 0
        if let raw {
            raw.withCString { cstr in
                quantap_music_automation_parse_volume_script(cstr, Int32(targetVolume), &outcome, &volume, &didWrite)
            }
        } else {
            quantap_music_automation_parse_volume_script(nil, Int32(targetVolume), &outcome, &volume, &didWrite)
        }
        return (
            outcome: outcomeFromCode(outcome),
            volume: volume >= 0 ? Int(volume) : nil,
            didWrite: didWrite != 0
        )
    }

    private static func outcomeFromCode(_ code: Int32) -> Outcome {
        switch Int(code) {
        case quantapMusicVolumeOutcomeAllowOnceDenied: .allowOnceDenied
        case quantapMusicVolumeOutcomeAutomationDenied: .automationDenied
        case quantapMusicVolumeOutcomeAlreadyMax: .alreadyMax
        case quantapMusicVolumeOutcomeSetConfirmed: .setConfirmed
        case quantapMusicVolumeOutcomeSetUnconfirmed: .setUnconfirmed
        default: .scriptFailed
        }
    }

    static func isMax(_ volume: Int?) -> Bool {
        volume == targetVolume
    }
}

/// Serializes `AVAudioApplication.requestRecordPermission` so concurrent starts share one prompt.
actor CaptureMicrophoneGate {
    private var inFlight: Task<Bool, Never>?

    @MainActor
    static func permission() -> CaptureRecordPermission {
        switch AVAudioApplication.shared.recordPermission {
        case .granted: .granted
        case .denied: .denied
        default: .undetermined
        }
    }

    func resolve(allowPrompt: Bool) async -> Bool {
        let currentPermission = await Self.permission()
        switch CaptureTCC.decide(
            permission: currentPermission,
            requestInFlight: inFlight != nil,
            allowPrompt: allowPrompt
        ) {
        case .proceed:
            return true
        case .denied, .skipPrompt:
            return false
        case .waitInFlight:
            return await inFlight?.value ?? false
        case .prompt:
            let created = Task { await AVAudioApplication.requestRecordPermission() }
            inFlight = created
            let granted = await created.value
            inFlight = nil
            return granted
        }
    }
}

typealias MusicAutomationAccess = QuantapMusicAutomationAccess
typealias MusicAutomationProbe = QuantapMusicAutomationProbe

extension QuantapMusicAutomationAccess: CaseIterable {
    public static let allCases: [Self] = [.granted, .denied, .needsPrompt, .queryFailed]
    var code: Int32 {
        Int32(rawValue)
    }

    var name: String {
        switch self {
        case .granted: "granted"
        case .denied: "denied"
        case .needsPrompt: "needsPrompt"
        default: "queryFailed"
        }
    }

    init(code: Int32) {
        self = Self(rawValue: code) ?? .queryFailed
    }
}

extension QuantapMusicAutomationProbe: Equatable {
    public static func == (lhs: Self, rhs: Self) -> Bool {
        lhs.available == rhs.available && lhs.isPlaying == rhs.isPlaying
            && lhs.positionSeconds == rhs.positionSeconds
            && lhs.unavailableReason == rhs.unavailableReason
    }

    var available: Bool {
        availableFlag != 0
    }

    var isPlaying: Bool {
        isPlayingFlag != 0
    }

    var positionSeconds: Double? {
        hasPosition != 0 ? positionSecondsValue : nil
    }

    var unavailableReason: String {
        quantapBridgedFixedCString(reasonBuf)
    }

    static func unavailable(_ reason: String) -> Self {
        var probe = Self()
        quantapBridgedCopyFixedCString(&probe.reasonBuf, reason)
        return probe
    }

    static let queue = DispatchQueue(label: "com.quantap.music.post-lock", qos: .userInteractive)
    static let musicBundleID = "com.apple.Music"

    static func musicAutomationAccess(askUserIfNeeded: Bool) -> MusicAutomationAccess {
        MusicAutomationAccess(code: quantap_music_automation_access(askUserIfNeeded ? 1 : 0))
    }

    static func probe(automation: MusicAutomationAccess) -> MusicAutomationProbe {
        var out = Self()
        quantap_music_automation_probe(automation.code, &out)
        return out
    }

    static func run(_ source: String) -> String? {
        guard let raw = QuantapCString.fillIf(1_024, { buf, n in
            source.withCString { quantap_music_automation_run($0, buf, Int(n)).ok != 0 }
        }) else { return nil }
        let trimmed = raw.trimmingCharacters(in: .whitespacesAndNewlines)
        return trimmed.isEmpty ? nil : trimmed
    }
}
