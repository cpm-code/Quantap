@testable import Quantap
import Testing

/// `playerInfo` parse only. No `tell application "Music"`.
final class FormatCoordinatorTests {
    @Test func trackKeyJoinsArtistAndName() {
        let key = MusicPlayerInfo.trackKey(userInfo: [
            "Name": "Song",
            "Artist": "Band",
        ])
        // Concrete RS join — not trackKey == makeTrackKey (trackKey calls makeTrackKey).
        #expect(key == "Band\u{1e}Song")
        #expect(key?.contains("\u{1e}") == true)
    }

    @Test func trackKeyIgnoresEmptyName() {
        #expect(MusicPlayerInfo.trackKey(userInfo: ["Artist": "Band"]) == nil)
        #expect(MusicPlayerInfo.trackKey(userInfo: ["Name": ""]) == nil)
    }

    @Test func playingFromPlayerState() {
        #expect(MusicPlayerInfo.playing(userInfo: ["Player State": "Playing"]) == true)
        #expect(MusicPlayerInfo.playing(userInfo: ["Player State": "Paused"]) == false)
        #expect(MusicPlayerInfo.playing(userInfo: ["Name": "Song"]) == nil)
    }

    @Test func albumComesFromPlayerInfo() {
        #expect(MusicPlayerInfo.album(userInfo: ["Album": " Abbey Road (2019 Mix) "]) == "Abbey Road (2019 Mix)")
        #expect(MusicPlayerInfo.album(userInfo: ["album": "Revolver"]) == "Revolver")
        #expect(MusicPlayerInfo.album(userInfo: ["Album": " "]) == nil)
        #expect(MusicPlayerInfo.album(userInfo: ["Album": "—"]) == nil)
        #expect(MusicPlayerInfo.album(userInfo: ["Name": "Song"]) == nil)
    }

    @Test func playbackPositionKeys() {
        #expect(MusicPlayerInfo.playbackPosition(userInfo: ["Playback Position": 14.2]) == 14.2)
        #expect(MusicPlayerInfo.playbackPosition(userInfo: ["Player Position": NSNumber(value: 0.0)]) == 0)
        #expect(MusicPlayerInfo.playbackPosition(userInfo: ["playbackPosition": 3.5]) == 3.5)
        #expect(MusicPlayerInfo.playbackPosition(userInfo: ["playerPosition": NSNumber(value: 1.25)]) == 1.25)
        #expect(MusicPlayerInfo.playbackPosition(userInfo: ["playerPosition": -1.0]) == nil)
        #expect(MusicPlayerInfo.playbackPosition(userInfo: ["Playback Position": Double.nan]) == nil)
        #expect(MusicPlayerInfo.playbackPosition(userInfo: ["Playback Position": Double.infinity]) == nil)
        #expect(MusicPlayerInfo.playbackPosition(userInfo: ["Name": "Song"]) == nil)
    }

    @Test func postScrubOkLogsCachedPosition() {
        MusicPlayerInfo.notePlaybackPosition(14.2)
        let cached = testPostScrubLine(
            tag: "ok",
            positionSeconds: nil,
            measuredHz: StreamFormat.cdRate,
            matches: true,
            lost: false,
            musicIO: true,
            hold: 0,
            splice: 1,
            sinceScrubSeconds: 0.2
        )
        #expect(cached.contains("post-lock post-scrub ok"))
        #expect(cached.contains("pos=14.20"), "\(cached)")
        #expect(!(cached.contains("pos=-")), "\(cached)")
        let probed = testPostScrubLine(
            tag: "ok",
            positionSeconds: 1.5,
            measuredHz: StreamFormat.cdRate,
            matches: true,
            lost: false,
            musicIO: true,
            hold: 0,
            splice: 0,
            sinceScrubSeconds: 0
        )
        #expect(probed.contains("pos=1.50"), "\(probed)")
        MusicPlayerInfo.notePlaybackPosition(nil)
        #expect(!(quantap_music_player_position() >= 0))
        let missing = testPostScrubLine(
            tag: "ok",
            positionSeconds: nil,
            measuredHz: StreamFormat.cdRate,
            matches: true,
            lost: false,
            musicIO: true,
            hold: 0,
            splice: 0,
            sinceScrubSeconds: 0
        )
        #expect(missing.contains("pos=-"), "\(missing)")
    }

    @Test func equality() {
        let a = MusicPlayerInfo(trackKey: "a", playing: true)
        let b = MusicPlayerInfo(trackKey: "a", playing: true)
        let c = MusicPlayerInfo(trackKey: "a", playing: false)
        #expect(a == b)
        #expect(a != c)
    }
}

private func testPostScrubLine(
    tag: String,
    positionSeconds: Double?,
    measuredHz: Double,
    matches: Bool,
    lost: Bool,
    musicIO: Bool,
    hold: Int,
    splice: Int,
    sinceScrubSeconds: Double
) -> String {
    let cached = quantap_music_player_position()
    let shown = positionSeconds.flatMap { $0.isFinite && $0 >= 0 ? $0 : nil }
        ?? (cached.isFinite && cached >= 0 ? cached : nil)
    var buf = [CChar](repeating: 0, count: 256)
    buf.withUnsafeMutableBufferPointer { ptr in
        if let shown {
            quantap_post_scrub_line(
                tag, 1, shown, measuredHz,
                matches ? 1 : 0, lost ? 1 : 0, musicIO ? 1 : 0,
                Int32(hold), Int32(splice), sinceScrubSeconds,
                ptr.baseAddress, Int32(ptr.count)
            )
        } else {
            quantap_post_scrub_line(
                tag, 0, 0, measuredHz,
                matches ? 1 : 0, lost ? 1 : 0, musicIO ? 1 : 0,
                Int32(hold), Int32(splice), sinceScrubSeconds,
                ptr.baseAddress, Int32(ptr.count)
            )
        }
    }
    return QuantapCString.decode(buf)
}

enum SRCPack {
    typealias Grid = QuantapSRCGrid

    static func word(_ x: Double, grid: QuantapSRCGrid, dither: Double) -> Int32 {
        quantap_src_pack_word(x, grid, dither)
    }

    static func pack(
        interleaved: UnsafePointer<Double>,
        frames: Int,
        outBPS: Int,
        dither: inout QuantapSRCHPTPDF,
        out: UnsafeMutablePointer<UInt8>
    ) -> (peakL: Float, peakR: Float) {
        let peaks = quantap_src_pack(interleaved, Int32(frames), Int32(outBPS), &dither, out)
        return (peaks.peakL, peaks.peakR)
    }
}

extension QuantapSRCGrid: Equatable {
    static func of(outBPS: Int) -> QuantapSRCGrid {
        quantap_src_grid_of(Int32(outBPS))
    }

    public static func == (lhs: QuantapSRCGrid, rhs: QuantapSRCGrid) -> Bool {
        lhs.bytes == rhs.bytes
            && lhs.scale == rhs.scale
            && lhs.minValue == rhs.minValue
            && rhs.maxValue == lhs.maxValue
    }
}

final class SRCStream {
    let table: SRCKernelTable
    let ptr: OpaquePointer

    init(table: SRCKernelTable) {
        self.table = table
        ptr = quantap_src_table_stream_create(table.ptr)!
    }

    deinit { quantap_src_stream_destroy(ptr) }

    var held: Int {
        Int(quantap_src_stream_held(ptr))
    }

    var position: Double {
        quantap_src_stream_position(ptr)
    }

    var capacity: Int {
        Int(quantap_src_stream_capacity(ptr))
    }

    var producedTotal: Int {
        Int(quantap_src_stream_produced(ptr))
    }

    var skippedOutputFrames: Int {
        Int(quantap_src_stream_skipped(ptr))
    }

    func process(
        interleaved: UnsafePointer<Float>,
        frames: Int,
        out: UnsafeMutablePointer<Double>,
        maxOut: Int
    ) -> Int {
        Int(quantap_src_stream_process(ptr, interleaved, Int32(frames), out, Int32(maxOut)))
    }
}
