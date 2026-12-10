#pragma once

#include "FixedText.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <ranges>
#include <span>

inline void paintCopy(char* dst, std::size_t cap, const char* src) {
    copyCStr(dst, cap, src);
}

template <typename Paint>
inline void paintClear(Paint* out) {
    if (out == nullptr) return;
    *out = Paint{};
}

struct DSPKnobPaintRow {
    int32_t code{};
    const char* persist{};
    const char* picker{};
    const char* hearingPicker{};
    const char* shortLabel{};
    const char* whatItIs{};
    const char* hearingShort{};
    const char* hearingCaption{};
    int32_t menuSection{};
    int32_t usesGain{};
    int32_t usesTopology{};
    int32_t usesSlope{};
    double nyquistFraction{};
    int32_t designCode{};
};

struct SpectrumKnobPaintRow {
    int32_t code{};
    const char* persist{};
    const char* picker{};
    const char* help{};
    double numeric{};
    int32_t intNumeric{};
    int32_t flagA{};
    int32_t flagB{};
};

struct PaintScatterRow {
    int32_t code{};
    const char* persist{};
    const char* label{};
    const char* help{};
    double r{};
    double g{};
    double b{};
    int32_t aux{};
};

struct PaintLabelRow {
    int32_t code{};
    const char* label{};
};

struct PaintCodeIntRow {
    int32_t code{};
    int32_t value{};
};

// cppcheck-suppress-begin constStatement
#define QUANTAP_PAINT_COPY_FIELD(dstField, rowField) \
    if constexpr (requires { out->dstField; row.rowField; })                      \
    paintCopy(out->dstField, sizeof(out->dstField), row.rowField)

#define QUANTAP_PAINT_ASSIGN_FIELD(dstField, rowField) \
    if constexpr (requires { out->dstField; row.rowField; })                        \
    out->dstField = row.rowField

template <typename Paint, typename Row>
inline void paintFill(Paint* out, const Row& row) {
    if constexpr (requires { row.fill(out); }) {
        row.fill(out);
        return;
    }
    QUANTAP_PAINT_COPY_FIELD(persistBuf, persist);
    QUANTAP_PAINT_COPY_FIELD(pickerLabelBuf, picker);
    QUANTAP_PAINT_COPY_FIELD(hearingPickerLabelBuf, hearingPicker);
    QUANTAP_PAINT_COPY_FIELD(shortLabelBuf, shortLabel);
    QUANTAP_PAINT_COPY_FIELD(whatItIsBuf, whatItIs);
    QUANTAP_PAINT_COPY_FIELD(hearingShortBuf, hearingShort);
    QUANTAP_PAINT_COPY_FIELD(hearingCaptionBuf, hearingCaption);
    QUANTAP_PAINT_COPY_FIELD(helpBuf, help);
    QUANTAP_PAINT_ASSIGN_FIELD(menuSection, menuSection);
    QUANTAP_PAINT_ASSIGN_FIELD(usesGain, usesGain);
    QUANTAP_PAINT_ASSIGN_FIELD(usesTopology, usesTopology);
    QUANTAP_PAINT_ASSIGN_FIELD(usesSlope, usesSlope);
    QUANTAP_PAINT_ASSIGN_FIELD(nyquistFraction, nyquistFraction);
    QUANTAP_PAINT_ASSIGN_FIELD(designCode, designCode);
    QUANTAP_PAINT_ASSIGN_FIELD(numeric, numeric);
    QUANTAP_PAINT_ASSIGN_FIELD(intNumeric, intNumeric);
    QUANTAP_PAINT_ASSIGN_FIELD(flagA, flagA);
    QUANTAP_PAINT_ASSIGN_FIELD(flagB, flagB);
    QUANTAP_PAINT_COPY_FIELD(menuTitleBuf, menuTitle);
    QUANTAP_PAINT_COPY_FIELD(captionBuf, caption);
    QUANTAP_PAINT_COPY_FIELD(labelBuf, label);
    QUANTAP_PAINT_ASSIGN_FIELD(floor, floor);
    QUANTAP_PAINT_ASSIGN_FIELD(ceiling, ceiling);
    QUANTAP_PAINT_ASSIGN_FIELD(reference, reference);
    QUANTAP_PAINT_ASSIGN_FIELD(hasReference, hasReference);
    QUANTAP_PAINT_ASSIGN_FIELD(loudSpan, loudSpan);
    QUANTAP_PAINT_ASSIGN_FIELD(hasLoudSpan, hasLoudSpan);
    QUANTAP_PAINT_ASSIGN_FIELD(r, r);
    QUANTAP_PAINT_ASSIGN_FIELD(g, g);
    QUANTAP_PAINT_ASSIGN_FIELD(b, b);
    QUANTAP_PAINT_ASSIGN_FIELD(a, a);
    QUANTAP_PAINT_ASSIGN_FIELD(peakR, peakR);
    QUANTAP_PAINT_ASSIGN_FIELD(peakG, peakG);
    QUANTAP_PAINT_ASSIGN_FIELD(peakB, peakB);
    QUANTAP_PAINT_ASSIGN_FIELD(peakA, peakA);
}

#undef QUANTAP_PAINT_ASSIGN_FIELD
#undef QUANTAP_PAINT_COPY_FIELD
// cppcheck-suppress-end constStatement

template <typename Row, std::size_t Extent>
inline const Row* paintFindByCode(std::span<const Row, Extent> rows, int32_t code) {
    auto it = std::ranges::find(rows, code, &Row::code);
    return it == rows.end() ? nullptr : &*it;
}

template <typename Row, std::size_t Extent>
inline int32_t paintIntByCode(std::span<const Row, Extent> rows, int32_t code, int32_t fallback) {
    if (const Row* row = paintFindByCode(rows, code); row != nullptr) {
        if constexpr (requires { row->value; }) return row->value;
        if constexpr (requires { row->intNumeric; }) return row->intNumeric;
    }
    return fallback;
}

template <typename Row, std::size_t Extent>
inline const char* paintTextByCode(std::span<const Row, Extent> rows, int32_t code) {
    const Row* row = paintFindByCode(rows, code);
    if (row == nullptr) return "";
    if constexpr (requires { Row::label; })
        return row->label != nullptr ? row->label : "";
    if constexpr (requires { Row::persist; })
        return row->persist != nullptr ? row->persist : "";
    return "";
}

template <typename Row, std::size_t Extent>
inline int32_t paintParse(const char* raw, std::span<const Row, Extent> rows) {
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
inline void paintFromTable(Paint* out, std::span<const Row, Extent> rows, int32_t code) {
    if (out == nullptr) return;
    *out = Paint{};
    if (const Row* row = paintFindByCode(rows, code)) paintFill(out, *row);
}

template <typename Row, std::size_t Extent>
inline void paintScatter(
    int32_t code, std::span<const Row, Extent> rows,
    char* persist, std::size_t persistCap,
    char* label, std::size_t labelCap,
    char* help, std::size_t helpCap,
    double* r, double* g, double* b,
    const Row* defaultRow = nullptr) {
    const Row* row = paintFindByCode(rows, code);
    if (row == nullptr) row = defaultRow;
    paintCopy(persist, persistCap, "");
    if (label != nullptr && labelCap > 0) paintCopy(label, labelCap, "");
    if (help != nullptr && helpCap > 0) paintCopy(help, helpCap, "");
    if (r) *r = 0;
    if (g) *g = 0;
    if (b) *b = 0;
    if (row == nullptr) return;
    if (row->persist != nullptr) paintCopy(persist, persistCap, row->persist);
    if (label != nullptr && labelCap > 0 && row->label != nullptr) paintCopy(label, labelCap, row->label);
    if (help != nullptr && helpCap > 0 && row->help != nullptr) paintCopy(help, helpCap, row->help);
    if (r) *r = row->r;
    if (g) *g = row->g;
    if (b) *b = row->b;
}

template <typename Row, std::size_t Extent>
inline void paintHiddenPack(uint32_t hiddenBits, std::span<const Row, Extent> rows, char* out, std::size_t cap) {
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
inline uint32_t paintHiddenParse(const char* stored, int32_t maxCode, std::span<const Row, Extent> rows) {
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
        const int32_t code = paintParse(tok, rows);
        if (code >= 0 && code < maxCode) bits |= (uint32_t(1) << code);
    }
    return bits;
}

inline int32_t paintHiddenShows(uint32_t hiddenBits, int32_t code, int32_t maxCode) {
    if (code < 0 || code > maxCode) return 1;
    return (hiddenBits & (uint32_t(1) << code)) == 0 ? 1 : 0;
}

inline uint32_t paintHiddenToggled(uint32_t hiddenBits, int32_t code, int32_t maxCode) {
    if (code < 0 || code > maxCode) return hiddenBits;
    return hiddenBits ^ (uint32_t(1) << code);
}

template <typename Row, std::size_t Extent>
inline void paintLabelByCode(
    char* dst,
    std::size_t cap,
    std::span<const Row, Extent> rows,
    int32_t code,
    const char* fallback = nullptr) {
    if (dst == nullptr || cap == 0) return;
    if (const Row* row = paintFindByCode(rows, code); row != nullptr) {
        const char* text = paintTextByCode(rows, code);
        if (text[0] != '\0') {
            paintCopy(dst, cap, text);
            return;
        }
    }
    if (fallback != nullptr)
        paintCopy(dst, cap, fallback);
    else
        dst[0] = '\0';
}

inline int32_t paintAppendCommaField(char* buf, std::size_t cap, int32_t count, const char* name) {
    if (buf == nullptr || cap == 0 || name == nullptr) return count;
    const std::size_t used = std::strlen(buf);
    const std::size_t need = std::strlen(name) + (used > 0 ? 1 : 0);
    if (used + need + 1 > cap) return count;
    if (used > 0) {
        (void)formatInto(std::span<char>(buf + used, cap - used), ",{}", name);
    } else {
        paintCopy(buf, cap, name);
    }
    return count + 1;
}

// NOLINTBEGIN(bugprone-macro-parentheses)
#define QUANTAP_PAINT_PARSE_TABLE_DOOR(prefix, PaintStruct, table) \
    void prefix##_paint(int32_t code, PaintStruct* out) {          \
        paintFromTable(out, std::span{table}, code);               \
    }                                                              \
    int32_t prefix##_parse(const char* raw) {                      \
        return paintParse(raw, std::span{table});                  \
    }
// NOLINTEND(bugprone-macro-parentheses)

#define QUANTAP_SCATTER_PAINT_DOOR(prefix, table, defaultCode) \
    void prefix##_paint(                                       \
        int32_t code,                                          \
        char* persist,                                         \
        int persistCap,                                        \
        char* label,                                           \
        int labelCap,                                          \
        char* help,                                            \
        int helpCap) {                                         \
        paintScatter(                                          \
            code,                                              \
            std::span{table},                                  \
            persist,                                           \
            std::size_t(persistCap),                           \
            label,                                             \
            std::size_t(labelCap),                             \
            help,                                              \
            std::size_t(helpCap),                              \
            nullptr,                                           \
            nullptr,                                           \
            nullptr,                                           \
            paintFindByCode(std::span{table}, defaultCode));   \
    }

#define QUANTAP_SCATTER_PARSE_DOOR(prefix, table, defaultCode) \
    QUANTAP_SCATTER_PAINT_DOOR(prefix, table, defaultCode)     \
    int32_t prefix##_parse(const char* raw) {                  \
        return paintParse(raw, std::span{table});              \
    }
