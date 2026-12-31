@testable import Quantap
import Testing

/// `playerInfo` parse only. No `tell application "Music"`.
final class FormatCoordinatorTests {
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

    @Test func notePlaybackPositionCachesAndClearsPosition() {
        MusicPlayerInfo.notePlaybackPosition(14.2)
        #expect(abs(quantap_music_player_position() - 14.2) < 1e-6)
        MusicPlayerInfo.notePlaybackPosition(nil)
        #expect(!(quantap_music_player_position() >= 0))
    }

    @Test func equality() {
        let a = MusicPlayerInfo(trackKey: "a", playing: true)
        let b = MusicPlayerInfo(trackKey: "a", playing: true)
        let c = MusicPlayerInfo(trackKey: "a", playing: false)
        #expect(a == b)
        #expect(a != c)
    }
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
