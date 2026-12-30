#include "DSPToneCurveBridge.h"
#include "TextOps.hpp"

#include "DSPPolicyBridge.h"
#include "DSPToneEQ.h"

#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include "FixedText.hpp"

using quantap::textOps::asciiIeq;
using quantap::textOps::upper;

namespace {

bool isFilterLine(const std::string& compact) {
    size_t i = 0;
    while (i < compact.size() && std::isspace(static_cast<unsigned char>(compact[i]))) ++i;
    return i + 6 <= compact.size() && asciiIeq(compact.substr(i, 6), "filter");
}

bool wordChar(unsigned char c) { return std::isalnum(c) != 0 || c == '_'; }

bool hasOffToken(const std::string& upper) {
    // :\s*OFF\b
    for (size_t i = 0; i < upper.size(); ++i) {
        if (upper[i] != ':') continue;
        size_t j = i + 1;
        while (j < upper.size() && std::isspace(static_cast<unsigned char>(upper[j]))) ++j;
        if (j + 3 <= upper.size() && upper.compare(j, 3, "OFF") == 0) {
            if (j + 3 == upper.size() || !wordChar(static_cast<unsigned char>(upper[j + 3]))) return true;
        }
    }
    return false;
}

bool hasNoneWord(const std::string& upper) {
    for (size_t i = 0; i + 4 <= upper.size(); ++i) {
        if (upper.compare(i, 4, "NONE") != 0) continue;
        if (i > 0 && wordChar(static_cast<unsigned char>(upper[i - 1]))) continue;
        if (i + 4 < upper.size() && wordChar(static_cast<unsigned char>(upper[i + 4]))) continue;
        return true;
    }
    return false;
}

std::vector<std::string> tokens(const std::string& upperLine) {
    std::vector<std::string> out;
    std::string cur;
    auto flush = [&]() {
        while (!cur.empty() && (cur.back() == ',' || cur.back() == ';')) cur.pop_back();
        size_t b = 0;
        while (b < cur.size() && (cur[b] == ',' || cur[b] == ';')) ++b;
        if (b < cur.size()) out.push_back(cur.substr(b));
        cur.clear();
    };
    for (char c : upperLine) {
        if (std::isspace(static_cast<unsigned char>(c)) || c == ':') {
            flush();
        } else {
            cur.push_back(c);
        }
    }
    flush();
    return out;
}

int32_t kindFromToken(const std::string& token) {
    const char* t = token.c_str();
    if (std::strcmp(t, "PK") == 0 || std::strcmp(t, "PEQ") == 0 || std::strcmp(t, "MODAL") == 0 || std::strcmp(t, "PEAK") == 0 || std::strcmp(t, "PEAKING") == 0)
        return quantapDSPTonePeak;
    if (std::strcmp(t, "LSC") == 0 || std::strcmp(t, "LSQ") == 0 || std::strcmp(t, "LS") == 0 || std::strcmp(t, "LOWSHELF") == 0)
        return quantapDSPToneLowShelf;
    if (std::strcmp(t, "HSC") == 0 || std::strcmp(t, "HSQ") == 0 || std::strcmp(t, "HS") == 0 || std::strcmp(t, "HIGHSHELF") == 0)
        return quantapDSPToneHighShelf;
    if (std::strcmp(t, "HPQ") == 0 || std::strcmp(t, "HP") == 0 || std::strcmp(t, "HIGHPASS") == 0)
        return quantapDSPToneLowCut;
    if (std::strcmp(t, "LPQ") == 0 || std::strcmp(t, "LP") == 0 || std::strcmp(t, "LOWPASS") == 0)
        return quantapDSPToneHighCut;
    if (std::strcmp(t, "NO") == 0 || std::strcmp(t, "NOTCH") == 0) return quantapDSPToneNotch;
    if (std::strcmp(t, "BP") == 0 || std::strcmp(t, "BANDPASS") == 0) return quantapDSPToneBandPass;
    if (std::strcmp(t, "BS") == 0 || std::strcmp(t, "BANDSTOP") == 0) return quantapDSPToneBandStop;
    return -1;
}

bool analogMatched(const std::string& compact) {
    // topology\s+analog[- ]?matched case insensitive
    const std::string u = upper(compact);
    const size_t at = u.find("TOPOLOGY");
    if (at == std::string::npos) return false;
    size_t i = at + 8;
    while (i < u.size() && std::isspace(static_cast<unsigned char>(u[i]))) ++i;
    if (u.compare(i, 6, "ANALOG") != 0) return false;
    i += 6;
    if (i < u.size() && (u[i] == '-' || u[i] == ' ')) ++i;
    return u.compare(i, 7, "MATCHED") == 0;
}

std::string normalizeNumericToken(const std::string& raw, bool allowThousandsComma) {
    size_t commas = 0;
    size_t dots = 0;
    size_t lastComma = std::string::npos;
    size_t lastDot = std::string::npos;
    for (size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] == ',') {
            commas += 1;
            lastComma = i;
        } else if (raw[i] == '.') {
            dots += 1;
            lastDot = i;
        }
    }
    std::string norm;
    norm.reserve(raw.size());
    if (commas > 0 && dots > 0) {
        if (lastComma > lastDot) {
            for (char c : raw) {
                if (c == '.') continue;
                norm.push_back(c == ',' ? '.' : c);
            }
        } else {
            for (char c : raw) {
                if (c != ',') norm.push_back(c);
            }
        }
        return norm;
    }
    if (commas > 1) {
        for (char c : raw) {
            if (c != ',') norm.push_back(c);
        }
        return norm;
    }
    if (commas == 1) {
        const size_t signOff = (!raw.empty() && (raw[0] == '+' || raw[0] == '-')) ? 1 : 0;
        const size_t beforeDigits = lastComma > signOff ? (lastComma - signOff) : 0;
        const size_t afterDigits = raw.size() - lastComma - 1;
        const bool isFrequencyThousands =
            allowThousandsComma &&
            beforeDigits >= 1 && beforeDigits <= 2 &&
            raw[signOff] >= '1' && raw[signOff] <= '9' &&
            afterDigits == 3 &&
            std::isdigit(static_cast<unsigned char>(raw[lastComma + 1])) != 0 &&
            std::isdigit(static_cast<unsigned char>(raw[lastComma + 2])) != 0 &&
            std::isdigit(static_cast<unsigned char>(raw[lastComma + 3])) != 0;
        for (char c : raw) {
            if (c == ',') {
                if (!isFrequencyThousands) norm.push_back('.');
            } else {
                norm.push_back(c);
            }
        }
        return norm;
    }
    return raw;
}

bool labeledNumber(const std::string& compact, const char* name, double* out) {
    const std::string key = name;
    const bool isFreqField = asciiIeq(key, "fc");
    for (size_t i = 0; i + key.size() < compact.size(); ++i) {
        if (i > 0 && wordChar(static_cast<unsigned char>(compact[i - 1]))) continue;
        if (!asciiIeq(compact.substr(i, key.size()), key)) continue;
        const unsigned char after = static_cast<unsigned char>(compact[i + key.size()]);
        if (after != ':' && after != '=' && !std::isspace(after)) continue;
        size_t j = i + key.size();
        while (j < compact.size() && (std::isspace(static_cast<unsigned char>(compact[j])) || compact[j] == ':' || compact[j] == '=')) ++j;
        if (j >= compact.size()) continue;
        size_t k = j;
        if (k < compact.size() && (compact[k] == '+' || compact[k] == '-')) ++k;
        bool hasDigit = false;
        while (k < compact.size()) {
            const char c = compact[k];
            if (std::isdigit(static_cast<unsigned char>(c)) != 0) {
                hasDigit = true;
                ++k;
            } else if (c == '.' || c == ',') {
                ++k;
            } else {
                break;
            }
        }
        if (!hasDigit) continue;
        if (k < compact.size() && (compact[k] == 'e' || compact[k] == 'E')) {
            size_t ePos = k + 1;
            if (ePos < compact.size() && (compact[ePos] == '+' || compact[ePos] == '-')) ++ePos;
            size_t eDigits = ePos;
            while (eDigits < compact.size() && std::isdigit(static_cast<unsigned char>(compact[eDigits])) != 0) ++eDigits;
            if (eDigits > ePos) k = eDigits;
        }
        std::string token = compact.substr(j, k - j);
        while (!token.empty() && (token.back() == ',' || token.back() == '.')) token.pop_back();
        if (token.empty()) continue;
        const std::string norm = normalizeNumericToken(token, isFreqField);
        char* end = nullptr;
        const double v = std::strtod(norm.c_str(), &end);
        if (end != norm.c_str() + norm.size() || !std::isfinite(v)) continue;
        *out = v;
        return true;
    }
    return false;
}

} // namespace

extern "C" {

QuantapToneImportFilter quantap_tone_import_filter_line(const char* line) {
    QuantapToneImportFilter out{};
    out.ok = 0;
    if (line == nullptr) return out;
    std::string compact = line;
    for (char& c : compact) {
        if (c == '\t') c = ' ';
    }
    if (!isFilterLine(compact)) return out;
    const std::string compactUpper = upper(compact);
    if (hasOffToken(compactUpper)) return out;
    if (hasNoneWord(compactUpper)) return out;
    int32_t kind = -1;
    for (const auto& tok : tokens(compactUpper)) {
        kind = kindFromToken(tok);
        if (kind >= 0) break;
    }
    if (kind < 0) return out;
    double fc = 0.0;
    double gain = 0.0;
    double q = 0.0;
    if (!labeledNumber(compact, "fc", &fc) || !(fc > 0.0)) return out;
    bool hasQ = labeledNumber(compact, "q", &q);
    double bw = 0.0;
    bool hasBW = labeledNumber(compact, "bw oct", &bw) || labeledNumber(compact, "bw/60", &bw) || labeledNumber(compact, "bw", &bw);
    labeledNumber(compact, "gain", &gain);
    if (!hasQ && hasBW) {
        q = quantap_tone_q_from_bandwidth_octaves(bw);
        hasQ = true;
    }
    const bool shelf = kind == quantapDSPToneLowShelf || kind == quantapDSPToneHighShelf;
    out.ok = 1;
    out.kind = kind;
    out.analogMatched = analogMatched(compact) ? 1 : 0;
    out.frequency = fc;
    out.gainDb = gain;
    out.q = hasQ ? q : (shelf ? 0.70 : 0.707);
    return out;
}

void quantap_tone_import_caption(int32_t format, int32_t dropped, int32_t count, char* out, int cap) {
    char buf[160];
    if (format == 2) {
        copyCStrSigned(out, cap, "Quantap curve");
        return;
    }
    if (format == 0) {
        if (dropped > 0) {
            (void)formatInto(buf, "Equalizer APO / AutoEq filters ({} extra skipped)", int(dropped));
        } else if (count == 1) {
            copyCStr(buf, sizeof(buf), "Equalizer APO / AutoEq filters (1 band)");
        } else {
            (void)formatInto(buf, "Equalizer APO / AutoEq filters ({} bands)", int(count));
        }
        copyCStrSigned(out, cap, buf);
        return;
    }
    if (dropped > 0) {
        (void)formatInto(buf, "GraphicEQ ({} nodes, {} extra skipped)", int(count), int(dropped));
    } else {
        (void)formatInto(buf, "GraphicEQ ({} nodes, log interpolation)", int(count));
    }
    copyCStrSigned(out, cap, buf);
}

void quantap_tone_import_apo_type(int32_t kind, char* out, int cap) {
    switch (int(kind)) {
    case quantapDSPTonePeak:
        copyCStrSigned(out, cap, "PK");
        break;
    case quantapDSPToneLowShelf:
        copyCStrSigned(out, cap, "LSC");
        break;
    case quantapDSPToneHighShelf:
        copyCStrSigned(out, cap, "HSC");
        break;
    case quantapDSPToneLowCut:
        copyCStrSigned(out, cap, "HP");
        break;
    case quantapDSPToneHighCut:
        copyCStrSigned(out, cap, "LP");
        break;
    case quantapDSPToneNotch:
    case quantapDSPToneBandStop:
        copyCStrSigned(out, cap, "NO");
        break;
    case quantapDSPToneBandPass:
        copyCStrSigned(out, cap, "BP");
        break;
    default:
        copyCStrSigned(out, cap, "PK");
        break;
    }
}

void quantap_dsp_tone_band_clamp(
    QuantapDSPToneBand in,
    double nyquist,
    int32_t usesSlope,
    int32_t usesTopology,
    QuantapDSPToneBand* out) {
    if (out == nullptr) return;
    *out = in;
    const double kMinHz = quantap_dsp_tone_band_min_hz();
    const double kMinQ = quantap_dsp_tone_q_min();
    const double kMaxQ = quantap_dsp_tone_q_max();
    const double kMinGain = quantap_dsp_tone_band_gain_min_db();
    const double kMaxGain = quantap_dsp_tone_band_gain_max_db();
    constexpr int kSlopes[] = {6, 12, 18, 24, 30, 36};
    const double top = nyquist * 0.90 > kMinHz + 1 ? nyquist * 0.90 : kMinHz + 1;
    double f = std::isfinite(in.frequency) ? in.frequency : kMinHz;
    if (f < kMinHz) f = kMinHz;
    if (f > top) f = top;
    out->frequency = f;
    double g = std::isfinite(in.gainDb) ? in.gainDb : 0.0;
    if (g < kMinGain) g = kMinGain;
    if (g > kMaxGain) g = kMaxGain;
    out->gainDb = g;
    double q = std::isfinite(in.q) ? in.q : 0.707;
    if (q < kMinQ) q = kMinQ;
    if (q > kMaxQ) q = kMaxQ;
    out->q = q;
    if (usesSlope != 0) {
        const int s = in.slopeCode >= 0 ? int(in.slopeCode) : 12;
        int nearest = 12;
        int best = 1000;
        for (int v : kSlopes) {
            const int d = v > s ? v - s : s - v;
            if (d < best) {
                best = d;
                nearest = v;
            }
        }
        out->slopeCode = int32_t(nearest);
    } else {
        out->slopeCode = -1;
    }
    if (usesTopology == 0) out->topologyCode = 0;
}

int32_t quantap_dsp_tone_band_shapes(int32_t enabled, int32_t usesGain, double gainDb) {
    if (enabled == 0) return 0;
    if (usesGain != 0) return std::fabs(gainDb) >= 0.05 ? 1 : 0;
    return 1;
}

} // extern "C"
