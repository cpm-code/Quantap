#include "QuantapVersionDoor.h"
#include "QuantapVersionInternal.hpp"
#include <cctype>
#include <cstring>
#include <string>
#include "FixedText.hpp"

namespace {

using quantap::versionInternal::isASCIIDigits;
using quantap::versionInternal::kComponentMax;
using quantap::versionInternal::maturityCode;
using quantap::versionInternal::parseComponent;

constexpr const char* kUnstamped = "unstamped";
constexpr const char* kUnknownCommit = "unknown";

const char* maturityMark(int code) {
    switch (code) {
    case quantapQuantapMaturityBeta:
        return "\u03B2";
    case quantapQuantapMaturityGold:
        return "gold";
    default:
        return "\u03B1";
    }
}

bool leap(int year) { return year % 4 == 0 && (year % 100 != 0 || year % 400 == 0); }

bool civilDate(int year, int month, int day, int hour, int minute, int second) {
    if (month < 1 || month > 12 || hour < 0 || hour > 23 || minute < 0 || minute > 59 || second < 0 || second > 59)
        return false;
    const int lengths[] = {31, leap(year) ? 29 : 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return day >= 1 && day <= lengths[month - 1];
}

bool offsetIsValid(const char* offset) {
    if (std::strcmp(offset, "Z") == 0) return true;
    if (std::strlen(offset) != 5 || (offset[0] != '+' && offset[0] != '-')) return false;
    if (!std::isdigit(static_cast<unsigned char>(offset[1])) || !std::isdigit(static_cast<unsigned char>(offset[2])) || !std::isdigit(static_cast<unsigned char>(offset[3])) || !std::isdigit(static_cast<unsigned char>(offset[4])))
        return false;
    const int hour = (offset[1] - '0') * 10 + (offset[2] - '0');
    const int minute = (offset[3] - '0') * 10 + (offset[4] - '0');
    return hour >= 0 && hour <= 23 && minute >= 0 && minute <= 59;
}

int parseBuiltInto(const char* raw, char* out, int cap) {
    if (raw == nullptr || std::strcmp(raw, kUnstamped) == 0) return 0;
    const size_t n = std::strlen(raw);
    if (n != 20 && n != 24) return 0;
    auto d = [&](int i) { return std::isdigit(static_cast<unsigned char>(raw[i])) != 0; };
    if (!(d(0) && d(1) && d(2) && d(3) && raw[4] == '-' && d(5) && d(6) && raw[7] == '-' && d(8) && d(9) && raw[10] == 'T' && d(11) && d(12) && raw[13] == ':' && d(14) && d(15) && raw[16] == ':' && d(17) && d(18)))
        return 0;
    const int year = (raw[0] - '0') * 1000 + (raw[1] - '0') * 100 + (raw[2] - '0') * 10 + (raw[3] - '0');
    const int month = (raw[5] - '0') * 10 + (raw[6] - '0');
    const int day = (raw[8] - '0') * 10 + (raw[9] - '0');
    const int hour = (raw[11] - '0') * 10 + (raw[12] - '0');
    const int minute = (raw[14] - '0') * 10 + (raw[15] - '0');
    const int second = (raw[17] - '0') * 10 + (raw[18] - '0');
    if (year < 1 || second > 59) return 0;
    std::string offset;
    if (n == 20 && raw[19] == 'Z') {
        offset = "Z";
    } else if (n == 24 && (raw[19] == '+' || raw[19] == '-')) {
        offset.assign(raw + 19, 5);
    } else {
        return 0;
    }
    if (!offsetIsValid(offset.c_str()) || !civilDate(year, month, day, hour, minute, second)) return 0;
    copyCStrSigned(out, cap, raw);
    return 1;
}

int resolvedBuilt(const char* raw, int* has, char* buf, int cap) {
    *has = 0;
    if (buf != nullptr && cap > 0) buf[0] = '\0';
    if (raw == nullptr) return 1;
    if (std::strcmp(raw, kUnstamped) == 0) return 1;
    if (parseBuiltInto(raw, buf, cap) == 0) return 0;
    *has = 1;
    return 1;
}

void shortVersion(const QuantapVersion& v, char* out, int cap) {
    if (out == nullptr || cap <= 0) return;
    (void)formatInto(std::span<char>(out, size_t(cap)), "{}.{}.{}", v.major, v.minor, v.revision);
}

} // namespace

extern "C" {

void quantap_version_make(
    int32_t major, int32_t minor, int32_t revision,
    const char* built, const char* gitCommit, int32_t maturity,
    QuantapVersion* out) {
    if (out == nullptr) return;
    *out = QuantapVersion{};
    out->major = major;
    out->minor = minor;
    out->revision = revision;
    out->maturityCode = maturity;
    if (built != nullptr && built[0] != '\0') {
        out->hasBuilt = 1;
        copyCStrSigned(out->builtBuf, int(sizeof(out->builtBuf)), built);
    }
    if (gitCommit != nullptr && gitCommit[0] != '\0') {
        out->hasCommit = 1;
        copyCStrSigned(out->gitCommitBuf, int(sizeof(out->gitCommitBuf)), gitCommit);
    }
}

int32_t quantap_version_component(const char* raw) { return int32_t(parseComponent(raw)); }

int32_t quantap_version_parse_built(const char* raw, char* out, int cap) {
    return int32_t(parseBuiltInto(raw, out, cap));
}

int32_t quantap_version_semver_metadata(const char* built, char* out, int cap) {
    char parsed[40];
    if (parseBuiltInto(built, parsed, int(sizeof(parsed))) == 0) return 0;
    if (std::strlen(parsed) <= 19) return 0;
    char compact[24];
    int j = 0;
    for (int i = 0; i < 19 && parsed[i] != '\0' && j + 1 < int(sizeof(compact)); ++i) {
        if (std::isdigit(static_cast<unsigned char>(parsed[i])) || parsed[i] == 'T') compact[j++] = parsed[i];
    }
    compact[j] = '\0';
    const char* offset = parsed + 19;
    char tail[8];
    if (std::strcmp(offset, "Z") == 0) {
        copyCStrSigned(tail, int(sizeof(tail)), "Z");
    } else if (offset[0] == '+') {
        (void)formatInto(tail, "p{}", offset + 1);
    } else if (offset[0] == '-') {
        (void)formatInto(tail, "m{}", offset + 1);
    } else {
        return 0;
    }
    char* dest = out != nullptr ? out : parsed;
    const std::size_t destCap = out != nullptr ? size_t(cap) : sizeof(parsed);
    (void)formatInto(std::span<char>(dest, destCap), "{}.{}", compact, tail);
    return 1;
}

int32_t quantap_version_parse(
    const char* shortVersionText, const char* build, const char* rawBuilt,
    const char* rawMaturity, const char* gitCommit, QuantapVersion* out) {
    if (out == nullptr || shortVersionText == nullptr || build == nullptr) return 0;
    *out = QuantapVersion{};
    int parts[3] = {-1, -1, -1};
    int idx = 0;
    const char* p = shortVersionText;
    char tok[16];
    int t = 0;
    auto flush = [&]() {
        tok[t] = '\0';
        if (idx < 3) parts[idx++] = parseComponent(tok);
        t = 0;
    };
    int dots = 0;
    for (; *p != '\0'; ++p) {
        if (*p == '.') {
            ++dots;
            flush();
            continue;
        }
        if (t + 1 < int(sizeof(tok))) tok[t++] = *p;
    }
    flush();
    if (dots != 2 || idx != 3) return 0;
    const int buildNumber = parseComponent(build);
    if (parts[0] < 0 || parts[1] < 0 || parts[2] < 0 || buildNumber < 0 || buildNumber != parts[2]) return 0;
    int hasBuilt = 0;
    char builtBuf[40] = {};
    if (!resolvedBuilt(rawBuilt, &hasBuilt, builtBuf, int(sizeof(builtBuf)))) return 0;
    const int maturity = maturityCode(rawMaturity);
    if (maturity < 0) return 0;
    out->major = parts[0];
    out->minor = parts[1];
    out->revision = parts[2];
    out->hasBuilt = hasBuilt;
    copyCStrSigned(out->builtBuf, int(sizeof(out->builtBuf)), builtBuf);
    out->maturityCode = maturity;
    if (gitCommit != nullptr && gitCommit[0] != '\0') {
        out->hasCommit = 1;
        copyCStrSigned(out->gitCommitBuf, int(sizeof(out->gitCommitBuf)), gitCommit);
    }
    return 1;
}

int32_t quantap_version_bumped(QuantapVersion version, int32_t kind, QuantapVersion* out) {
    if (out == nullptr) return 0;
    QuantapVersion next = version;
    next.hasBuilt = 0;
    next.builtBuf[0] = '\0';
    switch (kind) {
    case quantapQuantapVersionBumpRelease:
        if (version.major >= kComponentMax) return 0;
        next.major = version.major + 1;
        next.minor = 0;
        break;
    case quantapQuantapVersionBumpUpdate:
        if (version.minor >= kComponentMax) return 0;
        next.minor = version.minor + 1;
        break;
    case quantapQuantapVersionBumpBuild:
        if (version.revision >= kComponentMax) return 0;
        next.revision = version.revision + 1;
        break;
    default:
        return 0;
    }
    *out = next;
    return 1;
}

void quantap_version_built(QuantapVersion version, char* out, int cap) {
    copyCStrSigned(out, cap, version.hasBuilt != 0 ? version.builtBuf : "");
}
void quantap_version_git_commit(QuantapVersion version, char* out, int cap) {
    copyCStrSigned(out, cap, version.hasCommit != 0 ? version.gitCommitBuf : "");
}
void quantap_version_short(QuantapVersion version, char* out, int cap) { shortVersion(version, out, cap); }

void quantap_version_build_number(QuantapVersion version, char* out, int cap) {
    if (out != nullptr && cap > 0) {
        (void)formatInto(std::span<char>(out, size_t(cap)), "{}", version.revision);
    }
}

void quantap_version_marked(QuantapVersion version, char* out, int cap) {
    char shortBuf[48];
    shortVersion(version, shortBuf, int(sizeof(shortBuf)));
    char* dest = out != nullptr ? out : shortBuf;
    const std::size_t destCap = out != nullptr ? size_t(cap) : sizeof(shortBuf);
    (void)formatInto(
        std::span<char>(dest, destCap), "{} {}", shortBuf, maturityMark(version.maturityCode));
}

void quantap_version_display(QuantapVersion version, char* out, int cap) {
    char marked[80];
    quantap_version_marked(version, marked, int(sizeof(marked)));
    if (version.hasBuilt == 0) {
        copyCStrSigned(out, cap, marked);
        return;
    }
    char* dest = out != nullptr ? out : marked;
    const std::size_t destCap = out != nullptr ? size_t(cap) : sizeof(marked);
    (void)formatInto(std::span<char>(dest, destCap), "{} \u00B7 {}", marked, version.builtBuf);
}

void quantap_version_git_tag(QuantapVersion version, char* out, int cap) {
    char shortBuf[48];
    shortVersion(version, shortBuf, int(sizeof(shortBuf)));
    char* dest = out != nullptr ? out : shortBuf;
    const std::size_t destCap = out != nullptr ? size_t(cap) : sizeof(shortBuf);
    (void)formatInto(std::span<char>(dest, destCap), "v{}", shortBuf);
}

void quantap_version_semver(QuantapVersion version, char* out, int cap) {
    char shortBuf[48];
    shortVersion(version, shortBuf, int(sizeof(shortBuf)));
    char meta[40];
    if (version.hasBuilt == 0 || quantap_version_semver_metadata(version.builtBuf, meta, int(sizeof(meta))) == 0) {
        copyCStrSigned(out, cap, shortBuf);
        return;
    }
    char* dest = out != nullptr ? out : shortBuf;
    const std::size_t destCap = out != nullptr ? size_t(cap) : sizeof(shortBuf);
    (void)formatInto(std::span<char>(dest, destCap), "{}+{}", shortBuf, meta);
}

void quantap_version_about_commit_line(const char* raw, char* out, int cap) {
    if (raw == nullptr || raw[0] == '\0' || std::strcmp(raw, kUnknownCommit) == 0) {
        copyCStrSigned(out, cap, "");
        return;
    }
    copyCStrSigned(out, cap, raw);
}

void quantap_version_log_line(int32_t ok, QuantapVersion version, char* out, int cap) {
    if (ok == 0) {
        copyCStrSigned(out, cap, "Quantap version unreadable");
        return;
    }
    char display[128];
    quantap_version_display(version, display, int(sizeof(display)));
    char* dest = out != nullptr ? out : display;
    const std::size_t destCap = out != nullptr ? size_t(cap) : sizeof(display);
    (void)formatInto(std::span<char>(dest, destCap), "Quantap {}", display);
}

} // extern "C"

namespace {

using quantap::versionInternal::maturityCode;
using quantap::versionInternal::parseComponent;

bool oneAssignment(const std::string& text, const char* name, std::string* value, size_t* pos, size_t* len) {
    int hits = 0;
    auto consider = [&](size_t at) {
        if (at != 0 && text[at - 1] != '\n') return;
        const size_t start = at + std::strlen(name) + 3;
        size_t end = start;
        while (end < text.size() && text[end] != '\n' && text[end] != '\r') ++end;
        ++hits;
        if (value != nullptr) *value = text.substr(start, end - start);
        if (pos != nullptr) *pos = at;
        if (len != nullptr) *len = end - at;
    };
    if (text.rfind(std::string(name) + " = ", 0) == 0) consider(0);
    size_t at = 0;
    while ((at = text.find(std::string("\n") + name + " = ", at)) != std::string::npos) {
        consider(at + 1);
        at += 1;
    }
    return hits == 1;
}

} // namespace

extern "C" {

int32_t quantap_version_file_parse(const char* text, QuantapVersion* out) {
    if (text == nullptr || out == nullptr) return 0;
    const std::string s(text);
    std::string majorS, minorS, revS, matS;
    if (!oneAssignment(s, "QUANTAP_MAJOR", &majorS, nullptr, nullptr)) return 0;
    if (!oneAssignment(s, "QUANTAP_MINOR", &minorS, nullptr, nullptr)) return 0;
    if (!oneAssignment(s, "QUANTAP_REVISION", &revS, nullptr, nullptr)) return 0;
    if (!oneAssignment(s, "QUANTAP_MATURITY", &matS, nullptr, nullptr)) return 0;
    const int major = parseComponent(majorS.c_str());
    const int minor = parseComponent(minorS.c_str());
    const int revision = parseComponent(revS.c_str());
    const int maturity = maturityCode(matS.c_str());
    if (major < 0 || minor < 0 || revision < 0 || maturity < 0) return 0;
    *out = QuantapVersion{};
    out->major = major;
    out->minor = minor;
    out->revision = revision;
    out->maturityCode = maturity;
    return 1;
}

int32_t quantap_version_file_setting(const char* text, int32_t maturity, char* out, int cap) {
    if (text == nullptr || out == nullptr || cap <= 0) return 0;
    QuantapVersion parsed{};
    if (quantap_version_file_parse(text, &parsed) == 0) return 0;
    const char* name = "alpha";
    if (maturity == quantapQuantapMaturityBeta)
        name = "beta";
    else if (maturity == quantapQuantapMaturityGold)
        name = "gold";
    else if (maturity != quantapQuantapMaturityAlpha)
        return 0;
    std::string s(text);
    size_t pos = 0, len = 0;
    std::string value;
    if (!oneAssignment(s, "QUANTAP_MATURITY", &value, &pos, &len)) return 0;
    s.replace(pos, len, std::string("QUANTAP_MATURITY = ") + name);
    if (int(s.size()) + 1 > cap) return 0;
    copyCStrSigned(out, cap, s.c_str());
    return 1;
}

int32_t quantap_version_file_applying(const char* text, int32_t kind, char* out, int cap) {
    if (text == nullptr || out == nullptr || cap <= 0) return 0;
    QuantapVersion parsed{};
    if (quantap_version_file_parse(text, &parsed) == 0) return 0;
    QuantapVersion next{};
    if (quantap_version_bumped(parsed, kind, &next) == 0) return 0;
    std::string s(text);
    auto replaceNum = [&](const char* name, int value) -> bool {
        size_t pos = 0, len = 0;
        std::string valueS;
        if (!oneAssignment(s, name, &valueS, &pos, &len)) return false;
        char line[64];
        (void)formatInto(line, "{} = {}", name, value);
        s.replace(pos, len, line);
        return true;
    };
    if (!replaceNum("QUANTAP_MAJOR", next.major) || !replaceNum("QUANTAP_MINOR", next.minor) ||
        !replaceNum("QUANTAP_REVISION", next.revision))
        return 0;
    if (int(s.size()) + 1 > cap) return 0;
    copyCStrSigned(out, cap, s.c_str());
    return 1;
}

} // extern "C"
