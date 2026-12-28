#pragma once

#include "FixedText.hpp"

#include <CoreFoundation/CoreFoundation.h>
#include <cstring>
#include <vector>

namespace quantap {
namespace format_coordinator {

inline void appendCString(std::vector<char>* blob, const char* s) {
    if (s == nullptr) s = "";
    blob->insert(blob->end(), s, s + std::strlen(s));
    blob->push_back(0);
}

inline void appendCFString(std::vector<char>* blob, CFStringRef s) {
    if (s == nullptr) return appendCString(blob, "");
    const CFIndex max =
        CFStringGetMaximumSizeForEncoding(CFStringGetLength(s), kCFStringEncodingUTF8) + 1;
    if (max <= 1) return appendCString(blob, "");
    std::vector<char> buf(static_cast<size_t>(max));
    appendCString(
        blob, CFStringGetCString(s, buf.data(), max, kCFStringEncodingUTF8) ? buf.data() : "");
}

inline void packNumber(std::vector<char>* blob, CFNumberRef num) {
    if (num == nullptr) return appendCString(blob, "");
    if (!CFNumberIsFloatType(num)) {
        int64_t i = 0;
        if (CFNumberGetValue(num, kCFNumberSInt64Type, &i)) {
            char tmp[32];
            (void)formatInto(tmp, "{}", static_cast<long long>(i));
            return appendCString(blob, tmp);
        }
    }
    double d = 0;
    if (!CFNumberGetValue(num, kCFNumberDoubleType, &d)) return appendCString(blob, "");
    char tmp[64];
    (void)formatInto(tmp, "{:.17g}", d);
    appendCString(blob, tmp);
}

inline void packUserInfo(CFDictionaryRef userInfo, std::vector<char>* blob) {
    blob->clear();
    if (userInfo != nullptr) {
        const CFIndex count = CFDictionaryGetCount(userInfo);
        std::vector<const void*> keys(static_cast<size_t>(count > 0 ? count : 0));
        std::vector<const void*> values(static_cast<size_t>(count > 0 ? count : 0));
        if (count > 0) CFDictionaryGetKeysAndValues(userInfo, keys.data(), values.data());
        for (CFIndex i = 0; i < count; ++i) {
            if (keys[i] == nullptr || CFGetTypeID(keys[i]) != CFStringGetTypeID()) continue;
            const void* value = values[i];
            if (value == nullptr) continue;
            const CFTypeID type = CFGetTypeID(value);
            if (type == CFStringGetTypeID()) {
                appendCFString(blob, static_cast<CFStringRef>(keys[i]));
                appendCFString(blob, static_cast<CFStringRef>(value));
            } else if (type == CFNumberGetTypeID()) {
                appendCFString(blob, static_cast<CFStringRef>(keys[i]));
                packNumber(blob, static_cast<CFNumberRef>(value));
            }
        }
    }
    blob->push_back(0);
}

} // namespace format_coordinator
} // namespace quantap
