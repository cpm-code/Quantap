#include "LocalDACProgramInternal.hpp"

#include <cstring>
#include "FixedText.hpp"

namespace quantap {
namespace dacprog {

namespace {

int physicalBitsOf(const QuantapPhysicalASBD& pod) {
    return quantap_usb_integer_pcm_bit_depth(&pod);
}

void remember(
    uint32_t device, double rate, int bitDepth, int matchPipe, int hasWant, int wantBits, double target, int depth) {
    QuantapOutputClockSkipView entry{};
    entry.hasEntry = 1;
    entry.device = device;
    entry.rate = rate;
    entry.bitDepth = bitDepth;
    entry.matchPipe = matchPipe;
    entry.hasWantDeviceBits = hasWant;
    entry.wantDeviceBits = wantBits;
    entry.target = target;
    entry.depth = depth;
    rememberSkip(entry);
}

// Some drivers accept the set and keep another rate, width or alignment.
// The open path fills from the format read back, so only log the gap here.
void noteReadBack(uint32_t stream, const QuantapPhysicalASBD& want) {
    QuantapPhysicalASBD got{};
    if (getStreamPhysical(stream, &got) == noErr && quantap_usb_physical_read_back_matches(&want, &got) != 0) return;
    char line[160];
    (void)formatInto(line, "localDAC-clock physical read-back want={:.0f}/{}/{}/{:x} got={:.0f}/{}/{}/{:x}",
                     want.sampleRate, want.bitsPerChannel, want.bytesPerFrame, want.formatFlags,
                     got.sampleRate, got.bitsPerChannel, got.bytesPerFrame, got.formatFlags);
    logMix(1, line);
}

int cheapHit(
    uint32_t device, double rate, int bitDepth, int matchPipe, int hasWant, int wantBits, int hasNominal,
    double nominal, int hasBits, int bits) {
    const QuantapOutputClockSkipView skip = readSkip();
    return quantap_output_clock_skip_matches_cheap(
        skip.hasEntry,
        skip.device,
        skip.rate,
        skip.bitDepth,
        skip.matchPipe,
        skip.hasWantDeviceBits,
        skip.wantDeviceBits,
        skip.target,
        skip.depth,
        device,
        rate,
        bitDepth,
        matchPipe,
        hasWant,
        wantBits,
        hasNominal,
        nominal,
        hasBits,
        bits);
}

int maxAdvertised(const int* depths, int count) {
    if (count <= 0 || depths == nullptr) return 24;
    int maxDepth = depths[0];
    for (int i = 1; i < count; ++i) {
        if (depths[i] > maxDepth) maxDepth = depths[i];
    }
    return maxDepth;
}

QuantapPhysicalASBD picked(uint32_t stream, double rate, int depth, int* has) {
    QuantapPhysicalASBD chosen{};
    *has = 0;
    QuantapRangedPhysicalFormat available[256];
    const int count = copyStreamFormats(stream, available, 256);
    if (count > 0 && quantap_usb_choose_physical_format(available, count, rate, depth, &chosen) != 0) {
        *has = 1;
        return chosen;
    }
    QuantapPhysicalASBD current{};
    if (getStreamPhysical(stream, &current) != noErr) return chosen;
    if (quantap_hal_rate_matches(current.sampleRate, rate) != 0) {
        *has = 1;
        return current;
    }
    return chosen;
}

struct ResolvedClockTarget {
    double mTarget = 0;
    int mDepth = 0;
    bool mHasTarget = false;
    bool mHasDepth = false;
};

double resolveTargetRate(uint32_t device, double rate) {
    double rates[48];
    const int rateCount = copyNominalRates(device, rates, 48);
    return quantap_usb_resolved_nominal_rate(rate, rates, rateCount);
}

int resolveTargetDepth(uint32_t device, double target, int bitDepth, int matchPipe, int hasWant, int wantBits) {
    QuantapRangedPhysicalFormat formats[256];
    const int formatCount = copyDeviceFormats(device, formats, 256);
    int depths[8];
    const int depthCount = quantap_usb_physical_integer_bit_depths(formats, formatCount, target, depths, 8);
    const int maxDepth = maxAdvertised(depths, depthCount);
    return quantap_usb_physical_bit_depth(
        bitDepth, maxDepth, matchPipe, depthCount > 0 ? depths : nullptr, depthCount, hasWant, wantBits);
}

int clockAlreadyImpl(
    uint32_t device,
    double rate,
    int bitDepth,
    int matchPipe,
    int hasWant,
    int wantBits,
    ResolvedClockTarget* outResolved) {
    if (device == 0 || !(rate >= quantap_pcm_min_rate())) return 0;
    QuantapPhysicalASBD physical{};
    const int hasPhysical = readFirstPhysical(device, &physical);
    const int bits = hasPhysical ? physicalBitsOf(physical) : 0;
    const int hasBits = bits != 0;
    double nominal = 0;
    const int hasNominal = readNominal(device, &nominal);
    if (cheapHit(device, rate, bitDepth, matchPipe, hasWant, wantBits, hasNominal, nominal, hasBits, bits)) {
        return 1;
    }
    const double target = resolveTargetRate(device, rate);
    if (outResolved != nullptr) {
        outResolved->mTarget = target;
        outResolved->mHasTarget = true;
    }
    if (quantap_usb_nominal_clock_matches(hasNominal, nominal, target) == 0) return 0;
    const int depth = resolveTargetDepth(device, target, bitDepth, matchPipe, hasWant, wantBits);
    if (outResolved != nullptr) {
        outResolved->mDepth = depth;
        outResolved->mHasDepth = true;
    }
    if (hasBits && quantap_usb_integer_pcm_width(bits) != quantap_usb_integer_pcm_width(depth)) return 0;
    uint32_t streams[8];
    const int streamsN = copyOutputStreams(device, streams, 8);
    if (streamsN <= 0) return 0;
    for (int i = 0; i < streamsN; ++i) {
        int hasPick = 0;
        const QuantapPhysicalASBD want = picked(streams[i], target, depth, &hasPick);
        QuantapPhysicalASBD have{};
        if (!hasPick || getStreamPhysical(streams[i], &have) != noErr) return 0;
        if (quantap_usb_physical_clock_matches(&have, &want) == 0) return 0;
    }
    return 1;
}

} // namespace

int clockAlready(uint32_t device, double rate, int bitDepth, int matchPipe, int hasWant, int wantBits) {
    return clockAlreadyImpl(device, rate, bitDepth, matchPipe, hasWant, wantBits, nullptr);
}

int setOutputSampleRate(
    uint32_t device, double rate, int bitDepth, int matchPipe, int hasWant, int wantBits, int mixDump) {
    if (device == 0 || !(rate >= quantap_pcm_min_rate())) return 0;
    ResolvedClockTarget resolved{};
    if (clockAlreadyImpl(device, rate, bitDepth, matchPipe, hasWant, wantBits, &resolved)) {
        // The clock is already the rate sent to the DAC. The IO period still follows that rate.
        if (mixDump == 0) {
            double nominal = 0;
            if (readNominal(device, &nominal) == 0) return 0;
            if (setOutputBuffer(device, nominal) == 0) return 0;
        }
        if (resolved.mHasTarget && resolved.mHasDepth) {
            remember(device, rate, bitDepth, matchPipe, hasWant, wantBits, resolved.mTarget, resolved.mDepth);
        }
        return 1;
    }
    const double target = resolved.mHasTarget ? resolved.mTarget : resolveTargetRate(device, rate);
    const int depth = resolved.mHasDepth
                          ? resolved.mDepth
                          : resolveTargetDepth(device, target, bitDepth, matchPipe, hasWant, wantBits);
    if (mixDump) {
        logMix(2, "mix-clock skip mix-dump Set");
        return 1;
    }
    int wrotePhysical = 0;
    int physicalSetFailed = 0;
    if (!loopbackDriver(device)) {
        uint32_t streams[8];
        const int streamsN = copyOutputStreams(device, streams, 8);
        if (streamsN < 0) {
            return 0;
        }
        for (int i = 0; i < streamsN; ++i) {
            int hasPick = 0;
            const QuantapPhysicalASBD format = picked(streams[i], target, depth, &hasPick);
            if (!hasPick) {
                return 0;
            }
            QuantapPhysicalASBD current{};
            if (getStreamPhysical(streams[i], &current) == noErr &&
                quantap_usb_physical_clock_matches(&current, &format) != 0) {
                continue;
            }
            if (setStreamPhysical(streams[i], &format) == noErr) {
                wrotePhysical = 1;
                noteReadBack(streams[i], format);
            } else {
                physicalSetFailed = 1;
            }
        }
        if (physicalSetFailed) {
            return 0;
        }
        if (wrotePhysical) {
            char line[96];
            (void)formatInto(line, "localDAC-clock physical {:.0f} Hz", target);
            logMix(1, line);
        } else {
            uint32_t check[8];
            const int checkN = copyOutputStreams(device, check, 8);
            if (checkN < 0) {
                return 0;
            }
            for (int i = 0; i < checkN; ++i) {
                int hasPick = 0;
                const QuantapPhysicalASBD want = picked(check[i], target, depth, &hasPick);
                if (!hasPick) {
                    continue;
                }
                QuantapPhysicalASBD have{};
                if (getStreamPhysical(check[i], &have) != noErr ||
                    quantap_usb_physical_clock_matches(&have, &want) == 0) {
                    return 0;
                }
            }
        }
    }
    if (!wrotePhysical) {
        double nominal = 0;
        const int hasNominal = readNominal(device, &nominal);
        if (quantap_usb_nominal_clock_matches(hasNominal, nominal, target) == 0) {
            if (setNominalRate(device, target) != noErr) {
                return 0;
            }
            double landed = 0;
            if (readNominal(device, &landed) == 0 ||
                quantap_usb_nominal_clock_matches(1, landed, target) == 0) {
                return 0;
            }
            char line[96];
            (void)formatInto(line, "localDAC-clock Nominal {:.0f} Hz", target);
            logMix(1, line);
        }
    }
    if (setOutputBuffer(device, target) == 0) return 0;
    remember(device, rate, bitDepth, matchPipe, hasWant, wantBits, target, depth);
    return 1;
}

} // namespace dacprog
} // namespace quantap

int quantap_local_dac_program_set_output_sample_rate(uint32_t device, double rate, int bitDepth, int matchPipeDepth, int hasWantDeviceBits,
                                                     int wantDeviceBits, int isMusicMixDump) {
    return quantap::dacprog::setOutputSampleRate(
        device, rate, bitDepth, matchPipeDepth, hasWantDeviceBits, wantDeviceBits, isMusicMixDump);
}
