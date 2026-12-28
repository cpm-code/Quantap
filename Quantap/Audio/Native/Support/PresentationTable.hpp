#pragma once

#include "FixedText.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <ranges>
#include <span>

inline void presentationCopy(char* dst, std::size_t cap, const char* src) {
    copyCStr(dst, cap, src);
}

template <typename Paint>
inline void presentationClear(Paint* out) {
    if (out == nullptr) return;
    *out = Paint{};
}

struct DSPParameterPresentationRow {
    int32_t code{};
    const char* persist{};
    const char* picker{};
    const char* explainerPicker{};
    const char* shortLabel{};
    const char* whatItIs{};
    const char* explainerShort{};
    const char* explainerCaption{};
    int32_t menuSection{};
    int32_t usesGain{};
    int32_t usesTopology{};
    int32_t usesSlope{};
    double nyquistFraction{};
    int32_t designCode{};
};

struct SpectrumParameterPresentationRow {
    int32_t code{};
    const char* persist{};
    const char* picker{};
    const char* help{};
    double numeric{};
    int32_t intNumeric{};
    int32_t flagA{};
    int32_t flagB{};
};

struct PresentationScatterRow {
    int32_t code{};
    const char* persist{};
    const char* label{};
    const char* help{};
    double r{};
    double g{};
    double b{};
    int32_t aux{};
};

struct PresentationLabelRow {
    int32_t code{};
    const char* label{};
};

struct PresentationCodeIntRow {
    int32_t code{};
    int32_t value{};
};

// cppcheck-suppress-begin constStatement
#define QUANTAP_PRESENTATION_COPY_FIELD(dstField, rowField) \
    if constexpr (requires { out->dstField; row.rowField; })                             \
    presentationCopy(out->dstField, sizeof(out->dstField), row.rowField)

#define QUANTAP_PRESENTATION_ASSIGN_FIELD(dstField, rowField) \
    if constexpr (requires { out->dstField; row.rowField; })                               \
    out->dstField = row.rowField

template <typename Paint, typename Row>
inline void presentationFill(Paint* out, const Row& row) {
    if constexpr (requires { row.fill(out); }) {
        row.fill(out);
        return;
    }
    QUANTAP_PRESENTATION_COPY_FIELD(persistBuf, persist);
    QUANTAP_PRESENTATION_COPY_FIELD(pickerLabelBuf, picker);
    QUANTAP_PRESENTATION_COPY_FIELD(explainerPickerLabelBuf, explainerPicker);
    QUANTAP_PRESENTATION_COPY_FIELD(shortLabelBuf, shortLabel);
    QUANTAP_PRESENTATION_COPY_FIELD(whatItIsBuf, whatItIs);
    QUANTAP_PRESENTATION_COPY_FIELD(explainerShortBuf, explainerShort);
    QUANTAP_PRESENTATION_COPY_FIELD(explainerCaptionBuf, explainerCaption);
    QUANTAP_PRESENTATION_COPY_FIELD(helpBuf, help);
    QUANTAP_PRESENTATION_ASSIGN_FIELD(menuSection, menuSection);
    QUANTAP_PRESENTATION_ASSIGN_FIELD(usesGain, usesGain);
    QUANTAP_PRESENTATION_ASSIGN_FIELD(usesTopology, usesTopology);
    QUANTAP_PRESENTATION_ASSIGN_FIELD(usesSlope, usesSlope);
    QUANTAP_PRESENTATION_ASSIGN_FIELD(nyquistFraction, nyquistFraction);
    QUANTAP_PRESENTATION_ASSIGN_FIELD(designCode, designCode);
    QUANTAP_PRESENTATION_ASSIGN_FIELD(numeric, numeric);
    QUANTAP_PRESENTATION_ASSIGN_FIELD(intNumeric, intNumeric);
    QUANTAP_PRESENTATION_ASSIGN_FIELD(flagA, flagA);
    QUANTAP_PRESENTATION_ASSIGN_FIELD(flagB, flagB);
    QUANTAP_PRESENTATION_COPY_FIELD(menuTitleBuf, menuTitle);
    QUANTAP_PRESENTATION_COPY_FIELD(captionBuf, caption);
    QUANTAP_PRESENTATION_COPY_FIELD(labelBuf, label);
    QUANTAP_PRESENTATION_ASSIGN_FIELD(floor, floor);
    QUANTAP_PRESENTATION_ASSIGN_FIELD(ceiling, ceiling);
    QUANTAP_PRESENTATION_ASSIGN_FIELD(reference, reference);
    QUANTAP_PRESENTATION_ASSIGN_FIELD(hasReference, hasReference);
    QUANTAP_PRESENTATION_ASSIGN_FIELD(loudSpan, loudSpan);
    QUANTAP_PRESENTATION_ASSIGN_FIELD(hasLoudSpan, hasLoudSpan);
    QUANTAP_PRESENTATION_ASSIGN_FIELD(r, r);
    QUANTAP_PRESENTATION_ASSIGN_FIELD(g, g);
    QUANTAP_PRESENTATION_ASSIGN_FIELD(b, b);
    QUANTAP_PRESENTATION_ASSIGN_FIELD(a, a);
    QUANTAP_PRESENTATION_ASSIGN_FIELD(peakR, peakR);
    QUANTAP_PRESENTATION_ASSIGN_FIELD(peakG, peakG);
    QUANTAP_PRESENTATION_ASSIGN_FIELD(peakB, peakB);
    QUANTAP_PRESENTATION_ASSIGN_FIELD(peakA, peakA);
}

#undef QUANTAP_PRESENTATION_ASSIGN_FIELD
#undef QUANTAP_PRESENTATION_COPY_FIELD
// cppcheck-suppress-end constStatement

template <typename Row, std::size_t Extent>
inline const Row* presentationFindByCode(std::span<const Row, Extent> rows, int32_t code) {
    auto it = std::ranges::find(rows, code, &Row::code);
    return it == rows.end() ? nullptr : &*it;
}

template <typename Row, std::size_t Extent>
inline int32_t presentationIntByCode(std::span<const Row, Extent> rows, int32_t code, int32_t fallback) {
    if (const Row* row = presentationFindByCode(rows, code); row != nullptr) {
        if constexpr (requires { row->value; }) return row->value;
        if constexpr (requires { row->intNumeric; }) return row->intNumeric;
    }
    return fallback;
}

template <typename Row, std::size_t Extent>
inline const char* presentationTextByCode(std::span<const Row, Extent> rows, int32_t code) {
    const Row* row = presentationFindByCode(rows, code);
    if (row == nullptr) return "";
    if constexpr (requires { Row::label; })
        return row->label != nullptr ? row->label : "";
    if constexpr (requires { Row::persist; })
        return row->persist != nullptr ? row->persist : "";
    return "";
}

template <typename Row, std::size_t Extent>
inline int32_t presentationParse(const char* raw, std::span<const Row, Extent> rows) {
    if (raw == nullptr) return int32_t(-1);
    auto it = std::ranges::find_if(rows, [raw](const Row& row) {
        if (row.persist != nullptr && std::strcmp(raw, row.persist) == 0) return true;
        if constexpr (requires { row.alias; }) {
            if (row.alias != nullptr && std::strcmp(raw, row.alias) == 0) return true;
        }
        return false;
    });
    return it == rows.end() ? int32_t(-1) : it->code;
}

template <typename Paint, typename Row, std::size_t Extent>
inline void presentationFromTable(Paint* out, std::span<const Row, Extent> rows, int32_t code) {
    if (out == nullptr) return;
    *out = Paint{};
    if (const Row* row = presentationFindByCode(rows, code)) presentationFill(out, *row);
}

template <typename Row, std::size_t Extent>
inline void presentationScatter(
    int32_t code, std::span<const Row, Extent> rows,
    char* persist, std::size_t persistCap,
    char* label, std::size_t labelCap,
    char* help, std::size_t helpCap,
    double* r, double* g, double* b,
    const Row* defaultRow = nullptr) {
    const Row* row = presentationFindByCode(rows, code);
    if (row == nullptr) row = defaultRow;
    presentationCopy(persist, persistCap, "");
    if (label != nullptr && labelCap > 0) presentationCopy(label, labelCap, "");
    if (help != nullptr && helpCap > 0) presentationCopy(help, helpCap, "");
    if (r) *r = 0;
    if (g) *g = 0;
    if (b) *b = 0;
    if (row == nullptr) return;
    if (row->persist != nullptr) presentationCopy(persist, persistCap, row->persist);
    if (label != nullptr && labelCap > 0 && row->label != nullptr) presentationCopy(label, labelCap, row->label);
    if (help != nullptr && helpCap > 0 && row->help != nullptr) presentationCopy(help, helpCap, row->help);
    if (r) *r = row->r;
    if (g) *g = row->g;
    if (b) *b = row->b;
}

template <typename Row, std::size_t Extent>
inline void presentationHiddenPack(uint32_t hiddenBits, std::span<const Row, Extent> rows, char* out, std::size_t cap) {
    if (out == nullptr || cap == 0) return;
    out[0] = '\0';
    std::size_t pos = 0;
    bool first = true;
    for (const Row& row : rows) {
        const int32_t c = row.code;
        if (c < 0) continue;
        if ((hiddenBits & (uint32_t(1) << c)) == 0) continue;
        if (row.persist == nullptr) continue;
        if (!first) {
            if (pos + 1 >= cap) break;
            out[pos++] = ',';
        }
        first = false;
        const std::size_t n = std::strlen(row.persist);
        if (pos + n >= cap) break;
        std::memcpy(out + pos, row.persist, n);
        pos += n;
        out[pos] = '\0';
    }
}

template <typename Row, std::size_t Extent>
inline uint32_t presentationHiddenParse(const char* stored, int32_t maxCode, std::span<const Row, Extent> rows) {
    if (stored == nullptr || stored[0] == '\0') return 0;
    uint32_t bits = 0;
    const char* p = stored;
    while (*p != '\0') {
        while (*p == ',') ++p;
        if (*p == '\0') break;
        const char* start = p;
        while (*p != '\0' && *p != ',') ++p;
        char tok[32];
        const int n = int(p - start);
        if (n <= 0 || n >= int(sizeof(tok))) continue;
        std::memcpy(tok, start, std::size_t(n));
        tok[n] = '\0';
        const int32_t code = presentationParse(tok, rows);
        if (code >= 0 && code < maxCode) bits |= (uint32_t(1) << code);
    }
    return bits;
}

inline int32_t presentationHiddenShows(uint32_t hiddenBits, int32_t code, int32_t maxCode) {
    if (code < 0 || code > maxCode) return 1;
    return (hiddenBits & (uint32_t(1) << code)) == 0 ? 1 : 0;
}

inline uint32_t presentationHiddenToggled(uint32_t hiddenBits, int32_t code, int32_t maxCode) {
    if (code < 0 || code > maxCode) return hiddenBits;
    return hiddenBits ^ (uint32_t(1) << code);
}

// NOLINTBEGIN(bugprone-macro-parentheses)
#define QUANTAP_PRESENTATION_PARSE_TABLE_BRIDGE(prefix, PaintStruct, table) \
    void prefix##_presentation(int32_t code, PaintStruct* out) {            \
        presentationFromTable(out, std::span{table}, code);                 \
    }                                                                       \
    int32_t prefix##_parse(const char* raw) {                               \
        return presentationParse(raw, std::span{table});                    \
    }
// NOLINTEND(bugprone-macro-parentheses)

#define QUANTAP_SCATTER_PRESENTATION_BRIDGE(prefix, table, defaultCode) \
    void prefix##_presentation(                                         \
        int32_t code,                                                   \
        char* persist,                                                  \
        int persistCap,                                                 \
        char* label,                                                    \
        int labelCap,                                                   \
        char* help,                                                     \
        int helpCap) {                                                  \
        presentationScatter(                                            \
            code,                                                       \
            std::span{table},                                           \
            persist,                                                    \
            persistCap > 0 ? std::size_t(persistCap) : 0,               \
            label,                                                      \
            labelCap > 0 ? std::size_t(labelCap) : 0,                   \
            help,                                                       \
            helpCap > 0 ? std::size_t(helpCap) : 0,                     \
            nullptr,                                                    \
            nullptr,                                                    \
            nullptr,                                                    \
            presentationFindByCode(std::span{table}, defaultCode));     \
    }

#define QUANTAP_SCATTER_PRESENTATION_PARSE_BRIDGE(prefix, table, defaultCode) \
    QUANTAP_SCATTER_PRESENTATION_BRIDGE(prefix, table, defaultCode)           \
    int32_t prefix##_parse(const char* raw) {                                 \
        return presentationParse(raw, std::span{table});                      \
    }
