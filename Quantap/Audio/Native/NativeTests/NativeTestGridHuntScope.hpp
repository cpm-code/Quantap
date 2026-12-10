#pragma once

#include "GridHuntListen.h"
#include "NativeTestAssert.hpp"

namespace quantap::grid_hunt_test {

struct GridHuntScope {
    QuantapGridHunt* const hunt;

    GridHuntScope() : hunt(quantap_grid_hunt_create()) { QUANTAP_NATIVE_EXPECT(hunt != nullptr); }

    explicit operator bool() const { return hunt != nullptr; }

    operator QuantapGridHunt*() const { return hunt; }

    QuantapGridHunt* operator->() const { return hunt; }

    ~GridHuntScope() {
        if (hunt != nullptr) {
            quantap_grid_hunt_destroy(hunt);
        }
    }
};

} // namespace quantap::grid_hunt_test
