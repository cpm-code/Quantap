import Foundation

struct DSPKernelGuidePage {
    var title: String
    var familyLabel: String
    var what: String
    var delay: String
    var delayVsSource: String
    var preRing: String
    var postRing: String
    var frequency: String
    var when: String
    var down: String
    var irCaption: String
}

enum DSPKernelGuidePages {
    static let fallback = DSPKernelGuidePage(
        title: loc("Kernel"), familyLabel: "", what: "", delay: "", delayVsSource: "",
        preRing: "", postRing: "", frequency: "", when: "", down: "", irCaption: ""
    )

    static let phase: [DSPPhase: DSPKernelGuidePage] = [
        .linear: DSPKernelGuidePage(
            title: loc("Linear-phase"),
            familyLabel: loc("Same |H| as the brick-wall sinc"),
            what: loc("Hann-windowed interpolating sinc, cutoff at the original Nyquist. Peak at N/2. Brick-wall anti-imaging with Gibbs ringing on both sides of the peak."),
            delay: loc("N/2 output samples — several seconds at 1M taps."),
            delayVsSource: loc("Source plays now; you hear it later. The interpolator waits for the centred tap."),
            preRing: loc("Symmetric Gibbs pre-echo: oscillatory energy before the attack (a swish into hits)."),
            postRing: loc("Matching Gibbs post-echo after the attack. Same envelope as the pre-ring, mirrored."),
            frequency: loc("Same |H(f)| as min-phase, intermediate, and passband-linear when Passband is brick-wall. 95/99/90% roll off earlier."),
            when: loc("Reference listening, measurements, or when you want constant group delay and do not mind latency."),
            down: loc("Seconds of delay at 1M taps. Pre-ring on every hit. Heaviest digital ring of the sinc family."),
            irCaption: loc("Centred sinc · pre-echo + post-echo · peak at N/2. Sketch is 129 taps; live default is 1M.")
        ),
        .passbandLinear: DSPKernelGuidePage(
            title: loc("Passband linear"),
            familyLabel: loc("Same |H| as the brick-wall sinc"),
            what: loc("Same sinc magnitude. Phase is linear only through the audio-band passband; the stopband is min-phase."),
            delay: loc("Between min-phase and linear — far below N/2, not live with the source."),
            delayVsSource: loc("Shorter than linear-phase, still a real wait at 1M taps."),
            preRing: loc("Less pre-ring than linear (peak sits left of N/2), more than min-phase."),
            postRing: loc("Oscillatory post-ring; stopband energy behaves like min-phase."),
            frequency: loc("Same |H(f)| as the 1M Hann sinc. Linear phase only in the audio band."),
            when: loc("You want in-band linear phase without paying the full N/2 linear-phase delay."),
            down: loc("Not the same as linear-phase. Images in the stopband are min-phase. Delay is still not live."),
            irCaption: loc("Peak between min-phase and N/2 · same magnitude, mixed phase")
        ),
        .intermediate: DSPKernelGuidePage(
            title: loc("Intermediate-phase"),
            familyLabel: loc("Same |H| as the brick-wall sinc"),
            what: loc("Same sinc magnitude. Default Phase math blends unwrapped min-phase and −τω (SoX-style). Cepstral lifter is an option: same |H|, peak from a quefrency lifter instead of a spectral phase lerp."),
            delay: loc("Between min-phase and linear — more delay than min-phase, far below N/2."),
            delayVsSource: loc("Shorter than linear-phase. Still not live with the source at 1M taps."),
            preRing: loc("Less pre-echo than linear, more than min-phase."),
            postRing: loc("Less post-ring pile-up than min-phase, more than linear’s mirror."),
            frequency: loc("Same brick-wall |H(f)| as linear and min-phase when Passband is Nyquist."),
            when: loc("You want some of linear’s constant delay without the full pre-ring."),
            down: loc("Not linear-phase. Not min-phase. Not the hybrid mixer. Passband-linear is a different compromise (linear only in-band)."),
            irCaption: loc("Peak between min-phase and N/2 · phase blend")
        ),
        .minimum: DSPKernelGuidePage(
            title: loc("Min-phase"),
            familyLabel: loc("Same |H| as the brick-wall sinc"),
            what: loc("Same Hann sinc |H(f)|, converted with a real cepstrum so the peak sits at the start."),
            delay: loc("Tracks the source. Peak near t=0 — not N/2."),
            delayVsSource: loc("Playback stays with the source timeline (plus normal pipeline buffering)."),
            preRing: loc("Almost none. Energy before the peak is tiny compared with linear-phase."),
            postRing: loc("Gibbs energy moves after the attack: oscillatory tail, not a pre-echo."),
            frequency: loc("Same brick-wall |H(f)| as linear-phase. Only phase (delay and ring placement) changes."),
            when: loc("Live listening. Sharp imaging with attacks that do not swish in early."),
            down: loc("Phase is not linear. Post-ring is still Gibbs. Not a ringing-free kernel."),
            irCaption: loc("Peak at the start · almost no pre-echo · post-ring tail")
        ),
        .maximum: DSPKernelGuidePage(
            title: loc("Max-phase"),
            familyLabel: loc("Same |H| as the brick-wall sinc"),
            what: loc("Time-reversed min-phase. Same |H(f)|. The peak sits at the end of the kernel, so every Gibbs wiggle happens before the attack. Rarely useful for listening."),
            delay: loc("Almost N output samples — worse than linear-phase N/2."),
            delayVsSource: loc("You wait even longer than linear-phase. Not live with the source."),
            preRing: loc("Essentially the min-phase post-ring, played backward: a long oscillatory swish into the hit."),
            postRing: loc("Almost none after the peak."),
            frequency: loc("Same brick-wall |H| as min-phase when Passband is Nyquist."),
            when: loc("Measurement curiosity: hear what maximum-phase actually does."),
            down: loc("Pre-ring on everything. Longest delay in the picker. Not a listening default."),
            irCaption: loc("Peak at the end · pre-ring tail · reversed min-phase")
        ),
        .apodizing: DSPKernelGuidePage(
            title: loc("Apodizing"),
            familyLabel: loc("Trades stopband for less ring"),
            what: loc("Nyquist-aligned Kaiser sinc (20.0 → 22.05 kHz on 44.1 kHz masters), DC-matched. Flat through 20 kHz with deep stopband rejection at original Nyquist."),
            delay: loc("N/2 output samples — same multi-second wait as linear-phase at 1M taps."),
            delayVsSource: loc("Same lag as linear-phase. Apodizing does not reduce delay."),
            preRing: loc("Still centred Gibbs, but milder. Rolling off between 20 kHz and Nyquist strips mastering-ADC aliasing without dulling 19–20 kHz."),
            postRing: loc("Matching milder post-ring. Not ring-free."),
            frequency: loc("Not the brick-wall |H|. Earlier transition, weaker near-Nyquist. DC gain is matched only."),
            when: loc("Linear-phase listening where you want less source-filter ringing and will accept an earlier cutoff."),
            down: loc("Still N/2 delay. Still oscillatory Gibbs. Not the same |H| as the 1M sinc family."),
            irCaption: loc("Centred like linear · softer brick wall · still pre + post Gibbs")
        ),
        .mainLobe: DSPKernelGuidePage(
            title: loc("Main-lobe"),
            familyLabel: loc("Trades stopband for less ring"),
            what: loc("Only the first positive sinc lobe, packed at the start. Peak at L−1. No sidelobes, no oscillatory Gibbs. DC-matched."),
            delay: loc("About one input sample (peak at L−1) — not N/2."),
            delayVsSource: loc("Stays with the source. You are not waiting on a 1M centred kernel."),
            preRing: loc("None oscillatory. A short all-positive bump before the peak, not a Gibbs swish."),
            postRing: loc("Positive right half of the lobe, then zeros. Smear, not ringing."),
            frequency: loc("No brick wall: images are much softer than the 1M sinc. Same DC gain only."),
            when: loc("No oscillatory ring and live delay, if you accept weaker anti-imaging."),
            down: loc("Soft imaging. The array is still the selected tap count, so 1M still means a 1M-class FFT."),
            irCaption: loc("Positive lobe at the start · no sidelobes · rest of the buffer is zero")
        ),
        .gaussian: DSPKernelGuidePage(
            title: loc("Gaussian (never-ring)"),
            familyLabel: loc("Trades stopband for less ring"),
            what: loc("Causal all-positive Gaussian, peak at t=0, σ = 0.28×L, DC-matched. Every tap is ≥ 0, so the IR cannot oscillate through zero."),
            delay: loc("The short bump itself, not N/2. Peak is at tap 0."),
            delayVsSource: loc("Tracks the source. Delay is the Gaussian width, not a centred 1M FIR."),
            preRing: loc("None. Causal: nothing before t=0."),
            postRing: loc("Smooth positive decay. Smear / loss of tightness, not Gibbs."),
            frequency: loc("Softest images of the picker. Not a brick wall. Same DC as linear; |H(f)| is a wide Gaussian."),
            when: loc("Never-ring listening when image rejection is secondary to an all-positive kernel."),
            down: loc("Weakest anti-imaging. Not bit-perfect. 1M tap length still means a 1M-class FFT."),
            irCaption: loc("All taps ≥ 0 · peak at t=0 · smear, never oscillatory ring")
        ),
        .hybridBands: DSPKernelGuidePage(
            title: loc("Hybrid: bands"),
            familyLabel: loc("Dual interpolators"),
            what: loc("Default split is complementary 5 kHz FIR: lows through linear-phase sinc, highs through min-phase. HPSS is an option (harmonic→linear, percussive→min-phase). Min-phase is delayed to the linear peak so the paths do not comb."),
            delay: loc("Matches linear-phase: N/2 output samples. Alignment forces the min-phase path to wait."),
            delayVsSource: loc("Same multi-second lag as linear-phase at 1M taps. Band-splitting does not make it live."),
            preRing: loc("Bass/mids keep linear-phase pre-ring. Highs are min-phase (almost no pre-ring) after alignment."),
            postRing: loc("Lows: symmetric Gibbs. Highs: min-phase post-ring, delayed to the linear peak."),
            frequency: loc("Each path still has the brick-wall sinc |H|. Default crossover is complementary at Source rate; HPSS is a 75% overlap (25% hop) Hann STFT split (FFT capped at 1024)."),
            when: loc("Linear-phase fundamentals with min-phase treble, if you can live with linear delay."),
            down: loc("You still wait N/2 at 1M taps. Four interpolators run in parallel; wall-clock is about one stereo pass."),
            irCaption: loc("Both peaked at N/2. The heavier line is this click (mix delayed to the peak), not a 50/50 mix.")
        ),
        .hybridTransient: DSPKernelGuidePage(
            title: loc("Hybrid: transients"),
            familyLabel: loc("Dual interpolators"),
            what: loc("Sustained audio stays linear-phase; detected hits crossfade to aligned min-phase. Mix is linearly interpolated onto the high-rate grid, then delayed by the linear kernel peak so it lands when the interpolators emit the hit. Split can be the envelope detector or HPSS. Structure can share one Source FFT per channel (spectral mix) instead of four interpolators."),
            delay: loc("Matches linear-phase. Crossfading to min-phase does not drop the delay line."),
            delayVsSource: loc("Still the linear-phase wait. Transients change ring shape, not latency."),
            preRing: loc("Sustained: full linear pre-ring. Hits: pre-ring drops for ~40 ms hold (2 ms attack / 50 ms release)."),
            postRing: loc("Sustained: symmetric Gibbs. Hits: min-phase tail. Detector warms up 250 ms so startup is not a hit."),
            frequency: loc("Both paths are the brick-wall sinc |H|. The mix is time-varying, not a crossover."),
            when: loc("Linear-phase on tones, min-phase on attacks — if the detector agrees with what you hear."),
            down: loc("You still wait N/2. Mix follows the aligned impulse. Detector errors can still paint the wrong ring on a note."),
            irCaption: loc("The heavier line is this click: wait follows linear-phase; the hit leans aligned min-phase.")
        ),
    ]

    static let control: [DSPKernelGuideTopic: DSPKernelGuidePage] = [
        .soloDelta: DSPKernelGuidePage(
            title: loc("Solo delta"),
            familyLabel: loc("Diagnostic · not a Kernel"),
            what: loc("DSP Setup toggle (Hear ring only), not a Kernel case. Outputs linear minus aligned min-phase. You are listening to the ringing difference, not the music."),
            delay: loc("Whatever delay the hybrid already paid (linear-phase alignment)."),
            delayVsSource: loc("Still aligned to linear-phase. The difference is not a live feed of the source."),
            preRing: loc("Dominates the difference: linear’s pre-echo minus near-zero min-phase pre-echo."),
            postRing: loc("Residual of linear post-ring minus delayed min-phase post-ring."),
            frequency: loc("Not a filter for music. Residual of two brick-wall interpolators with different phase."),
            when: loc("Diagnosing what the two phase responses disagree on. Keep it off for listening."),
            down: loc("Not music. Easy to mistake for a more detailed kernel. Only available while a hybrid Kernel is selected."),
            irCaption: loc("Difference after alignment · diagnostic residue, not a listening kernel")
        ),
        .controlQuality: DSPKernelGuidePage(
            title: loc("Taps"),
            familyLabel: loc("Control · not a Kernel"),
            what: loc("Interpolator FIR length: 16k / 32k / 64k / 128k / 256k / 1M taps (all 2ⁿ). Longer = narrower transition, deeper stopband, more Gibbs, a bigger FFT."),
            delay: loc("Linear-phase delay is N/2 of whatever tap count you picked."),
            delayVsSource: loc("Min-phase still tracks the source at 1M; linear-phase waits seconds at 1M, tens of ms at 16k."),
            preRing: loc("More taps, longer oscillatory ring (same windowed-sinc shape, narrower transition)."),
            postRing: loc("Same as pre-ring for linear-phase; min-phase still dumps it after the peak."),
            frequency: loc("More taps → narrower transition around the Passband cutoff, deeper stopband for this Hann sinc."),
            when: loc("16k if hybrid@1M is sweating. 1M if you want the steepest brick wall this app offers."),
            down: loc("1M hybrid is four partitioned interpolators. More taps buy steepness, not a shorter delay for min-phase."),
            irCaption: ""
        ),
        .controlPassband: DSPKernelGuidePage(
            title: loc("Passband"),
            familyLabel: loc("Cutoff · sinc family"),
            what: loc("How much of the original Nyquist to keep. Brick-wall = 100% (this app’s default sinc |H|). 99% is a little earlier. 95% is the usual gentler cutoff. 90% is the most relaxed cutoff. Applies to linear, passband-linear, intermediate, min, max, and both hybrids."),
            delay: loc("Unchanged. Passband is cutoff, not group delay."),
            delayVsSource: loc("Same as the selected Kernel."),
            preRing: loc("Lower % → shorter Gibbs (wider transition, less steep)."),
            postRing: loc("Same trade: less ring, earlier rolloff."),
            frequency: loc("Brick-wall vs 95% (sketch at 129 taps)."),
            when: loc("95% for a bit less ring. Brick-wall if |H| at Nyquist is the point."),
            down: loc("95/90% are not the brick-wall |H|. Near-Nyquist source content is attenuated."),
            irCaption: loc("Brick-wall vs 95% at 129 taps. Earlier cutoff shortens the Gibbs tail.")
        ),
        .controlImaging: DSPKernelGuidePage(
            title: loc("Allow imaging"),
            familyLabel: loc("Sinc family"),
            what: loc("Lets energy above the passband through so the filter can be less steep (shorter echo). Tap count stays fixed, so this only moves the cutoff: 95% + imaging centres the transition between 95% and Nyquist; brick-wall + imaging pushes cutoff 5% past Nyquist (source to 22.05 kHz kept, first image not fully killed)."),
            delay: loc("Unchanged."),
            delayVsSource: loc("Unchanged."),
            preRing: loc("A bit shorter than the same passband with imaging off, because the transition is less steep."),
            postRing: loc("Same."),
            frequency: loc("95% with no imaging vs 95% plus the first leftover copy."),
            when: loc("Upsampling when you want a gentler transition. Never for a path that downsamples (this app does not downsample)."),
            down: loc("Images just above the old Nyquist leak. Harmless ultrasonics for 44.1→176.4; do not use if you need a hard kill of the first image."),
            irCaption: loc("Imaging lets a little of the first spectral copy through so the filter can be less steep.")
        ),
        .controlMultiplier: DSPKernelGuidePage(
            title: loc("Multiplier (target rate)"),
            familyLabel: loc("Integer L only"),
            what: loc("Whole-integer L only (2/4/8/16, or Auto to the DAC’s max). 44.1→176.4 is 4×. 44.1→48 is forbidden. Source stays at its native rate; only the HTTP/DAC pipe is upsampled."),
            delay: loc("Does not set kernel delay. L changes the interpolator grid and FFT cost (L inverse FFTs per channel)."),
            delayVsSource: loc("Unchanged by L for min-phase. Linear-phase delay is N/2 high-rate samples, so higher L is more seconds for the same tap count."),
            preRing: loc("Same kernel family; images move with L."),
            postRing: loc("Same."),
            frequency: loc("Cutoff is always relative to original Nyquist (1/L of the high-rate Nyquist)."),
            when: loc("Auto unless you want a specific integer multiple the renderer accepts."),
            down: loc("No 44.1→48, no HDMI-forced 48 k. This interpolator only does integer L. A source on another clock uses a standard sample-rate converter."),
            irCaption: ""
        ),
        .controlDither: DSPKernelGuidePage(
            title: loc("Dither"),
            familyLabel: loc("Last stage · not a control"),
            what: loc("Last stage after the interpolator. DSP on: 64-bit convolution quantized to 16-, 24-, or 32-bit with high-pass triangular dither (HP-TPDF at 2×; plus 1st-order noise shaping at 4×/8×, or psychoacoustic/ultrasonic shaping: 9th-order F-weighted at 16-bit 44.1/48 kHz, 3rd-order at 88.2/96 kHz, and 5th/7th-order ultrasonic at 16/24-bit 176.4–768 kHz). DSP off: packed bits, no dither."),
            delay: loc("N/A."),
            delayVsSource: loc("N/A."),
            preRing: loc("N/A."),
            postRing: loc("N/A."),
            frequency: loc("N/A."),
            when: loc("Nothing to choose. It is on whenever DSP is on. Shaping puts quantization noise into ultrasonics at 4×/8×."),
            down: loc("Packed 24- or 32-bit even from 16-bit Source. Not bit-perfect Source Out."),
            irCaption: ""
        ),
        .controlPrototype: DSPKernelGuidePage(
            title: loc("Prototype"),
            familyLabel: loc("Sinc |H| design · default Hann"),
            what: loc("Hann is the historical interpolating sinc window. Kaiser/Slepian (β=10–18) scales up on long kernels for up to −172 dB ultrasonic rejection at 1M taps. Remez/WLS is Parks–McClellan for N≤1023 and a weighted least-squares IFFT for longer kernels. Applies to the sinc family (not apodizing, main-lobe, or Gaussian)."),
            delay: loc("Unchanged. Prototype is the window / equiripple design, not group delay."),
            delayVsSource: loc("Same as the selected Kernel."),
            preRing: loc("Kaiser/Remez change sidelobe shape; delay placement still follows Kernel."),
            postRing: loc("Same."),
            frequency: loc("Hann vs Kaiser (sketch at 129 taps). DC gain is matched to Hann."),
            when: loc("Kaiser if you want more stopband at the same tap count. Remez if you want equiripple / WLS instead of a window."),
            down: loc("Not a claim that Kaiser or Remez sounds better. Hann stays the default so existing measurements stay comparable."),
            irCaption: loc("Same cutoff. Kaiser’s stopband is quieter; the sketch is 129 taps.")
        ),
        .controlPhaseMath: DSPKernelGuidePage(
            title: loc("Phase math"),
            familyLabel: loc("Intermediate only · default SoX lerp"),
            what: loc("How Intermediate is derived from the same |H|. SoX lerp blends unwrapped min-phase with −τω. Cepstral lifter uses a raised-cosine on anti-causal quefrency (α=0.5). Min-phase is still Kolmogorov / real cepstrum either way."),
            delay: loc("Still between min-phase and linear. The two maths put the peak in slightly different places."),
            delayVsSource: loc("Neither is live with the source at 1M taps."),
            preRing: loc("Both less than linear, more than min-phase. Not the same IR."),
            postRing: loc("Same trade, different sample-by-sample IR."),
            frequency: loc("Same |H|. SoX lerp vs cepstral lifter."),
            when: loc("Intermediate Kernel, if you want the quefrency lifter instead of the spectral phase blend."),
            down: loc("Does nothing unless Kernel is Intermediate. α=0 of the lifter is min-phase; this picker is the halfway setting only."),
            irCaption: loc("Same |H|. Peak location is the difference (spectral lerp vs quefrency lifter).")
        ),
        .controlHybridSplit: DSPKernelGuidePage(
            title: loc("Hybrid split"),
            familyLabel: loc("Hybrids and Transient bandwidth · default 5 kHz / envelope"),
            what: loc("How the two interpolators are fed. Bands: complementary 5 kHz FIR, or HPSS (harmonic→linear, percussive→min-phase). Transients: |Δx|/slow envelope, or HPSS mix from percussive vs harmonic energy. Dual paths stay delay-aligned."),
            delay: loc("Still the linear-phase wait. Split does not drop the alignment delay."),
            delayVsSource: loc("Same as Hybrid: bands / transients."),
            preRing: loc("Depends which path the split sends the hit through."),
            postRing: loc("Same."),
            frequency: loc("Not a third interpolator. HPSS is a 75% overlap (25% hop) Hann STFT median split at Source rate with Bark-adaptive percussive median width (±7–9 bins in bass to ±20 bins in treble) and stereo-linked max(L, R) energy detection. The FFT is capped at 1024 with a rate-scaled temporal history (17 hops at 44.1 kHz up to 65 hops at 192 kHz, ~0.09–0.10 s)."),
            when: loc("A hybrid Kernel or Transient bandwidth, if the 5 kHz / envelope split is the wrong cut for the music."),
            down: loc("HPSS hop is min(block, 1024)/4 with a 17–65 hop rate-scaled history and Bark-scaled spectral median. Mix is hop energy lerped across the hop. It is not a claim it detects transients better."),
            irCaption: ""
        ),
        .controlConvolve: DSPKernelGuidePage(
            title: loc("Structure"),
            familyLabel: loc("Interpolator realisation · default polyphase FFT"),
            what: loc("Polyphase FFT is the current partitioned overlap-add (one interpolator per path). Spectral mix is only offered with Hybrid: transients — one Source FFT per channel, two kernel delay lines. Halfband cascade and Transient bandwidth are only offered with a single-kernel Kernel. Halfband: log₂ L stages of 2× halfband FIRs; last stage uses the selected taps, earlier stages are 255 taps. Transient bandwidth: two min-phase interpolators (brick-wall on tones, 90% cutoff on transients) mixed by the envelope detector or HPSS."),
            delay: loc("Halfband: sum of short linear-phase 2× stages (not min-phase, not N/2 of 1M). Spectral mix: same delay as the hybrid. Transient bandwidth: min-phase — tracks the source."),
            delayVsSource: loc("Min-phase + polyphase still tracks the source. Transient bandwidth tracks the source. Halfband cascade does not — it is a linear-phase 2× chain."),
            preRing: loc("Halfband IRs are linear-phase sincs with even taps zeroed (except the centre). Transient bandwidth is min-phase on both paths, so pre-ring stays tiny."),
            postRing: loc("Brick-wall path: long min-phase Gibbs. 90% path: shorter post-ring. Halfband: matching linear-phase Gibbs on each 2× stage."),
            frequency: loc("Transient bandwidth: same prototype; cutoff 1/L vs 0.90/L. Sketch is 129-tap halfband (blue) plus the two min-phase kernels (orange brick, pink 90%)."),
            when: loc("Transient bandwidth if you want shorter ring on hits without mixing linear-phase and min-phase. Halfband for 2/4/8/16 on a single-kernel Kernel if you want cascaded 2×. Spectral mix only for Hybrid: transients."),
            down: loc("The Structure menu only lists combinations that drive the interpolator. None is a quality claim."),
            irCaption: loc("Structure choices, not Kernel phase. Halfband is centred; the two min-phase kernels share a peak.")
        ),
    ]

    static func namedConfigsPage() -> DSPKernelGuidePage {
        let names = DSPUserConfig.factory.map(\.name)
        let listed = names.joined(separator: ", ")
        return DSPKernelGuidePage(
            title: loc("Presets"),
            familyLabel: loc("\(names.count) shipped snapshots plus your saves"),
            what: loc("The dashboard Presets menu has \(listed) plus names you save. Loading a preset sets DSP on/off, multiplier, taps, Kernel, passband, imaging, prototype, phase math, hybrid split, and structure. Shipped names cannot be overwritten."),
            delay: loc("N/A."),
            delayVsSource: loc("N/A."),
            preRing: loc("N/A."),
            postRing: loc("N/A."),
            frequency: loc("N/A."),
            when: loc("MQT is the default: hybrid transients, Kaiser, HPSS, spectral mix. Tracks Source is the historical min-phase 1M brick-wall. Transient bandwidth mixes two min-phase cutoffs. Linear-phase is the N/2 reference. 90% min-phase rolls off earlier. Gaussian has no oscillatory ring. Bypass skips the FIR interpolator at 1× while keeping EQ, loudness, crossfeed, and the limiter active."),
            down: loc("A name is only a snapshot of parameters, not a claim that one preset sounds better."),
            irCaption: ""
        )
    }
}
