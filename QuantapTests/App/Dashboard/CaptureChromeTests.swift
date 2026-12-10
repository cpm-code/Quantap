@testable import Quantap
import XCTest

final class CaptureChromeTests: XCTestCase {
    func testStoredFieldsAreExactlyTheTapHopSnapshot() {
        XCTAssertEqual(
            Mirror(reflecting: CaptureChrome.default).children.compactMap(\.label),
            [
                "usesLoopback",
                "tapIOFormat",
                "tapSampleRate",
                "loopbackSampleRate",
                "inputFormat",
                "lastMusicFormat",
                "clockHz",
                "payloadKind",
                "silent",
                "modified24",
                "floatPCMUnitDyadic",
                "slidingOn",
                "slidingOff",
                "slidingBuilding",
                "endpointLimited",
                "depthConfirmed",
                "holdCause",
                "stateKind",
                "streaming",
                "reclockPhase",
                "halPressure",
                "tapAllowed",
                "musicSource",
                "musicPlaying",
                "musicTrackKnown",
                "outputWarning",
                "rateOrigin",
                "huntCadence",
                "gridPhase",
                "scrubProving",
                "silence",
                "noData",
            ]
        )
        let labels = Set(Mirror(reflecting: CaptureChrome.default).children.compactMap(\.label))
        XCTAssertFalse(labels.contains("pipeBitPerfect"))
        XCTAssertFalse(labels.contains("handoff24"))
        XCTAssertFalse(labels.contains("always24BitPipe"))
        XCTAssertEqual(CaptureChrome.default, CaptureChrome.default)
        XCTAssertNotEqual(CaptureChrome.default.streaming, true)
        XCTAssertEqual(CaptureChrome.unknownTrackName, "—")
        XCTAssertFalse(CaptureChrome.musicTrackKnown(cardName: CaptureChrome.unknownTrackName))
        XCTAssertFalse(CaptureChrome.musicTrackKnown(cardName: "—"))
        XCTAssertFalse(CaptureChrome.musicTrackKnown(cardName: ""))
        XCTAssertFalse(CaptureChrome.musicTrackKnown(cardName: "   "))
        XCTAssertFalse(CaptureChrome.musicTrackKnown(cardName: "\t—\n"))
        XCTAssertTrue(CaptureChrome.musicTrackKnown(cardName: "Artist — Song"))
        XCTAssertTrue(CaptureChrome.musicTrackKnown(cardName: "Song"))
        XCTAssertTrue(CaptureChrome.musicTrackKnown(cardName: "-"))
        XCTAssertTrue(CaptureChrome.musicTrackKnown(cardName: "  Song  "))
    }

    func testMusicCardTrackAndArtHoverNormalAndOutliers() {
        let nameRows: [(String?, String?, String, String)] = [
            ("Song", nil, "x", "Song"),
            ("Song", "", "x", "Song"),
            ("Song", "Artist", "x", "Artist — Song"),
            ("", "Artist", "Fallback", "Fallback"),
            (nil, "Artist", "Fallback", "Fallback"),
            (nil, nil, "", CaptureChrome.unknownTrackName),
            (nil, nil, "   ", CaptureChrome.unknownTrackName),
            (nil, nil, "—", CaptureChrome.unknownTrackName),
            (nil, nil, "  —  ", CaptureChrome.unknownTrackName),
            (nil, nil, "  Alone  ", "Alone"),
        ]
        for (track, artist, fallback, want) in nameRows {
            XCTAssertEqual(
                CaptureChrome.musicCardTrackName(trackName: track, trackArtist: artist, fallbackTitle: fallback),
                want,
                "track=\(String(describing: track)) artist=\(String(describing: artist)) fallback=\(fallback)"
            )
        }
        XCTAssertFalse(
            CaptureChrome.musicTrackKnown(
                cardName: CaptureChrome.musicCardTrackName(
                    trackName: nil, trackArtist: nil, fallbackTitle: "—"
                )
            )
        )
        XCTAssertTrue(
            CaptureChrome.musicTrackKnown(
                cardName: CaptureChrome.musicCardTrackName(
                    trackName: "A", trackArtist: "B", fallbackTitle: "—"
                )
            )
        )

        XCTAssertEqual(CaptureChrome.MusicCardArtHoverRole.allCases.map(\.rawValue), ["track", "album", "kind"])
        for role in CaptureChrome.MusicCardArtHoverRole.allCases {
            XCTAssertFalse(role.label.isEmpty, "\(role)")
            XCTAssertFalse(role.help.isEmpty, "\(role)")
            XCTAssertEqual(CaptureChrome.MusicCardArtHoverRole(rawValue: role.rawValue), role)
        }
        XCTAssertEqual(CaptureChrome.MusicCardArtHoverRole.track.label, "Track")
        XCTAssertEqual(CaptureChrome.MusicCardArtHoverRole.album.label, "Album")
        XCTAssertEqual(CaptureChrome.MusicCardArtHoverRole.kind.label, "Kind")
        XCTAssertTrue(CaptureChrome.MusicCardArtHoverRole.album.help.contains("Album"))
        XCTAssertTrue(CaptureChrome.MusicCardArtHoverRole.kind.help.contains("kind"))

        // Empty / dash / whitespace → nil (omit line)
        XCTAssertNil(CaptureChrome.musicCardArtHoverLine(role: .track, value: ""))
        XCTAssertNil(CaptureChrome.musicCardArtHoverLine(role: .track, value: "   "))
        XCTAssertNil(CaptureChrome.musicCardArtHoverLine(role: .track, value: "—"))
        XCTAssertNil(CaptureChrome.musicCardArtHoverLine(role: .album, value: "  "))
        XCTAssertNil(CaptureChrome.musicCardArtHoverLine(role: .kind, value: ""))
        XCTAssertEqual(CaptureChrome.musicCardArtHoverLine(role: .track, value: "  Artist — Song  "), "Artist — Song")
        XCTAssertEqual(CaptureChrome.musicCardArtHoverLine(role: .album, value: "  Trilogy  "), "Album · Trilogy")
        XCTAssertEqual(CaptureChrome.musicCardArtHoverLine(role: .kind, value: "AAC audio file"), "Kind · AAC audio file")
        let hoverRows: [(String, String, String, String)] = [
            ("—", "", "", ""),
            ("Artist — Song", "", "", "Artist — Song"),
            ("—", "Trilogy", "", "Album · Trilogy"),
            ("—", "", "Apple Music", "Kind · Apple Music"),
            ("Artist — Song", "Trilogy", "AAC audio file", "Artist — Song\nAlbum · Trilogy\nKind · AAC audio file"),
            ("  Alone  ", "  ", "  ", "Alone"),
        ]
        for (name, album, kind, want) in hoverRows {
            XCTAssertEqual(
                CaptureChrome.musicCardArtHover(cardName: name, album: album, kind: kind),
                want,
                "name=\(name) album=\(album) kind=\(kind)"
            )
        }
    }

    func testCaseIterableLocksEveryChromeBlock() {
        XCTAssertEqual(CaptureChrome.StateKind.allCases, [.idle, .running, .switching, .failed])
        XCTAssertEqual(CaptureChrome.Tone.allCases, [.secondary, .orange, .yellow, .green, .gray, .blue, .red])
        XCTAssertEqual(CaptureChrome.Match.allCases, [.match, .src, .mismatch])
        XCTAssertEqual(CaptureChrome.MusicCardArtHoverRole.allCases, [.track, .album, .kind])
        XCTAssertEqual(CaptureChrome.GridVoteHop.allCases, [.sourceOut, .tapOutAlias])
        XCTAssertEqual(CaptureChrome.RateOrigin.allCases, [.db, .discovered, .file])
        XCTAssertEqual(ReclockPhase.allCases, [.matching, .reclocking, .pipeRebuild, .ready])
        XCTAssertEqual(TapCardHuntLabel.allCases, [.holding, .reclocking, .matching])
        XCTAssertEqual(TapPayloadKind.allCases.count, 6)
        XCTAssertEqual(Set(CaptureChrome.Tone.allCases.map(\.rawValue)).count, CaptureChrome.Tone.allCases.count)
        XCTAssertEqual(Set(CaptureChrome.Match.allCases.map(\.rawValue)).count, CaptureChrome.Match.allCases.count)
        XCTAssertEqual(Set(CaptureChrome.StateKind.allCases.map(\.rawValue)).count, CaptureChrome.StateKind.allCases.count)
        XCTAssertEqual(
            Set(CaptureChrome.MusicCardArtHoverRole.allCases.map(\.rawValue)).count,
            CaptureChrome.MusicCardArtHoverRole.allCases.count
        )
        XCTAssertEqual(Set(CaptureChrome.GridVoteHop.allCases.map(\.rawValue)).count, CaptureChrome.GridVoteHop.allCases.count)
        XCTAssertEqual(Set(CaptureChrome.RateOrigin.allCases.map(\.rawValue)).count, CaptureChrome.RateOrigin.allCases.count)
    }
}

extension CaptureChromeTests {
    func testRateOriginBadgesHelpsTonesAndResolveEveryBranch() {
        XCTAssertEqual(CaptureChrome.RateOrigin.allCases.map(\.rawValue), ["db", "discovered", "file"])
        XCTAssertEqual(CaptureChrome.RateOrigin.badges, ["DB", "Discovered", "File"])
        XCTAssertEqual(Set(CaptureChrome.RateOrigin.badges).count, CaptureChrome.RateOrigin.allCases.count)
        for origin in CaptureChrome.RateOrigin.allCases {
            XCTAssertEqual(CaptureChrome.RateOrigin(rawValue: origin.rawValue), origin)
            XCTAssertFalse(origin.badge.isEmpty, "\(origin)")
            XCTAssertTrue(CaptureChrome.RateOrigin.badges.contains(origin.badge), "\(origin)")
            XCTAssertFalse(origin.help.isEmpty, "\(origin)")
            XCTAssertFalse(origin.help.contains("TAP"), "\(origin)")
            switch origin {
            case .db:
                XCTAssertEqual(origin.badge, "DB")
                XCTAssertEqual(origin.tone, .blue)
                XCTAssertTrue(origin.help.contains("track-rate"), "\(origin.help)")
                XCTAssertTrue(origin.help.contains("database"), "\(origin.help)")
            case .discovered:
                XCTAssertEqual(origin.badge, "Discovered")
                XCTAssertEqual(origin.tone, .green)
                XCTAssertTrue(origin.help.contains("grid hunt"), "\(origin.help)")
            case .file:
                XCTAssertEqual(origin.badge, "File")
                XCTAssertEqual(origin.tone, .blue)
                XCTAssertTrue(origin.help.contains("Music file"), "\(origin.help)")
            }
        }

        XCTAssertNil(CaptureChrome.RateOrigin.resolve(seedHz: nil, lockedHz: 0))
        XCTAssertNil(CaptureChrome.RateOrigin.resolve(seedHz: StreamFormat.cdRate, lockedHz: 7_999))
        XCTAssertNil(CaptureChrome.RateOrigin.resolve(seedHz: StreamFormat.cdRate, lockedHz: .nan))
        XCTAssertNil(CaptureChrome.RateOrigin.resolve(seedHz: nil, lockedHz: 8_000))

        XCTAssertEqual(
            CaptureChrome.RateOrigin.resolve(seedHz: nil, lockedHz: StreamFormat.cdRate),
            .discovered,
            "cold park lock is Discovered"
        )
        XCTAssertEqual(
            CaptureChrome.RateOrigin.resolve(seedHz: 96_000, lockedHz: StreamFormat.cdRate),
            .discovered,
            "seed rejected / walked away is Discovered"
        )
        XCTAssertEqual(CaptureChrome.RateOrigin.resolve(seedHz: 96_000, lockedHz: 96_000, historyEnabled: true), .db, "matching track-rate seed is DB")
        XCTAssertEqual(
            CaptureChrome.RateOrigin.resolve(
                seedHz: 96_000,
                lockedHz: 96_000,
                historyEnabled: false
            ),
            .discovered,
            "history off never claims DB origin"
        )
        XCTAssertEqual(
            CaptureChrome.RateOrigin.resolve(
                seedHz: 96_000,
                lockedHz: 96_000,
                historyEnabled: false,
                fileSeed: true
            ),
            .file,
            "matching Music file seed is File even with history off"
        )
        XCTAssertEqual(
            CaptureChrome.RateOrigin.resolve(
                seedHz: 96_000,
                lockedHz: 96_000,
                fileSeed: true
            ),
            .file,
            "file seed wins over a would-be DB match"
        )
        XCTAssertEqual(
            CaptureChrome.RateOrigin.resolve(
                seedHz: nil,
                lockedHz: StreamFormat.cdRate,
                historyEnabled: false
            ),
            .discovered
        )
        for rate in GridSession.huntRates {
            XCTAssertEqual(
                CaptureChrome.RateOrigin.resolve(
                    seedHz: rate,
                    lockedHz: rate,
                    historyEnabled: false
                ),
                .discovered,
                "history off \(rate)"
            )
        }
        XCTAssertEqual(
            CaptureChrome.RateOrigin.resolve(seedHz: 44_100.4, lockedHz: StreamFormat.cdRate, historyEnabled: true),
            .db,
            "walk-rate snap still DB"
        )
        XCTAssertEqual(CaptureChrome.RateOrigin.resolve(seedHz: StreamFormat.dvdRate, lockedHz: 48_000.2, historyEnabled: true), .db)
        for rate in GridSession.huntRates {
            XCTAssertEqual(CaptureChrome.RateOrigin.resolve(seedHz: rate, lockedHz: rate, historyEnabled: true), .db, "\(rate)")
            XCTAssertEqual(CaptureChrome.RateOrigin.resolve(seedHz: nil, lockedHz: rate), .discovered, "cold \(rate)")
        }
        for seed in GridSession.huntRates {
            for locked in GridSession.huntRates where locked != seed {
                XCTAssertEqual(
                    CaptureChrome.RateOrigin.resolve(seedHz: seed, lockedHz: locked),
                    .discovered,
                    "seed=\(seed) lock=\(locked)"
                )
            }
        }

        XCTAssertNil(CaptureChrome.default.rateOrigin)
        var snap = CaptureChrome.default
        snap.rateOrigin = .db
        XCTAssertEqual(snap.rateOrigin?.badge, "DB")
        snap.rateOrigin = .discovered
        XCTAssertEqual(snap.rateOrigin?.badge, "Discovered")
    }

    func testLoopbackAudioFormatIsTapIOEvenWhenRatesAreJunk() {
        let io = StreamFormat(sampleRate: 96_000, bitDepth: 24, channels: 2)
        XCTAssertEqual(
            CaptureChrome.fmt(loopback: true, tapIO: io, input: StreamFormat.fallback, lastMusic: StreamFormat.fallback, kind: .int16),
            io
        )
        XCTAssertNil(
            CaptureChrome.fmt(loopback: true, tapHz: 192_000, loopbackHz: 192_000, input: StreamFormat.fallback, lastMusic: StreamFormat.fallback, kind: .int24)
        )
        var deadIO = StreamFormat.fallback
        deadIO.sampleRate = 0
        XCTAssertEqual(
            CaptureChrome.fmt(loopback: true, tapIO: deadIO, tapHz: 192_000, loopbackHz: 192_000, input: StreamFormat.fallback, lastMusic: StreamFormat.fallback, kind: .int24),
            deadIO,
            "loopback chrome is tapIOFormat even when that ASBD is sub-floor"
        )
        var snap = CaptureChrome.default
        snap.usesLoopback = true
        snap.tapIOFormat = io
        snap.tapSampleRate = StreamFormat.cdRate
        XCTAssertEqual(snap.audioFormat, io)
        snap.inputFormat = StreamFormat(sampleRate: StreamFormat.dvdRate, bitDepth: 16, channels: 2)
        snap.stateKind = .running
        XCTAssertEqual(snap.match, .src, "loopback Match uses tapIOFormat, not tapSampleRate")
        XCTAssertTrue(snap.matchRow.hasPrefix("Resampled"))
    }
}
