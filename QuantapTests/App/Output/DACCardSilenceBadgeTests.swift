@testable import Quantap
import Testing

struct DACCardSilenceBadgeTests {
    @Test func stalledLabelSitsOnHeaderNotPackedHop() {
        let silence = (label: "stalled", help: "DSP produced no blocks.", tone: CaptureChrome.Tone.orange)
        let painted = StageStatusView.DACCardChrome.paint(silence: silence, exclusive: true, live: true)
        #expect(painted.status == "stalled")
        #expect(painted.help == "DSP produced no blocks.")
        #expect(painted.packedSignal == nil)
        let idle = StageStatusView.DACCardChrome.paint(silence: nil, exclusive: true, live: false)
        #expect(idle.status == "Exclusive")
        #expect(idle.packedSignal == nil)
    }
}
