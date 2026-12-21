import Foundation
@testable import Quantap
import Testing

@Suite(.serialized)
@MainActor
struct AlbumBadgeHuntHintTests {
    private nonisolated static let huntRates: [Double] = [44_100, 48_000, 88_200, 96_000, 176_400, 192_000]

    struct OrderCase: Sendable {
        let preset: GridHuntOrderPreset
        let custom: [Int]
        let order: [Double]
    }

    private nonisolated static let orderCases: [OrderCase] = [
        OrderCase(preset: .production, custom: [], order: [44_100, 48_000, 88_200, 96_000, 176_400, 192_000]),
        OrderCase(preset: .hiResFirst, custom: [], order: [44_100, 88_200, 176_400, 48_000, 96_000, 192_000]),
        OrderCase(preset: .hiResLadder, custom: [], order: [88_200, 176_400, 192_000, 44_100, 48_000, 96_000]),
        OrderCase(preset: .descending, custom: [], order: [192_000, 176_400, 96_000, 88_200, 48_000, 44_100]),
        OrderCase(preset: .custom, custom: [5, 0, 3, 1, 4, 2], order: [192_000, 44_100, 96_000, 48_000, 176_400, 88_200]),
        OrderCase(preset: .custom, custom: [1, 0, 2, 3, 4, 5], order: [48_000, 44_100, 88_200, 96_000, 176_400, 192_000]),
    ]

    struct ParkCase: Sendable {
        let hint: AlbumBadgeHint
        let order: OrderCase
        let forceCold: Bool
        let expected: Double
    }

    private nonisolated static let parkCases: [ParkCase] = orderCases.flatMap { order in
        AlbumBadgeHint.allCases.flatMap { hint in
            [false, true].map { forceCold in
                ParkCase(
                    hint: hint,
                    order: order,
                    forceCold: forceCold,
                    expected: parkHz(hint: hint, order: order.order)
                )
            }
        }
    }

    struct SeedCase: Sendable {
        let hint: AlbumBadgeHint
        let fileHz: Double?
        let dbHz: Double?
        let expected: Double
        let origin: Int32
    }

    private nonisolated static let seedCases: [SeedCase] = AlbumBadgeHint.allCases.flatMap { hint in
        huntRates.flatMap { rate in
            [
                SeedCase(
                    hint: hint,
                    fileHz: rate,
                    dbHz: 96_000,
                    expected: rate,
                    origin: Int32(quantapCaptureRateOriginFile)
                ),
                SeedCase(
                    hint: hint,
                    fileHz: nil,
                    dbHz: rate,
                    expected: rate,
                    origin: Int32(quantapCaptureRateOriginDB)
                ),
            ]
        }
    }

    struct WalkCase: Sendable {
        let hint: AlbumBadgeHint
        let rejectedHz: Double
        let tried: [Double]
    }

    private nonisolated static let walkCases: [WalkCase] = AlbumBadgeHint.allCases.flatMap { hint in
        huntRates.flatMap { rejected in
            [
                WalkCase(hint: hint, rejectedHz: rejected, tried: []),
                WalkCase(hint: hint, rejectedHz: rejected, tried: [rejected]),
                WalkCase(hint: hint, rejectedHz: rejected, tried: huntRates),
            ]
        }
    }

    struct SettingCase: Sendable {
        let stored: Bool?
        let enabled: Bool
    }

    private nonisolated static let settingCases: [SettingCase] = [
        SettingCase(stored: nil, enabled: true),
        SettingCase(stored: false, enabled: false),
        SettingCase(stored: true, enabled: true),
    ]

    struct LocalFileCase: Sendable {
        let filePath: String?
        let probedSampleRate: Double?
        let skipsLookup: Bool
    }

    private nonisolated static let localFileCases: [LocalFileCase] = [
        LocalFileCase(filePath: "/tmp/track.flac", probedSampleRate: nil, skipsLookup: true),
        LocalFileCase(filePath: nil, probedSampleRate: 96_000, skipsLookup: true),
        LocalFileCase(filePath: "", probedSampleRate: nil, skipsLookup: false),
        LocalFileCase(filePath: nil, probedSampleRate: nil, skipsLookup: false),
    ]

    init() {
        AlbumBadgeHuntHint.clear()
        _ = GridHuntOrder.apply(preset: .production, custom: GridHuntOrder.productionRates)
    }

    @Test(arguments: parkCases)
    func coldParkUsesHintFamilyAcrossOrders(_ c: ParkCase) {
        defer { restoreHunt() }
        apply(order: c.order)
        AlbumBadgeHuntHint.apply(c.hint)
        var state = QuantapHuntPackParkState()
        quantap_hunt_pack_park_state_init(&state)
        var hz = 0.0
        var seeded: Int32 = 1
        quantap_hunt_pack_park_state_resolve_seed(&state, c.forceCold ? 1 : 0, &hz, &seeded)
        #expect(hz == c.expected)
        #expect(seeded == 0)
        #expect(AlbumBadgeHuntHint.parkHz == (c.hint == .none ? nil : c.expected))
    }

    @Test(arguments: seedCases)
    func fileAndHistorySeedsWinOverBadgeHint(_ c: SeedCase) {
        defer { restoreHunt() }
        _ = GridHuntOrder.apply(preset: .production, custom: GridHuntOrder.productionRates)
        AlbumBadgeHuntHint.apply(c.hint)
        var state = QuantapHuntPackParkState()
        quantap_hunt_pack_park_state_init(&state)
        if let fileHz = c.fileHz {
            state.hasMusicFileSeed = 1
            state.musicFileSeedHz = fileHz
        }
        if let dbHz = c.dbHz, c.fileHz == nil {
            state.historyEnabled = 1
            state.hasIdentity = 1
            state.identityTrusted = 1
            state.hasDbLookup = 1
            state.dbLookupHz = dbHz
        }
        var hz = 0.0
        var seeded: Int32 = 0
        quantap_hunt_pack_park_state_resolve_seed(&state, 0, &hz, &seeded)
        #expect(hz == c.expected)
        #expect(seeded == c.origin)
    }

    @Test(arguments: walkCases)
    func hintPrioritizesFamilyInCandidateWalk(_ c: WalkCase) {
        defer { restoreHunt() }
        _ = GridHuntOrder.apply(preset: .production, custom: GridHuntOrder.productionRates)
        AlbumBadgeHuntHint.clear()
        var mask: UInt32 = 0
        for hz in c.tried {
            mask = quantap_grid_hunt_mask_insert(mask, hz)
        }
        let baseline = quantap_grid_hunt_next_candidate(c.rejectedHz, mask)
        AlbumBadgeHuntHint.apply(c.hint)
        let actual = quantap_grid_hunt_next_candidate(c.rejectedHz, mask)
        if c.hint == .none || baseline == 0 {
            #expect(actual == baseline)
            return
        }
        let seen = quantap_grid_hunt_mask_insert(mask, c.rejectedHz)
        let preferred = Self.huntRates.first { hz in
            let bit = quantap_grid_hunt_rate_mask_bit(hz)
            guard bit >= 0, (seen & (1 << UInt32(bit))) == 0 else { return false }
            return c.hint == .lossless ? hz <= 48_000 : hz > 48_000
        }
        #expect(actual == (preferred ?? baseline))
    }

    @Test(arguments: settingCases)
    func settingRestoreKeepsHuntWhenOffAndAllowsHintWhenOn(_ c: SettingCase) throws {
        defer { restoreHunt() }
        _ = GridHuntOrder.apply(preset: .production, custom: GridHuntOrder.productionRates)
        let suiteName = "com.quantap.tests.album-badge-hint.\(UUID().uuidString)"
        let defaults = try #require(UserDefaults(suiteName: suiteName))
        defer { defaults.removePersistentDomain(forName: suiteName) }
        if let stored = c.stored {
            defaults.set(stored, forKey: StreamSession.useAlbumBadgeHuntHintKey)
        }
        AlbumBadgeHuntHint.apply(.hiResLossless)
        let hunt = SessionGridHuntController()
        hunt.restoreStartupSettings(defaults: defaults)
        #expect(hunt.useAlbumBadgeHuntHint == c.enabled)
        #expect(AlbumBadgeHuntHint.current == .none)
        var state = QuantapHuntPackParkState()
        quantap_hunt_pack_park_state_init(&state)
        var hz = 0.0
        var seeded: Int32 = 1
        quantap_hunt_pack_park_state_resolve_seed(&state, 0, &hz, &seeded)
        #expect(hz == StreamFormat.cdRate)
        if c.enabled {
            AlbumBadgeHuntHint.apply(.lossless)
            quantap_hunt_pack_park_state_resolve_seed(&state, 0, &hz, &seeded)
            #expect(hz == StreamFormat.cdRate)
            AlbumBadgeHuntHint.apply(.hiResLossless)
            quantap_hunt_pack_park_state_resolve_seed(&state, 0, &hz, &seeded)
            #expect(hz == 88_200)
        }
        hunt.useAlbumBadgeHuntHint = false
        hunt.refreshAlbumBadgeHuntHint()
        #expect(AlbumBadgeHuntHint.current == .none)
        hunt.resetListeningDefaults()
        #expect(hunt.useAlbumBadgeHuntHint)
        #expect(AlbumBadgeLookup.enabledDefault)
    }

    @Test(arguments: localFileCases)
    func localFilesSkipLookupAndStreamingTracksClearStaleHint(_ c: LocalFileCase) {
        defer { restoreHunt() }
        let session = StreamSession(preview: .idle)
        session.gridHunt.useAlbumBadgeHuntHint = true
        session.music.track = NowPlayingTrack(
            name: "Comfortably Numb",
            artist: "Pink Floyd",
            sampleRate: nil,
            bitRate: nil,
            kind: "song",
            persistentID: "1",
            filePath: c.filePath,
            probedSampleRate: c.probedSampleRate
        )
        session.music.musicAlbumName = "The Wall"
        AlbumBadgeHuntHint.apply(.hiResLossless)
        session.gridHunt.refreshAlbumBadgeHuntHint()
        #expect(AlbumBadgeHuntHint.current == .none)
        #expect(session.music.track?.hasLocalFile == c.skipsLookup)
        session.gridHunt.useAlbumBadgeHuntHint = false
        AlbumBadgeHuntHint.apply(.lossless)
        session.gridHunt.refreshAlbumBadgeHuntHint()
        #expect(AlbumBadgeHuntHint.current == .none)
    }

    @Test func streamingBadgeQueryFieldsResolveWithoutLocalTrack() {
        let fields = SessionGridHuntController.resolveBadgeQueryFields(
            trackKey: "Ozzy Osbourne\u{1e}Crazy Train",
            track: nil,
            lastTrackKey: nil,
            musicTrackTitle: "",
            album: "Blizzard of Ozz (40th Anniversary Expanded Edition)",
            pendingAlbum: nil,
            musicAlbumName: "Stale Album",
            durationMs: 293_000,
            lastTrackDurationMs: 0
        )
        #expect(fields.artist == "Ozzy Osbourne")
        #expect(fields.title == "Crazy Train")
        #expect(fields.album == "Blizzard of Ozz (40th Anniversary Expanded Edition)")
        #expect(fields.durationMs == 293_000)

        let fallback = SessionGridHuntController.resolveBadgeQueryFields(
            trackKey: nil,
            track: nil,
            lastTrackKey: "Bryan Adams\u{1e}Summer of 69 (Classic Version)",
            musicTrackTitle: "",
            album: nil,
            pendingAlbum: "Classic",
            musicAlbumName: "Stale Album",
            durationMs: 0,
            lastTrackDurationMs: 248_000
        )
        #expect(fallback.artist == "Bryan Adams")
        #expect(fallback.title == "Summer of 69 (Classic Version)")
        #expect(fallback.album == "Classic")
        #expect(fallback.durationMs == 248_000)
    }

    @Test(arguments: AlbumBadgeHint.allCases)
    func applyAndClearRoundTrip(_ hint: AlbumBadgeHint) {
        defer { restoreHunt() }
        AlbumBadgeHuntHint.apply(hint)
        #expect(AlbumBadgeHuntHint.current == hint)
        AlbumBadgeHuntHint.clear()
        #expect(AlbumBadgeHuntHint.current == .none)
        #expect(AlbumBadgeHuntHint.parkHz == nil)
    }

    private func apply(order: OrderCase) {
        let custom = order.custom.compactMap { GridHuntRate.from(raw: Int64($0)) }
        #expect(GridHuntOrder.apply(preset: order.preset, custom: custom.isEmpty ? GridHuntOrder.productionRates : custom))
    }

    private func restoreHunt() {
        AlbumBadgeHuntHint.clear()
        _ = GridHuntOrder.apply(preset: .production, custom: GridHuntOrder.productionRates)
    }

    private nonisolated static func parkHz(hint: AlbumBadgeHint, order: [Double]) -> Double {
        switch hint {
        case .none:
            order[0]
        case .lossless:
            order.first { $0 == 44_100 || $0 == 48_000 } ?? order[0]
        case .hiResLossless:
            order.first { $0 >= 88_200 } ?? order[0]
        }
    }
}
