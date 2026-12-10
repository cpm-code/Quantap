#pragma once

#include <cstdio>
#include <cstring>

namespace quantap::native_test {

template <std::size_t MaxLines, std::size_t LineCap>
struct FixedLineLog {
    char lines[MaxLines][LineCap]{};
    int count = 0;

    void clear() { count = 0; }

    bool push(const char* text) {
        if (text == nullptr || count >= static_cast<int>(MaxLines)) {
            return false;
        }
        std::snprintf(lines[static_cast<std::size_t>(count)], LineCap, "%s", text);
        count += 1;
        return true;
    }

    [[nodiscard]] bool containsExact(const char* text) const {
        if (text == nullptr) {
            return false;
        }
        for (int i = 0; i < count; ++i) {
            if (std::strcmp(lines[static_cast<std::size_t>(i)], text) == 0) {
                return true;
            }
        }
        return false;
    }

    [[nodiscard]] bool containsSubstring(const char* needle) const {
        if (needle == nullptr) {
            return false;
        }
        for (int i = 0; i < count; ++i) {
            if (std::strstr(lines[static_cast<std::size_t>(i)], needle) != nullptr) {
                return true;
            }
        }
        return false;
    }

    [[nodiscard]] int indexOf(const char* text) const {
        if (text == nullptr) {
            return -1;
        }
        for (int i = 0; i < count; ++i) {
            if (std::strcmp(lines[static_cast<std::size_t>(i)], text) == 0) {
                return i;
            }
        }
        return -1;
    }

    [[nodiscard]] const char* lineAt(int index) const {
        if (index < 0 || index >= count) {
            return nullptr;
        }
        return lines[static_cast<std::size_t>(index)];
    }
};

template <std::size_t MaxN>
struct IntTrace {
    int items[MaxN]{};
    int count = 0;

    void clear() { count = 0; }

    bool push(int value) {
        if (count >= static_cast<int>(MaxN)) {
            return false;
        }
        items[static_cast<std::size_t>(count++)] = value;
        return true;
    }

    [[nodiscard]] int operator[](std::size_t index) const { return items[index]; }
};

template <std::size_t MaxSteps>
struct StepTrace {
    int steps[MaxSteps]{};
    int count = 0;

    void clear() { count = 0; }

    void note(int step) {
        if (count < static_cast<int>(MaxSteps)) {
            steps[static_cast<std::size_t>(count++)] = step;
        }
    }
};

template <std::size_t MaxLines, std::size_t LineCap>
struct AmountLineLog {
    FixedLineLog<MaxLines, LineCap> lines{};
    int amounts[MaxLines]{};

    void clear() {
        lines.clear();
        std::memset(amounts, 0, sizeof(amounts));
    }

    bool push(int32_t amount, const char* text) {
        if (!lines.push(text)) {
            return false;
        }
        amounts[lines.count - 1] = amount;
        return true;
    }

    [[nodiscard]] int32_t amountAt(int index) const {
        if (index < 0 || index >= lines.count) {
            return 0;
        }
        return amounts[index];
    }
};

} // namespace quantap::native_test
