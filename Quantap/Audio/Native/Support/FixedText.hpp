#pragma once

#include <cstddef>
#include <cstring>
#include <format>
#include <span>
#include <string>
#include <string_view>

/// Fixed-size NUL-terminated text buffers for chrome and logs off the audio callback.

struct FixedTextResult {
    std::size_t characters{}; /// chars written excluding NUL (snprintf-style count)
    bool truncated{false};
};

inline void copyCStr(char* dst, std::size_t cap, const char* src) {
    if (dst == nullptr || cap == 0) {
        return;
    }
    if (src == nullptr) {
        dst[0] = '\0';
        return;
    }
    const std::size_t n = std::strlen(src);
    if (n + 1 <= cap) {
        std::memcpy(dst, src, n + 1);
        return;
    }
    if (cap > 1) {
        std::memcpy(dst, src, cap - 1);
    }
    dst[cap - 1] = '\0';
}

template <std::size_t N>
inline void copyCStr(char (&dst)[N], const char* src) {
    copyCStr(dst, N, src);
}

inline void copyCStrSigned(char* dst, int cap, const char* src) {
    if (cap > 0) {
        copyCStr(dst, static_cast<std::size_t>(cap), src);
    }
}

inline void copyCStrView(char* dst, std::size_t cap, std::string_view src) {
    if (dst == nullptr || cap == 0) {
        return;
    }
    const std::size_t n = src.size() < cap - 1 ? src.size() : cap - 1;
    if (n > 0) {
        std::memcpy(dst, src.data(), n);
    }
    dst[n] = '\0';
}

inline void copyCStrViewSigned(char* dst, int cap, std::string_view src) {
    if (cap > 0) {
        copyCStrView(dst, static_cast<std::size_t>(cap), src);
    }
}

template <class... Args>
inline FixedTextResult formatInto(
    std::span<char> buf,
    std::format_string<Args...> fmt,
    Args&&... args) {
    FixedTextResult out{};
    if (buf.empty()) {
        return out;
    }
    const std::size_t cap = buf.size();
    const auto [end, size] =
        std::format_to_n(buf.data(), cap, fmt, std::forward<Args>(args)...);
    (void)end;
    out.characters = static_cast<std::size_t>(size);
    out.truncated = out.characters >= cap;
    const std::size_t term = out.truncated ? cap - 1 : out.characters;
    buf[term] = '\0';
    return out;
}

template <std::size_t N, class... Args>
inline FixedTextResult formatInto(
    char (&buf)[N],
    std::format_string<Args...> fmt,
    Args&&... args) {
    return formatInto(std::span<char, N>(buf), fmt, std::forward<Args>(args)...);
}

template <class... Args>
inline FixedTextResult formatIntoSigned(
    char* buf,
    int cap,
    std::format_string<Args...> fmt,
    Args&&... args) {
    if (buf == nullptr || cap <= 0) {
        return FixedTextResult{};
    }
    return formatInto(std::span<char>(buf, static_cast<std::size_t>(cap)), fmt, std::forward<Args>(args)...);
}

template <class... Args>
inline int formatIntoChecked(char* buf, std::size_t cap, std::format_string<Args...> fmt, Args&&... args) {
    if (buf == nullptr || cap == 0) {
        return 0;
    }
    const auto wrote = formatInto(std::span<char>(buf, cap), fmt, std::forward<Args>(args)...);
    return wrote.characters > 0 && !wrote.truncated ? 1 : 0;
}

template <class... Args>
inline int formatIntoCheckedSigned(
    char* buf,
    int cap,
    std::format_string<Args...> fmt,
    Args&&... args) {
    if (buf == nullptr || cap <= 0) {
        return 0;
    }
    return formatIntoChecked(buf, static_cast<std::size_t>(cap), fmt, std::forward<Args>(args)...);
}

/// Table-driven chrome: runtime format string with the same NUL truncation as `formatInto`.
template <class... Args>
inline FixedTextResult formatIntoRuntime(std::span<char> buf, std::string_view fmt, Args&&... args) {
    FixedTextResult out{};
    if (buf.empty()) {
        return out;
    }
    const std::size_t cap = buf.size();
    const std::string scratch = std::vformat(fmt, std::make_format_args(args...));
    const std::size_t n = scratch.size();
    out.characters = n;
    out.truncated = n >= cap;
    const std::size_t term = out.truncated ? cap - 1 : n;
    if (term > 0) {
        std::memcpy(buf.data(), scratch.data(), term);
    }
    buf[term] = '\0';
    return out;
}

/// Size-query + NUL write (UPnP XML build SOAP/device bodies).
inline int copyCStrNeed(const char* src, char* out, int cap) {
    if (src == nullptr) {
        src = "";
    }
    const int n = static_cast<int>(std::strlen(src));
    const int need = n + 1;
    if (out == nullptr || cap <= 0) {
        return need;
    }
    if (need > cap) {
        return need;
    }
    std::memcpy(out, src, static_cast<size_t>(n));
    out[n] = '\0';
    return need;
}

inline int copyCStrNeed(const std::string& s, char* out, int cap) {
    const int need = static_cast<int>(s.size()) + 1;
    if (out == nullptr || cap <= 0) {
        return need;
    }
    if (cap < need) {
        return need;
    }
    if (!s.empty()) {
        std::memcpy(out, s.data(), s.size());
    }
    out[s.size()] = '\0';
    return need;
}

/// Element/text slice write (UPnP XML parse); `cap == 0` is byte-length query only.
inline int copyBytesNeed(const char* src, int len, char* out, int cap) {
    if (len < 0) {
        len = 0;
    }
    if (cap == 0) {
        return len;
    }
    if (out == nullptr || cap <= 0) {
        return len;
    }
    if (len + 1 > cap) {
        out[0] = '\0';
        return len;
    }
    if (len > 0 && src != nullptr) {
        std::memcpy(out, src, static_cast<size_t>(len));
    }
    out[len] = '\0';
    return len;
}

/// Bounded copy; clears on overflow (DMR chrome / HTTP body bridges).
/// A null `out` or non-positive `cap` is a size probe and returns the source length.
inline int copyCStrOrFail(char* out, int cap, const char* src) {
    if (src == nullptr) {
        src = "";
    }
    const int n = static_cast<int>(std::strlen(src));
    if (out == nullptr || cap <= 0) {
        return n;
    }
    if (n + 1 > cap) {
        out[0] = '\0';
        return 0;
    }
    std::memcpy(out, src, static_cast<size_t>(n) + 1);
    return n;
}
