@testable import Quantap
import Testing

struct CaptureChromeTests {
    @Test func storedFieldsAreExactlyTheTapHopSnapshot() {
        #expect(Mirror(reflecting: CaptureChrome.default).children.compactMap(\.label) == [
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
        ])
        let labels = Set(Mirror(reflecting: CaptureChrome.default).children.compactMap(\.label))
        #expect(!(labels.contains("pipeBitPerfect")))
        #expect(!(labels.contains("handoff24")))
        #expect(!(labels.contains("always24BitPipe")))
        #expect(CaptureChrome.default == CaptureChrome.default)
        #expect(CaptureChrome.default.streaming != true)
        #expect(CaptureChrome.unknownTrackName == "—")
        #expect(!(CaptureChrome.musicTrackKnown(cardName: CaptureChrome.unknownTrackName)))
        #expect(!(CaptureChrome.musicTrackKnown(cardName: "—")))
        #expect(!(CaptureChrome.musicTrackKnown(cardName: "")))
        #expect(!(CaptureChrome.musicTrackKnown(cardName: "   ")))
        #expect(!(CaptureChrome.musicTrackKnown(cardName: "\t—\n")))
        #expect(CaptureChrome.musicTrackKnown(cardName: "Artist — Song"))
        #expect(CaptureChrome.musicTrackKnown(cardName: "Song"))
        #expect(CaptureChrome.musicTrackKnown(cardName: "-"))
        #expect(CaptureChrome.musicTrackKnown(cardName: "  Song  "))
    }

    @Test func musicCardTrackAndArtHoverNormalAndOutliers() {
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
            #expect(CaptureChrome.musicCardTrackName(trackName: track, trackArtist: artist, fallbackTitle: fallback) == want, "track=\(String(describing: track)) artist=\(String(describing: artist)) fallback=\(fallback)")
        }
        #expect(!(CaptureChrome.musicTrackKnown(
            cardName: CaptureChrome.musicCardTrackName(
                trackName: nil, trackArtist: nil, fallbackTitle: "—"
            )
        )))
        #expect(CaptureChrome.musicTrackKnown(
            cardName: CaptureChrome.musicCardTrackName(
                trackName: "A", trackArtist: "B", fallbackTitle: "—"
            )
        ))

        #expect(CaptureChrome.MusicCardArtHoverRole.allCases.map(\.rawValue) == ["track", "album", "kind"])
        for role in CaptureChrome.MusicCardArtHoverRole.allCases {
            #expect(!(role.label.isEmpty), "\(role)")
            #expect(!(role.help.isEmpty), "\(role)")
            #expect(CaptureChrome.MusicCardArtHoverRole(rawValue: role.rawValue) == role)
        }
        #expect(CaptureChrome.MusicCardArtHoverRole.track.label == "Track")
        #expect(CaptureChrome.MusicCardArtHoverRole.album.label == "Album")
        #expect(CaptureChrome.MusicCardArtHoverRole.kind.label == "Kind")
        #expect(CaptureChrome.MusicCardArtHoverRole.album.help.contains("Album"))
        #expect(CaptureChrome.MusicCardArtHoverRole.kind.help.contains("kind"))

        // Empty / dash / whitespace → nil (omit line)
        #expect(CaptureChrome.musicCardArtHoverLine(role: .track, value: "") == nil)
        #expect(CaptureChrome.musicCardArtHoverLine(role: .track, value: "   ") == nil)
        #expect(CaptureChrome.musicCardArtHoverLine(role: .track, value: "—") == nil)
        #expect(CaptureChrome.musicCardArtHoverLine(role: .album, value: "  ") == nil)
        #expect(CaptureChrome.musicCardArtHoverLine(role: .kind, value: "") == nil)
        #expect(CaptureChrome.musicCardArtHoverLine(role: .track, value: "  Artist — Song  ") == "Artist — Song")
        #expect(CaptureChrome.musicCardArtHoverLine(role: .album, value: "  Trilogy  ") == "Album · Trilogy")
        #expect(CaptureChrome.musicCardArtHoverLine(role: .kind, value: "AAC audio file") == "Kind · AAC audio file")
        let hoverRows: [(String, String, String, String)] = [
            ("—", "", "", ""),
            ("Artist — Song", "", "", "Artist — Song"),
            ("—", "Trilogy", "", "Album · Trilogy"),
            ("—", "", "Apple Music", "Kind · Apple Music"),
            ("Artist — Song", "Trilogy", "AAC audio file", "Artist — Song\nAlbum · Trilogy\nKind · AAC audio file"),
            ("  Alone  ", "  ", "  ", "Alone"),
        ]
        for (name, album, kind, want) in hoverRows {
            #expect(CaptureChrome.musicCardArtHover(cardName: name, album: album, kind: kind) == want, "name=\(name) album=\(album) kind=\(kind)")
        }
    }

    @Test func caseIterableLocksEveryChromeBlock() {
        #expect(CaptureChrome.StateKind.allCases == [.idle, .running, .switching, .failed])
        #expect(CaptureChrome.Tone.allCases == [.secondary, .orange, .yellow, .green, .gray, .blue, .red])
        #expect(CaptureChrome.Match.allCases == [.match, .src, .mismatch])
        #expect(CaptureChrome.MusicCardArtHoverRole.allCases == [.track, .album, .kind])
        #expect(CaptureChrome.GridVoteHop.allCases == [.sourceOut, .tapOutAlias])
        #expect(CaptureChrome.RateOrigin.allCases == [.db, .discovered, .file])
        #expect(ReclockPhase.allCases == [.matching, .reclocking, .pipeRebuild, .ready])
        #expect(TapPayloadKind.allCases.count == 6)
        #expect(Set(CaptureChrome.Tone.allCases.map(\.rawValue)).count == CaptureChrome.Tone.allCases.count)
        #expect(Set(CaptureChrome.Match.allCases.map(\.rawValue)).count == CaptureChrome.Match.allCases.count)
        #expect(Set(CaptureChrome.StateKind.allCases.map(\.rawValue)).count == CaptureChrome.StateKind.allCases.count)
        #expect(Set(CaptureChrome.MusicCardArtHoverRole.allCases.map(\.rawValue)).count == CaptureChrome.MusicCardArtHoverRole.allCases.count)
        #expect(Set(CaptureChrome.GridVoteHop.allCases.map(\.rawValue)).count == CaptureChrome.GridVoteHop.allCases.count)
        #expect(Set(CaptureChrome.RateOrigin.allCases.map(\.rawValue)).count == CaptureChrome.RateOrigin.allCases.count)
    }
}

extension CaptureChromeTests {
    @Test func rateOriginBadgesHelpsTonesAndResolveEveryBranch() {
        #expect(CaptureChrome.RateOrigin.allCases.map(\.rawValue) == ["db", "discovered", "file"])
        #expect(CaptureChrome.RateOrigin.badges == ["DB", "Discovered", "File"])
        #expect(Set(CaptureChrome.RateOrigin.badges).count == CaptureChrome.RateOrigin.allCases.count)
        for origin in CaptureChrome.RateOrigin.allCases {
            #expect(CaptureChrome.RateOrigin(rawValue: origin.rawValue) == origin)
            #expect(!(origin.badge.isEmpty), "\(origin)")
            #expect(CaptureChrome.RateOrigin.badges.contains(origin.badge), "\(origin)")
            #expect(!(origin.help.isEmpty), "\(origin)")
            #expect(!(origin.help.contains("TAP")), "\(origin)")
            switch origin {
            case .db:
                #expect(origin.badge == "DB")
                #expect(origin.tone == .blue)
                #expect(origin.help.contains("track-rate"), "\(origin.help)")
                #expect(origin.help.contains("history"), "\(origin.help)")
            case .discovered:
                #expect(origin.badge == "Discovered")
                #expect(origin.tone == .green)
                #expect(origin.help.contains("detected automatically"), "\(origin.help)")
            case .file:
                #expect(origin.badge == "File")
                #expect(origin.tone == .blue)
                #expect(origin.help.contains("Music file"), "\(origin.help)")
            }
        }

        #expect(CaptureChrome.default.rateOrigin == nil)
        var snap = CaptureChrome.default
        snap.rateOrigin = .db
        #expect(snap.rateOrigin?.badge == "DB")
        snap.rateOrigin = .discovered
        #expect(snap.rateOrigin?.badge == "Discovered")
    }

    @Test func loopbackAudioFormatIsTapIOEvenWhenRatesAreJunk() {
        let io = StreamFormat(sampleRate: 96_000, bitDepth: 24, channels: 2)
        #expect(CaptureChrome.fmt(loopback: true, tapIO: io, input: StreamFormat.fallback, lastMusic: StreamFormat.fallback, kind: .int16) == io)
        #expect(CaptureChrome.fmt(loopback: true, tapHz: 192_000, loopbackHz: 192_000, input: StreamFormat.fallback, lastMusic: StreamFormat.fallback, kind: .int24) == nil)
        var deadIO = StreamFormat.fallback
        deadIO.sampleRate = 0
        #expect(CaptureChrome.fmt(loopback: true, tapIO: deadIO, tapHz: 192_000, loopbackHz: 192_000, input: StreamFormat.fallback, lastMusic: StreamFormat.fallback, kind: .int24) == deadIO, "loopback chrome is tapIOFormat even when that ASBD is sub-floor")
        var snap = CaptureChrome.default
        snap.usesLoopback = true
        snap.tapIOFormat = io
        snap.tapSampleRate = StreamFormat.cdRate
        #expect(snap.audioFormat == io)
        snap.inputFormat = StreamFormat(sampleRate: StreamFormat.dvdRate, bitDepth: 16, channels: 2)
        snap.stateKind = .running
        #expect(snap.matchRow.hasPrefix("Resampled"))
    }
}
