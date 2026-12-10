#pragma once

#include "NativeTestAssert.hpp"
#include "QuantapThreadPolicy.hpp"

#include <cmath>
#include <vector>

namespace quantap::native_test {

inline void fillOverlapInput(std::vector<double>& left, std::vector<double>& right, int pass) {
    for (int i = 0; i < static_cast<int>(left.size()); ++i) {
        left[static_cast<size_t>(i)] = 0.3 * std::sin(0.11 * i + pass);
        right[static_cast<size_t>(i)] = 0.2 * std::cos(0.19 * i + 0.3 * pass);
    }
    if (!left.empty()) left[0] = 1e-320;
    if (right.size() > 1) right[1] = -1e-310;
}

template <typename Body>
inline void expectOverlapMatchesSerialWithFTZ(
    void (*prepareFn)(), void (*setSerialFn)(int), Body&& body) {
    const int had = quantap_ftz_daz_enabled();
    if (prepareFn) prepareFn();
    for (int ftz = 0; ftz < 2; ++ftz) {
        if (ftz != 0)
            quantap_prefer_ftz_daz();
        else
            quantap_clear_ftz_daz();
        body(ftz);
    }
    if (setSerialFn) setSerialFn(0);
    if (had != 0)
        quantap_prefer_ftz_daz();
    else
        quantap_clear_ftz_daz();
}

template <typename Body>
inline void expectOverlapMatchesSerialWithFTZ(
    void (*prepareFn)(), void (*setSerialFn)(int), int (*postsFn)(), Body&& body) {
    expectOverlapMatchesSerialWithFTZ(prepareFn, setSerialFn, [&](int) {
        for (int serial = 1; serial >= 0; --serial) {
            setSerialFn(serial);
            const int posts = postsFn();
            body();
            const int after = postsFn();
            if (serial != 0)
                QUANTAP_NATIVE_EXPECT_EQ(after, posts);
            else
                QUANTAP_NATIVE_EXPECT(after > posts);
        }
    });
}

} // namespace quantap::native_test
