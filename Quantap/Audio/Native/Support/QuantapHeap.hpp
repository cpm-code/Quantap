#pragma once

#include <cstddef>
#include <cstdlib>
#include <memory>

/// Owner for `calloc` / `malloc` blocks.
struct QuantapFree {
    void operator()(void* p) const { std::free(p); }
};

template <typename T>
using QuantapHeapPtr = std::unique_ptr<T, QuantapFree>;

/// Zeroed storage for `count` elements, or null when the allocation fails.
template <typename T>
QuantapHeapPtr<T> quantapHeapCalloc(size_t count) {
    return QuantapHeapPtr<T>(static_cast<T*>(std::calloc(count, sizeof(T))));
}
